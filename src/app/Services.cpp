// SPDX-License-Identifier: GPL-3.0-or-later
#include "Services.h"

#include "Application.h"
#include "PushStatus.h"
#include "bridge/CoreBackend.h"
#include "log/Log.h"
#include "log/LogCategories.h"
#include "models/TelelingApi.h"
#include "platform/AddressBook.h"
#include "platform/ClockJumpDetector.h"
#include "platform/ContactDirectory.h"
#include "platform/NetworkMonitor.h"
#include "platform/Notifier.h"
#include "platform/PowerState.h"
#include "platform/PushReceiver.h"
#include "platform/Settings.h"
#ifdef TUXLING
#include "platform/LullRuns.h"
#endif
#include "platform/SleepMonitor.h"
#include "platform/TrayIndicator.h"
#include "platform/WakeupScheduler.h"
#include "sync/PushWatch.h"
#include "sync/SyncScheduler.h"

#include <KLocalizedString>
#include <KWindowSystem>
#include <QCoreApplication>
#include <QMetaEnum>

using namespace Qt::StringLiterals;

namespace
{
void useToken(const QString &token)
{
    if (!token.isEmpty()) {
        KWindowSystem::setCurrentXdgActivationToken(token);
    }
}

qint64 msOf(const QDateTime &t)
{
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}
}

Services::Services(CoreBackend *core, Application *app, Settings *settings, QObject *parent)
    : QObject(parent)
    , m_core(core)
    , m_app(app)
    , m_settings(settings)
    , m_network(new NetworkMonitor(this))
    , m_sleep(new SleepMonitor(this))
    , m_wakeup(new WakeupScheduler(this))
    , m_jump(new ClockJumpDetector(nullptr, this))
    , m_power(new PowerState(this))
    , m_scheduler(new SyncScheduler(core, m_sleep, m_wakeup, nullptr, Backoff(), this))
    , m_pushReceiver(new PushReceiver(this))
    , m_pushWatch(new PushWatch(nullptr, this))
    , m_push(new PushStatus(core, settings, m_pushReceiver, m_pushWatch, m_scheduler, this))
    , m_addressBook(new AddressBook(this))
    , m_contacts(new ContactDirectory(core, m_addressBook, this))
    , m_notifier(new Notifier(core, this))
    , m_tray(new TrayIndicator(core, this))
{
    // Scheduler inputs.
#ifdef TUXLING
    m_scheduler->setRunControl(new LullRuns(this));
#endif
    // The core learns the kind of network first, so that it connects over it right away. On another medium it opens
    // its connections anew by itself (not SyncScheduler::mediumChanged).
    connect(m_network, &NetworkMonitor::networkChanged, this, [this] { sendDeviceState(); });
    connect(m_network, &NetworkMonitor::mediumChanged, this, [this] { sendDeviceState(); });
    connect(m_network, &NetworkMonitor::meteredChanged, this, [this] { sendDeviceState(); });
    connect(m_network, &NetworkMonitor::networkChanged, m_scheduler, &SyncScheduler::setNetwork);
    connect(m_network, &NetworkMonitor::changed, m_scheduler, &SyncScheduler::networkChanged);
    // First: whether pushes still carry decides what the scheduler does for the sleep.
    connect(m_sleep, &SleepMonitor::aboutToSleep, m_pushWatch, &PushWatch::refresh);
    connect(m_sleep, &SleepMonitor::resumed, m_pushWatch, &PushWatch::refresh);
    connect(m_scheduler, &SyncScheduler::stateChanged, m_pushWatch, &PushWatch::refresh);
    connect(m_sleep, &SleepMonitor::aboutToSleep, m_scheduler, &SyncScheduler::prepareForSleep);
    connect(m_sleep, &SleepMonitor::resumed, m_scheduler, &SyncScheduler::resumed);
    connect(m_sleep, &SleepMonitor::resumed, m_jump, &ClockJumpDetector::rebase);
    connect(m_sleep, &SleepMonitor::resumed, m_network, &NetworkMonitor::recheck);
    connect(m_jump, &ClockJumpDetector::sleepDetected, m_scheduler, &SyncScheduler::resumed);
    connect(m_sleep, &SleepMonitor::availableChanged, m_jump, [this](bool available) {
        m_jump->setPolling(!available);
    });
    m_jump->setPolling(!m_sleep->isAvailable());
    connect(m_power, &PowerState::levelChanged, m_scheduler, &SyncScheduler::setPower);
    connect(m_app, &Application::windowVisibleChanged, m_scheduler, &SyncScheduler::setWindowVisible);

    // Settings.
    for (auto signal : {&Settings::syncModeChanged, &Settings::wakeIntervalChanged, &Settings::nightStretchChanged,
                        &Settings::nightHoursChanged, &Settings::lowBatteryStretchChanged,
                        &Settings::notificationPreviewChanged, &Settings::inlineReplyChanged,
                        &Settings::notificationsEnabledChanged, &Settings::windowReleaseDelayChanged,
                        &Settings::logLevelChanged, &Settings::logToFileChanged}) {
        connect(m_settings, signal, this, &Services::applySettings);
    }
    connect(m_settings, &Settings::autoDownloadMaxBytesChanged, this, [this] { sendDeviceState(); });
    connect(m_settings, &Settings::autoDownloadOnMeteredChanged, this, [this] { sendDeviceState(); });

    m_contacts->followSettings(m_settings);

    // Notifications and tray open the window.
    m_notifier->setContacts(m_contacts);
    connect(m_notifier, &Notifier::openThread, this, [this](const QString &thread, const QString &token) {
        useToken(token);
        m_app->openThread(thread);
    });
    connect(m_notifier, &Notifier::problemActivated, this, [this](const QString &token) {
        useToken(token);
        m_app->showWindow();
    });
    connect(m_tray, &TrayIndicator::activateRequested, this, [this](const QString &token) {
        useToken(token);
        m_app->showWindow();
    });
    connect(m_tray, &TrayIndicator::openThreadRequested, this, [this](const QString &thread, const QString &token) {
        useToken(token);
        m_app->openThread(thread);
    });
    connect(m_app, &Application::windowVisibleChanged, this, [this](bool visible) {
        if (visible) {
            return;
        }
        m_notifier->setActiveThread({});
        if (m_api) {
            m_api->setWindowActive(false);
        }
        if (!m_settings->runInBackground()) {
            qCInfo(lcMain) << "window closed, not running in the background: quitting";
            QCoreApplication::quit();
        }
    });

    connect(m_scheduler, &SyncScheduler::stateChanged, this, &Services::publishSyncStatus);
    connect(m_scheduler, &SyncScheduler::statusChanged, this, &Services::publishSyncStatus);
    connect(m_scheduler, &SyncScheduler::lastSyncChanged, this, &Services::publishSyncStatus);
    connect(m_scheduler, &SyncScheduler::nextSyncChanged, this, &Services::publishSyncStatus);

    connect(m_core, &CoreBackend::event, this, &Services::onCoreEvent);
    applySettings();
}

