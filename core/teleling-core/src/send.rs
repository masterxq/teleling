// SPDX-License-Identifier: AGPL-3.0-or-later
//! Sending and changing messages.

use std::path::Path;
use std::rc::Rc;

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::core::Core;
use crate::json::{flag, int, kind, list, text};
use crate::text::to_td;

const ALBUM: usize = 10;
/// Limits of Telegram for photos; larger pictures go as files.
const PHOTO_BYTES: u64 = 10 << 20;
const PHOTO_SIDES: u32 = 10_000;
const PHOTO_RATIO: u32 = 20;

/// What may be together in an album.
#[derive(Clone, Copy, PartialEq, Debug)]
enum Class {
    Visual,
    Document,
    Audio,
    Single,
}

fn photo_size(path: &Path) -> Option<(u32, u32)> {
    let (w, h) = image::image_dimensions(path).ok()?;
    let fits = w > 0 && h > 0 && w + h <= PHOTO_SIDES && w.max(h) / w.min(h) < PHOTO_RATIO;
    let small = std::fs::metadata(path).ok()?.len() <= PHOTO_BYTES;
    (fits && small).then_some((w, h))
}

/// The content for a file to be sent.
fn content(attachment: &Value) -> Result<(Class, Value)> {
    let path = Path::new(text(&attachment["path"]));
    if !path.is_file() {
        bail!("not_found: no such file");
    }
    let file = json!({"@type": "inputFileLocal", "path": path});
    let seconds = int(&attachment["duration_ms"]).saturating_add(500) / 1000;
    let document = || {
        json!({"@type": "inputMessageDocument", "document": {"@type": "inputDocument", "document": file,
            "disable_content_type_detection": flag(&attachment["as_file"])}})
    };
    if flag(&attachment["voice_note"]) {
        return Ok((
            Class::Single,
            json!({"@type": "inputMessageVoiceNote",
                "voice_note": {"@type": "inputVoiceNote", "voice_note": file, "duration": seconds, "waveform": ""}}),
        ));
    }
    if flag(&attachment["as_file"]) {
        return Ok((Class::Document, document()));
    }
    let extension = path.extension().and_then(|e| e.to_str()).unwrap_or_default().to_lowercase();
    Ok(match extension.as_str() {
        "jpg" | "jpeg" | "png" | "webp" => match photo_size(path) {
            Some((w, h)) => (
                Class::Visual,
                json!({"@type": "inputMessagePhoto", "photo": {"@type": "inputPhoto", "photo": file,
                    "added_sticker_file_ids": [], "width": w, "height": h}}),
            ),
            None => (Class::Document, document()),
        },
        "gif" => (
            Class::Single,
            json!({"@type": "inputMessageAnimation", "animation": {"@type": "inputAnimation", "animation": file,
                "added_sticker_file_ids": [], "duration": seconds, "width": 0, "height": 0}}),
        ),
        "mp4" | "mov" | "m4v" | "webm" | "mkv" | "3gp" => (
            Class::Visual,
            json!({"@type": "inputMessageVideo", "video": {"@type": "inputVideo", "video": file, "start_timestamp": 0,
                "added_sticker_file_ids": [], "duration": seconds, "width": 0, "height": 0,
                "supports_streaming": extension == "mp4"}}),
        ),
        "mp3" | "m4a" | "flac" | "ogg" | "oga" | "opus" | "wav" => (
            Class::Audio,
            json!({"@type": "inputMessageAudio", "audio": {"@type": "inputAudio", "audio": file, "duration": seconds,
                "title": "", "performer": ""}}),
        ),
        _ => (Class::Document, document()),
    })
}

/// Consecutive files of one class, at most ten each.
fn albums(contents: Vec<(Class, Value)>) -> Vec<Vec<Value>> {
    let mut out: Vec<(Class, Vec<Value>)> = Vec::new();
    for (class, content) in contents {
        match out.last_mut() {
            Some((c, album)) if *c == class && class != Class::Single && album.len() < ALBUM => album.push(content),
            _ => out.push((class, vec![content])),
        }
    }
    out.into_iter().map(|(_, album)| album).collect()
}

fn ids(answer: &Value) -> Vec<i64> {
    let one = std::slice::from_ref(answer);
    let messages = if kind(answer) == "message" { one } else { list(&answer["messages"]) };
    messages.iter().map(|m| int(&m["id"])).filter(|id| *id != 0).collect()
}

