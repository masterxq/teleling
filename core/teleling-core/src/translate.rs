// SPDX-License-Identifier: GPL-3.0-or-later
//! TDLib objects -> objects of docs/interface.md. Reads the mirror only, never fails: content that is unknown or
//! damaged becomes `unsupported` or an empty field.

use base64::Engine;
use serde_json::{json, Value};

use crate::json::{flag, int, kind, list, ms, now_ms, text};
use crate::mirror::{Chat, Mirror};
use crate::text::{from_td, shorten, Rich};
use crate::thread::Thread;

/// What can be sent, and the field of `chatPermissions` it needs.
pub const SENDABLE: [(&str, &str); 10] = [
    ("text", "can_send_basic_messages"),
    ("image", "can_send_photos"),
    ("video", "can_send_videos"),
    ("audio", "can_send_audios"),
    ("voice", "can_send_voice_notes"),
    ("file", "can_send_documents"),
    ("sticker", "can_send_other_messages"),
    ("gif", "can_send_other_messages"),
    ("poll", "can_send_polls"),
    ("location", "can_send_basic_messages"),
];

const NULL: Value = Value::Null;
/// Longest text of a chat list entry or notification.
const SNIPPET: usize = 200;
/// Shown pictures are not larger than this if there is a smaller size.
const PHOTO_SIDE: i64 = 1600;
/// Preview pictures are at least this large if possible.
const THUMB_SIDE: i64 = 200;

/// A file in a message.
pub struct Part<'a> {
    pub kind: &'static str,
    pub file: &'a Value,
    pub thumb: &'a Value,
    mini: &'a Value,
    media: &'a Value,
    size: (i64, i64),
    spoiler: bool,
}

/// The size of a photo to show and the one for the preview.
fn photo_sizes(photo: &Value) -> (&Value, &Value) {
    let mut sizes: Vec<&Value> = list(&photo["sizes"]).iter().collect();
    let side = |s: &Value| int(&s["width"]).max(int(&s["height"]));
    sizes.sort_by_key(|s| side(s));
    let shown = sizes.iter().rev().find(|s| side(s) <= PHOTO_SIDE).or(sizes.first()).copied().unwrap_or(&NULL);
    let thumb = sizes.iter().find(|s| side(s) >= THUMB_SIDE).or(sizes.first()).copied().unwrap_or(&NULL);
    (shown, thumb)
}

/// The files of a message content.
pub fn parts(content: &Value) -> Vec<Part<'_>> {
    let part = |kind, media: &'static str, file: &'static str| {
        let m = &content[media];
        Part {
            kind,
            file: &m[file],
            thumb: &m["thumbnail"]["file"],
            mini: &m["minithumbnail"],
            media: m,
            size: (int(&m["width"]), int(&m["height"])),
            spoiler: flag(&content["has_spoiler"]),
        }
    };
    let part = match kind(content) {
        "messagePhoto" => {
            let photo = &content["photo"];
            let (shown, thumb) = photo_sizes(photo);
            Part {
                kind: "image",
                file: &shown["photo"],
                thumb: &thumb["photo"],
                mini: &photo["minithumbnail"],
                media: photo,
                size: (int(&shown["width"]), int(&shown["height"])),
                spoiler: flag(&content["has_spoiler"]),
            }
        }
        "messageVideo" => part("video", "video", "video"),
        "messageAnimation" => part("animation", "animation", "animation"),
        "messageVideoNote" => {
            let mut p = part("video", "video_note", "video");
            let side = int(&p.media["length"]);
            p.size = (side, side);
            p
        }
        "messageVoiceNote" => part("voice", "voice_note", "voice"),
        "messageAudio" => {
            let mut p = part("audio", "audio", "audio");
            p.thumb = &p.media["album_cover_thumbnail"]["file"];
            p.mini = &p.media["album_cover_minithumbnail"];
            p
        }
        "messageDocument" => part("file", "document", "document"),
        "messageSticker" => part("sticker", "sticker", "sticker"),
        _ => return Vec::new(),
    };
    vec![part]
}

fn waveform(encoded: &Value) -> Vec<u8> {
    // Packed values of 5 bits, least significant bits first.
    let bytes = base64::engine::general_purpose::STANDARD.decode(text(encoded)).unwrap_or_default();
    (0..bytes.len() * 8 / 5)
        .map(|i| {
            let (byte, shift) = (i * 5 / 8, i * 5 % 8);
            let wide = u16::from(bytes[byte]) | u16::from(bytes.get(byte + 1).copied().unwrap_or(0)) << 8;
            ((wide >> shift) & 31) as u8
        })
        .collect()
}

fn minithumbnail(mini: &Value) -> String {
    match text(&mini["data"]) {
        "" => String::new(),
        data => format!("data:image/jpeg;base64,{data}"),
    }
}

fn sticker_format(format: &Value) -> &'static str {
    match kind(format) {
        "stickerFormatWebp" => "webp",
        "stickerFormatTgs" => "tgs",
        "stickerFormatWebm" => "webm",
        _ => "",
    }
}

fn thumb_format(thumbnail: &Value) -> &'static str {
    match kind(&thumbnail["format"]) {
        "thumbnailFormatJpeg" => "jpeg",
        "thumbnailFormatGif" => "gif",
        "thumbnailFormatMpeg4" => "mp4",
        "thumbnailFormatPng" => "png",
        "thumbnailFormatTgs" => "tgs",
        "thumbnailFormatWebm" => "webm",
        "thumbnailFormatWebp" => "webp",
        _ => "",
    }
}

