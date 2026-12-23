// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QString>
#include <QtGlobal>

// Short texts and facts about messages and chats, shared by the chat list, the tray and the notifications.
namespace MessageText
{
// A chat is muted while muted_until is -1 (always) or in the future.
bool isMuted(qint64 mutedUntil);

// One line for a message in the chat list, notifications and replies. text is what the core gives as snippet (text,
// caption, file name, question; may be empty), kind what the message is (text, image, video, animation, voice, audio,
// file, sticker, poll, album, location, contact, system, unsupported; see docs/schnittstelle.md). For kind "system"
// the text is a code: use systemText() where the actor is known.
QString snippet(const QString &text, const QString &kind);

// A system message (code or code:argument) as a sentence. self: we did it ourselves; actor: who did it otherwise.
QString systemText(const QString &body, bool self, const QString &actor);

// What an unsupported message is ("Story", "Invoice"), for its place in the chat.
QString unsupportedText(const QString &what);
}
