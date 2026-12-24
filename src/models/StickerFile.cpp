// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StickerFile.h"

using namespace Qt::StringLiterals;

std::unique_ptr<StickerFile> StickerFile::open(const QString &path, const QString &format)
{
    if (format == "tgs"_L1)
        return Lottie::open(path);
    if (format == "webm"_L1)
        return Webm::open(path);
    return {};
}