/// Id of a sticker set, empty for none.
fn set_id(id: &Value) -> String {
    match int(id) {
        0 => String::new(),
        id => id.to_string(),
    }
}

/// Path of a file that is complete, from the file object itself.
pub fn local_path(file: &Value) -> &str {
    let local = &file["local"];
    if flag(&local["is_downloading_completed"]) { text(&local["path"]) } else { "" }
}

/// A sticker of the collection.
pub fn sticker(s: &Value) -> Value {
    let (file, thumb) = (&s["sticker"], &s["thumbnail"]["file"]);
    json!({"file_id": int(&file["id"]), "thumb_id": int(&thumb["id"]), "set": set_id(&s["set_id"]), "emoji": text(&s["emoji"]),
        "width": int(&s["width"]), "height": int(&s["height"]), "format": sticker_format(&s["format"]),
        "file": local_path(file), "thumb": local_path(thumb), "thumb_format": thumb_format(&s["thumbnail"])})
}

/// A `stickerSet` or `stickerSetInfo`.
pub fn sticker_set(s: &Value) -> Value {
    let thumb = &s["thumbnail"]["file"];
    let covers: Vec<Value> = list(&s["covers"]).iter().map(sticker).collect();
    json!({"id": set_id(&s["id"]), "title": text(&s["title"]), "name": text(&s["name"]),
        "installed": flag(&s["is_installed"]) && !flag(&s["is_archived"]), "official": flag(&s["is_official"]),
        "count": int(&s["size"]).max(list(&s["stickers"]).len() as i64), "thumb_id": int(&thumb["id"]),
        "thumb": local_path(thumb), "thumb_format": thumb_format(&s["thumbnail"]), "covers": covers})
}

/// A saved GIF.
pub fn gif(a: &Value) -> Value {
    let (file, thumb) = (&a["animation"], &a["thumbnail"]["file"]);
    json!({"file_id": int(&file["id"]), "thumb_id": int(&thumb["id"]), "width": int(&a["width"]), "height": int(&a["height"]),
        "duration_ms": ms(&a["duration"]), "mime": text(&a["mime_type"]), "file": local_path(file),
        "thumb": local_path(thumb), "thumb_format": thumb_format(&a["thumbnail"]), "preview": minithumbnail(&a["minithumbnail"])})
}

fn attachment(m: &Mirror, index: usize, p: &Part, pending: bool) -> Value {
    let file = m.file(p.file);
    let (local, remote) = (&file["local"], &file["remote"]);
    let size = int(&file["size"]).max(int(&file["expected_size"]));
    let complete = flag(&local["is_downloading_completed"]);
    let (state, done) = if flag(&remote["is_uploading_active"]) || (pending && !flag(&remote["is_uploading_completed"])) {
        ("uploading", int(&remote["uploaded_size"]))
    } else if complete {
        ("ready", size)
    } else if flag(&local["is_downloading_active"]) {
        ("loading", int(&local["downloaded_size"]))
    } else if m.download_failed(int(&file["id"])) {
        ("failed", 0)
    } else {
        ("remote", 0)
    };
    let media = p.media;
    let round = kind(media) == "videoNote";
    let mime = match (p.kind, text(&media["mime_type"])) {
        ("image", _) => "image/jpeg",
        ("sticker", _) => match kind(&media["format"]) {
            "stickerFormatTgs" => "application/x-tgsticker",
            "stickerFormatWebm" => "video/webm",
            _ => "image/webp",
        },
        ("video", "") => "video/mp4",
        (_, mime) => mime,
    };
    json!({
        "index": index,
        "kind": p.kind,
        "voice_note": p.kind == "voice",
        "name": text(&media["file_name"]),
        "mime": mime,
        "size": size,
        "width": p.size.0,
        "height": p.size.1,
        "duration_ms": ms(&media["duration"]),
        "file": if complete { text(&local["path"]) } else { "" },
        "thumb": m.path(p.thumb),
        "state": state,
        "progress": if size > 0 { (done as f64 / size as f64).clamp(0.0, 1.0) } else { 0.0 },
        "preview": minithumbnail(p.mini),
        "emoji": text(&media["emoji"]),
        "round": round,
        "title": text(&media["title"]),
        "performer": text(&media["performer"]),
        "waveform": waveform(&media["waveform"]),
        "spoiler": p.spoiler,
        "file_id": int(&file["id"]),
        "format": sticker_format(&media["format"]),
        "sticker_set": set_id(&media["set_id"]),
    })
}

/// Plain text of the blocks of a rich message, one line per block.
fn rich_message_text(v: &Value, out: &mut String) {
    match v {
        Value::Array(items) => items.iter().for_each(|i| rich_message_text(i, out)),
        Value::Object(o) => {
            if kind(v) == "richTextPlain" {
                out.push_str(text(&v["text"]));
                return;
            }
            for (key, value) in o {
                if key != "@type" && (value.is_object() || value.is_array()) {
                    rich_message_text(value, out);
                }
            }
            if kind(v).starts_with("pageBlock") && !out.is_empty() && !out.ends_with('\n') {
                out.push('\n');
            }
        }
        _ => {}
    }
}

/// Text or caption of a content.
fn rich(content: &Value) -> Rich {
    match kind(content) {
        "messageText" => from_td(&content["text"]),
        "messageAnimatedEmoji" | "messageDice" | "messageStakeDice" => {
            let emoji = match text(&content["emoji"]) {
                "" => "🎲",
                e => e,
            };
            let body = match int(&content["value"]) {
                0 => emoji.to_owned(),
                n => format!("{emoji} {n}"),
            };
            Rich { body, ..Rich::default() }
        }
        "messageRichMessage" => {
            let mut body = String::new();
            rich_message_text(&content["message"]["blocks"], &mut body);
            Rich { body: body.trim_end().to_owned(), ..Rich::default() }
        }
        _ => from_td(&content["caption"]),
    }
}

