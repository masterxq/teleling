// SPDX-License-Identifier: AGPL-3.0-or-later
// Tests and the preview never reach the user's session. The test bus plays that session here: stand-ins for the portals
// and the notification server count every call, and every other connection to the bus is noticed. Turns red when a
// program started by hand gets to it, or when a page asks for the real camera, position or microphone.
#include "CameraCapture.h"
#include "OwnLocation.h"
#include "RealDevices.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "VoiceRecorder.h"
#include "demo/DemoSession.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusVirtualObject>
#include <QGuiApplication>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <atomic>

using namespace Qt::StringLiterals;

namespace
{
class Recorder : public QDBusVirtualObject
{
public:
    QStringList calls;

    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &) override
    {
        calls << message.interface() + u'.' + message.member();
        return false;
    }
};
}

class TestIsolation : public QObject
{
    Q_OBJECT

    Recorder m_recorder;
    QStringList m_connections; // of others
    QTemporaryDir m_dir;

    // Runs a test program until it ends; environment on top of ours.
    void run(const QString &program, const QStringList &arguments, bool testBus)
    {
        m_recorder.calls.clear();
        m_connections.clear();
        QProcess process;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        for (const char *name : {"TELELING_TEST_BUS", "TELELING_CAMERA_SOURCE", "TELELING_LOCATION_SOURCE", "TELELING_VOICE_SOURCE"})
            env.remove(QString::fromLatin1(name));
        if (testBus)
            env.insert(u"TELELING_TEST_BUS"_s, qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS"));
        env.insert(u"TMPDIR"_s, m_dir.path());
        process.setProcessEnvironment(env);
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(program, arguments);
        QVERIFY(process.waitForStarted());
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, 120000);
        const QByteArray output = process.readAll();
        QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, output.right(3000).constData());
        QTest::qWait(100);
    }

private Q_SLOTS:
    void onOwnerChanged(const QString &name, const QString &, const QString &owner)
    {
        if (name.startsWith(u':') && !owner.isEmpty())
            m_connections << name;
    }

    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("TELELING_TEST_BUS"))
            QSKIP("needs the test bus (run through on-test-bus.sh)");
        QStandardPaths::setTestModeEnabled(true);
        // Whatever the caller has set: the point is what happens without.
        for (const char *name : {"TELELING_CAMERA_SOURCE", "TELELING_LOCATION_SOURCE", "TELELING_VOICE_SOURCE"})
            qunsetenv(name);
        QDBusConnection session = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"session"_s);
        QVERIFY2(session.isConnected(), "the test bus is out of reach");
        QVERIFY(session.registerVirtualObject(u"/"_s, &m_recorder, QDBusConnection::SubPath));
        for (const QString &name : {u"org.freedesktop.portal.Desktop"_s, u"org.freedesktop.Notifications"_s, u"org.freedesktop.secrets"_s,
                                    u"org.kde.StatusNotifierWatcher"_s})
            QVERIFY(session.registerService(name));
        QVERIFY(QDBusConnection::sessionBus().isConnected());
        QVERIFY(session.connect(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s, u"NameOwnerChanged"_s, this,
                                SLOT(onOwnerChanged(QString, QString, QString))));
    }

    // What this test relies on: a call and a connection are noticed.
    void standInsNotice()
    {
        m_connections.clear();
        {
            QDBusConnection other = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"other"_s);
            QVERIFY(other.isConnected());
            other.asyncCall(QDBusMessage::createMethodCall(u"org.freedesktop.Notifications"_s, u"/org/freedesktop/Notifications"_s,
                                                           u"org.freedesktop.Notifications"_s, u"GetCapabilities"_s));
            QTRY_COMPARE(m_recorder.calls, QStringList{u"org.freedesktop.Notifications.GetCapabilities"_s});
        }
        QDBusConnection::disconnectFromBus(u"other"_s);
        QTRY_COMPARE(m_connections.size(), 1);
    }

    // Started by hand in a session: the bus is not touched at all.
    void startedByHand()
    {
        run(QString::fromLatin1(TELELING_PREVIEW),
            {u"--states"_s, u"page:LinkDevice,location:Mia,attachmenu:Mia,chat:Mia"_s, u"--out"_s, m_dir.path(), u"--sizes"_s, u"415x920"_s}, false);
        QCOMPARE(m_connections, QStringList());
        QCOMPARE(m_recorder.calls, QStringList());
        run(QString::fromLatin1(TELELING_TST_ACCOUNT), {u"cameraOnlyWhileVisible"_s}, false);
        QCOMPARE(m_connections, QStringList());
        QCOMPARE(m_recorder.calls, QStringList());
    }

    // Also where there is a bus, the pages ask no portal and show no notification.
    void pagesAskNoPortal()
    {
        run(QString::fromLatin1(TELELING_PREVIEW),
            {u"--states"_s, u"page:LinkDevice,location:Mia,attachmenu:Mia"_s, u"--out"_s, m_dir.path(), u"--sizes"_s, u"415x920"_s}, true);
        QVERIFY(!m_connections.isEmpty());
        QCOMPARE(m_recorder.calls, QStringList());
    }

    void generatedWithoutPermission()
    {
        m_recorder.calls.clear();
        QVERIFY(!RealDevices::allowed());

        CameraCapture camera;
        std::atomic<int> frames{0};
        camera.setFrameHandler([&frames](const uchar *, qsizetype, int, int, int) { ++frames; });
        camera.refresh();
        camera.start();
        QTRY_VERIFY(frames > 0);
        camera.stop();

        OwnLocation location;
        location.setActive(true);
        QTRY_COMPARE(location.state(), u"found"_s);

        QCOMPARE(m_recorder.calls, QStringList());
    }

    // The permission works (the stand-in is asked), and the demo mode takes it back for good.
    void demoTakesPermissionBack()
    {
        m_recorder.calls.clear();
        RealDevices::allow();
        QVERIFY(RealDevices::allowed());
        {
            CameraCapture camera;
            camera.refresh();
            QTRY_COMPARE(m_recorder.calls.size(), 1);
        }
        DemoSession demo{DemoSession::Options()};
        QVERIFY(!RealDevices::allowed());
        QVERIFY(QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs));
        RealDevices::allow();
        QVERIFY(!RealDevices::allowed());
        demo.setUpModels();
        QTRY_VERIFY(!TelelingModels::api()->outbox().isEmpty());

        VoiceRecorder recorder;
        QStringList log;
        static QStringList *lines = nullptr;
        lines = &log;
        static QtMessageHandler previous = nullptr;
        previous = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context, const QString &text) {
            if (lines && text.contains("voice recording started"_L1))
                *lines << text;
            previous(type, context, text);
        });
        recorder.start();
        qInstallMessageHandler(previous);
        lines = nullptr;
        QVERIFY(recorder.isActive());
        recorder.cancel();
        QVERIFY2(log.join(u' ').contains("test tone"_L1), qPrintable(log.join(u' ')));

        m_recorder.calls.clear();
        CameraCapture camera;
        camera.refresh();
        camera.start();
        QTest::qWait(300);
        QCOMPARE(m_recorder.calls, QStringList());
    }
};

QTEST_MAIN(TestIsolation)
#include "tst_isolation.moc"
