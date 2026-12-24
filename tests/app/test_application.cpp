// SPDX-License-Identifier: AGPL-3.0-or-later
// Window life cycle of Application with the real QML (sample data, offscreen): visibility of the first window,
// engine release after the grace period, and a rebuilt engine that still sees the Teleling singleton.
#include "Application.h"
#include "demo/DemoSession.h"
#include "TelelingApi.h"
#include "TelelingModels.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <QJsonArray>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

using namespace std::chrono_literals;
using namespace Qt::StringLiterals;

namespace
{
QStringList g_problems;
QStringList g_log;
QtMessageHandler g_previous = nullptr;

void messageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    g_log << msg;
    if (type != QtDebugMsg && type != QtInfoMsg
        && (msg.contains("org/teleling/ui"_L1) || msg.contains("Singleton"_L1) || msg.contains("is not available"_L1))
        && !msg.contains("not placed in the graphics scene"_L1)) {
        g_problems << msg;
    }
    if (g_previous)
        g_previous(type, ctx, msg);
}
}

class TestApplication : public QObject
{
    Q_OBJECT

private:
    DemoSession *m_demo = nullptr;
    TelelingApi *m_api = nullptr;

    Application::Ui ui() const
    {
        Application::Ui ui;
        ui.module = u"org.teleling.ui"_s;
        ui.component = u"Main"_s;
        ui.prepare = [](QQmlApplicationEngine &engine) {
            KLocalization::setupLocalizedContext(&engine);
            TelelingModels::registerImageProviders(&engine);
        };
        return ui;
    }

    QString firstThread() const
    {
        const QJsonArray threads = m_demo->core()->query({{u"q"_s, u"threads"_s}}).toArray();
        return threads.isEmpty() ? QString() : threads.first().toObject().value(u"id").toString();
    }

    // Shows and hides the window until the engine is released (at most a few rounds).
    static bool cycleUntilReleased(Application &app)
    {
        for (int round = 0; round < 3; ++round) {
            app.showWindow();
            if (!app.window())
                return false;
            QTest::qWait(50);
            app.window()->hide();
            if (QTest::qWaitFor([&] { return !app.hasEngine(); }, 1000))
                return true;
        }
        return false;
    }

private Q_SLOTS:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler(messageHandler);
        KLocalizedString::setApplicationDomain("teleling");
        m_demo = new DemoSession({}, this);
        m_api = m_demo->setUpModels();
        QVERIFY(m_api);
        QVERIFY(!firstThread().isEmpty());
    }

    void init()
    {
        g_problems.clear();
    }

    void cleanup()
    {
        QVERIFY2(g_problems.isEmpty(), qPrintable(g_problems.join(u'\n')));
    }

    // The main component is visible as soon as it is loaded (Kirigami windows default to visible); the
    // application must notice that, so closing the window releases the engine later.
    void firstWindowIsSeen()
    {
        Application app(ui());
        app.setEngineGracePeriod(10ms);
        QSignalSpy visible(&app, &Application::windowVisibleChanged);
        app.showWindow();
        QVERIFY(app.window());
        QVERIFY(app.window()->isVisible());
        QVERIFY(app.windowVisible());
        QCOMPARE(visible.count(), 1);
        QCOMPARE(visible.first().first().toBool(), true);

        app.window()->hide();
        QCOMPARE(visible.count(), 2);
        QCOMPARE(visible.last().first().toBool(), false);
        QVERIFY(!app.windowVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!app.hasEngine(), 1000);
    }

    // A rebuilt engine sees the same Teleling singleton; the page reads account state from it.
    void singletonAfterRebuild()
    {
        Application app(ui());
        app.setEngineGracePeriod(10ms);
        QVERIFY(cycleUntilReleased(app));
        QVERIFY(TelelingModels::api() == m_api);

        app.showWindow();
        QVERIFY(app.window());
        QTest::qWait(100);
        // Bindings of the new engine follow the singleton.
        m_api->setActiveThread(u"12345"_s);
        QCOMPARE(app.window()->property("currentThread").toString(), u"12345"_s);
        m_api->setActiveThread(QString());

        // And again: a second rebuild works the same way.
        QVERIFY(cycleUntilReleased(app));
        app.showWindow();
        QTest::qWait(100);
    }

    // Notification -> open chat -> focus the input, with a fresh engine.
    void openThreadAfterRebuild()
    {
        Application app(ui());
        app.setEngineGracePeriod(10ms);
        QVERIFY(cycleUntilReleased(app));
        QCOMPARE(m_api->activeThread(), QString());

        const QString thread = firstThread();
        QSignalSpy focus(m_api, &TelelingApi::composerFocusRequested);
        app.openThread(thread);
        QMetaObject::invokeMethod(m_api, "focusComposer", Qt::QueuedConnection, Q_ARG(QString, thread));
        QTRY_COMPARE(m_api->activeThread(), thread);
        QTRY_COMPARE(focus.count(), 1);
        QVERIFY(app.windowVisible());
    }

    // Whoever sends a login link would get into the account: from outside it never links a device, neither with the
    // window open nor when it waits for one, and its token stays out of the log.
    void loginLinkFromOutside_data()
    {
        QTest::addColumn<QString>("link");
        QTest::newRow("plain") << u"tg://login?token=SeCrEt"_s;
        QTest::newRow("slash") << u"tg://login/?token=SeCrEt"_s;
        QTest::newRow("no slashes") << u"tg:login?token=SeCrEt"_s;
        QTest::newRow("capitals") << u"TG://LOGIN?token=SeCrEt"_s;
        QTest::newRow("spaces") << u"  tg://login?token=SeCrEt "_s;
        QTest::newRow("encoded") << u"tg://log%69n?token=SeCrEt"_s;
    }
    void loginLinkFromOutside()
    {
        QFETCH(const QString, link);
        QStringList commands;
        int sessions = 0;
        const auto listening = connect(m_demo->core(), &CoreBackend::event, this, [&](const QString &type, const QJsonObject &payload) {
            if (type == "result"_L1) {
                commands << payload.value(u"cmd").toString();
                sessions = payload.value(u"data").toObject().value(u"sessions").toArray().size();
            }
        });
        const auto stop = qScopeGuard([&] {
            disconnect(listening);
        });
        const auto count = [&] {
            const qsizetype before = commands.count(u"sessions_load"_s);
            m_demo->core()->command({{u"cmd"_s, u"sessions_load"_s}});
            return QTest::qWaitFor([&] { return commands.count(u"sessions_load"_s) > before; }) ? sessions : -1;
        };
        const int devices = count();
        QVERIFY(devices > 0);
        g_log.clear();

        Application app(ui());
        m_api->handleLink(link);
        app.showWindow();
        QVERIFY(app.window());
        QTest::qWait(300);
        m_api->handleLink(link);
        QTest::qWait(300);
        // Taken by the window, and answered with a hint at most.
        QCOMPARE(m_api->takeLink(), QString());
        QCOMPARE(count(), devices);
        QVERIFY2(!commands.contains(u"device_link"_s), qPrintable(commands.join(u' ')));
        QVERIFY(std::ranges::none_of(g_log, [](const QString &line) {
            return line.contains(u"SeCrEt"_s);
        }));
    }
};

QTEST_MAIN(TestApplication)
#include "test_application.moc"