/// Code of a content that Teleling cannot show.
fn unsupported(content: &Value) -> &'static str {
    match kind(content) {
        "messageStory" => "story",
        "messageGame" => "game",
        "messageInvoice" => "invoice",
        "messageChecklist" => "checklist",
        "messagePaidMedia" => "paid_media",
        "messageGift" | "messageUpgradedGift" | "messageRefundedUpgradedGift" | "messageGiftedPremium"
        | "messagePremiumGiftCode" | "messageGiftedStars" | "messageGiftedTon" | "messageGiveaway"
        | "messageGiveawayWinners" | "messageGiveawayPrizeStars" => "gift",
        _ => "other",
    }
}

/// What a content is: the values of `last_kind`.
pub fn content_kind(content: &Value) -> &'static str {
    match kind(content) {
        "messageText" | "messageAnimatedEmoji" | "messageDice" | "messageStakeDice" | "messageRichMessage" => "text",
        "messagePoll" => "poll",
        "messageLocation" | "messageLiveLocation" | "messageVenue" => "location",
        "messageContact" => "contact",
        _ => {
            if let Some(p) = parts(content).first() {
                p.kind
            } else if is_service(content) {
                "system"
            } else {
                "unsupported"
            }
        }
    }
}

/// Whether a content is an event of the chat, not something somebody wrote.
pub fn is_service(content: &Value) -> bool {
    let k = kind(content);
    const PREFIXES: [&str; 15] = [
        "messageExpired", "messageChat", "messageBasicGroup", "messageSupergroup", "messageForumTopic", "messageVideoChat",
        "messageSuggest", "messagePayment", "messagePinMessage", "messageGameScore", "messagePassport", "messageChecklistTasks",
        "messageWebApp", "messagePaidMessage", "messageDirectMessage",
    ];
    PREFIXES.iter().any(|p| k.starts_with(p))
        || matches!(
            k,
            "messageCall" | "messageGroupCall" | "messageInviteVideoChatParticipants" | "messagePollOptionAdded"
                | "messagePollOptionDeleted" | "messageScreenshotTaken" | "messageCustomServiceAction"
                | "messageManagedBotCreated" | "messageGiveawayCreated" | "messageGiveawayCompleted"
                | "messageContactRegistered" | "messageUsersShared" | "messageBotWriteAccessAllowed"
                | "messageProximityAlertTriggered" | "messageUpgradedGiftPurchaseOffer"
                | "messageUpgradedGiftPurchaseOfferRejected"
        )
}

/// Code of an event of the chat.
fn system(m: &Mirror, message: &Value) -> String {
    let content = &message["content"];
    let names = |ids: &Value| {
        let names: Vec<String> = list(ids).iter().map(|u| m.user_name(int(u))).filter(|n| !n.is_empty()).collect();
        names.join(", ")
    };
    let call = |missed: bool, declined: bool| {
        let (outgoing, seconds) = (flag(&message["is_outgoing"]), int(&content["duration"]));
        if declined {
            "call_declined".to_owned()
        } else if missed && !outgoing {
            "call_missed".to_owned()
        } else if missed || (outgoing && seconds == 0) {
            "call_unanswered".to_owned()
        } else {
            format!("call_{}:{seconds}", if outgoing { "outgoing" } else { "incoming" })
        }
    };
    match kind(content) {
        "messageBasicGroupChatCreate" => "group_created".into(),
        "messageSupergroupChatCreate" => {
            if flag(&message["is_channel_post"]) { "channel_created" } else { "group_created" }.into()
        }
        "messageChatChangeTitle" => format!("group_title:{}", text(&content["title"])),
        "messageChatChangePhoto" => "group_avatar".into(),
        "messageChatDeletePhoto" => "group_avatar_removed".into(),
        "messageChatAddMembers" => {
            let ids = list(&content["member_user_ids"]);
            // Somebody who joins by himself is "added" by himself.
            if ids.len() == 1 && int(&ids[0]) == int(&message["sender_id"]["user_id"]) {
                "member_joined".into()
            } else {
                format!("member_added:{}", names(&content["member_user_ids"]))
            }
        }
        "messageChatJoinByLink" | "messageChatJoinByRequest" => "member_joined".into(),
        "messageChatDeleteMember" => {
            let user = int(&content["user_id"]);
            if user == int(&message["sender_id"]["user_id"]) {
                "member_left".into()
            } else {
                format!("member_removed:{}", m.user_name(user))
            }
        }
        "messagePinMessage" => "message_pinned".into(),
        "messageChatSetMessageAutoDeleteTime" => format!("auto_delete:{}", int(&content["message_auto_delete_time"])),
        "messageContactRegistered" => "contact_joined".into(),
        "messageVideoChatStarted" => "video_chat_started".into(),
        "messageVideoChatEnded" => format!("video_chat_ended:{}", int(&content["duration"])),
        "messageCall" => {
            let reason = kind(&content["discard_reason"]);
            call(reason == "callDiscardReasonMissed", reason == "callDiscardReasonDeclined")
        }
        "messageGroupCall" => call(flag(&content["was_missed"]), false),
        "messageScreenshotTaken" => "screenshot".into(),
        "messageExpiredPhoto" => "expired:image".into(),
        "messageExpiredVideo" | "messageExpiredVideoNote" => "expired:video".into(),
        "messageExpiredVoiceNote" => "expired:voice".into(),
        "messageForumTopicCreated" => format!("topic_created:{}", text(&content["name"])),
        // Without a name only the symbol was changed.
        "messageForumTopicEdited" => format!("topic_edited:{}", text(&content["name"])),
        "messageForumTopicIsClosedToggled" => if flag(&content["is_closed"]) { "topic_closed" } else { "topic_reopened" }.into(),
        "messageForumTopicIsHiddenToggled" => if flag(&content["is_hidden"]) { "topic_hidden" } else { "topic_shown" }.into(),
        "messageCustomServiceAction" => format!("custom:{}", text(&content["text"])),
        _ => "service".into(),
    }
}