/// Command `send`. The messages themselves come as updates.
pub async fn send(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.require_registered()?;
    let chat = int(&cmd["thread"]);
    let reply_to = match int(&cmd["reply_to"]) {
        0 => Value::Null,
        id => json!({"@type": "inputMessageReplyToMessage", "message_id": id, "checklist_task_id": 0, "poll_option_id": ""}),
    };
    let options = json!({"@type": "messageSendOptions", "disable_notification": flag(&cmd["silent"])});
    let caption = to_td(cmd);
    let empty = text(&caption["text"]).trim().is_empty();
    let mut albums = albums(list(&cmd["attachments"]).iter().map(content).collect::<Result<_>>()?);
    match albums.first_mut().and_then(|a| a.first_mut()) {
        Some(first) if !empty => first["caption"] = caption,
        Some(_) => {}
        None if empty => bail!("invalid_command: empty message"),
        None => albums.push(vec![json!({"@type": "inputMessageText", "text": caption, "clear_draft": true})]),
    }
    let mut sent = Vec::new();
    for (i, mut album) in albums.into_iter().enumerate() {
        let mut request = json!({"chat_id": chat, "options": options});
        if i == 0 && !reply_to.is_null() {
            request["reply_to"] = reply_to.clone();
        }
        if album.len() == 1 {
            request["@type"] = json!("sendMessage");
            request["input_message_content"] = album.remove(0);
        } else {
            request["@type"] = json!("sendMessageAlbum");
            request["input_message_contents"] = Value::Array(album);
        }
        sent.extend(ids(&core.request(request).await?));
    }
    Ok(json!({"ids": sent}))
}

pub async fn resend(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let request = json!({"@type": "resendMessages", "chat_id": int(&cmd["thread"]), "message_ids": [int(&cmd["id"])],
        "paid_message_star_count": 0});
    let sent = ids(&core.request(request).await?);
    if sent.is_empty() {
        bail!("forbidden");
    }
    Ok(json!({"ids": sent}))
}

pub async fn edit(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let (chat, id) = (int(&cmd["thread"]), int(&cmd["id"]));
    let is_text = {
        let mirror = core.mirror();
        mirror.message(chat, id).is_none_or(|m| kind(&m["content"]) == "messageText")
    };
    let text = to_td(cmd);
    core.request(if is_text {
        json!({"@type": "editMessageText", "chat_id": chat, "message_id": id,
            "input_message_content": {"@type": "inputMessageText", "text": text, "clear_draft": false}})
    } else {
        json!({"@type": "editMessageCaption", "chat_id": chat, "message_id": id, "caption": text,
            "show_caption_above_media": false})
    })
    .await?;
    Ok(json!({}))
}

pub async fn delete(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let ids: Vec<i64> = list(&cmd["ids"]).iter().map(int).collect();
    let everyone = text(&cmd["scope"]) == "everyone";
    core.request(json!({"@type": "deleteMessages", "chat_id": int(&cmd["thread"]), "message_ids": ids, "revoke": everyone}))
        .await?;
    Ok(json!({}))
}

pub async fn forward(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let mut messages: Vec<i64> = list(&cmd["ids"]).iter().map(int).collect();
    // TDLib wants them in order.
    messages.sort_unstable();
    let request = json!({"@type": "forwardMessages", "chat_id": int(&cmd["to"]), "from_chat_id": int(&cmd["thread"]),
        "message_ids": messages, "send_copy": false, "remove_caption": false});
    let sent = ids(&core.request(request).await?);
    if sent.is_empty() {
        bail!("forbidden");
    }
    Ok(json!({"ids": sent}))
}

pub async fn react(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let mut request = json!({"chat_id": int(&cmd["thread"]), "message_id": int(&cmd["id"]),
        "reaction_type": {"@type": "reactionTypeEmoji", "emoji": text(&cmd["emoji"])}});
    if flag(&cmd["remove"]) {
        request["@type"] = json!("removeMessageReaction");
    } else {
        request["@type"] = json!("addMessageReaction");
        request["is_big"] = json!(false);
        request["update_recent_reactions"] = json!(true);
    }
    core.request(request).await?;
    Ok(json!({}))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn grouping() {
        let v = |c: Class, n: usize| (0..n).map(move |i| (c, json!(i)));
        let sizes = |contents: Vec<(Class, Value)>| albums(contents).iter().map(Vec::len).collect::<Vec<_>>();
        assert_eq!(sizes(v(Class::Visual, 12).collect()), [10, 2]);
        assert_eq!(sizes(v(Class::Visual, 2).chain(v(Class::Document, 2)).chain(v(Class::Visual, 1)).collect()), [2, 2, 1]);
        assert_eq!(sizes(v(Class::Single, 2).collect()), [1, 1]);
        assert!(albums(Vec::new()).is_empty());
    }

    #[test]
    fn files() {
        let dir = tempfile::tempdir().unwrap();
        let path = |n: &str| dir.path().join(n);
        std::fs::write(path("a.jpg"), "no picture").unwrap();
        image::RgbImage::new(40, 30).save(path("b.png")).unwrap();
        image::RgbImage::new(4000, 10).save(path("c.png")).unwrap();
        let class = |v: Value| content(&v).unwrap();
        assert_eq!(class(json!({"path": path("a.jpg")})).0, Class::Document);
        let (photo, v) = class(json!({"path": path("b.png")}));
        assert_eq!((photo, int(&v["photo"]["width"])), (Class::Visual, 40));
        assert_eq!(class(json!({"path": path("c.png")})).0, Class::Document);
        assert_eq!(class(json!({"path": path("b.png"), "as_file": true})).0, Class::Document);
        let (_, voice) = class(json!({"path": path("a.jpg"), "voice_note": true, "duration_ms": 3100}));
        assert_eq!(voice["voice_note"]["duration"], 3);
        assert!(content(&json!({"path": path("missing")})).unwrap_err().to_string().starts_with("not_found"));
    }
}