void Services::attachApi(TelelingApi *api)
{
    m_api = api;
    // The chat on screen gets no notifications.
    const auto updateActiveThread = [this] {
        const QString thread = m_api->windowActive() ? m_api->activeThread() : QString();
        m_notifier->setActiveThread(thread);
        m_notifier->setWindowActive(m_api->windowActive());
    };
    connect(api, &TelelingApi::activeThreadChanged, this, updateActiveThread);
    connect(api, &TelelingApi::windowActiveChanged, this, updateActiveThread);
    connect(api, &TelelingApi::windowActiveChanged, this, [this] { sendDeviceState(); });
    connect(api, &TelelingApi::openThreadRequested, m_app, &Application::openThread);
    connect(api, &TelelingApi::fetchRequested, m_scheduler, &SyncScheduler::fetchNow);
    // "Reply" from a notification: open the window on the thread, then focus the input there.
    connect(m_notifier, &Notifier::replyRequested, this, [this](const QString &thread, const QString &token) {
        useToken(token);
        m_app->openThread(thread);
        QMetaObject::invokeMethod(m_api, [this, thread] { m_api->focusComposer(thread); }, Qt::QueuedConnection);
    });
    connect(m_notifier, &Notifier::devicesRequested, this, [this](const QString &token) {
        useToken(token);
        m_api->openDevices();
        m_app->showWindow();
    });

    publishSyncStatus();
}

