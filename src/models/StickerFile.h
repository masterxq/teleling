// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QImage>
#include <QString>

#include <memory>

// The pictures of an animated sticker. The files come from strangers: nothing larger, longer or more nested than a sticker
// needs is taken, and nothing that refers to other files. Used by one thread at a time.
class StickerFile
{
public:
    virtual ~StickerFile() = default;

    // format: "tgs" (Lottie, gzipped) or "webm" (VP9 with transparency). Not possible: null.
    static std::unique_ptr<StickerFile> open(const QString &path, const QString &format);

    // ms of one run
    qint64 duration() const { return m_duration; }
    // The picture at this time of a run (ms), size x size with transparency around it; last: number of the picture shown, set to
    // the new one. The same picture: null with last unchanged. Broken: null with last -1.
    virtual QImage picture(qint64 at, int size, qint64 &last) = 0;

protected:
    qint64 m_duration = 0;
};

namespace Lottie
{
std::unique_ptr<StickerFile> open(const QString &path);
// The unpacked text, empty if it is broken or larger than maxSize.
QByteArray unpack(const QByteArray &gzip, qsizetype maxSize);
// Whether it is an animation of the size and length of a sticker.
bool acceptable(const QByteArray &json);
}

namespace Webm
{
// Through GStreamer; null as well where its plugins (matroska, vpx, codecalpha, videoparsersbad) are missing.
std::unique_ptr<StickerFile> open(const QString &path);
}
