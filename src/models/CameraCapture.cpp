// SPDX-License-Identifier: AGPL-3.0-or-later
#include "CameraCapture.h"

#include "RealDevices.h"
#include "log/LogCategories.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QRandomGenerator>

#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <thread>

#include <sys/socket.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace
{
const QString PortalService = u"org.freedesktop.portal.Desktop"_s;
const QString PortalPath = u"/org/freedesktop/portal/desktop"_s;
const QString CameraInterface = u"org.freedesktop.portal.Camera"_s;
const QString RequestInterface = u"org.freedesktop.portal.Request"_s;

// I420 of at most 720p at up to 30 frames per second, square pixels: plenty for a code.
const char *const Convert = "videoconvert ! videoscale ! videorate ! "
                            "video/x-raw,format=I420,width=(int)[16,1280],height=(int)[16,720],"
                            "framerate=(fraction)[1/1,30/1],pixel-aspect-ratio=(fraction)1/1 ! "
                            "appsink name=sink max-buffers=2 drop=true sync=false";

constexpr int TimeLimitMs = 10000;

std::atomic<int> s_openCameras{0};

void ensureGstreamer()
{
    // Of its own thread each: more than one can be here.
    static std::once_flag once;
    std::call_once(once, [] {
        if (!gst_is_initialized())
            gst_init(nullptr, nullptr);
    });
}

QString valueText(const GstStructure *s, const char *field)
{
    const GValue *v = s ? gst_structure_get_value(s, field) : nullptr;
    if (!v)
        return {};
    if (G_VALUE_HOLDS_STRING(v))
        return QString::fromUtf8(g_value_get_string(v));
    gchar *text = gst_value_serialize(v);
    const QString result = QString::fromUtf8(text);
    g_free(text);
    return result;
}
}

struct CameraCapture::Run {
    // Set before the thread starts
    QString description; // empty: list the cameras
    int fd = -1; // own copy of the PipeWire connection
    int block = 0; // ms
    int mountRotation = 0;
    bool front = true;
    std::shared_ptr<Run> before;

    // Held while a thread uses owner, frame handler included. owner changes in the Qt thread only.
    std::recursive_mutex ownerMutex;
    CameraCapture *owner = nullptr;

    // Streaming thread
    QByteArray buffer;
    bool seen = false; // a frame

    std::mutex mutex;
    std::condition_variable changed;
    bool stop = false;
    bool over = false; // the camera is free again

    // Runs f(owner) in the Qt thread, unless this run was cut off by then.
    template<typename F>
    static void post(const std::shared_ptr<Run> &run, F f)
    {
        std::lock_guard lock(run->ownerMutex);
        if (!run->owner)
            return;
        QMetaObject::invokeMethod(
            run->owner,
            [run, f] {
                if (run->owner)
                    f(run->owner);
            },
            Qt::QueuedConnection);
    }
    static void fail(const std::shared_ptr<Run> &run, const QString &message)
    {
        post(run, [message](CameraCapture *owner) { owner->fail(message); });
    }
    static QList<Device> listDevices(int fd);
    // The thread.
    static void work(const std::shared_ptr<Run> &run);
    static void play(const std::shared_ptr<Run> &run);
    static void deliver(const std::shared_ptr<Run> &run, GstElement *sink);
};

int CameraCapture::openCameras()
{
    return s_openCameras;
}

CameraCapture::CameraCapture(QObject *parent)
    : QObject(parent)
{
    m_limit.setSingleShot(true);
    m_limit.setInterval(TimeLimitMs);
    connect(&m_limit, &QTimer::timeout, this, [this] { fail(u"camera does not answer"_s, true); });
    QByteArray source = qgetenv("TELELING_CAMERA_SOURCE");
    if (source.isEmpty() && !RealDevices::allowed())
        source = "test";
    if (source == "test") {
        m_source = Source::Test;
        m_devices = {{u"Test front"_s, {}, true}, {u"Test back"_s, {}, false}};
        m_count = 2;
    } else if (source.startsWith("file:")) {
        m_source = Source::Test;
        m_file = QString::fromLocal8Bit(source.mid(5));
        m_devices = {{u"Test file"_s, {}, false}};
        m_count = 1;
    } else if (source.startsWith("block:")) {
        m_source = Source::Test;
        m_block = source.mid(6).toInt();
        m_devices = {{u"Test blocked"_s, {}, false}};
        m_count = 1;
    } else if (source == "none") {
        m_source = Source::None;
    }
}

