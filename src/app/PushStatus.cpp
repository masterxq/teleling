// SPDX-License-Identifier: GPL-3.0-or-later
#include "PushStatus.h"

#include "bridge/CoreBackend.h"
#include "platform/PushReceiver.h"
#include "platform/Settings.h"
#include "sync/PushWatch.h"
#include "sync/SyncScheduler.h"

#include <QMetaEnum>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
qint64 msOf(const QDateTime &t)
{
    return t.isValid() ? t.toMSecsSinceEpoch() : 0;
}
}

PushStatus::PushStatus(CoreBackend *core, Settings *settings, PushReceiver *receiver, PushWatch *watch, SyncScheduler *scheduler,
                       QObject *parent)
    : QObject(parent)
    , m_core(core)
    , m_settings(settings)
    , m_receiver(receiver)
    , m_watch(watch)
{
    connect(watch, &PushWatch::carriesChanged, scheduler, &SyncScheduler::setPushCarries);
    connect(watch, &PushWatch::changed, this, &PushStatus::changed);
    connect(watch, &PushWatch::renewRequested, receiver, &PushReceiver::renew);

    connect(receiver, &PushReceiver::availableChanged, this, [this](bool available) {
        m_watch->setAvailable(available);
        Q_EMIT changed();
    });
    connect(receiver, &PushReceiver::connectedChanged, watch, &PushWatch::setConnected);
    connect(receiver, &PushReceiver::received, this, [this, scheduler] {
        m_watch->received();
        scheduler->pushReceived();
    });
    connect(receiver, &PushReceiver::endpointChanged, this, [this](const QString &endpoint, const QString &p256dh, const QString &auth) {
        m_set = true;
        m_core->command({{u"cmd"_s, u"push_set"_s}, {u"endpoint"_s, endpoint}, {u"p256dh"_s, p256dh}, {u"auth"_s, auth}});
    });
    connect(receiver, &PushReceiver::endpointGone, this, &PushStatus::clear);
    watch->setAvailable(receiver->isAvailable());
    watch->setConnected(receiver->isConnected());

    connect(settings, &Settings::pushModeChanged, this, [this] {
        apply();
        Q_EMIT changed();
    });
    connect(core, &CoreBackend::event, this, &PushStatus::onCoreEvent);
}

PushStatus::PushStatus(Settings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
{
    connect(settings, &Settings::pushModeChanged, this, &PushStatus::changed);
}

void PushStatus::enable()
{
    m_enabled = true;
    if (m_settings->pushMode() != Settings::PushMode::Connection) {
        m_receiver->listen();
    }
    apply();
}

QString PushStatus::mode() const
{
    switch (m_settings->pushMode()) {
    case Settings::PushMode::Auto:
        return u"auto"_s;
    case Settings::PushMode::Push:
        return u"push"_s;
    case Settings::PushMode::Connection:
        break;
    }
    return u"connection"_s;
}

void PushStatus::setMode(const QString &mode)
{
    m_settings->setPushMode(mode == "auto"_L1       ? Settings::PushMode::Auto
                                : mode == "push"_L1 ? Settings::PushMode::Push
                                                    : Settings::PushMode::Connection);
}

bool PushStatus::available() const
{
    return m_receiver && m_receiver->isAvailable();
}

QString PushStatus::state() const
{
    if (!m_watch) {
        return u"off"_s;
    }
    return QString::fromLatin1(QMetaEnum::fromType<PushWatch::State>().valueToKey(int(m_watch->state()))).toLower();
}

qint64 PushStatus::lastPush() const
{
    return m_watch ? msOf(m_watch->lastPush()) : 0;
}

qint64 PushStatus::fallbackUntil() const
{
    return m_watch ? msOf(m_watch->fallbackUntil()) : 0;
}

void PushStatus::setAccountState(const QString &state)
{
    if (state == "registered"_L1 || state == "unregistered"_L1) {
        setAccountReady(state == "registered"_L1);
    }
}

void PushStatus::setAccountReady(bool ready)
{
    if (m_accountKnown && ready == m_accountReady) {
        return;
    }
    m_accountKnown = true;
    m_accountReady = ready;
    setRegistration(ready ? m_core->query({{u"q"_s, u"push"_s}}).toObject() : QJsonObject());
    apply();
}

void PushStatus::apply()
{
    if (!m_enabled || !m_accountKnown) {
        return;
    }
    const bool wanted = m_accountReady && m_settings->pushMode() != Settings::PushMode::Connection;
    m_watch->setWanted(wanted);
    m_receiver->setRegistered(wanted);
    if (!wanted && m_accountReady && m_watch->registration() != PushWatch::Registration::None) {
        // Also one from the last time, without a push service now.
        m_set = true;
        clear();
    }
}

void PushStatus::clear()
{
    // Signing out ends the registration by itself.
    if (std::exchange(m_set, false) && m_accountReady) {
        m_core->command({{u"cmd"_s, u"push_clear"_s}});
    }
}

void PushStatus::onCoreEvent(const QString &type, const QJsonObject &payload)
{
    if (type == "account_state"_L1) {
        setAccountState(payload.value(u"state").toString());
    } else if (type == "push_state"_L1) {
        setRegistration(payload);
    } else if (type == "connection"_L1) {
        const QString state = payload.value(u"state").toString();
        m_watch->setLinked(state == "online"_L1 || state == "draining"_L1);
    } else if (type == "notify"_L1) {
        const qint64 at = payload.value(u"at").toInteger();
        m_watch->messageArrived(at > 0 ? QDateTime::fromMSecsSinceEpoch(at) : QDateTime());
    }
}

void PushStatus::setRegistration(const QJsonObject &payload)
{
    using Registration = PushWatch::Registration;
    const QString state = payload.value(u"state").toString();
    m_watch->setRegistration(state == "registered"_L1     ? Registration::Registered
                                 : state == "pending"_L1  ? Registration::Pending
                                 : state == "rejected"_L1 ? Registration::Rejected
                                                          : Registration::None);
}
