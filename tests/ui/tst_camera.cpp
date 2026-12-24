// SPDX-License-Identifier: AGPL-3.0-or-later
// Cameras that take long or never answer: the Qt thread goes on, the page hears of it, and the camera is free afterwards.
// No real camera: a generated one that blocks, and a stand-in for the camera portal on the test bus whose PipeWire
// connection stays silent.
#include "CameraCapture.h"
#include "CodeCamera.h"
#include "RealDevices.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <atomic>

#include <sys/socket.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
// The camera portal: there is a camera, access is granted, nobody answers at the other end of the connection.
class SilentPortal : public QDBusVirtualObject
{
public:
    QList<int> ends; // ours of the connections handed out

    ~SilentPortal() override
    {
        for (int fd : std::as_const(ends))
            ::close(fd);
    }
    QString introspect(const QString &) const override { return {}; }
    bool handleMessage(const QDBusMessage &message, const QDBusConnection &connection) override
    {
        if (message.member() == "Get"_L1) {
            connection.send(message.createReply(QVariant::fromValue(QDBusVariant(true))));
        } else if (message.member() == "AccessCamera"_L1) {
            const QVariantMap options = qdbus_cast<QVariantMap>(message.arguments().value(0));
            const QString path = u"/org/freedesktop/portal/desktop/request/%1/%2"_s
                                     .arg(message.service().mid(1).replace(u'.', u'_'), options.value(u"handle_token"_s).toString());
            connection.send(message.createReply(QVariant::fromValue(QDBusObjectPath(path))));
            auto response = QDBusMessage::createSignal(path, u"org.freedesktop.portal.Request"_s, u"Response"_s);
            response << 0u << QVariantMap();
            connection.send(response);
        } else if (message.member() == "OpenPipeWireRemote"_L1) {
            int pair[2];
            if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) != 0)
                return false;
            ends << pair[0];
            connection.send(message.createReply(QVariant::fromValue(QDBusUnixFileDescriptor(pair[1]))));
            ::close(pair[1]);
        } else {
            return false;
        }
        return true;
    }
    // The program has closed its end, all copies of it.
    static bool closed(int fd)
    {
        char buffer[4096];
        ssize_t n;
        while ((n = ::recv(fd, buffer, sizeof buffer, MSG_DONTWAIT)) > 0) { }
        return n == 0;
    }
};

int openFiles()
{
    return int(QDir(u"/proc/self/fd"_s).entryList(QDir::Files | QDir::System | QDir::NoDotAndDotDot).size());
}

// The longest time the event loop did not turn.
class Pulse
{
public:
    Pulse()
    {
        m_clock.start();
        QObject::connect(&m_timer, &QTimer::timeout, [this] { beat(); });
        m_timer.start(5);
    }
    qint64 longest()
    {
        beat();
        return m_longest;
    }

private:
    void beat() { m_longest = std::max(m_longest, m_clock.restart()); }
    QElapsedTimer m_clock;
    QTimer m_timer;
    qint64 m_longest = 0;
};

// A pause that nobody notices, on a busy machine as well; every blocking source here takes far longer.
constexpr qint64 Smooth = 400;
}