fn contact_name(contact: &Value) -> String {
    format!("{} {}", text(&contact["first_name"]), text(&contact["last_name"])).trim().to_owned()
}

/// Text of a message in the chat list, in a notification or as quoted message.
pub fn snippet(m: &Mirror, message: &Value) -> String {
    let content = &message["content"];
    let s = match content_kind(content) {
        "system" => return system(m, message),
        "unsupported" => return unsupported(content).to_owned(),
        "poll" => text(&content["poll"]["question"]["text"]).to_owned(),
        "sticker" => text(&content["sticker"]["emoji"]).to_owned(),
        "contact" => contact_name(&content["contact"]),
        "location" => text(&content["venue"]["title"]).to_owned(),
        "file" => match rich(content).body {
            caption if caption.is_empty() => text(&content["document"]["file_name"]).to_owned(),
            caption => caption,
        },
        "audio" => match rich(content).body {
            caption if caption.is_empty() => text(&content["audio"]["file_name"]).to_owned(),
            caption => caption,
        },
        _ => rich(content).body,
    };
    shorten(&s, SNIPPET)
}

/// Author of a `MessageSender`: a user id or "chat:<id>".
pub fn author(sender: &Value) -> String {
    match kind(sender) {
        "messageSenderUser" => int(&sender["user_id"]).to_string(),
        "messageSenderChat" => format!("chat:{}", int(&sender["chat_id"])),
        _ => String::new(),
    }
}

fn origin_name(m: &Mirror, origin: &Value) -> String {
    match kind(origin) {
        "messageOriginUser" => m.user_name(int(&origin["sender_user_id"])),
        "messageOriginHiddenUser" => text(&origin["sender_name"]).to_owned(),
        "messageOriginChat" => m.title(int(&origin["sender_chat_id"])),
        "messageOriginChannel" => m.title(int(&origin["chat_id"])),
        _ => String::new(),
    }
}

fn origin_author(origin: &Value) -> String {
    match kind(origin) {
        "messageOriginUser" => int(&origin["sender_user_id"]).to_string(),
        "messageOriginChat" => format!("chat:{}", int(&origin["sender_chat_id"])),
        "messageOriginChannel" => format!("chat:{}", int(&origin["chat_id"])),
        _ => String::new(),
    }
}

/// The message a reply refers to, when TDLib does not describe it in the reply: chat and message id.
pub fn replied(message: &Value) -> Option<(i64, i64)> {
    let r = &message["reply_to"];
    if kind(r) != "messageReplyToMessage" || !r["content"].is_null() || !r["origin"].is_null() {
        return None;
    }
    let chat = match int(&r["chat_id"]) {
        0 => int(&message["chat_id"]),
        chat => chat,
    };
    let id = int(&r["message_id"]);
    (id != 0).then_some((chat, id))
}

fn reply_json(m: &Mirror, message: &Value) -> Value {
    let r = &message["reply_to"];
    match kind(r) {
        "messageReplyToMessage" => {}
        "messageReplyToStory" => {
            let chat = int(&r["story_poster_chat_id"]);
            return json!({"id": 0, "thread": chat.to_string(), "author": "", "author_name": m.title(chat),
                "kind": "unsupported", "body": "story"});
        }
        _ => return Value::Null,
    }
    let quote = text(&r["quote"]["text"]["text"]);
    let chat = match int(&r["chat_id"]) {
        0 => int(&message["chat_id"]),
        chat => chat,
    };
    let mut out = json!({"id": int(&r["message_id"]), "thread": chat.to_string(), "author": "", "author_name": "",
        "kind": "text", "body": ""});
    if let Some(original) = replied(message).and_then(|(chat, id)| m.message(chat, id)) {
        out["author"] = json!(author(&original["sender_id"]));
        out["author_name"] = json!(m.author_name(&original["sender_id"]));
        out["kind"] = json!(content_kind(&original["content"]));
        out["body"] = json!(snippet(m, original));
    } else if !r["origin"].is_null() || !r["content"].is_null() {
        out["author"] = json!(origin_author(&r["origin"]));
        out["author_name"] = json!(origin_name(m, &r["origin"]));
        if !r["content"].is_null() {
            out["kind"] = json!(content_kind(&r["content"]));
            out["body"] = json!(snippet(m, r));
        }
    }
    if !quote.is_empty() {
        out["body"] = json!(shorten(quote, SNIPPET));
    }
    out
}

fn status(m: &Mirror, message: &Value) -> &'static str {
    match kind(&message["sending_state"]) {
        "messageSendingStatePending" => return "pending",
        "messageSendingStateFailed" => return "failed",
        _ => {}
    }
    if !flag(&message["is_outgoing"]) {
        return "";
    }
    if message["scheduling_state"].is_object() {
        return "scheduled";
    }
    let t = m.thread_of(message);
    let read = int(&message["id"]) <= int(&m.state(t)["last_read_outbox_message_id"]);
    if read || m.chat(t.chat).is_some_and(|c| m.chat_kind(c) == "self") { "read" } else { "sent" }
}