CameraCapture::~CameraCapture()
{
    stop();
}

int CameraCapture::frameRotation(int mountRotation, bool front, int deviceRotation)
{
    // libcamera counts the mounting anticlockwise; Android's sensor orientation is the clockwise correction.
    const int sensor = (360 - mountRotation % 360) % 360;
    // A front camera looks the other way: turning the device turns its picture the other way round.
    return front ? (sensor - deviceRotation + 360) % 360 : (sensor + deviceRotation) % 360;
}

bool CameraCapture::front() const
{
    return m_current < m_devices.size() ? m_devices.at(m_current).front : true;
}

void CameraCapture::setCount(int count)
{
    if (count == m_count)
        return;
    m_count = count;
    Q_EMIT changed();
}

void CameraCapture::setFrameHandler(FrameHandler handler)
{
    std::lock_guard lock(m_handlerMutex);
    m_handler = std::move(handler);
}

void CameraCapture::refresh()
{
    if (m_source != Source::Portal || m_fd >= 0)
        return;
    auto msg = QDBusMessage::createMethodCall(PortalService, PortalPath, u"org.freedesktop.DBus.Properties"_s, u"Get"_s);
    msg << CameraInterface << u"IsCameraPresent"_s;
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        QDBusPendingReply<QDBusVariant> reply = *w;
        const bool present = !reply.isError() && reply.value().variant().toBool();
        if (reply.isError())
            qCInfo(lcUi) << "no camera portal:" << reply.error().name();
        if (m_fd < 0)
            setCount(present ? std::max(1, int(m_devices.size())) : 0);
    });
}

void CameraCapture::start()
{
    m_wanted = true;
    if (m_run || m_source == Source::None)
        return;
    if (m_source == Source::Portal && m_fd < 0) {
        requestAccess();
        return;
    }
    launch();
}

void CameraCapture::stop()
{
    m_wanted = false;
    const bool wasRunning = running();
    endRun();
    closeRemote();
    if (wasRunning) {
        qCInfo(lcUi) << "camera stopped";
        Q_EMIT changed();
    }
}

void CameraCapture::endRun()
{
    m_limit.stop();
    const auto run = std::exchange(m_run, {});
    if (!run)
        return;
    {
        // Waits for a frame handler: none runs after this.
        std::lock_guard lock(run->ownerMutex);
        run->owner = nullptr;
    }
    std::lock_guard lock(run->mutex);
    run->stop = true;
    run->changed.notify_all();
}

void CameraCapture::closeRemote()
{
    if (m_fd < 0)
        return;
    // Ends the connection for the copies as well: a thread that waits for an answer on it comes back.
    ::shutdown(m_fd, SHUT_RDWR);
    ::close(std::exchange(m_fd, -1));
}

void CameraCapture::switchCamera()
{
    if (m_devices.size() < 2)
        return;
    m_current = (m_current + 1) % int(m_devices.size());
    qCInfo(lcUi) << "camera switched, front:" << front();
    if (m_run) {
        endRun();
        launch();
    } else {
        Q_EMIT changed();
    }
}

void CameraCapture::requestAccess()
{
    if (m_requesting)
        return;
    m_requesting = true;
    QDBusConnection bus = QDBusConnection::sessionBus();
    // The portal answers on a request object whose path follows from our name and the token; listen before asking.
    const QString token = u"teleling%1"_s.arg(QRandomGenerator::global()->generate());
    const QString sender = bus.baseService().mid(1).replace(u'.', u'_');
    m_request = u"/org/freedesktop/portal/desktop/request/%1/%2"_s.arg(sender, token);
    bus.connect(PortalService, m_request, RequestInterface, u"Response"_s, this, SLOT(onAccessResponse(uint, QVariantMap)));
    auto msg = QDBusMessage::createMethodCall(PortalService, PortalPath, CameraInterface, u"AccessCamera"_s);
    msg << QVariantMap{{u"handle_token"_s, token}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError()) {
            m_requesting = false;
            stopListening();
            fail(u"camera portal refused: "_s + w->error().message());
        }
    });
}

