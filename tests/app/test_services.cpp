// SPDX-License-Identifier: AGPL-3.0-or-later
// Services: what the core learns about the device (network, use of the window), and a session ended elsewhere.
// Runs on a private session bus without a system bus.
#include "Application.h"
#include "Services.h"
#include "Fakes.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "demo/DemoSession.h"
#include "platform/Settings.h"

#include <KSharedConfig>
#include <QDBusConnection>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

// The part of a notification server that shows and withdraws.
class NotificationServer : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
public:
    QStringList bodies;
    QList<QStringList> actions;
    QList<uint> closed;

public Q_SLOTS:
    Q_SCRIPTABLE QStringList GetCapabilities() { return {u"body"_s, u"actions"_s}; }
    Q_SCRIPTABLE QString GetServerInformation(QString &vendor, QString &version, QString &spec)
    {
        vendor = version = u"test"_s;
        spec = u"1.2"_s;
        return u"test"_s;
    }
    Q_SCRIPTABLE uint Notify(const QString &, uint, const QString &, const QString &, const QString &body, const QStringList &labels,
                             const QVariantMap &, int)
    {
        bodies << body;
        actions << labels;
        return uint(bodies.size());
    }
    Q_SCRIPTABLE void CloseNotification(uint id)
    {
        closed << id;
        Q_EMIT NotificationClosed(id, 3);
    }

Q_SIGNALS:
    Q_SCRIPTABLE void NotificationClosed(uint id, uint reason);
    Q_SCRIPTABLE void ActionInvoked(uint id, const QString &action);
};

class TestServices : public QObject
{
    Q_OBJECT

private:
    static QList<QJsonObject> sent(const FakeCore &core, const QString &cmd)
    {
        QList<QJsonObject> found;
        for (const QJsonObject &c : core.commands) {
            if (c.value(u"cmd").toString() == cmd) {
                found << c;
            }
        }
        return found;
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (!qEnvironmentVariableIsSet("TELELING_PRIVATE_BUS")) {
            QSKIP("needs a private session bus (run through ctest)");
        }
    }

    void deviceState()
    {
        QTemporaryDir tmp;
        QStringList log;
        FakeCore core(&log);
        core.queryReplies.insert(u"account"_s, QJsonObject{{u"state"_s, u"registered"_s}});
        Settings settings(KSharedConfig::openConfig(tmp.filePath(u"rc"_s), KConfig::SimpleConfig));
        Application app({});
        Services services(&core, &app, &settings);
        TelelingApi *api = TelelingModels::initialize(&core, services.contacts());
        services.attachApi(api);

        services.start();
        QCOMPARE(sent(core, u"network"_s).size(), 1);
        QCOMPARE(sent(core, u"network"_s).last().value(u"auto_download_max_bytes").toInteger(), 10 * 1024 * 1024);
        QVERIFY(sent(core, u"network"_s).last().contains(u"metered"));
        QVERIFY(sent(core, u"network"_s).last().contains(u"type"));
        QCOMPARE(sent(core, u"app_active"_s).size(), 1);
        QCOMPARE(sent(core, u"app_active"_s).last().value(u"active").toBool(true), false);
        QStringList order;
        for (const QJsonObject &c : std::as_const(core.commands)) {
            order << c.value(u"cmd").toString();
        }
        // First of all, whatever the network of this machine makes the scheduler do next.
        QCOMPARE(order.mid(0, 2), (QStringList{u"network"_s, u"app_active"_s}));

        // In use, and not any more.
        api->setWindowActive(true);
        QCOMPARE(sent(core, u"app_active"_s).size(), 2);
        QVERIFY(sent(core, u"app_active"_s).last().value(u"active").toBool());
        api->setWindowActive(false);
        QCOMPARE(sent(core, u"app_active"_s).size(), 3);
        QVERIFY(!sent(core, u"app_active"_s).last().value(u"active").toBool());

        // The setting goes to the core at once.
        settings.setAutoDownloadMaxBytes(0);
        QCOMPARE(sent(core, u"network"_s).last().value(u"auto_download_max_bytes").toInteger(-1), 0);

        // A core that starts again hears everything anew.
        const qsizetype networks = sent(core, u"network"_s).size();
        core.emitEvent(u"account_state"_s, QJsonObject{{u"state"_s, u"registered"_s}});
        QCOMPARE(sent(core, u"network"_s).size(), networks + 1);
        QCOMPARE(sent(core, u"app_active"_s).size(), 4);
    }

    void sessionEnded()
    {
        NotificationServer server;
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"notifications"_s);
        QVERIFY(bus.registerObject(u"/org/freedesktop/Notifications"_s, &server, QDBusConnection::ExportScriptableContents));
        QVERIFY(bus.registerService(u"org.freedesktop.Notifications"_s));
        QTemporaryDir tmp;
        QStringList log;
        FakeCore core(&log);
        Settings settings(KSharedConfig::openConfig(tmp.filePath(u"rc"_s), KConfig::SimpleConfig));
        Application app({});
        Services services(&core, &app, &settings);

