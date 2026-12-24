// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StickerFile.h"

#undef signals // GLib uses the name
#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <QFileInfo>
#include <QPainter>

namespace
{
constexpr qint64 MaxFile = 1024 * 1024; // Telegram: 256 KiB
constexpr qint64 MaxDuration = 4000; // Telegram: 3 s
constexpr GstClockTime Patience = 2 * GST_SECOND;

// Only WebM with VP9 up to 512 x 512; sound is not even linked. Both pictures, colours and transparency, are measured
// before they are decoded (vp9parse), and few are kept.
#define VP9(NAME) "vp9parse ! video/x-vp9,width=[1,512],height=[1,512] ! vp9dec threads=1 ! queue max-size-buffers=2 max-size-bytes=0 max-size-time=0 ! " NAME
#define OUTPUT "videoconvert n-threads=1 ! video/x-raw,format=BGRA,width=[1,512],height=[1,512] ! appsink name=out sync=false max-buffers=2 qos=false"
constexpr auto Transparent = "filesrc name=in ! matroskademux ! video/x-vp9,codec-alpha=(boolean)true ! codecalphademux name=both "
                             "alphacombine name=joined ! " OUTPUT " "
                             "both.src ! queue max-size-buffers=2 ! " VP9("joined.sink") " "
                             "both.alpha ! queue max-size-buffers=2 ! " VP9("joined.alpha");
constexpr auto Opaque = "filesrc name=in ! matroskademux ! video/x-vp9 ! " VP9(OUTPUT);

class WebmFile : public StickerFile
{
public:
    ~WebmFile() override
    {
        drop();
        if (m_sink)
            gst_object_unref(m_sink);
        if (m_pipeline) {
            gst_element_set_state(m_pipeline, GST_STATE_NULL);
            gst_object_unref(m_pipeline);
        }
    }

    bool start(const char *description, const QString &path)
    {
        GError *error = nullptr;
        m_pipeline = gst_parse_launch_full(description, nullptr, GST_PARSE_FLAG_FATAL_ERRORS, &error);
        g_clear_error(&error);
        if (!m_pipeline)
            return false;
        GstElement *in = gst_bin_get_by_name(GST_BIN(m_pipeline), "in");
        g_object_set(in, "location", path.toUtf8().constData(), nullptr);
        gst_object_unref(in);
        m_sink = gst_bin_get_by_name(GST_BIN(m_pipeline), "out");
        if (gst_element_set_state(m_pipeline, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE || !pull() || !m_next)
            return false;
        gint64 length = 0;
        // Without a length the end shows itself.
        m_known = gst_element_query_duration(m_pipeline, GST_FORMAT_TIME, &length) && length > 0;
        m_duration = m_known ? length / GST_MSECOND : MaxDuration;
        return m_duration <= MaxDuration;
    }

    QImage picture(qint64 at, int size, qint64 &last) override
    {
        const bool again = m_shown < 0 || at < m_shown;
        if (again && m_shown >= 0) {
            // The next run
            drop();
            m_ended = false;
            if (!gst_element_seek_simple(m_pipeline, GST_FORMAT_TIME, GST_SEEK_FLAG_FLUSH, 0) || !pull() || !m_next) {
                last = -1;
                return {};
            }
            m_shown = -1;
        }
        GstSample *shown = nullptr;
        while (m_next && (m_shown < 0 || timeOf(m_next) <= at)) {
            if (shown)
                gst_sample_unref(shown);
            shown = m_next;
            m_next = nullptr;
            m_shown = qMax(m_shown + 1, timeOf(shown));
            if (!pull()) {
                gst_sample_unref(shown);
                last = -1;
                return {};
            }
        }
        if (m_ended && !m_known)
            m_duration = qMax(qint64(1), m_shown + 33);
        // Cut off
        if (m_ended && m_known && m_shown + 300 < m_duration) {
            if (shown)
                gst_sample_unref(shown);
            last = -1;
            return {};
        }
        if (!shown) {
            last = m_shown;
            return {};
        }
        const QImage image = convert(shown, size);
        gst_sample_unref(shown);
        last = image.isNull() ? -1 : m_shown;
        return image;
    }

private:
    static qint64 timeOf(GstSample *sample)
    {
        const GstClockTime pts = GST_BUFFER_PTS(gst_sample_get_buffer(sample));
        return GST_CLOCK_TIME_IS_VALID(pts) ? qint64(pts / GST_MSECOND) : 0;
    }

    void drop()
    {
        if (m_next)
            gst_sample_unref(m_next);
        m_next = nullptr;
    }

    // Takes the next picture; false for a broken file or one that takes too long. At the end there is none.
    bool pull()
    {
        if (m_ended)
            return true;
        m_next = gst_app_sink_try_pull_sample(GST_APP_SINK(m_sink), Patience);
        if (m_next && timeOf(m_next) > MaxDuration)
            return false;
        if (!m_next) {
            m_ended = gst_app_sink_is_eos(GST_APP_SINK(m_sink));
            // A cut file ends early, with an error or without.
            GstBus *bus = gst_element_get_bus(m_pipeline);
            GstMessage *error = gst_bus_pop_filtered(bus, GST_MESSAGE_ERROR);
            gst_object_unref(bus);
            if (error) {
                gst_message_unref(error);
                return false;
            }
        }
        return m_next || m_ended;
    }

    static QImage convert(GstSample *sample, int size)
    {
        GstVideoInfo info;
        GstVideoFrame frame;
        if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample)) || !gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ))
            return {};
        // BGRA in memory is ARGB32 on little endian.
        const QImage source(static_cast<const uchar *>(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)), info.width, info.height, GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0),
                            QImage::Format_ARGB32);
        const QImage scaled = source.convertToFormat(QImage::Format_ARGB32_Premultiplied).scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        gst_video_frame_unmap(&frame);
        if (scaled.size() == QSize(size, size))
            return scaled;
        QImage square(size, size, QImage::Format_ARGB32_Premultiplied);
        square.fill(Qt::transparent);
        QPainter(&square).drawImage((size - scaled.width()) / 2, (size - scaled.height()) / 2, scaled);
        return square;
    }

    GstElement *m_pipeline = nullptr;
    GstElement *m_sink = nullptr;
    GstSample *m_next = nullptr;
    qint64 m_shown = -1; // time of the picture shown
    bool m_known = false; // the length
    bool m_ended = false;
};
}

std::unique_ptr<StickerFile> Webm::open(const QString &path)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() < 1 || info.size() > MaxFile || !gst_init_check(nullptr, nullptr, nullptr))
        return {};
    for (const char *description : {Transparent, Opaque}) {
        auto file = std::make_unique<WebmFile>();
        if (file->start(description, path))
            return file;
    }
    return {};
}
