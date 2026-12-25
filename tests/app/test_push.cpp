// SPDX-License-Identifier: GPL-3.0-or-later
// Push messages from the push service to the scheduler and the core. Runs on a private session bus with a push service
// of its own; nothing leaves the machine.
#include "Fakes.h"
#include "PushStatus.h"
#include "UiSettings.h"
#include "log/Log.h"
#include "platform/PushReceiver.h"
#include "platform/Settings.h"
#include "sync/PushWatch.h"
#include "sync/SyncScheduler.h"

#include <KSharedConfig>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingReply>
#include <QLoggingCategory>
#include <QMutex>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

using namespace Qt::StringLiterals;

namespace
{
const QString Kde = u"org.unifiedpush.Distributor.kde"_s;
const QString Client = u"org.teleling.Teleling"_s;
}

// The management interface of KDE's push service.
class Management : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.kunifiedpush.Management")
public:
    std::atomic<int> value = 2;

public Q_SLOTS:
    Q_SCRIPTABLE int status() { return value; }

Q_SIGNALS:
    Q_SCRIPTABLE void statusChanged();
};

// The push service. It lives in a thread with a connection of its own: the library asks it blocking questions.
class Distributor : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.unifiedpush.Distributor2")
public:
    explicit Distributor(const QString &name)
        : m_name(name)
    {
        moveToThread(&m_thread);
        m_management.moveToThread(&m_thread);
        m_thread.start();
        call([this] {
            QDBusConnection bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, m_name);
            bus.registerObject(u"/org/unifiedpush/Distributor"_s, this, QDBusConnection::ExportScriptableSlots);
            if (m_name == Kde) {
                bus.registerObject(u"/Management"_s, &m_management, QDBusConnection::ExportScriptableContents);
            }
            bus.registerService(m_name);
        });
    }
    ~Distributor() override
    {
        call([this] {
            QDBusConnection(m_name).unregisterService(m_name);
            QDBusConnection::disconnectFromBus(m_name);
            moveToThread(QCoreApplication::instance()->thread());
            m_management.moveToThread(QCoreApplication::instance()->thread());
        });
        m_thread.quit();
        m_thread.wait();
    }

    void setStatus(int status)
    {
        m_management.value = status;
        QMetaObject::invokeMethod(&m_management, &Management::statusChanged, Qt::BlockingQueuedConnection);
    }
    // Hands over a push and waits until it is taken, as the real one does before it confirms it to its server.
    bool push(const QByteArray &content = "x")
    {
        return send(u"Message"_s, {{u"token"_s, lastToken()}, {u"message"_s, content}, {u"id"_s, u"1"_s}}).value(u"id"_s) == u"1"_s;
    }
    void newEndpoint(const QString &endpoint) { send(u"NewEndpoint"_s, {{u"token"_s, lastToken()}, {u"endpoint"_s, endpoint}}); }
    void endRegistration() { send(u"Unregistered"_s, {{u"token"_s, lastToken()}}); }

    QString lastToken() { QMutexLocker lock(&m_mutex); return m_tokens.value(m_tokens.size() - 1); }
    int registrations() { QMutexLocker lock(&m_mutex); return int(m_tokens.size()); }
    int unregistrations() { QMutexLocker lock(&m_mutex); return m_unregistered; }

    std::atomic<bool> refuse = false;
    // Does not confirm the end of a registration.
    std::atomic<bool> silent = false;