fn reactions(message: &Value) -> Vec<Value> {
    list(&message["interaction_info"]["reactions"]["reactions"])
        .iter()
        .map(|r| {
            let (emoji, custom) = match kind(&r["type"]) {
                "reactionTypeEmoji" => (text(&r["type"]["emoji"]), String::new()),
                "reactionTypePaid" => ("⭐", String::new()),
                _ => ("", int(&r["type"]["custom_emoji_id"]).to_string()),
            };
            let authors: Vec<String> = list(&r["recent_sender_ids"]).iter().map(author).collect();
            json!({"emoji": emoji, "custom": custom, "count": int(&r["total_count"]), "mine": flag(&r["is_chosen"]),
                "authors": authors})
        })
        .collect()
}

fn poll(content: &Value) -> Value {
    let p = &content["poll"];
    if !p.is_object() {
        return Value::Null;
    }
    let options: Vec<Value> = list(&p["options"])
        .iter()
        .map(|o| {
            let voters: Vec<String> = list(&o["recent_voter_ids"]).iter().map(author).collect();
            json!({"text": text(&o["text"]["text"]), "votes": int(&o["voter_count"]), "percent": int(&o["vote_percentage"]),
                "mine": flag(&o["is_chosen"]) || flag(&o["is_being_chosen"]), "voters": voters})
        })
        .collect();
    let correct: Vec<i64> = list(&p["type"]["correct_option_ids"]).iter().map(int).collect();
    json!({"question": text(&p["question"]["text"]), "correct": correct, "explanation": text(&p["type"]["explanation"]["text"]), "multiple": flag(&p["allows_multiple_answers"]),
        "quiz": kind(&p["type"]) == "pollTypeQuiz", "anonymous": flag(&p["is_anonymous"]), "ended": flag(&p["is_closed"]),
        "voters": int(&p["total_voter_count"]), "options": options})
}

fn location(content: &Value) -> Value {
    let (place, venue) = match kind(content) {
        "messageLocation" => (&content["location"], &NULL),
        "messageLiveLocation" => (&content["location"]["location"], &NULL),
        "messageVenue" => (&content["venue"]["location"], &content["venue"]),
        _ => return Value::Null,
    };
    json!({"lat": place["latitude"].as_f64().unwrap_or(0.0), "lon": place["longitude"].as_f64().unwrap_or(0.0),
        "accuracy": place["horizontal_accuracy"].as_f64().unwrap_or(0.0),
        "title": text(&venue["title"]), "address": text(&venue["address"]),
        "live": kind(content) == "messageLiveLocation" && int(&content["expires_in"]) > 0})
}

fn scheduled(state: &Value) -> Value {
    if !state.is_object() {
        return Value::Null;
    }
    json!({"ts": ms(&state["send_date"]), "when_online": kind(state) == "messageSchedulingStateSendWhenOnline"})
}

fn shared_contact(content: &Value) -> Value {
    let c = &content["contact"];
    if !c.is_object() {
        return Value::Null;
    }
    let user = match int(&c["user_id"]) {
        0 => String::new(),
        id => id.to_string(),
    };
    json!({"name": contact_name(c), "number": number(text(&c["phone_number"])), "user": user})
}

/// The picture shown for the sponsor of an advertisement.
fn sponsor_photo(ad: &Value) -> &Value {
    &photo_sizes(&ad["sponsor"]["photo"]).1["photo"]
}

/// Ids of the files a `sponsoredMessage` cannot be shown without.
pub fn ad_files(ad: &Value) -> Vec<i64> {
    let media = parts(&ad["content"]);
    media.iter().flat_map(|p| [p.file, p.thumb]).chain([sponsor_photo(ad)]).map(|f| int(&f["id"])).collect()
}

/// Object `ad` of a `sponsoredMessage` whose files are complete; null when it cannot be shown.
pub fn ad(m: &Mirror, chat: i64, ad: &Value) -> Value {
    let content = &ad["content"];
    if !matches!(kind(content), "messageText" | "messagePhoto" | "messageAnimation" | "messageVideo") {
        return NULL;
    }
    let rich = rich(content);
    let media = parts(content).first().map_or(NULL, |p| attachment(m, 0, p, false));
    let sponsor = &ad["sponsor"];
    json!({"id": int(&ad["message_id"]).to_string(), "thread": chat.to_string(), "recommended": flag(&ad["is_recommended"]),
        "can_report": flag(&ad["can_be_reported"]), "title": text(&ad["title"]), "body": rich.body, "styles": rich.styles,
        "button": text(&ad["button_text"]), "url": text(&sponsor["url"]), "trusted": crate::ads::trusted(text(&sponsor["url"])),
        "photo": local_path(sponsor_photo(ad)), "sponsor_info": text(&sponsor["info"]),
        "additional_info": text(&ad["additional_info"]), "color": int(&ad["accent_color_id"]), "media": media})
}

/// The picture of a link preview, whatever its type calls it.
pub fn preview_photo(content: &Value) -> &Value {
    let t = &content["link_preview"]["type"];
    let photo = [&t["photo"], &t["thumbnail"], &t["cover"]].into_iter().find(|p| p["sizes"].is_array());
    photo.map_or(&NULL, |p| &photo_sizes(p).1["photo"])
}

fn link_preview(m: &Mirror, content: &Value) -> Value {
    let p = &content["link_preview"];
    if !p.is_object() {
        return Value::Null;
    }
    json!({"url": text(&p["url"]), "site": text(&p["site_name"]), "title": text(&p["title"]),
        "description": text(&p["description"]["text"]), "thumb": m.path(preview_photo(content))})
}

