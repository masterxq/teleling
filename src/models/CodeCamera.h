// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QVideoFrame>
#include <QVideoSink>

class CameraCapture;

// The camera for reading a code, for QML: pictures go to a video sink only (shown by a VideoOutput and read by Prison's
// VideoScanner), nothing is kept. The camera runs while active is true; the page sets that only while it is on screen.
class CodeCamera : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(QVideoSink *videoSink READ videoSink WRITE setVideoSink NOTIFY videoSinkChanged)
    // "off", "starting" (the system may be asking for permission), "running", "denied", "timeout" (the camera
    // does not answer) or "unavailable".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // Shown mirrored, as a mirror.
    Q_PROPERTY(bool front READ front NOTIFY cameraChanged)
    Q_PROPERTY(bool canSwitch READ canSwitch NOTIFY cameraChanged)

public:
    explicit CodeCamera(QObject *parent = nullptr);
    ~CodeCamera() override;

    bool active() const { return m_active; }
    void setActive(bool active);
    QVideoSink *videoSink() const { return m_sink; }
    void setVideoSink(QVideoSink *sink);
    QString state() const { return m_state; }
    bool front() const;
    bool canSwitch() const;

    Q_INVOKABLE void switchCamera();
    // Asks again after "denied", "timeout" or "unavailable".
    Q_INVOKABLE void retry();

Q_SIGNALS:
    void activeChanged();
    void videoSinkChanged();
    void stateChanged();
    void cameraChanged();

private:
    void setState(const QString &state);
    void onCameraChanged();
    // Streaming thread.
    void deliver(const uchar *i420, qsizetype length, int width, int height, int rotation);
    void showPending();

    CameraCapture *m_camera;
    QPointer<QVideoSink> m_sink;
    QString m_state = QStringLiteral("off");
    bool m_active = false;
    bool m_chosen = false;
    QMutex m_mutex;
    QVideoFrame m_pending; // the newest frame wins
    bool m_queued = false;
};