public Q_SLOTS:
    Q_SCRIPTABLE QVariantMap Register(const QVariantMap &args)
    {
        QMutexLocker lock(&m_mutex);
        const QString token = args.value(u"token"_s).toString();
        if (refuse || args.value(u"service"_s) != Client) {
            return {{u"success"_s, u"REGISTRATION_FAILED"_s}, {u"reason"_s, u"ACTION_REQUIRED"_s}};
        }
        m_tokens << token;
        const QString endpoint = u"https://push.example.org/wpush/v1/secret-"_s + token;
        QMetaObject::invokeMethod(this, [this, token, endpoint] {
            post(u"NewEndpoint"_s, {{u"token"_s, token}, {u"endpoint"_s, endpoint}});
        }, Qt::QueuedConnection);
        return {{u"success"_s, u"REGISTRATION_SUCCEEDED"_s}};
    }
    Q_SCRIPTABLE QVariantMap Unregister(const QVariantMap &args)
    {
        QMutexLocker lock(&m_mutex);
        ++m_unregistered;
        if (!silent) {
            const QString token = args.value(u"token"_s).toString();
            QMetaObject::invokeMethod(this, [this, token] {
                post(u"Unregistered"_s, {{u"token"_s, token}});
            }, Qt::QueuedConnection);
        }
        return {};
    }

private:
    template<typename F>
    void call(F f)
    {
        QMetaObject::invokeMethod(this, f, Qt::BlockingQueuedConnection);
    }
    QDBusPendingCall post(const QString &method, const QVariantMap &args)
    {
        auto msg = QDBusMessage::createMethodCall(Client, u"/org/unifiedpush/Connector"_s, u"org.unifiedpush.Connector2"_s, method);
        msg << args;
        return QDBusConnection(m_name).asyncCall(msg);
    }
    QVariantMap send(const QString &method, const QVariantMap &args)
    {
        QDBusPendingReply<QVariantMap> reply = post(method, args);
        QDBusPendingCallWatcher watcher(reply);
        QSignalSpy finished(&watcher, &QDBusPendingCallWatcher::finished);
        if (!watcher.isFinished()) {
            finished.wait(3000);
        }
        reply = watcher;
        return reply.isError() ? QVariantMap() : reply.value();
    }

    const QString m_name;
    QThread m_thread;
    Management m_management;
    QMutex m_mutex;
    QStringList m_tokens;
    int m_unregistered = 0;
};

// Everything but the platform monitors.
struct Rig {
    explicit Rig(KSharedConfigPtr config, bool enable = true)
        : settings(config)
        , core(&log)
        , sleep(&log)
        , wakeup(&clock, &log)
        , scheduler(&core, &sleep, &wakeup, &clock)
        , watch(&clock)
        , status(&core, &settings, &receiver, &watch, &scheduler)
    {
        receiver.setDropTimeout(300);
        receiver.setRetryInterval(300);
        scheduler.setNetwork(Sync::Network::Online);
        if (enable) {
            status.enable();
        }
    }
    void signIn()
    {
        scheduler.setAccountReady(true);
        status.setAccountState(u"registered"_s);
        scheduler.start();
        core.connection(u"online"_s);
        core.emitEvent(u"queue_empty"_s);
    }
    void pushState(const QString &state) { core.emitEvent(u"push_state"_s, {{u"state"_s, state}}); }
    QList<QJsonObject> sent(const QString &cmd) const
    {
        QList<QJsonObject> found;
        for (const QJsonObject &c : core.commands) {
            if (c.value(u"cmd").toString() == cmd) {
                found << c;
            }
        }
        return found;
    }

    QStringList log;
    VirtualClock clock;
    Settings settings;
    FakeCore core;
    FakeSleep sleep;
    FakeWakeup wakeup;
    SyncScheduler scheduler;
    PushReceiver receiver;
    PushWatch watch;
    PushStatus status;
};

