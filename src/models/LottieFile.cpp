// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StickerFile.h"

#undef signals // GLib uses the name
#include <gio/gio.h>

#include <rlottie.h>

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace Qt::StringLiterals;

namespace
{
constexpr qsizetype MaxFile = 1024 * 1024; // Telegram takes 64 KiB
constexpr qsizetype MaxText = 4 * 1024 * 1024;
constexpr double MaxSeconds = 4; // Telegram: 3
constexpr int MaxLayers = 4000;
constexpr int MaxDepth = 16;

// Layers to draw, those of the compositions they use included; more than MaxLayers when there are too many or they
// contain themselves.
int layerCount(const QJsonArray &layers, const QHash<QString, QJsonArray> &compositions, int depth)
{
    if (depth > MaxDepth)
        return MaxLayers + 1;
    int count = 0;
    for (const auto &l : layers) {
        ++count;
        const QString ref = l.toObject().value(u"refId").toString();
        if (!ref.isEmpty())
            count += layerCount(compositions.value(ref), compositions, depth + 1);
        if (count > MaxLayers)
            break;
    }
    return count;
}

class LottieFile : public StickerFile
{
public:
    explicit LottieFile(std::unique_ptr<rlottie::Animation> animation)
        : m_animation(std::move(animation))
    {
        m_duration = qint64(double(m_animation->totalFrame()) * 1000 / m_animation->frameRate());
    }

    QImage picture(qint64 at, int size, qint64 &last) override
    {
        const auto frames = qint64(m_animation->totalFrame());
        const qint64 number = qBound(qint64(0), qint64(double(at) * m_animation->frameRate() / 1000), frames - 1);
        if (number == last)
            return {};
        QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
        last = image.isNull() ? -1 : number;
        if (image.isNull())
            return {};
        image.fill(Qt::transparent);
        rlottie::Surface surface(reinterpret_cast<uint32_t *>(image.bits()), size_t(size), size_t(size), size_t(image.bytesPerLine()));
        m_animation->renderSync(size_t(number), surface);
        return image;
    }

private:
    std::unique_ptr<rlottie::Animation> m_animation;
};
}

QByteArray Lottie::unpack(const QByteArray &gzip, qsizetype maxSize)
{
    GZlibDecompressor *unzip = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP);
    QByteArray out;
    gsize done = 0;
    for (bool finished = false; !finished;) {
        char buffer[16384];
        gsize read = 0, written = 0;
        GError *error = nullptr;
        const auto result = g_converter_convert(G_CONVERTER(unzip), gzip.constData() + done, gsize(gzip.size()) - done, buffer, sizeof buffer,
                                                G_CONVERTER_INPUT_AT_END, &read, &written, &error);
        g_clear_error(&error);
        finished = result == G_CONVERTER_FINISHED;
        done += read;
        out.append(buffer, qsizetype(written));
        if (result == G_CONVERTER_ERROR || out.size() > maxSize || (read == 0 && written == 0 && !finished)) {
            out.clear();
            break;
        }
    }
    g_object_unref(unzip);
    return out;
}

bool Lottie::acceptable(const QByteArray &json)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const double rate = root.value(u"fr").toDouble();
    const double length = root.value(u"op").toDouble() - root.value(u"ip").toDouble();
    const double width = root.value(u"w").toDouble(), height = root.value(u"h").toDouble();
    if (!(rate >= 1 && rate <= 120 && length >= 1 && length <= rate * MaxSeconds && width >= 1 && width <= 4096 && height >= 1 && height <= 4096))
        return false;
    QHash<QString, QJsonArray> compositions;
    for (const auto &a : root.value(u"assets").toArray()) {
        const QJsonObject asset = a.toObject();
        // Pictures: rlottie would read a file by this name.
        if (asset.contains(u"p") || asset.contains(u"u"))
            return false;
        compositions.insert(asset.value(u"id").toString(), asset.value(u"layers").toArray());
    }
    return layerCount(root.value(u"layers").toArray(), compositions, 0) <= MaxLayers;
}

std::unique_ptr<StickerFile> Lottie::open(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > MaxFile)
        return {};
    const QByteArray json = unpack(f.readAll(), MaxText);
    if (json.isEmpty() || !acceptable(json))
        return {};
    auto animation = rlottie::Animation::loadFromData(json.toStdString(), {}, {}, false);
    if (!animation || animation->totalFrame() < 1 || !(animation->frameRate() >= 1))
        return {};
    return std::make_unique<LottieFile>(std::move(animation));
}
