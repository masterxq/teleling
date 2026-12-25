// SPDX-License-Identifier: GPL-3.0-or-later
#include "MessageText.h"

#include <KLocalizedString>
#include <QDateTime>

using namespace Qt::StringLiterals;

namespace
{
// "📷 A caption" or "📷 Photo"
QString withSymbol(QLatin1StringView symbol, const QString &text, const QString &name)
{
    return QString::fromUtf8(symbol.data(), symbol.size()) + u' ' + (text.isEmpty() ? name : text);
}

QString duration(int seconds)
{
    if (seconds < 60)
        return i18np("%1 second", "%1 seconds", seconds);
    if (seconds < 3600)
        return i18np("%1 minute", "%1 minutes", (seconds + 30) / 60);
    if (seconds < 86400)
        return i18np("%1 hour", "%1 hours", (seconds + 1800) / 3600);
    return i18np("%1 day", "%1 days", (seconds + 43200) / 86400);
}
}

bool MessageText::isMuted(qint64 mutedUntil)
{
    return mutedUntil < 0 || mutedUntil > QDateTime::currentMSecsSinceEpoch();
}

QString MessageText::snippet(const QString &body, const QString &kind)
{
    // One line: the list cuts it off, a line break would leave it half empty.
    QString text = body;
    text.replace(u'\n', u' ');
    if (kind.isEmpty() || kind == "text"_L1)
        return text;
    if (kind == "image"_L1)
        return withSymbol("📷"_L1, text, i18nc("last message is a picture", "Photo"));
    if (kind == "video"_L1)
        return withSymbol("🎥"_L1, text, i18nc("last message is a video", "Video"));
    if (kind == "animation"_L1)
        return withSymbol("🎞️"_L1, text, i18nc("last message is an animation", "GIF"));
    if (kind == "album"_L1)
        return withSymbol("🖼️"_L1, text, i18nc("last message is several pictures or videos", "Album"));
    if (kind == "voice"_L1)
        return withSymbol("🎤"_L1, text, i18nc("last message is a voice message", "Voice message"));
    if (kind == "audio"_L1)
        return withSymbol("🎵"_L1, text, i18nc("last message is an audio file", "Audio"));
    if (kind == "file"_L1)
        return withSymbol("📎"_L1, text, i18nc("last message is a file", "File"));
    if (kind == "sticker"_L1)
        return text.isEmpty() ? i18nc("last message is a sticker", "Sticker") : i18nc("last message is a sticker, %1 its emoji", "%1 Sticker", text);
    if (kind == "poll"_L1)
        return withSymbol("📊"_L1, text, i18nc("last message is a poll", "Poll"));
    if (kind == "location"_L1)
        return withSymbol("📍"_L1, text, i18nc("last message is a place on the map", "Location"));
    if (kind == "contact"_L1)
        return withSymbol("👤"_L1, text, i18nc("last message is a shared contact", "Contact"));
    if (kind == "system"_L1)
        return systemText(body, false, {});
    if (kind == "unsupported"_L1)
        return unsupportedText(body);
    return text;
}

QString MessageText::unsupportedText(const QString &what)
{
    if (what == "story"_L1)
        return i18nc("kind of message", "Story");
    if (what == "game"_L1)
        return i18nc("kind of message", "Game");
    if (what == "invoice"_L1)
        return i18nc("kind of message", "Invoice");
    if (what == "gift"_L1)
        return i18nc("kind of message", "Gift");
    if (what == "checklist"_L1)
        return i18nc("kind of message", "Checklist");
    if (what == "paid_media"_L1)
        return i18nc("kind of message", "Paid media");
    return i18nc("kind of message", "Unsupported message");
}

