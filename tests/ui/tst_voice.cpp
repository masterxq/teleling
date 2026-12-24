// SPDX-License-Identifier: AGPL-3.0-or-later
// Voice messages in the composer, by touch on the real QML in the demo mode: hold to record and release to send,
// slide left to cancel, tap to record without holding. The recorder takes a generated tone instead of the microphone
// (TELELING_VOICE_SOURCE=tone) and encodes it as a real recording would be.
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QTouchEvent>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

class TestVoice : public QObject
{
    Q_OBJECT

    DemoSession *session = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    QPointingDevice *touch = nullptr;
    QString thread;

    QQuickItem *item(const char *name) const
    {
        auto *chat = window->property("chatPage").value<QObject *>();
        return chat ? chat->findChild<QQuickItem *>(QString::fromLatin1(name)) : nullptr;
    }
    QPoint centerOf(QQuickItem *i) const
    {
        return i->mapToScene(QPointF(i->width() / 2, i->height() / 2)).toPoint();
    }
    void tap(QQuickItem *i)
    {
        const QPoint pt = centerOf(i);
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTest::qWait(80);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(200);
    }
    // The recorder of the open chat.
    QObject *recorder() const
    {
        for (QObject *o : window->property("chatPage").value<QObject *>()->findChildren<QObject *>()) {
            if (o->inherits("VoiceRecorder"))
                return o;
        }
        return nullptr;
    }
    bool sounding() const { return recorder()->property("recording").toBool(); }
    QJsonArray messages() const
    {
        return session->core()
            ->query(QJsonObject{{QStringLiteral("q"), QStringLiteral("messages")}, {QStringLiteral("thread"), thread}, {QStringLiteral("limit"), 500}})
            .toArray();
    }
    QString voiceDir() const
    {
        return session->core()->query(QJsonObject{{QStringLiteral("q"), QStringLiteral("paths")}}).toObject().value(QLatin1String("outbox")).toString();
    }
    QStringList recordings() const
    {
        return QDir(voiceDir()).entryList(QDir::Files);
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(QStringLiteral("org.kde.breeze"));
        QCoreApplication::setOrganizationName(QStringLiteral("teleling-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_voice"));
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        QCOMPARE(qEnvironmentVariable("TELELING_VOICE_SOURCE"), QStringLiteral("tone"));
        session = new DemoSession({}, this);
        session->setUpModels();
        touch = QTest::createTouchDevice();
        engine = new QQmlApplicationEngine(this);
        KLocalization::setupLocalizedContext(engine);
        engine->loadFromModule("org.teleling.ui", "Main");
        QVERIFY(!engine->rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst());
        QVERIFY(window);
        window->resize(415, 920);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(300);
        thread = session->threadByTitle(QStringLiteral("Mia"));
        QVERIFY(!thread.isEmpty());
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, thread));
        QTRY_VERIFY(!window->property("pageStack").value<QObject *>()->property("columnView").value<QObject *>()->property("moving").toBool());
        QVERIFY(item("voiceButton"));
        QVERIFY(recorder());
    }

    // With text in the field the send button is there, without it the voice message button.
    void buttonFollowsText()
    {
        auto *field = item("composerField");
        QVERIFY(item("voiceButton")->isVisible());
        QVERIFY(!item("sendButton")->isVisible());
        field->setProperty("text", QStringLiteral("x"));
        QVERIFY(!item("voiceButton")->isVisible());
        QVERIFY(item("sendButton")->isVisible());
        field->setProperty("text", QString());
        QVERIFY(item("voiceButton")->isVisible());
    }

    void holdAndReleaseSends()
    {
        const int before = messages().size();
        auto *mic = item("voiceButton");
        const QPoint pt = centerOf(mic);
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTRY_VERIFY(item("voiceDuration")->isVisible());
        QVERIFY(!item("composerField")->isVisible());
        QTRY_VERIFY(sounding());
        QTest::qWait(1700);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTRY_COMPARE(messages().size(), before + 1);
        QTRY_VERIFY(item("composerField")->isVisible());

        const QJsonObject msg = messages().last().toObject();
        QVERIFY(msg.value(QLatin1String("outgoing")).toBool());
        const QJsonArray atts = msg.value(QLatin1String("attachments")).toArray();
        QCOMPARE(atts.size(), 1);
        const QJsonObject a = atts.first().toObject();
        QVERIFY(a.value(QLatin1String("voice_note")).toBool());
        QCOMPARE(a.value(QLatin1String("mime")).toString(), QStringLiteral("audio/ogg"));
        // The length as measured by the recorder.
        const qint64 ms = a.value(QLatin1String("duration_ms")).toInteger();
        QVERIFY2(ms >= 1000 && ms <= 4000, qPrintable(QString::number(ms)));
        QFile f(a.value(QLatin1String("file")).toString());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray head = f.read(64);
        QVERIFY(head.startsWith("OggS"));
        QVERIFY(head.contains("OpusHead"));
        QCOMPARE(f.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
    }

    void slideLeftCancels()
    {
        const int before = messages().size();
        const QStringList files = recordings();
        auto *mic = item("voiceButton");
        QPoint pt = centerOf(mic);
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTRY_VERIFY(item("voiceDuration")->isVisible());
        QTest::qWait(600);
        for (int i = 0; i < 12; ++i) {
            pt.rx() -= 20;
            QTest::touchEvent(window, touch).move(0, pt, window);
            QTest::qWait(20);
        }
        QTRY_VERIFY(!item("voiceDuration")->isVisible());
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(500);
        QCOMPARE(messages().size(), before);
        QCOMPARE(recordings(), files);
        QVERIFY(item("composerField")->isVisible());
    }

    void tapRecordsWithoutHolding()
    {
        const int before = messages().size();
        tap(item("voiceButton"));
        QTRY_VERIFY(item("voiceSendButton") && item("voiceSendButton")->isVisible());
        QVERIFY(item("voiceDuration")->isVisible());
        QTRY_VERIFY(sounding());
        QTest::qWait(1500);
        tap(item("voiceSendButton"));
        QTRY_COMPARE(messages().size(), before + 1);
        QVERIFY(messages().last().toObject().value(QLatin1String("attachments")).toArray().first().toObject().value(QLatin1String("voice_note")).toBool());
        QTRY_VERIFY(item("voiceButton")->isVisible());
    }

    // Deleted from the bar, or too short to send: nothing is sent and no file stays behind.
    void deleteAndTooShort()
    {
        const int before = messages().size();
        const QStringList files = recordings();
        tap(item("voiceButton"));
        QTRY_VERIFY(item("voiceDeleteButton")->isVisible());
        QTest::qWait(300);
        tap(item("voiceDeleteButton"));
        QTRY_VERIFY(item("voiceButton")->isVisible());

        tap(item("voiceButton"));
        QTRY_VERIFY(item("voiceSendButton")->isVisible());
        tap(item("voiceSendButton"));
        QTRY_VERIFY(item("voiceButton")->isVisible());
        QTest::qWait(300);
        QCOMPARE(messages().size(), before);
        QCOMPARE(recordings(), files);
    }

    // A microphone that starts late: the time runs only from then on, and what was held long enough is sent, or the user
    // is told that nothing was recorded.
    void lateMicrophone_data()
    {
        QTest::addColumn<int>("delay");
        QTest::addColumn<int>("heldAfter"); // sound
        QTest::addColumn<bool>("sent");
        QTest::newRow("late") << 1200 << 1500 << true;
        QTest::newRow("short after it") << 1200 << 600 << true;
        QTest::newRow("never") << 60000 << -1 << false;
    }
    void lateMicrophone()
    {
        QFETCH(int, delay);
        QFETCH(int, heldAfter);
        QFETCH(bool, sent);
        qputenv("TELELING_VOICE_SOURCE", QByteArray("tone:" + QByteArray::number(delay)));
        const auto restore = qScopeGuard([] { qputenv("TELELING_VOICE_SOURCE", "tone"); });
        const int before = messages().size();
        const QStringList files = recordings();
        QSignalSpy failed(recorder(), SIGNAL(failed(QString)));
        const QPoint pt = centerOf(item("voiceButton"));
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTRY_VERIFY(item("voiceDuration")->isVisible());
        QCOMPARE(item("voiceDuration")->property("text").toString(), QStringLiteral("Starting…"));
        if (heldAfter < 0) {
            QTest::qWait(1500);
            QVERIFY(!sounding());
        } else {
            QTRY_VERIFY(sounding());
            QVERIFY(item("voiceDuration")->property("text").toString().contains(u':'));
            QTest::qWait(heldAfter);
        }
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTRY_VERIFY(item("composerField")->isVisible());
        QTRY_COMPARE(failed.size(), sent ? 0 : 1);
        QTRY_COMPARE(messages().size(), before + (sent ? 1 : 0));
        if (!sent)
            QCOMPARE(recordings(), files);
    }

    // The touch is taken away while holding: the recording stays, with the choice to send it.
    void takenTouchKeepsRecording()
    {
        const int before = messages().size();
        const QPoint pt = centerOf(item("voiceButton"));
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTRY_VERIFY(sounding());
        QTouchEvent cancel(QEvent::TouchCancel, touch);
        QCoreApplication::sendEvent(window, &cancel);
        QTRY_VERIFY(item("voiceSendButton")->isVisible());
        QVERIFY(sounding());
        QTest::qWait(1200);
        tap(item("voiceSendButton"));
        QTRY_COMPARE(messages().size(), before + 1);
        QTRY_VERIFY(item("voiceButton")->isVisible());
    }

    // On the phone the keyboard closes when recording hides the text field: the window grows and the button moves
    // away under the resting finger. That is no slide (no lock, no cancel); releasing sends.
    void holdSurvivesLayoutShift()
    {
        const int before = messages().size();
        window->resize(415, 520);
        QTest::qWait(300);
        const QPoint pt = centerOf(item("voiceButton"));
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTRY_VERIFY(item("voiceDuration")->isVisible());
        QTRY_VERIFY(sounding());
        window->resize(415, 920);
        QTest::qWait(300);
        QVERIFY(centerOf(item("voiceButton")).y() > pt.y() + 100);
        QTest::touchEvent(window, touch).move(0, pt + QPoint(1, 0), window);
        QTest::qWait(1200);
        QVERIFY(item("voiceDuration")->isVisible());
        QVERIFY(!item("voiceSendButton")->isVisible());
        QTest::touchEvent(window, touch).release(0, pt + QPoint(1, 0), window);
        QTRY_COMPARE(messages().size(), before + 1);
        QTRY_VERIFY(item("voiceButton")->isVisible());
    }
};

QTEST_MAIN(TestVoice)
#include "tst_voice.moc"