/// A phone number as E.164; TDLib leaves out the "+".
pub fn number(phone: &str) -> String {
    if phone.is_empty() || phone.starts_with('+') { phone.to_owned() } else { format!("+{phone}") }
}

/// Rows of `message.buttons`.
fn buttons(markup: &Value) -> Vec<Value> {
    if kind(markup) != "replyMarkupInlineKeyboard" {
        return Vec::new();
    }
    let button = |b: &Value| {
        let t = &b["type"];
        let mut out = json!({"text": text(&b["text"]), "kind": inline_kind(t), "url": "", "user": "", "copy": "",
            "style": match kind(&b["style"]) {
                "buttonStylePrimary" => "primary",
                "buttonStyleSuccess" => "success",
                "buttonStyleDanger" => "danger",
                _ => "",
            }});
        match inline_kind(t) {
            "url" => out["url"] = json!(text(&t["url"])),
            "user" => out["user"] = json!(int(&t["user_id"]).to_string()),
            "copy" => out["copy"] = json!(text(&t["text"])),
            _ => {}
        }
        out
    };
    list(&markup["rows"]).iter().map(|row| list(row).iter().map(button).collect()).collect()
}

/// `kind` of a button below a message.
pub fn inline_kind(button_type: &Value) -> &'static str {
    match kind(button_type) {
        "inlineKeyboardButtonTypeCallback" => "callback",
        // The website is opened without signing in to it.
        "inlineKeyboardButtonTypeUrl" | "inlineKeyboardButtonTypeLoginUrl" => "url",
        "inlineKeyboardButtonTypeUser" => "user",
        "inlineKeyboardButtonTypeCopyText" => "copy",
        _ => "unsupported",
    }
}

/// `kind` of a button of a keyboard.
pub fn key_kind(button_type: &Value) -> &'static str {
    match kind(button_type) {
        "keyboardButtonTypeText" => "text",
        "keyboardButtonTypeRequestPhoneNumber" => "phone",
        "keyboardButtonTypeRequestLocation" => "location",
        _ => "unsupported",
    }
}

/// `thread.keyboard`: null without one or when it is not meant for the user.
fn keyboard(m: &Mirror, t: Thread, c: &Chat) -> Value {
    let (id, markup) = (c.keyboard_message(t.topic), &c.keyboard);
    if id == 0 || !(flag(&markup["is_personal"]) || m.private_user(c).is_some()) {
        return NULL;
    }
    let force_reply = match kind(markup) {
        "replyMarkupShowKeyboard" => false,
        "replyMarkupForceReply" => true,
        _ => return NULL,
    };
    let button = |b: &Value| json!({"text": text(&b["text"]), "kind": key_kind(&b["type"])});
    let rows: Vec<Value> = list(&markup["rows"]).iter().map(|row| list(row).iter().map(button).collect()).collect();
    json!({"message_id": id, "rows": rows, "one_time": flag(&markup["one_time"]), "persistent": flag(&markup["is_persistent"]),
        "force_reply": force_reply, "placeholder": text(&markup["input_field_placeholder"])})
}

pub fn message(m: &Mirror, v: &Value) -> Value {
    let content = &v["content"];
    let outgoing = flag(&v["is_outgoing"]);
    let status = status(m, v);
    let (kind_name, rich) = match content_kind(content) {
        "system" => ("system", Rich { body: system(m, v), ..Rich::default() }),
        "unsupported" => ("unsupported", Rich { body: unsupported(content).into(), ..Rich::default() }),
        k @ ("sticker" | "location" | "contact") => (k, Rich::default()),
        "poll" => ("poll", from_td(&content["description"])),
        _ => ("text", rich(content)),
    };
    let attachments: Vec<Value> =
        parts(content).iter().enumerate().map(|(i, p)| attachment(m, i, p, status == "pending")).collect();
    let forwarded = match &v["forward_info"]["origin"] {
        Value::Null => text(&v["import_info"]["sender_name"]).to_owned(),
        origin => origin_name(m, origin),
    };
    let album = match int(&v["media_album_id"]) {
        0 => String::new(),
        id => id.to_string(),
    };
    let self_destruct = match kind(&v["self_destruct_type"]) {
        "messageSelfDestructTypeTimer" => json!({"once": false, "seconds": int(&v["self_destruct_type"]["self_destruct_time"])}),
        "messageSelfDestructTypeImmediately" => json!({"once": true, "seconds": 0}),
        _ => Value::Null,
    };
    let unopened = !outgoing
        && match kind(content) {
            "messageVoiceNote" => !flag(&content["is_listened"]),
            "messageVideoNote" => !flag(&content["is_viewed"]),
            _ => false,
        };
    json!({
        "id": int(&v["id"]),
        "thread": m.thread_of(v).to_string(),
        "author": author(&v["sender_id"]),
        "author_name": if outgoing { String::new() } else { m.author_name(&v["sender_id"]) },
        "outgoing": outgoing,
        "ts": ms(&v["date"]),
        "status": status,
        "kind": kind_name,
        "body": rich.body,
        "styles": rich.styles,
        "mentions": rich.mentions,
        "edited": int(&v["edit_date"]) > 0,
        "reply_to": reply_json(m, v),
        "forwarded_from": forwarded,
        "album": album,
        "reactions": reactions(v),
        "views": int(&v["interaction_info"]["view_count"]),
        "attachments": attachments,
        "can_save": flag(&v["can_be_saved"]),
        "signature": text(&v["author_signature"]),
        "via_bot": m.username(int(&v["via_bot_user_id"])),
        "error": if status == "failed" { crate::errors::code(&v["sending_state"]["error"]) } else { String::new() },
        "mentions_me": flag(&v["contains_unread_mention"]),
        "unopened": unopened,
        "self_destruct": self_destruct,
        "link_preview": link_preview(m, content),
        "location": location(content),
        "contact": shared_contact(content),
        "poll": poll(content),
        "scheduled": scheduled(&v["scheduling_state"]),
        "buttons": buttons(&v["reply_markup"]),
    })
}