void CameraCapture::stopListening()
{
    QDBusConnection::sessionBus().disconnect(PortalService, std::exchange(m_request, QString()), RequestInterface, u"Response"_s,
                                             this, SLOT(onAccessResponse(uint, QVariantMap)));
}

void CameraCapture::onAccessResponse(uint response, const QVariantMap &)
{
    stopListening();
    if (response != 0) {
        m_requesting = false;
        fail(u"camera access not granted (%1)"_s.arg(response));
        return;
    }
    if (!m_wanted) {
        m_requesting = false;
        return;
    }
    openRemote();
}

void CameraCapture::openRemote()
{
    auto msg = QDBusMessage::createMethodCall(PortalService, PortalPath, CameraInterface, u"OpenPipeWireRemote"_s);
    msg << QVariantMap();
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        m_requesting = false;
        QDBusPendingReply<QDBusUnixFileDescriptor> reply = *w;
        if (reply.isError() || !reply.value().isValid()) {
            fail(u"no PipeWire connection for the camera: "_s + reply.error().message());
            return;
        }
        if (!m_wanted)
            return;
        m_fd = ::dup(reply.value().fileDescriptor());
        enumerate();
    });
}

void CameraCapture::enumerate()
{
    begin(std::make_shared<Run>());
}

void CameraCapture::onListed(const QList<Device> &devices)
{
    endRun();
    // The camera used last, if it is still there.
    const QString last = m_current < m_devices.size() ? m_devices.at(m_current).target : QString();
    m_devices = devices;
    const auto it = std::find_if(m_devices.cbegin(), m_devices.cend(), [&last](const Device &d) { return d.target == last; });
    m_current = last.isEmpty() || it == m_devices.cend() ? 0 : int(it - m_devices.cbegin());
    qCInfo(lcUi) << "cameras:" << m_devices.size();
    setCount(int(m_devices.size()));
    Q_EMIT changed();
    if (m_wanted)
        launch();
}

QList<CameraCapture::Device> CameraCapture::Run::listDevices(int fd)
{
    QList<Device> devices;
    if (GstDeviceProvider *provider = gst_device_provider_factory_get_by_name("pipewiredeviceprovider")) {
        g_object_set(provider, "fd", fd, nullptr);
        if (gst_device_provider_start(provider)) {
            GList *list = gst_device_provider_get_devices(provider);
            for (GList *l = list; l; l = l->next) {
                GstDevice *device = GST_DEVICE(l->data);
                if (!gst_device_has_classes(device, "Video/Source"))
                    continue;
                GstStructure *props = gst_device_get_properties(device);
                gchar *name = gst_device_get_display_name(device);
                const QString serial = valueText(props, "object.serial");
                // The provider can report a node more than once.
                const bool known = !serial.isEmpty()
                    && std::any_of(devices.cbegin(), devices.cend(), [&serial](const Device &d) { return d.target == serial; });
                if (!known)
                    devices.append({QString::fromUtf8(name), serial, valueText(props, "api.libcamera.location") == "front"_L1,
                                    valueText(props, "api.libcamera.rotation").toInt()});
                g_free(name);
                if (props)
                    gst_structure_free(props);
            }
            g_list_free_full(list, gst_object_unref);
            gst_device_provider_stop(provider);
        }
        gst_object_unref(provider);
    }
    if (devices.isEmpty())
        devices.append({u"Camera"_s, {}, true});
    // Video calls begin with the camera facing the user.
    std::stable_sort(devices.begin(), devices.end(), [](const Device &a, const Device &b) {
        return a.front && !b.front;
    });
    return devices;
}

