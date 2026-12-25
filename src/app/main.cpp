// SPDX-License-Identifier: GPL-3.0-or-later
#include "Application.h"
#include "CoreBoot.h"
#include "PushStatus.h"
#include "Services.h"
#include "UiSettings.h"
#include "bridge/RustCore.h"
#include "demo/DemoSession.h"
#include "log/Log.h"
#include "log/LogCategories.h"
#include "models/TelelingApi.h"
#include "models/PerfDiagnostics.h"
#include "models/RealDevices.h"
#include "models/TelelingModels.h"
#include "platform/AddressBook.h"
#include "platform/Settings.h"

#include <KAboutData>
#include <KDBusService>
#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <KSignalHandler>
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <csignal>
#include <functional>
#include <memory>

#include <unistd.h>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

using namespace Qt::StringLiterals;

namespace
{
struct Options {
    bool background = false;
    QStringList urls;
};

// Requests from outside (launcher, links) that arrive while the core is still starting wait until the attempt is
// over: before that the account state is unknown (the window would show the welcome page, commands would go
// nowhere).
class StartGate
{
public:
    void run(std::function<void()> action)
    {
        if (m_open) {
            action();
        } else {
            m_waiting.append(std::move(action));
        }
    }
    void setOpen(bool open)
    {
        m_open = open;
        while (m_open && !m_waiting.isEmpty()) {
            m_waiting.takeFirst()();
        }
    }

private:
    bool m_open = false;
    QList<std::function<void()>> m_waiting;
};

Options parse(QCommandLineParser &parser, const QStringList &arguments)
{
    parser.parse(arguments);
    Options o;
    o.background = parser.isSet(u"background"_s);
    o.urls = parser.positionalArguments();
    return o;
}

// tg:// links from the browser or other apps, and links to t.me given as arguments.
bool isTelegramLink(const QUrl &url)
{
    if (url.scheme() == "tg"_L1) {
        return true;
    }
    if (url.scheme() != "https"_L1 && url.scheme() != "http"_L1) {
        return false;
    }
    const QString host = url.host();
    return host.endsWith(".t.me"_L1) || QStringList{u"t.me"_s, u"telegram.me"_s, u"telegram.dog"_s}.contains(host);
}

void handleUrls(const QStringList &urls, TelelingApi *api, Application *app)
{
    for (const QString &url : urls) {
        if (isTelegramLink(QUrl(url))) {
            // Never logged: links carry invitations, phone numbers and log-in tokens.
            qCInfo(lcMain) << "link received";
            api->handleLink(url);
        } else {
            qCWarning(lcMain) << "not a Telegram link, ignored";
        }
        app->showWindow();
    }
}
}

