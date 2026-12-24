// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CodeCamera.h"

#include "CameraCapture.h"

#include <QMutexLocker>
#include <QVideoFrameFormat>

#include <cstring>

CodeCamera::CodeCamera(QObject *parent)
    : QObject(parent)
    , m_camera(new CameraCapture(this))
{
    connect(m_camera, &CameraCapture::changed, this, &CodeCamera::onCameraChanged);
    connect(m_camera, &CameraCapture::failed, this, [this](const QString &message, bool timedOut) {
        if (!m_active)
            return;
        setState(timedOut ? QStringLiteral("timeout")
                 : message.startsWith(QLatin1String("camera access not granted")) ? QStringLiteral("denied")
                                                                                  : QStringLiteral("unavailable"));
    });
    m_camera->setFrameHandler([this](const uchar *i420, qsizetype length, int width, int height, int rotation) {
        deliver(i420, length, width, height, rotation);
    });
}

CodeCamera::~CodeCamera()
{
    m_camera->setFrameHandler({});
    m_camera->stop();
}

void CodeCamera::setState(const QString &state)
{
    if (state == m_state)
        return;
    m_state = state;
    Q_EMIT stateChanged();
}

void CodeCamera::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    Q_EMIT activeChanged();
    if (active) {
        retry();
        return;
    }
    m_camera->stop();
    {
        QMutexLocker lock(&m_mutex);
        m_pending = {};
    }
    if (m_sink)
        m_sink->setVideoFrame({});
    setState(QStringLiteral("off"));
}

void CodeCamera::retry()
{
    if (!m_active || m_camera->running())
        return;
    if (qgetenv("TELELING_CAMERA_SOURCE") == "none") {
        setState(QStringLiteral("unavailable"));
        return;
    }
    setState(QStringLiteral("starting"));
    m_camera->start();
}

void CodeCamera::setVideoSink(QVideoSink *sink)
{
    if (sink == m_sink)
        return;
    m_sink = sink;
    Q_EMIT videoSinkChanged();
}

bool CodeCamera::front() const
{
    return m_camera->front();
}

bool CodeCamera::canSwitch() const
{
    return m_camera->count() > 1;
}

void CodeCamera::switchCamera()
{
    m_chosen = true;
    m_camera->switchCamera();
}

void CodeCamera::onCameraChanged()
{
    // The cameras are known before the first one starts; codes are read with the one on the back.
    if (!m_chosen && canSwitch() && front()) {
        switchCamera();
        return;
    }
    Q_EMIT cameraChanged();
}

void CodeCamera::deliver(const uchar *i420, qsizetype length, int width, int height, int rotation)
{
    const int chromaWidth = (width + 1) / 2;
    const int chromaHeight = (height + 1) / 2;
    if (width <= 0 || height <= 0 || length < qsizetype(width) * height + 2 * qsizetype(chromaWidth) * chromaHeight)
        return;
    QVideoFrame frame(QVideoFrameFormat(QSize(width, height), QVideoFrameFormat::Format_YUV420P));
    if (!frame.map(QVideoFrame::WriteOnly))
        return;
    const int widths[3] = {width, chromaWidth, chromaWidth};
    const int heights[3] = {height, chromaHeight, chromaHeight};
    for (int plane = 0; plane < 3; ++plane) {
        uchar *out = frame.bits(plane);
        for (int row = 0; row < heights[plane]; ++row) {
            std::memcpy(out + qsizetype(row) * frame.bytesPerLine(plane), i420, size_t(widths[plane]));
            i420 += widths[plane];
        }
    }
    frame.unmap();
    frame.setRotation(QtVideo::Rotation(rotation));
    QMutexLocker lock(&m_mutex);
    m_pending = frame;
    if (!std::exchange(m_queued, true))
        QMetaObject::invokeMethod(this, &CodeCamera::showPending, Qt::QueuedConnection);
}

void CodeCamera::showPending()
{
    QVideoFrame frame;
    {
        QMutexLocker lock(&m_mutex);
        frame = std::exchange(m_pending, {});
        m_queued = false;
    }
    if (!m_active || !frame.isValid())
        return;
    setState(QStringLiteral("running"));
    if (m_sink)
        m_sink->setVideoFrame(frame);
}