class TestCamera : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        // The first start loads GStreamer's plugins.
        qputenv("TELELING_CAMERA_SOURCE", "test");
        CameraCapture camera;
        std::atomic<int> frames{0};
        camera.setFrameHandler([&frames](const uchar *, qsizetype, int, int, int) { ++frames; });
        camera.start();
        QTRY_VERIFY_WITH_TIMEOUT(frames > 0, 30000);
    }

    void cleanup()
    {
        QTRY_COMPARE_WITH_TIMEOUT(CameraCapture::openCameras(), 0, 10000);
    }

    void blockedStartAndEnd()
    {
        qputenv("TELELING_CAMERA_SOURCE", "block:1500");
        Pulse pulse;
        CameraCapture camera;
        std::atomic<int> frames{0};
        camera.setFrameHandler([&frames](const uchar *, qsizetype, int, int, int) { ++frames; });
        QSignalSpy failed(&camera, &CameraCapture::failed);
        camera.start();
        QVERIFY(camera.running());
        QTRY_VERIFY_WITH_TIMEOUT(frames > 0, 10000);
        camera.stop();
        QVERIFY(!camera.running());
        const int seen = frames;
        QCOMPARE(CameraCapture::openCameras(), 1); // still ending
        QTRY_COMPARE_WITH_TIMEOUT(CameraCapture::openCameras(), 0, 10000);
        QCOMPARE(int(frames), seen);
        QCOMPARE(failed.size(), 0);
        QVERIFY2(pulse.longest() < Smooth, qPrintable(QString::number(pulse.longest())));
    }

    // The page says that the camera does not answer; trying again waits for the first one, never two at a time.
    void timeLimit()
    {
        qputenv("TELELING_CAMERA_SOURCE", "block:1500");
        Pulse pulse;
        CodeCamera camera;
        camera.findChild<CameraCapture *>()->setTimeLimit(300);
        camera.setActive(true);
        QCOMPARE(camera.state(), u"starting"_s);
        QTRY_COMPARE_WITH_TIMEOUT(camera.state(), u"timeout"_s, 1200);
        QCOMPARE(CameraCapture::openCameras(), 1);
        camera.findChild<CameraCapture *>()->setTimeLimit(10000);
        camera.retry();
        QCOMPARE(camera.state(), u"starting"_s);
        int most = 0;
        QTRY_VERIFY_WITH_TIMEOUT((most = std::max(most, CameraCapture::openCameras()), camera.state() == u"running"_s), 15000);
        QCOMPARE(most, 1);
        QVERIFY2(pulse.longest() < Smooth, qPrintable(QString::number(pulse.longest())));
    }

    // Leaving the page and coming back while a camera starts, again and again.
    void leavingWhileStarting()
    {
        qputenv("TELELING_CAMERA_SOURCE", "block:200");
        const int files = openFiles();
        Pulse pulse;
        int most = 0;
        for (int i = 0; i < 12; ++i) {
            CodeCamera camera;
            camera.setActive(true);
            QTest::qWait(i * 40);
            most = std::max(most, CameraCapture::openCameras());
        }
        QVERIFY(most <= 1);
        QVERIFY2(pulse.longest() < Smooth, qPrintable(QString::number(pulse.longest())));
        QTRY_COMPARE_WITH_TIMEOUT(CameraCapture::openCameras(), 0, 10000);
        QTRY_VERIFY2(openFiles() <= files, qPrintable(u"%1 files, before %2"_s.arg(openFiles()).arg(files)));
    }

    // The real way through the portal, up to a PipeWire server that does not answer.
    void silentPipeWire()
    {
        if (qEnvironmentVariableIsEmpty("TELELING_TEST_BUS"))
            QSKIP("needs the test bus (run through on-test-bus.sh)");
        qunsetenv("TELELING_CAMERA_SOURCE");
        SilentPortal portal;
        QDBusConnection session = QDBusConnection::connectToBus(QDBusConnection::SessionBus, u"portal"_s);
        QVERIFY(session.registerVirtualObject(u"/"_s, &portal, QDBusConnection::SubPath));
        QVERIFY(session.registerService(u"org.freedesktop.portal.Desktop"_s));
        RealDevices::allow();

        Pulse pulse;
        {
            CodeCamera camera;
            camera.findChild<CameraCapture *>()->setTimeLimit(700);
            camera.setActive(true);
            QTRY_COMPARE(portal.ends.size(), 1);
            QTRY_VERIFY_WITH_TIMEOUT(camera.state() == u"timeout"_s || camera.state() == u"unavailable"_s, 5000);
            QTRY_VERIFY_WITH_TIMEOUT(SilentPortal::closed(portal.ends.at(0)), 5000);
            // Again, and away while it hangs.
            camera.retry();
            QTRY_COMPARE_WITH_TIMEOUT(portal.ends.size(), 2, 5000);
            QTest::qWait(100);
        }
        QTRY_VERIFY_WITH_TIMEOUT(SilentPortal::closed(portal.ends.at(1)), 5000);
        QVERIFY2(pulse.longest() < Smooth, qPrintable(QString::number(pulse.longest())));

        // Nothing left behind that a working camera would wait for.
        qputenv("TELELING_CAMERA_SOURCE", "test");
        CodeCamera camera;
        camera.setActive(true);
        QTRY_COMPARE_WITH_TIMEOUT(camera.state(), u"running"_s, 5000);
    }

    // The program ends while a camera hangs, and while one is just ending.
    void programEnds()
    {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        for (int i = 0; i < 25; ++i) {
            const bool hangs = i < 3;
            env.insert(u"TELELING_CAMERA_SOURCE"_s, hangs ? u"block:20000"_s : u"block:%1"_s.arg(20 + i * 4));
            QProcess process;
            process.setProcessEnvironment(env);
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start(QCoreApplication::applicationFilePath(), {u"--end-with-camera"_s});
            QVERIFY2(process.waitForFinished(8000), "hangs");
            QVERIFY2(process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0, process.readAll().constData());
        }
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    if (app.arguments().contains("--end-with-camera"_L1)) {
        CodeCamera camera;
        camera.setActive(true);
        QTimer::singleShot(150, &app, &QCoreApplication::quit);
        return app.exec();
    }
    TestCamera test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_camera.moc"