fn last_seen(status: &Value) -> (bool, i64, &'static str) {
    match kind(status) {
        "userStatusOnline" => (ms(&status["expires"]) > now_ms(), 0, ""),
        "userStatusOffline" => (false, ms(&status["was_online"]), ""),
        "userStatusRecently" => (false, 0, "recently"),
        "userStatusLastWeek" => (false, 0, "week"),
        "userStatusLastMonth" => (false, 0, "month"),
        _ => (false, 0, ""),
    }
}

/// The fields of a thread that are about its messages; `chat` and `forumTopic` name them alike.
fn state(m: &Mirror, raw: &Value) -> Value {
    let last = &raw["last_message"];
    let last_outgoing = flag(&last["is_outgoing"]);
    let last_kind = match content_kind(&last["content"]) {
        _ if !last.is_object() => "",
        _ if int(&last["media_album_id"]) != 0 => "album",
        k => k,
    };
    json!({
        "last_ts": ms(&last["date"]),
        "last_id": int(&last["id"]),
        "last_snippet": if last.is_object() { snippet(m, last) } else { String::new() },
        "last_author": if last_outgoing { String::new() } else { m.author_name(&last["sender_id"]) },
        "last_author_user": author(&last["sender_id"]),
        "last_kind": last_kind,
        "last_status": if last_outgoing { status(m, last) } else { "" },
        "last_outgoing": last_outgoing,
        "unread": int(&raw["unread_count"]),
        "unread_mentions": int(&raw["unread_mention_count"]),
        "unread_reactions": int(&raw["unread_reaction_count"]),
        "last_read_inbox_id": int(&raw["last_read_inbox_message_id"]),
        "last_read_outbox_id": int(&raw["last_read_outbox_message_id"]),
        // Older databases may hold the former shape of a draft.
        "draft": text(&raw["draft_message"]["content"]["text"]["text"]),
    })
}

/// A chat, or a topic of a forum with what it takes from its group; null for a topic whose name is not known.
pub fn thread(m: &Mirror, t: Thread, c: &Chat) -> Value {
    let raw = &c.raw;
    let user = m.private_user(c).unwrap_or(0);
    let (online, last_seen, last_seen_kind) = last_seen(&m.user(user)["status"]);
    let group = m.group_of(c);
    let topic = m.topic(t);
    if t.topic != 0 && !topic.is_some_and(|topic| topic.named()) {
        return Value::Null;
    }
    let (archived, mut order, mut pinned) = c.position();
    let listed = order != 0 && topic.is_none();
    if let Some(topic) = topic {
        (order, pinned) = (topic.order(), flag(&topic.raw["is_pinned"]));
    }
    let verification = match user {
        0 => &group["verification_status"],
        user => &m.user(user)["verification_status"],
    };
    let typing: Vec<&str> = m.view(t).iter().flat_map(|v| &v.typing).map(|(a, _)| a.as_str()).collect();
    let may_send = |permission: &str| m.may_send(t, c, permission);
    let mut can: serde_json::Map<String, Value> =
        SENDABLE.iter().map(|(what, permission)| ((*what).to_owned(), json!(may_send(permission)))).collect();
    can.insert("when_online".into(), json!(m.when_online(c)));
    let mut v = state(m, m.state(t));
    // Whether something is unread without a number for it.
    let mut uncounted = false;
    if let Some(topic) = topic {
        let unread = topic.unread();
        v["unread"] = json!(unread.unwrap_or(0));
        uncounted = unread.is_none();
    } else if m.is_forum(c) {
        let (unread, more) = m.forum_unread(t.chat);
        v["unread"] = json!(unread);
        uncounted = more;
    }
    let about = json!({
        "id": t.to_string(),
        "kind": m.chat_kind(c),
        "user": if user == 0 { String::new() } else { user.to_string() },
        "joined": m.joined(c),
        "can_save": !flag(&raw["has_protected_content"]),
        "title": if topic.is_some() { m.topic_name(t).to_owned() } else { m.title(t.chat) },
        "avatar": m.path(&raw["photo"]["small"]),
        "order": format!("{order:020}"),
        "listed": listed,
        "pinned": pinned,
        "archived": archived,
        "marked_unread": uncounted || (topic.is_none() && flag(&raw["is_marked_as_unread"])),
        "muted_until": m.thread_muted_until(t, c),
        "typing": typing,
        "blocked": kind(&raw["block_list"]) == "blockListMain",
        "member_count": int(&group["member_count"]).max(int(&m.group_full(c)["member_count"])),
        "can_send": may_send("can_send_basic_messages"),
        "can": can,
        "scheduled": m.has_scheduled(t, c),
        "keyboard": keyboard(m, t, c),
        "can_react": kind(&raw["available_reactions"]) == "chatAvailableReactionsAll"
            || !list(&raw["available_reactions"]["reactions"]).is_empty(),
        "username": match user { 0 => first_username(group), user => m.username(user) },
        "verified": flag(&verification["is_verified"]),
        "scam": flag(&verification["is_scam"]) || flag(&verification["is_fake"]),
        "forum": topic.is_none() && m.is_forum(c),
        "parent": if topic.is_some() { t.chat.to_string() } else { String::new() },
        "can_manage_topics": m.is_forum(c) && m.manages_topics(c),
        "topic": topic.map_or(NULL, |topic| topic_json(&topic.raw["info"])),
        "online": online,
        "last_seen": last_seen,
        "last_seen_kind": last_seen_kind,
    });
    if let (Value::Object(all), Value::Object(about)) = (&mut v, about) {
        all.extend(about);
    }
    v
}