void CameraCapture::launch()
{
    if (m_run || m_devices.isEmpty())
        return;
    const Device &device = m_devices.at(std::min<int>(m_current, int(m_devices.size()) - 1));
    auto run = std::make_shared<Run>();
    QString &description = run->description;
    if (m_block > 0) {
        run->block = m_block;
        description = u"videotestsrc is-live=true ! video/x-raw,width=640,height=480,framerate=15/1 ! identity sleep-time=%1 ! "_s
                          .arg(m_block * 1000);
    } else if (!m_file.isEmpty()) {
        description = u"filesrc location=\"%1\" blocksize=460800 ! rawvideoparse format=i420 width=640 height=480 framerate=15/1 ! clocksync ! "_s
                          .arg(m_file);
    } else if (m_source == Source::Test) {
        description = u"videotestsrc is-live=true pattern=%1 ! video/x-raw,width=640,height=480,framerate=15/1 ! "_s
                          .arg(device.front ? u"ball"_s : u"smpte"_s);
    } else {
        description = u"pipewiresrc name=camera fd=%1 always-copy=true"_s;
        if (!device.target.isEmpty())
            description += u" target-object=%1"_s.arg(device.target);
        // Raw video only: PipeWire classes the stream by the formats it accepts, and with any format (decodebin) it is
        // no video stream, so the session manager links no camera to it. At most 720p: a camera
        // offers its full sensor size first, and scaling that down on the CPU leaves a few frames per second.
        description += u" ! video/x-raw,width=(int)[16,1280],height=(int)[16,720] ! "_s;
    }
    description += QString::fromLatin1(Convert);
    run->mountRotation = device.rotation;
    run->front = device.front;
    qCInfo(lcUi) << "camera starting, front:" << device.front << "mounted at" << device.rotation;
    begin(run);
    Q_EMIT changed();
}

void CameraCapture::begin(const std::shared_ptr<Run> &run)
{
    // The latest one of all, also when it is over. Never destroyed: a thread can outlast main().
    static auto &latest = *new std::shared_ptr<Run>;
    run->owner = this;
    if (m_fd >= 0)
        run->fd = ::dup(m_fd);
    run->before = std::exchange(latest, run);
    m_run = run;
    m_limit.start();
    std::thread([run] { Run::work(run); }).detach();
}

void CameraCapture::Run::work(const std::shared_ptr<Run> &run)
{
    if (const auto before = std::exchange(run->before, {})) {
        std::unique_lock lock(before->mutex);
        before->changed.wait(lock, [&before] { return before->over; });
    }
    const auto stopped = [&run] {
        std::lock_guard lock(run->mutex);
        return run->stop;
    };
    if (!stopped()) {
        ensureGstreamer();
        if (run->description.isEmpty()) {
            const QList<Device> devices = listDevices(run->fd);
            post(run, [devices](CameraCapture *owner) { owner->onListed(devices); });
        } else {
            ++s_openCameras;
            play(run);
            --s_openCameras;
        }
    }
    if (run->fd >= 0)
        ::close(run->fd);
    run->buffer = {};
    std::lock_guard lock(run->mutex);
    run->over = true;
    run->changed.notify_all();
}