void Services::start()
{
    m_scheduler->setNetwork(m_network->network());
    m_scheduler->setPower(m_power->level());
    const QJsonObject account = m_core->query({{u"q"_s, u"account"_s}}).toObject();
    const QString state = account.value(u"state").toString();
    m_scheduler->setAccountReady(state == u"registered");
    m_push->setAccountState(state);
    applySettings();
    sendDeviceState(true);
    m_scheduler->start();
}

void Services::reportProblem(const QString &text)
{
    m_tray->setProblem(text);
    if (!m_app->windowVisible()) {
        m_notifier->showProblem(i18nc("@title notification", "Teleling cannot receive messages"), i18n("%1 Tap to open Teleling.", text));
    }
}

void Services::clearProblem()
{
    m_tray->setProblem({});
    m_notifier->clearProblem();
}

void Services::applySettings()
{
    Log::setLevel(m_settings->logLevel());
    Log::setFileEnabled(m_settings->logToFile());

    m_scheduler->setMode(m_settings->syncMode());
    m_scheduler->setWakeIntervalMinutes(m_settings->wakeInterval());
    m_scheduler->setNightStretch(m_settings->nightStretch());
    m_scheduler->setNightHours(m_settings->nightStartHour(), m_settings->nightEndHour());
    m_scheduler->setLowBatteryStretch(m_settings->lowBatteryStretch());

    m_notifier->setEnabled(m_settings->notificationsEnabled());
    m_notifier->setPreview(m_settings->notificationPreview());
    m_notifier->setInlineReply(m_settings->inlineReply());

    m_app->setEngineGracePeriod(std::chrono::seconds(m_settings->windowReleaseDelay()));
}

void Services::sendDeviceState(bool force)
{
    const auto send = [this, force](QJsonObject &sent, const QJsonObject &cmd) {
        if (force || cmd != sent) {
            sent = cmd;
            m_core->command(cmd);
        }
    };
    // Without a network the last kind stays: the scheduler disconnects, and the next network may be the same.
    QString type = m_sentNetwork.value(u"type").toString();
    if (type.isEmpty() || m_network->network() != Sync::Network::Offline) {
        const auto medium = m_network->medium();
        type = medium == NetworkMonitor::Medium::WiFi ? u"wifi"_s : medium == NetworkMonitor::Medium::Cellular ? u"mobile"_s : u"other"_s;
    }
    send(m_sentNetwork, QJsonObject{{u"cmd"_s, u"network"_s},
                                    {u"type"_s, type},
                                    {u"metered"_s, m_network->isMetered() && !m_settings->autoDownloadOnMetered()},
                                    {u"auto_download_max_bytes"_s, m_settings->autoDownloadMaxBytes()}});
    send(m_sentActive, QJsonObject{{u"cmd"_s, u"app_active"_s}, {u"active"_s, m_api && m_api->windowActive()}});
}

void Services::publishSyncStatus()
{
    if (!m_api) {
        return;
    }
    const QString state = QString::fromLatin1(QMetaEnum::fromType<SyncScheduler::State>().valueToKey(int(m_scheduler->state()))).toLower();
    m_api->setSyncStatus(state, m_scheduler->syncing(), msOf(m_scheduler->lastSync()), msOf(m_scheduler->nextSync()),
                         msOf(m_scheduler->retryAt()));
}

void Services::onCoreEvent(const QString &type, const QJsonObject &payload)
{
    if (type == "error"_L1) {
        const QString scope = payload.value(u"scope").toString();
        if (scope == "account"_L1) {
            reportProblem(i18n("Your account could not be loaded."));
        } else if (scope == "send"_L1 && !m_app->windowVisible()) {
            m_notifier->showFailure(i18nc("@title notification", "Message not sent"), i18n("Open Teleling to see which message failed."));
        }
    } else if (type == "account_state"_L1) {
        const QString state = payload.value(u"state").toString();
        if (state == "registered"_L1 || state == "unregistered"_L1) {
            // Comes after every start of the core (also a later one, after a key or start error) and after signing in.
            sendDeviceState(true);
        }
        if (state == "unregistered"_L1 && payload.value(u"reason").toString() == "session_ended"_L1) {
            m_sessionProblem = true;
            reportProblem(i18n("You were logged out from another device."));
        } else if (state == "registered"_L1 && m_sessionProblem) {
            m_sessionProblem = false;
            clearProblem();
        }
    }
}