/// `thread.topic` of a `forumTopicInfo`.
fn topic_json(info: &Value) -> Value {
    let emoji = match int(&info["icon"]["custom_emoji_id"]) {
        0 => String::new(),
        id => id.to_string(),
    };
    json!({"color": format!("#{:06x}", int(&info["icon"]["color"]) & 0xff_ffff), "emoji": emoji,
        "general": flag(&info["is_general"]), "closed": flag(&info["is_closed"]), "hidden": flag(&info["is_hidden"])})
}

/// The public name of a user or supergroup.
pub fn first_username(v: &Value) -> String {
    list(&v["usernames"]["active_usernames"]).first().map(|n| text(n).to_owned()).unwrap_or_default()
}

pub fn contact(m: &Mirror, id: i64) -> Value {
    let u = m.user(id);
    let full = m.user_full(id);
    let (online, last_seen, last_seen_kind) = last_seen(&u["status"]);
    let bio = match text(&full["bio"]["text"]) {
        "" => text(&full["bot_info"]["short_description"]),
        bio => bio,
    };
    let blocked = kind(&full["block_list"]) == "blockListMain"
        || m.private_chat(id).is_some_and(|c| kind(&c.raw["block_list"]) == "blockListMain");
    json!({"user": id.to_string(), "name": m.user_name(id), "number": number(text(&u["phone_number"])),
        "username": m.username(id), "avatar": m.path(&u["profile_photo"]["small"]), "blocked": blocked,
        "is_contact": flag(&u["is_contact"]), "bot": kind(&u["type"]) == "userTypeBot", "bio": bio, "online": online,
        "last_seen": last_seen, "last_seen_kind": last_seen_kind, "verified": flag(&u["verification_status"]["is_verified"]),
        "common_groups": int(&full["group_in_common_count"])})
}

pub fn profile(m: &Mirror) -> Value {
    let u = m.user(m.me());
    json!({"user": m.me().to_string(), "first_name": text(&u["first_name"]), "last_name": text(&u["last_name"]),
        "username": m.username(m.me()), "number": number(text(&u["phone_number"])),
        "bio": text(&m.user_full(m.me())["bio"]["text"]), "avatar": m.path(&u["profile_photo"]["small"])})
}

fn role(status: &Value) -> &'static str {
    match kind(status) {
        "chatMemberStatusCreator" => "owner",
        "chatMemberStatusAdministrator" => "admin",
        "chatMemberStatusRestricted" => "restricted",
        "chatMemberStatusMember" => "member",
        _ => "",
    }
}

pub fn group(m: &Mirror, id: i64, c: &Chat) -> Value {
    let full = m.group_full(c);
    let Some(loaded) = &c.members else { return Value::Null };
    let basic = kind(&c.raw["type"]) == "chatTypeBasicGroup";
    let members: Vec<Value> = loaded
        .list
        .iter()
        .map(|member| {
            let sender = &member["member_id"];
            let user = int(&sender["user_id"]);
            let avatar = match user {
                0 => m.chat(int(&sender["chat_id"])).map_or(&NULL, |c| &c.raw["photo"]["small"]),
                user => &m.user(user)["profile_photo"]["small"],
            };
            json!({"user": author(sender), "name": m.author_name(sender), "avatar": m.path(avatar),
                "role": role(&member["status"]), "online": last_seen(&m.user(user)["status"]).0, "tag": text(&member["tag"])})
        })
        .collect();
    let group = m.group_of(c);
    json!({"thread": id.to_string(), "title": m.title(id), "description": text(&full["description"]),
        "avatar": m.path(&c.raw["photo"]["small"]), "kind": m.chat_kind(c), "username": first_username(group),
        "invite_link": text(&full["invite_link"]["invite_link"]),
        "member_count": int(&group["member_count"]).max(int(&full["member_count"])),
        "members": members, "can_get_members": basic || flag(&full["can_get_members"]), "my_role": role(&group["status"]),
        "members_complete": loaded.complete})
}

/// `message_properties` from the message, TDLib's answer and the reactions the chat allows.
pub fn properties(message: &Value, p: &Value, reactions: &Value) -> Value {
    let poll = &message["content"]["poll"];
    let mut emoji: Vec<&str> = Vec::new();
    for group in ["top_reactions", "recent_reactions", "popular_reactions"] {
        for r in list(&reactions[group]) {
            let e = text(&r["type"]["emoji"]);
            if !e.is_empty() && !flag(&r["needs_premium"]) && !emoji.contains(&e) {
                emoji.push(e);
            }
        }
    }
    let edit = flag(&p["can_be_edited"]);
    json!({"can_edit": edit && !poll.is_object(), "can_stop_poll": edit && poll.is_object() && !flag(&poll["is_closed"]),
        "can_reschedule": flag(&p["can_edit_scheduling_state"]), "can_delete_me": flag(&p["can_be_deleted_only_for_self"]),
        "can_delete_all": flag(&p["can_be_deleted_for_all_users"]), "can_forward": flag(&p["can_be_forwarded"]),
        "can_reply": flag(&p["can_be_replied"]), "can_save": flag(&p["can_be_saved"]), "reactions": emoji})
}
