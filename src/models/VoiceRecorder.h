// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>

class QAudioBufferInput;
class QAudioInput;
class QMediaCaptureSession;
class QMediaRecorder;
class QTimer;

// Records a voice message from the microphone into a file as Telegram expects it (Opus in an Ogg stream, 48 kHz, mono;
// MIME type audio/ogg): other formats arrive as a music file. The file goes into the core's outbox directory; the core
// removes it when the message is sent.
//
// start() begins at once (no words lost while a finger is held down); finish() ends the recording and reports the
// file with finished(), unless it is shorter than MinimumMs; cancel() throws it away. A recorder that goes away
// while recording throws the recording away as well.
//
// Without a microphone at hand (tests, a PC without one) the environment variable TELELING_VOICE_SOURCE=tone records a
// generated tone instead, through the same encoder; the audio devices are not touched then. So it is without
// RealDevices::allow(). =tone:<ms> starts that late, as a microphone may.
class VoiceRecorder : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ isActive NOTIFY activeChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    // Sound arrives; a microphone can take a second or more after start() (Bluetooth, a busy device).
    Q_PROPERTY(bool recording READ isRecording NOTIFY recordingChanged)
public:
    // Recordings shorter than this are dropped (a slip of the finger, not a message).
    static constexpr qint64 MinimumMs = 1000;
    // Enough when it was held for MinimumMs and the microphone came late.
    static constexpr qint64 MinimumLateMs = 300;

    explicit VoiceRecorder(QObject *parent = nullptr);
    ~VoiceRecorder() override;

    // Recording or finishing the file.
    bool isActive() const;
    // Length recorded so far, in milliseconds.
    qint64 duration() const;
    bool isRecording() const { return m_active && m_duration > 0; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void finish();
    Q_INVOKABLE void cancel();

Q_SIGNALS:
    void activeChanged();
    void durationChanged();
    void recordingChanged();
    // The file of a finished recording; the caller sends it (and the core owns it from then on).
    void finished(const QString &path, qint64 durationMs);
    // finish() came before MinimumMs: nothing was kept. After that nothing is dropped without failed().
    void tooShort();
    // Recording did not start or broke off; message is for the user.
    void failed(const QString &message);

private:
    enum class End { None, Keep, Discard };

    // Directory for new recordings (created when missing), or an empty string.
    QString directory() const;
    void onStateChanged();
    void fail(const QString &message);
    void reset();
    void feedTone();
    bool sendTone();
    void setDuration(qint64 ms);

    QMediaCaptureSession *m_session = nullptr;
    QMediaRecorder *m_recorder = nullptr;
    QAudioInput *m_input = nullptr;
    QAudioBufferInput *m_toneInput = nullptr;
    QTimer *m_toneTimer = nullptr;
    qint64 m_toneFrames = 0;
    QString m_path;
    qint64 m_duration = 0;
    QElapsedTimer m_held; // since start()
    qint64 m_heldMs = 0; // until finish()
    int m_toneDelay = 0;
    QElapsedTimer m_toneClock; // since the first tone
    End m_end = End::None;
    bool m_active = false;
};
