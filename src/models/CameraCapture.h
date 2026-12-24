// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <functional>
#include <memory>
#include <mutex>

// The camera for reading codes, the way the platform hands out cameras: the camera portal
// (org.freedesktop.portal.Camera: is there one, may Teleling use it, a PipeWire connection with the cameras only), the
// stream through GStreamer (pipewiresrc, converted and scaled to I420 of at most 1280x720 at up to 30 frames per
// second). Qt Multimedia in Debian forky reaches cameras only through V4L2, which misses cameras behind libcamera.
//
// Frames go to the frame handler on GStreamer's streaming thread, packed I420, with the clockwise rotation that shows
// them upright on a device held in its natural orientation: from the mounting of the camera (libcamera's rotation
// property, as PipeWire passes it on). They are not mirrored; a front camera's own preview is mirrored by the page.
//
// GStreamer can take long to list, start and end a camera (half a minute with one that does not answer): all of that runs
// on a thread per camera start, never on the Qt thread. After stop() a camera ends by itself, however long that takes, and
// the next one, of any CameraCapture, waits for it: there is never more than one open.
//
// TELELING_CAMERA_SOURCE=test stands in two generated cameras (front and back, test patterns) for tests and
// screenshots; =none has no camera; =file:<path> plays a file of raw I420 frames, 640x480, once; =block:<ms> takes
// that long to start and to end. None of them touches the portal or a device. Without RealDevices::allow() it is "test".
class CameraCapture : public QObject
{
    Q_OBJECT
public:
    using FrameHandler = std::function<void(const uchar *i420, qsizetype length, int width, int height, int rotation)>;

    explicit CameraCapture(QObject *parent = nullptr);
    ~CameraCapture() override;

    // Cameras known: 0 until the portal reports one (refresh()), then the number found once
    // access was granted (at least 1).
    int count() const { return m_count; }
    // The camera in use (or used next) faces the user.
    bool front() const;
    // Started; the first frame may still be missing.
    bool running() const { return m_run != nullptr; }
    // Time a camera has until its first frame.
    void setTimeLimit(int ms) { m_limit.setInterval(ms); }
    // Cameras of this process that are open, ending ones included: 0 or 1.
    static int openCameras();

    // Clockwise rotation (0, 90, 180, 270) that shows a frame upright: mountRotation is libcamera's (anticlockwise)
    // rotation property of the camera, deviceRotation the clockwise rotation of the device from its natural
    // orientation. As Android's sensor orientation and OrientationEventListener.
    static int frameRotation(int mountRotation, bool front, int deviceRotation);

    // Asks the portal again whether there is a camera.
    void refresh();
    // Runs on the streaming thread; set before start().
    void setFrameHandler(FrameHandler handler);
    // Starts the camera (asks the portal for access the first time); stop() ends it. switchCamera() moves to the
    // next camera, also while running.
    void start();
    void stop();
    void switchCamera();

Q_SIGNALS:
    void changed();
    // The camera could not start or broke off; message for the log. timedOut: it did not answer in time.
    void failed(const QString &message, bool timedOut);

private Q_SLOTS:
    void onAccessResponse(uint response, const QVariantMap &results);

private:
    struct Device {
        QString name;
        QString target; // object.serial for pipewiresrc, empty for the default camera
        bool front = false;
        int rotation = 0; // libcamera's rotation property (api.libcamera.rotation)
    };

    // One use of the camera on its own thread: listing the cameras, or one of them from start to end.
    struct Run;

    void setCount(int count);
    void requestAccess();
    void openRemote();
    // Stops listening for the answer of the access request.
    void stopListening();
    void closeRemote();
    void enumerate();
    void onListed(const QList<Device> &devices);
    void launch();
    void begin(const std::shared_ptr<Run> &run);
    // Cuts the current run off; it ends on its thread.
    void endRun();
    void fail(const QString &message, bool timedOut = false);

    enum class Source { Portal, Test, None };
    Source m_source = Source::Portal;
    QString m_file; // of the test source
    int m_block = 0; // ms, of the test source
    int m_count = 0;
    QList<Device> m_devices;
    int m_current = 0;
    // PipeWire connection from the portal (owned), -1 while the camera is not wanted or access was not granted.
    int m_fd = -1;
    bool m_wanted = false;
    bool m_requesting = false;
    // Object path of the portal's answer to the running access request.
    QString m_request;
    std::shared_ptr<Run> m_run;
    QTimer m_limit;
    std::mutex m_handlerMutex;
    FrameHandler m_handler;
};