void CameraCapture::Run::play(const std::shared_ptr<Run> &run)
{
    GError *error = nullptr;
    const QString text = run->fd >= 0 ? run->description.arg(run->fd) : run->description;
    GstElement *pipeline = gst_parse_launch(text.toUtf8().constData(), &error);
    if (error) {
        fail(run, u"camera pipeline: "_s + QString::fromUtf8(error->message));
        g_error_free(error);
        if (pipeline)
            gst_object_unref(pipeline);
        return;
    }
    // The pipeline is gone before the run: its callbacks may use it as they are.
    const auto *data = &run;
    if (GstElement *camera = gst_bin_get_by_name(GST_BIN(pipeline), "camera")) {
        // The format the camera delivers, once per negotiation.
        GstPad *pad = gst_element_get_static_pad(camera, "src");
        gst_pad_add_probe(
            pad, GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM,
            [](GstPad *, GstPadProbeInfo *info, gpointer data) {
                GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
                if (GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
                    GstCaps *caps = nullptr;
                    gst_event_parse_caps(event, &caps);
                    gchar *text = gst_caps_to_string(caps);
                    const auto &run = *static_cast<const std::shared_ptr<Run> *>(data);
                    std::lock_guard lock(run->ownerMutex);
                    if (run->owner) // not when the program may be ending
                        qCInfo(lcUi) << "camera delivers" << text;
                    g_free(text);
                }
                return GST_PAD_PROBE_OK;
            },
            gpointer(data), nullptr);
        gst_object_unref(pad);
        gst_object_unref(camera);
    }
    GstElement *sink = gst_bin_get_by_name(GST_BIN(pipeline), "sink");
    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = [](GstAppSink *appSink, gpointer data) {
        deliver(*static_cast<const std::shared_ptr<Run> *>(data), GST_ELEMENT(appSink));
        return GST_FLOW_OK;
    };
    gst_app_sink_set_callbacks(GST_APP_SINK(sink), &callbacks, gpointer(data), nullptr);
    gst_object_unref(sink);
    // Errors come on the streaming threads; the camera is ended in the Qt thread, if it is still the current one.
    GstBus *bus = gst_element_get_bus(pipeline);
    gst_bus_set_sync_handler(
        bus,
        [](GstBus *, GstMessage *message, gpointer data) {
            if (GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) {
                GError *err = nullptr;
                gst_message_parse_error(message, &err, nullptr);
                const QString text = err ? QString::fromUtf8(err->message) : QString();
                if (err)
                    g_error_free(err);
                fail(*static_cast<const std::shared_ptr<Run> *>(data), u"camera: "_s + text);
            }
            // Dropping does not free it, and it holds the pipeline.
            gst_message_unref(message);
            return GST_BUS_DROP;
        },
        gpointer(data), nullptr);
    if (run->block > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(run->block));
    if (gst_element_set_state(pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE)
        fail(run, u"camera did not start"_s);
    {
        std::unique_lock lock(run->mutex);
        run->changed.wait(lock, [&run] { return run->stop; });
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
    gst_object_unref(bus);
    gst_object_unref(pipeline);
}

void CameraCapture::Run::deliver(const std::shared_ptr<Run> &run, GstElement *sink)
{
    GstSample *sample = gst_app_sink_pull_sample(GST_APP_SINK(sink));
    if (!sample)
        return;
    GstVideoInfo info;
    GstVideoFrame frame;
    std::lock_guard ownerLock(run->ownerMutex);
    CameraCapture *owner = run->owner;
    if (owner && gst_video_info_from_caps(&info, gst_sample_get_caps(sample))
        && gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ)) {
        const int width = GST_VIDEO_FRAME_WIDTH(&frame);
        const int height = GST_VIDEO_FRAME_HEIGHT(&frame);
        const int chromaWidth = (width + 1) / 2;
        const int chromaHeight = (height + 1) / 2;
        // Packed planes, as the frame handler takes them.
        run->buffer.resize(qsizetype(width) * height + 2 * qsizetype(chromaWidth) * chromaHeight);
        uchar *out = reinterpret_cast<uchar *>(run->buffer.data());
        const int widths[3] = {width, chromaWidth, chromaWidth};
        const int heights[3] = {height, chromaHeight, chromaHeight};
        for (int plane = 0; plane < 3; ++plane) {
            const auto *in = static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, plane));
            const int stride = GST_VIDEO_FRAME_PLANE_STRIDE(&frame, plane);
            for (int row = 0; row < heights[plane]; ++row) {
                std::memcpy(out, in + qsizetype(row) * stride, size_t(widths[plane]));
                out += widths[plane];
            }
        }
        gst_video_frame_unmap(&frame);
        if (!std::exchange(run->seen, true)) {
            post(run, [](CameraCapture *o) { o->m_limit.stop(); });
            qCInfo(lcUi) << "camera started";
        }
        const int rotation = frameRotation(run->mountRotation, run->front, 0);
        std::lock_guard lock(owner->m_handlerMutex);
        if (owner->m_handler)
            owner->m_handler(reinterpret_cast<const uchar *>(run->buffer.constData()), run->buffer.size(), width, height, rotation);
    }
    gst_sample_unref(sample);
}

void CameraCapture::fail(const QString &message, bool timedOut)
{
    qCWarning(lcUi) << message;
    stop();
    Q_EMIT failed(message, timedOut);
}