class TestPush : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> tmp;

    static QString stateFile()
    {
        return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + u"/kunifiedpush-"_s + Client;
    }
    KSharedConfigPtr config(Settings::PushMode mode = Settings::PushMode::Auto) const
    {
        const auto c = KSharedConfig::openConfig(tmp->filePath(u"rc"_s), KConfig::SimpleConfig);
        Settings(c).setPushMode(mode);
        return c;
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (!qEnvironmentVariableIsSet("TELELING_TEST_BUS")) {
            QSKIP("needs a private session bus (run through ctest)");
        }
        if (!PushReceiver::isSupported()) {
            QSKIP("built without KUnifiedPush");
        }
        QVERIFY(QDBusConnection::sessionBus().registerService(Client));
    }

    void init()
    {
        tmp = std::make_unique<QTemporaryDir>();
        QFile::remove(stateFile());
    }

    void registersAndTakesPushes()
    {
        Distributor service(Kde);
        Rig rig(config());
        QVERIFY(rig.status.available());
        QCOMPARE(rig.status.state(), u"off"_s);
        QCOMPARE(service.registrations(), 0);
        rig.signIn();
        QCOMPARE(rig.status.state(), u"connecting"_s);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        const QJsonObject set = rig.sent(u"push_set"_s).first();
        QVERIFY(set.value(u"endpoint").toString().startsWith(u"https://push.example.org/"_s));
        const auto raw = [&set](const char *key) {
            const QByteArray value = set.value(QLatin1String(key)).toString().toLatin1();
            return value.contains('=') ? QByteArray() : QByteArray::fromBase64(value, QByteArray::Base64UrlEncoding);
        };
        QCOMPARE(raw("p256dh").size(), 65);
        QCOMPARE(raw("auth").size(), 16);
        QTRY_VERIFY(rig.receiver.isConnected());
        rig.pushState(u"pending"_s);
        QCOMPARE(rig.status.state(), u"connecting"_s);
        rig.pushState(u"registered"_s);
        QCOMPARE(rig.status.state(), u"active"_s);
        QCOMPARE(rig.status.lastPush(), 0);

        // Asleep: a push connects.
        rig.scheduler.prepareForSleep();
        rig.core.connection(u"offline"_s);
        QCOMPARE(rig.scheduler.state(), SyncScheduler::State::Asleep);
        rig.log.clear();
        QVERIFY(service.push());
        QCOMPARE(rig.scheduler.state(), SyncScheduler::State::Fetching);
        QVERIFY(rig.log.contains(u"connect:persistent"_s));
        QCOMPARE(rig.status.lastPush(), rig.clock.now().toMSecsSinceEpoch());

        // Another endpoint goes to the core at once.
        service.newEndpoint(u"https://push.example.org/other"_s);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 2);
        QCOMPARE(rig.sent(u"push_set"_s).last().value(u"endpoint").toString(), u"https://push.example.org/other"_s);
        QVERIFY(rig.sent(u"push_clear"_s).isEmpty());
    }

    // The next start knows the registration; a push that comes before anything else runs is not lost.
    void pushBeforeTheStart()
    {
        Distributor service(Kde);
        const auto c = config();
        {
            Rig rig(c);
            rig.signIn();
            QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        }
        Rig rig(c);
        QVERIFY(service.push());
        QVERIFY(rig.sent(u"connect"_s).isEmpty());
        rig.scheduler.setAccountReady(true);
        rig.core.queryReplies.insert(u"push"_s, QJsonObject{{u"state"_s, u"registered"_s}});
        rig.status.setAccountState(u"registered"_s);
        rig.scheduler.start();
        QCOMPARE(rig.scheduler.state(), SyncScheduler::State::Fetching);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        QTRY_COMPARE(rig.status.state(), u"active"_s);
        QCOMPARE(service.unregistrations(), 0);
    }

    void withoutAPushService()
    {
        Rig rig(config());
        rig.signIn();
        QVERIFY(!rig.status.available());
        QCOMPARE(rig.status.state(), u"unavailable"_s);
        // It comes later, and goes again.
        {
            Distributor service(Kde);
            QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
            QTRY_VERIFY(rig.receiver.isConnected());
            rig.pushState(u"registered"_s);
            QCOMPARE(rig.status.state(), u"active"_s);
        }
        QTRY_COMPARE(rig.status.state(), u"unavailable"_s);
        QVERIFY(!rig.watch.carries());
        // The registration stays: the push service is back after an update.
        QVERIFY(rig.sent(u"push_clear"_s).isEmpty());
        Distributor service(Kde);
        QTRY_COMPARE(rig.status.state(), u"active"_s);
        QTRY_VERIFY(service.registrations() == 1);
    }

    void connectionOfThePushService()
    {
        Distributor service(Kde);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        rig.pushState(u"registered"_s);
        QTRY_COMPARE(rig.status.state(), u"active"_s);
        service.setStatus(3);
        QTRY_VERIFY(!rig.receiver.isConnected());
        QCOMPARE(rig.status.state(), u"active"_s);
        rig.clock.advance(91'000);
        QCOMPARE(rig.status.state(), u"connecting"_s);
        service.setStatus(2);
        QTRY_COMPARE(rig.status.state(), u"active"_s);
    }

    // Another push service says nothing about its connection.
    void otherPushService()
    {
        Distributor service(u"org.unifiedpush.Distributor.other"_s);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        rig.pushState(u"registered"_s);
        QCOMPARE(rig.status.state(), u"active"_s);
    }

    void refusedByThePushService()
    {
        Distributor service(Kde);
        service.refuse = true;
        Rig rig(config());
        rig.signIn();
        QTest::qWait(200);
        QCOMPARE(rig.status.state(), u"connecting"_s);
        QVERIFY(rig.sent(u"push_set"_s).isEmpty());
        service.refuse = false;
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
    }

    void rejectedByTelegram()
    {
        Distributor service(Kde);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        rig.pushState(u"rejected"_s);
        QCOMPARE(rig.status.state(), u"rejected"_s);
        QVERIFY(!rig.watch.carries());
    }

    void renewed_data()
    {
        QTest::addColumn<bool>("silent");
        QTest::newRow("confirmed") << false;
        QTest::newRow("not confirmed") << true;
    }

    // Pushes that do not come: a new registration with another endpoint.
    void renewed()
    {
        QFETCH(bool, silent);
        Distributor service(Kde);
        service.silent = silent;
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        const QString token = service.lastToken();
        rig.pushState(u"registered"_s);
        QTRY_COMPARE(rig.status.state(), u"active"_s);
        rig.clock.advance(600'000);
        rig.scheduler.prepareForSleep();
        rig.core.connection(u"offline"_s);
        const qint64 at = rig.clock.now().addSecs(300).toMSecsSinceEpoch();
        rig.clock.sleepFor(900'000);
        rig.scheduler.resumed();
        rig.core.connection(u"online"_s);
        rig.core.emitEvent(u"notify"_s, {{u"thread"_s, u"1"_s}, {u"at"_s, at}});
        rig.core.emitEvent(u"queue_empty"_s);
        rig.clock.advance(61'000);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 2);
        QCOMPARE(service.unregistrations(), 1);
        QVERIFY(service.lastToken() != token);
        QVERIFY(rig.sent(u"push_set"_s).first().value(u"endpoint") != rig.sent(u"push_set"_s).last().value(u"endpoint"));
        QVERIFY(rig.sent(u"push_set"_s).first().value(u"auth") != rig.sent(u"push_set"_s).last().value(u"auth"));
        // The new one works.
        QVERIFY(service.push());
        QVERIFY(rig.status.lastPush() > 0);
    }

    void endedByThePushService()
    {
        Distributor service(Kde);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        service.endRegistration();
        QTRY_COMPARE(rig.sent(u"push_clear"_s).size(), 1);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 2);
    }

    void switchedOffAndOn()
    {
        Distributor service(Kde);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        rig.pushState(u"registered"_s);
        UiSettings ui(&rig.settings, nullptr, &rig.status);
        QObject *push = ui.push();
        QSignalSpy changed(&rig.status, &PushStatus::changed);
        QVERIFY(push->setProperty("mode", u"connection"_s));
        QVERIFY(!changed.isEmpty());
        QCOMPARE(push->property("state").toString(), u"off"_s);
        QCOMPARE(rig.sent(u"push_clear"_s).size(), 1);
        rig.pushState(u"off"_s);
        QTRY_COMPARE(service.unregistrations(), 1);
        QTRY_VERIFY(!QFile::exists(stateFile()));
        QVERIFY(!service.push());
        QCOMPARE(rig.sent(u"push_clear"_s).size(), 1);

        push->setProperty("mode", u"push"_s);
        QCOMPARE(push->property("mode").toString(), u"push"_s);
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 2);
    }

    void anotherAccount()
    {
        Distributor service(Kde);
        Rig rig(config());
        rig.signIn();
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        rig.pushState(u"registered"_s);
        // Telegram ends the registration of an account that signs out.
        rig.core.emitEvent(u"account_state"_s, {{u"state"_s, u"unregistered"_s}});
        QCOMPARE(rig.status.state(), u"off"_s);
        QVERIFY(!rig.watch.carries());
        QTRY_COMPARE(service.unregistrations(), 1);
        QVERIFY(rig.sent(u"push_clear"_s).isEmpty());
        const QString token = service.lastToken();
        rig.core.emitEvent(u"account_state"_s, {{u"state"_s, u"registered"_s}});
        QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 2);
        QVERIFY(service.lastToken() != token);
        QVERIFY(rig.sent(u"push_set"_s).first().value(u"endpoint") != rig.sent(u"push_set"_s).last().value(u"endpoint"));
    }

    // A registration that was left behind: no account any more, or switched off while the program did not run.
    void leftBehind()
    {
        Distributor service(Kde);
        {
            Rig rig(config());
            rig.signIn();
            QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
        }
        Rig rig(config());
        // A core that does not start knows nothing: kept.
        rig.status.setAccountState({});
        QTest::qWait(100);
        QCOMPARE(service.unregistrations(), 0);
        QVERIFY(QFile::exists(stateFile()));
        rig.status.setAccountState(u"unregistered"_s);
        QTRY_COMPARE(service.unregistrations(), 1);
        QTRY_VERIFY(!QFile::exists(stateFile()));

        Rig off(config(Settings::PushMode::Connection));
        off.core.queryReplies.insert(u"push"_s, QJsonObject{{u"state"_s, u"registered"_s}});
        off.signIn();
        QCOMPARE(off.sent(u"push_clear"_s).size(), 1);
    }

    // The demo mode shares neither the registration nor the push service.
    void nothingWithoutEnable()
    {
        Distributor service(Kde);
        Rig rig(config(), false);
        rig.signIn();
        QTest::qWait(200);
        QCOMPARE(rig.status.state(), u"off"_s);
        QCOMPARE(service.registrations(), 0);
        QVERIFY(!QFile::exists(stateFile()));
        UiSettings alone(&rig.settings);
        QVERIFY(alone.push());
        QCOMPARE(alone.push()->property("state").toString(), u"off"_s);
        QCOMPARE(alone.push()->property("available").toBool(), false);
    }

    // Whoever knows the endpoint can wake the phone.
    void nothingSecretInTheLog()
    {
        const QString logs = tmp->filePath(u"state"_s);
        qputenv("XDG_STATE_HOME", logs.toLocal8Bit());
        Log::install();
        Log::setFileEnabled(true);
        // Everything, whatever the level says.
        QLoggingCategory::setFilterRules(u"*.debug=true\n*.info=true"_s);
        QString secrets;
        {
            Distributor service(Kde);
            Rig rig(config());
            rig.signIn();
            QTRY_COMPARE(rig.sent(u"push_set"_s).size(), 1);
            QVERIFY(service.push("content"));
            const QJsonObject set = rig.sent(u"push_set"_s).first();
            secrets = set.value(u"endpoint").toString() + u' ' + set.value(u"p256dh").toString() + u' ' + set.value(u"auth").toString()
                + u' ' + service.lastToken();
            rig.settings.setPushMode(Settings::PushMode::Connection);
            QTRY_VERIFY(!QFile::exists(stateFile()));
        }
        QFile file(Log::filePath());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(file.readAll());
        Log::setFileEnabled(false);
        QVERIFY(text.contains(u"push_set"_s));
        for (const QString &secret : secrets.split(u' ')) {
            QVERIFY(!secret.isEmpty());
            QVERIFY(!text.contains(secret));
        }
        QVERIFY(!text.contains(u"push.example.org"_s));
    }
};

QTEST_GUILESS_MAIN(TestPush)
#include "test_push.moc"