int main(int argc, char *argv[])
{
    // KStatusNotifierItem builds a QMenu, so this has to be a widgets application.
    QApplication qapp(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    // One log stream from the first line on; level and file follow the settings (applied by Services).
    Log::install();
    KLocalizedString::setApplicationDomain("teleling");

    KAboutData about(u"teleling"_s,
                     i18n("Teleling"),
                     QStringLiteral(TELELING_VERSION),
                     i18n("Messenger for Telegram"),
                     KAboutLicense::GPL_V3,
                     i18n("Unofficial, uses the Telegram API."));
    about.setLicense(KAboutLicense::GPL_V3, KAboutLicense::OrLaterVersions);
    about.setOrganizationDomain("teleling.org");
    about.setDesktopFileName(u"org.teleling.Teleling"_s);
    KAboutData::setApplicationData(about);
    // KDBusService builds its bus name from the reversed organization domain and the application name. D-Bus
    // activation (DBusActivatable in the desktop file) expects the desktop file id, org.teleling.Teleling, and bus
    // names are case sensitive. Paths that would follow the application name are set explicitly below.
    QCoreApplication::setApplicationName(u"Teleling"_s);
    QApplication::setWindowIcon(QIcon::fromTheme(u"org.teleling.Teleling"_s));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    parser.addOption({u"background"_s, i18n("Start without a window and keep running in the background.")});
    parser.addOption({{u"demo"_s, u"mock"_s}, i18n("Show sample data instead of a Telegram account; nothing is stored.")});
    parser.addOption({{u"no-wallet"_s, u"no-keychain"_s}, i18n("Keep the database key in a file instead of the wallet.")});
    parser.addOption({u"data-dir"_s, i18n("Directory for account data and databases."), u"dir"_s});
    parser.addPositionalArgument(u"urls"_s, i18n("tg:// or https://t.me links to open."), u"[urls...]"_s);
    const QStringList startArguments = PerfDiagnostics::allowQmlProfiler(QCoreApplication::arguments());
    parser.process(startArguments);
    about.processCommandLine(&parser);

    // One instance per session; a second start forwards its arguments here.
    KDBusService dbusService(KDBusService::Unique);

    const Options options = parse(parser, startArguments);

    // The core's log joins the stream before any core starts; its filter follows Log::setLevel().
    RustCore::initLogging();

    // Demo mode: sample data and its own settings in a temporary directory; the user's data stays untouched.
    DemoSession *demo = parser.isSet(u"demo"_s) ? new DemoSession({}, &qapp) : nullptr;

    // The one settings store; the log level is known before anything else logs.
    Settings *settings = demo ? demo->settings() : new Settings(&qapp);
    Log::setSalt(settings->logSalt());
    Log::setLevel(settings->logLevel());
    Log::setFileEnabled(settings->logToFile());
    qCInfo(lcMain) << "Teleling" << TELELING_VERSION << "starting" << (options.background ? "in the background" : "");

    // Nothing else allows them: tests and the demo mode never touch the camera, the microphone or the position.
    if (!demo) {
        RealDevices::allow();
    }

    // Backend: the demo session's core, or the core on the user's data (started by CoreBoot below).
    RustCore *rustCore = demo ? nullptr : new RustCore(&qapp);
    CoreBackend *core = demo ? demo->core() : rustCore;

    // Window life cycle and platform services.
    Application *app = nullptr;
    Application::Ui ui;
    ui.module = u"org.teleling.ui"_s;
    ui.component = u"Main"_s;
    ui.prepare = [](QQmlApplicationEngine &engine) {
        KLocalization::setupLocalizedContext(&engine);
        TelelingModels::registerImageProviders(&engine);
    };
    app = new Application(ui, &qapp);
    auto *services = new Services(core, app, settings, &qapp);
    if (!demo) {
        // Now, before the event loop: the push that started the program is about to be handed over.
        services->push()->enable();
    }
    TelelingApi *api = TelelingModels::initialize(core, services->contacts());
    api->setSettings(new UiSettings(settings, &qapp, services->push()));
    // UI state of the QML pages (Settings in Main.qml); fixed, as the default file would follow the application name.
    api->setUiSettingsLocation(QUrl::fromLocalFile(
        demo ? demo->filePath(u"ui.conf"_s)
             : QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/teleling.org/teleling.conf"_s));
    if (demo) {
        services->addressBook()->setSourceModel(demo->phoneBook());
    }
    services->attachApi(api);

    // Further starts of the program (launcher, links, D-Bus activation).
    auto gate = std::make_shared<StartGate>();
    QObject::connect(&dbusService, &KDBusService::activateRequested, &qapp,
                     [&parser, api, app, gate](const QStringList &arguments, const QString &) {
                         const Options o = parse(parser, arguments);
                         gate->run([o, api, app] {
                             if (!o.urls.isEmpty()) {
                                 handleUrls(o.urls, api, app);
                             } else if (!o.background) {
                                 app->showWindow();
                             }
                         });
                     });
    // The desktop file declares no actions; any action request brings up the window.
    QObject::connect(&dbusService, &KDBusService::activateActionRequested, &qapp,
                     [app, gate](const QString &action, const QVariant &) {
                         qCDebug(lcMain) << "action requested:" << action;
                         gate->run([app] {
                             app->showWindow();
                         });
                     });
    QObject::connect(&dbusService, &KDBusService::openRequested, &qapp, [api, app, gate](const QList<QUrl> &urls) {
        qCDebug(lcMain) << "open requested with" << urls.size() << "link(s)";
        QStringList list;
        for (const QUrl &url : urls) {
            list << url.toString();
        }
        gate->run([list, api, app] {
            handleUrls(list, api, app);
        });
    });

    // Services, then the window or links of this start; then requests that came in meanwhile.
    auto startUi = [&options, services, api, app, gate] {
        services->start();
        if (!options.urls.isEmpty()) {
            handleUrls(options.urls, api, app);
        } else if (!options.background) {
            app->showWindow();
        }
        gate->setOpen(true);
    };

    if (rustCore) {
        QString dataDir = parser.value(u"data-dir"_s);
        if (dataDir.isEmpty()) {
            // Not AppDataLocation: that follows the application name.
            dataDir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/teleling"_s;
        }
        const bool useSecretService = !parser.isSet(u"no-wallet"_s);

        auto *boot = new CoreBoot(dataDir,
                                  useSecretService,
                                  {[rustCore](const QString &dir, const QString &key) {
                                       return rustCore->start(dir, key);
                                   },
                                   [rustCore] {
                                       return rustCore->shutdown();
                                   }},
                                  &qapp);
        // The start-up state for the UI. Without a window (start in the background) the tray and a notification
        // tell that nothing is received.
        QObject::connect(boot, &CoreBoot::attemptStarted, api, [api] {
            api->setCoreState(u"starting"_s);
        });
        QObject::connect(boot, &CoreBoot::failed, api, [api, services](CoreBoot::State state, const QString &message) {
            switch (state) {
            case CoreBoot::State::KeyFailed:
                api->setCoreState(u"keyFailed"_s, message);
                services->reportProblem(i18n("The wallet did not hand out the key for your messages."));
                break;
            case CoreBoot::State::DatabaseFailed:
                api->setCoreState(u"databaseFailed"_s, message);
                services->reportProblem(i18n("Your messages cannot be opened."));
                break;
            default:
                api->setCoreState(u"startFailed"_s, message);
                // The readable reason, without the core's error code.
                services->reportProblem(api->coreError());
                break;
            }
        });
        QObject::connect(boot, &CoreBoot::coreStarted, services, &Services::clearProblem);
        // Account state right away, not only once the core's first event arrives: requests waiting at the gate
        // (a link for example) depend on it.
        QObject::connect(boot, &CoreBoot::coreStarted, api, [api] {
            api->refresh();
            api->setCoreState(u"running"_s);
        });
        // Services and window come up after the first attempt, whatever its result. Later attempts (trying the
        // key again, starting over) close the gate while they run.
        QObject::connect(boot, &CoreBoot::attemptFinished, &qapp, [startUi, gate, started = false]() mutable {
            if (!std::exchange(started, true)) {
                startUi();
            } else {
                gate->setOpen(true);
            }
        });
        QObject::connect(boot, &CoreBoot::attemptStarted, &qapp, [gate] {
            gate->setOpen(false);
        });
        // "Try again" after a wallet or start error; "Start over" after data that does not open (old data kept aside).
        QObject::connect(api, &TelelingApi::retryStartRequested, boot, &CoreBoot::retry);
        QObject::connect(api, &TelelingApi::dataResetRequested, boot, &CoreBoot::resetData);
        boot->start();
    } else {
        startUi();
    }

    // Logout and shutdown end the session with SIGTERM (systemd), a terminal with SIGINT or SIGHUP: leave the event
    // loop so that the core is stopped properly below.
    for (const int signal : {SIGTERM, SIGINT, SIGHUP}) {
        KSignalHandler::self()->watchSignal(signal);
    }
    QObject::connect(KSignalHandler::self(), &KSignalHandler::signalReceived, &qapp, [](int signal) {
        qCInfo(lcMain) << "quitting on signal" << signal;
        QCoreApplication::quit();
    });

    const int rc = QApplication::exec();
    // The QML pages save what they hold (drafts) when they are destroyed: before the core stops, and the core gets a
    // moment to store it.
    app->releaseUi();
    QElapsedTimer waited;
    waited.start();
    while (core->busyCommands().contains(u"set_draft"_s) && waited.elapsed() < 2000) {
        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 50);
    }
    if (!CoreBoot::stopAndWait([core] {
            return core->shutdown();
        })) {
        // Settings are stored at every change and the log is flushed per line: nothing is left to write.
        qCWarning(lcMain) << "core still running, exiting without cleaning up";
        ::_exit(rc);
    }
    qCInfo(lcMain) << "core stopped, exiting";
    return rc;
}