        // Logged out here: nothing to tell.
        core.emitEvent(u"account_state"_s, QJsonObject{{u"state"_s, u"unregistered"_s}, {u"reason"_s, u"logout"_s}});
        QTest::qWait(200);
        QVERIFY(server.bodies.isEmpty());

        // Ended from another device: said, until signed in again.
        core.emitEvent(u"account_state"_s, QJsonObject{{u"state"_s, u"unregistered"_s}, {u"reason"_s, u"session_ended"_s}});
        QTRY_COMPARE(server.bodies.size(), 1);
        QVERIFY2(server.bodies.first().contains(u"another device"_s), qPrintable(server.bodies.first()));
        QVERIFY(server.closed.isEmpty());
        core.emitEvent(u"account_state"_s, QJsonObject{{u"state"_s, u"registered"_s}});
        QTRY_COMPARE(server.closed.size(), 1);
        bus.unregisterService(u"org.freedesktop.Notifications"_s);
        bus.unregisterObject(u"/org/freedesktop/Notifications"_s);
    }

    // A new login is reported without a window; a tap asks for the devices. A notice comes only while the window is
    // not in use.
    void accountNotices()
    {
        NotificationServer server;
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"notifications"_s);
        QVERIFY(bus.registerObject(u"/org/freedesktop/Notifications"_s, &server, QDBusConnection::ExportScriptableContents));
        QVERIFY(bus.registerService(u"org.freedesktop.Notifications"_s));
        QTemporaryDir tmp;
        QStringList log;
        FakeCore core(&log);
        Settings settings(KSharedConfig::openConfig(tmp.filePath(u"rc"_s), KConfig::SimpleConfig));
        Application app({});
        Services services(&core, &app, &settings);
        TelelingApi *api = TelelingModels::initialize(&core, services.contacts());
        services.attachApi(api);
        QSignalSpy devices(api, &TelelingApi::devicesRequested);

        core.emitEvent(u"session_unconfirmed"_s, QJsonObject{{u"id"_s, u"5"_s}, {u"device"_s, u"Pixel 9"_s}, {u"count"_s, 1}});
        QTRY_COMPARE(server.bodies.size(), 1);
        QTest::qWait(100);
        Q_EMIT server.ActionInvoked(1, u"default"_s);
        QTRY_COMPARE(devices.size(), 1);

        api->setWindowActive(true);
        core.emitEvent(u"service_notice"_s, QJsonObject{{u"body"_s, u"Maintenance"_s}});
        QTest::qWait(200);
        QCOMPARE(server.bodies.size(), 1);
        api->setWindowActive(false);
        core.emitEvent(u"service_notice"_s, QJsonObject{{u"body"_s, u"Maintenance"_s}});
        QTRY_COMPARE(server.bodies.size(), 2);
        bus.unregisterService(u"org.freedesktop.Notifications"_s);
        bus.unregisterObject(u"/org/freedesktop/Notifications"_s);
    }

    // The same with the core in demo mode: "yes" confirms the login there, which ends the matter.
    void newLoginInTheCore()
    {
        NotificationServer server;
        QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"notifications"_s);
        QVERIFY(bus.registerObject(u"/org/freedesktop/Notifications"_s, &server, QDBusConnection::ExportScriptableContents));
        QVERIFY(bus.registerService(u"org.freedesktop.Notifications"_s));
        DemoSession demo({});
        Application app({});
        Services services(demo.core(), &app, demo.settings());
        services.start();
        int pending = -1;
        connect(demo.core(), &CoreBackend::event, this, [&pending](const QString &type, const QJsonObject &payload) {
            if (type == "session_unconfirmed"_L1) {
                pending = payload.value(u"count").toInt();
            }
        });

        demo.notice(u"new_session"_s);
        QTRY_COMPARE(server.actions.size(), 1);
        QCOMPARE(pending, 1);
        QTest::qWait(100);
        const QStringList actions = server.actions.first();
        const qsizetype yes = actions.indexOf(u"Yes, it was me"_s);
        QVERIFY(yes > 0);
        Q_EMIT server.ActionInvoked(1, actions[yes - 1]);
        QTRY_COMPARE(pending, 0);
        QTRY_VERIFY(server.closed.contains(1u));

        demo.notice(u"service_notice"_s);
        demo.notice(u"terms"_s);
        QTRY_COMPARE(server.bodies.size(), 3);
        bus.unregisterService(u"org.freedesktop.Notifications"_s);
        bus.unregisterObject(u"/org/freedesktop/Notifications"_s);
    }
};

QTEST_MAIN(TestServices)
#include "test_services.moc"