QString MessageText::systemText(const QString &body, bool self, const QString &actor)
{
    const QString code = body.section(u':', 0, 0);
    const QString arg = body.section(u':', 1);
    const int seconds = arg.toInt();
    // Nobody to name (channels, anonymous admins, the chat list): the sentence goes without.
    const bool named = !actor.isEmpty();

    if (code == "group_created"_L1)
        return self ? i18n("You created the group") : named ? i18nc("%1 a person", "%1 created the group", actor) : i18n("Group created");
    if (code == "channel_created"_L1)
        return i18n("Channel created");
    if (code == "group_title"_L1) {
        return self ? i18nc("%1 the new name", "You changed the name to “%1”", arg)
            : named ? i18nc("%1 a person, %2 the new name", "%1 changed the name to “%2”", actor, arg)
                    : i18nc("%1 the new name", "New name: “%1”", arg);
    }
    if (code == "group_avatar"_L1)
        return self ? i18n("You changed the picture") : named ? i18nc("%1 a person", "%1 changed the picture", actor) : i18n("Picture changed");
    if (code == "group_avatar_removed"_L1)
        return self ? i18n("You removed the picture") : named ? i18nc("%1 a person", "%1 removed the picture", actor) : i18n("Picture removed");
    if (code == "member_added"_L1) {
        return self ? i18nc("%1 names", "You added %1", arg)
            : named ? i18nc("%1 a person, %2 names", "%1 added %2", actor, arg)
                    : i18nc("%1 names", "%1 was added", arg);
    }
    if (code == "member_joined"_L1)
        return self ? i18n("You joined") : named ? i18nc("%1 a person", "%1 joined", actor) : i18n("New member");
    if (code == "member_removed"_L1) {
        return self ? i18nc("%1 a name", "You removed %1", arg)
            : named ? i18nc("%1 a person, %2 a name", "%1 removed %2", actor, arg)
                    : i18nc("%1 a name", "%1 was removed", arg);
    }
    if (code == "member_left"_L1)
        return self ? i18n("You left") : named ? i18nc("%1 a person", "%1 left", actor) : i18n("A member left");
    if (code == "message_pinned"_L1)
        return self ? i18n("You pinned a message") : named ? i18nc("%1 a person", "%1 pinned a message", actor) : i18n("Message pinned");
    if (code == "topic_created"_L1)
        return self ? i18n("You created the topic") : named ? i18nc("%1 a person", "%1 created the topic", actor) : i18n("Topic created");
    if (code == "topic_edited"_L1)
        return arg.isEmpty() ? i18n("The topic has a new icon") : i18nc("%1 the new name", "New name of the topic: “%1”", arg);
    if (code == "topic_closed"_L1)
        return i18n("Topic closed");
    if (code == "topic_reopened"_L1)
        return i18n("Topic reopened");
    if (code == "topic_hidden"_L1)
        return i18n("Topic hidden");
    if (code == "topic_shown"_L1)
        return i18n("Topic shown again");
    if (code == "auto_delete"_L1) {
        return seconds > 0 ? i18nc("%1 a duration", "Messages are deleted automatically after %1", duration(seconds))
                           : i18n("Messages are no longer deleted automatically");
    }
    if (code == "contact_joined"_L1)
        return named ? i18nc("%1 a person", "%1 is now on Telegram", actor) : i18n("Now on Telegram");
    if (code == "video_chat_started"_L1)
        return i18n("Video chat started");
    if (code == "video_chat_ended"_L1)
        return seconds > 0 ? i18nc("%1 a duration", "Video chat ended (%1)", duration(seconds)) : i18n("Video chat ended");
    if (code == "call_incoming"_L1)
        return seconds > 0 ? i18nc("%1 a duration", "Incoming call (%1)", duration(seconds)) : i18n("Incoming call");
    if (code == "call_outgoing"_L1)
        return seconds > 0 ? i18nc("%1 a duration", "Outgoing call (%1)", duration(seconds)) : i18n("Outgoing call");
    if (code == "call_missed"_L1)
        return i18n("Missed call");
    if (code == "call_declined"_L1)
        return i18n("Declined call");
    if (code == "call_unanswered"_L1)
        return i18n("Unanswered call");
    if (code == "screenshot"_L1)
        return self ? i18n("You took a screenshot") : named ? i18nc("%1 a person", "%1 took a screenshot", actor) : i18n("Screenshot taken");
    if (code == "expired"_L1) {
        if (arg == "video"_L1)
            return i18n("The video has expired");
        if (arg == "voice"_L1)
            return i18n("The voice message has expired");
        return i18n("The photo has expired");
    }
    if (code == "custom"_L1)
        return arg;
    return i18n("Service message");
}
