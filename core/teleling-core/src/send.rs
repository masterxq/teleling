// SPDX-License-Identifier: GPL-3.0-or-later
//! Sending and changing messages.

use std::path::Path;
use std::rc::Rc;

use anyhow::{bail, Context, Result};
use serde_json::{json, Value};

use crate::core::{Core, Hook};
use crate::json::{flag, int, kind, list, now_ms, text};
use crate::mirror::{Effect, POLL_EXPLANATION, POLL_OPTION, POLL_QUESTION, SCHEDULE_DAYS};
use crate::thread::Thread;
use crate::{bots, preview};
use crate::text::to_td;
use crate::translate::SENDABLE;

const ALBUM: usize = 10;
/// Limits of Telegram for photos; larger pictures go as files.
const PHOTO_BYTES: u64 = 10 << 20;
const PHOTO_SIDES: u32 = 10_000;
const PHOTO_RATIO: u32 = 20;
/// A message scheduled for less than this ahead is sent at once.
const AT_ONCE_MS: i64 = 10_000;
/// Largest accuracy of a location Telegram takes, in metres.
const ACCURACY: f64 = 1500.0;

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

/// The content for a file to be sent. A preview picture is only made for what TDLib sends as it is; `thumb` names a
/// picture for files whose content cannot be read here (videos).
fn content(attachment: &Value, previews: &Path) -> Result<(Class, Value)> {
    let path = Path::new(text(&attachment["path"]));
    if !path.is_file() {
        bail!("not_found: no such file");
    }
    let file = json!({"@type": "inputFileLocal", "path": path});
    let seconds = int(&attachment["duration_ms"]).saturating_add(500) / 1000;
    let given = attachment["thumb"].as_str().filter(|p| !p.is_empty()).map(Path::new);
    let document = || {
        let mut document = json!({"@type": "inputDocument", "document": file,
            "disable_content_type_detection": flag(&attachment["as_file"])});
        if let Some(thumb) = preview::make(given.unwrap_or(path), previews) {
            document["thumbnail"] = thumb;
        }
        json!({"@type": "inputMessageDocument", "document": document})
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
        "mp4" | "mov" | "m4v" | "webm" | "mkv" | "3gp" => {
            let mut video = json!({"@type": "inputVideo", "video": file, "start_timestamp": 0, "added_sticker_file_ids": [],
                "duration": seconds, "width": 0, "height": 0, "supports_streaming": extension == "mp4"});
            if let Some(thumb) = given.and_then(|p| preview::make(p, previews)) {
                video["thumbnail"] = thumb;
            }
            (Class::Visual, json!({"@type": "inputMessageVideo", "video": video}))
        }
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

fn from_collection(file: &Value) -> Result<Value> {
    match int(&file["file_id"]) {
        0 => bail!("invalid_command: no file"),
        id => Ok(json!({"@type": "inputFileId", "id": id})),
    }
}

fn location(place: &Value) -> Result<Value> {
    let degrees = |field: &str, most: f64| place[field].as_f64().filter(|d| d.abs() <= most);
    let (Some(lat), Some(lon)) = (degrees("lat", 90.0), degrees("lon", 180.0)) else {
        bail!("invalid_command: no such place");
    };
    let accuracy = place["accuracy"].as_f64().unwrap_or(0.0).clamp(0.0, ACCURACY);
    Ok(json!({"@type": "inputMessageLocation", "location": {"@type": "location", "latitude": lat, "longitude": lon,
        "horizontal_accuracy": accuracy}}))
}

/// `most`: how many answers Telegram allows.
fn poll(poll: &Value, most: usize) -> Result<Value> {
    let plain = |s: &str| json!({"@type": "formattedText", "text": s, "entities": []});
    let question = text(&poll["question"]).trim();
    let options: Vec<&str> = list(&poll["options"]).iter().map(|o| text(o).trim()).collect();
    let explanation = text(&poll["explanation"]).trim();
    if question.is_empty() || options.is_empty() || options.iter().any(|o| o.is_empty()) || options.len() > most {
        bail!("invalid_command: a poll needs a question and 1 to {most} answers");
    }
    let long = |s: &str, max: usize| s.chars().count() > max;
    if long(question, POLL_QUESTION) || options.iter().any(|o| long(o, POLL_OPTION)) || long(explanation, POLL_EXPLANATION) {
        bail!("too_long");
    }
    let quiz = flag(&poll["quiz"]);
    let multiple = flag(&poll["multiple"]);
    let poll_type = if quiz {
        let mut correct: Vec<i64> = list(&poll["correct"]).iter().map(int).collect();
        correct.sort_unstable();
        correct.dedup();
        let known = correct.iter().all(|i| (0..options.len() as i64).contains(i));
        if correct.is_empty() || !known || (correct.len() > 1 && !multiple) || explanation.matches('\n').count() > 2 {
            bail!("invalid_command: correct answer or explanation");
        }
        json!({"@type": "inputPollTypeQuiz", "correct_option_ids": correct, "explanation": plain(explanation)})
    } else {
        json!({"@type": "inputPollTypeRegular", "allow_adding_options": false})
    };
    let options: Vec<Value> = options.iter().map(|o| json!({"@type": "inputPollOption", "text": plain(o)})).collect();
    Ok(json!({"@type": "inputMessagePoll", "question": plain(question), "options": options,
        "is_anonymous": poll["anonymous"].as_bool().unwrap_or(true), "allows_multiple_answers": multiple,
        "allows_revoting": !quiz, "members_only": false, "country_codes": [], "shuffle_options": false,
        "hide_results_until_closes": false, "type": poll_type, "open_period": 0, "close_date": 0, "is_closed": false}))
}

/// What a command `send` asks for, as messages and albums.
async fn contents(core: &Core, cmd: &Value) -> Result<Vec<Vec<Value>>> {
    let caption = to_td(cmd);
    let empty = text(&caption["text"]).trim().is_empty();
    let special: Vec<&str> =
        ["sticker", "gif", "location", "poll"].into_iter().filter(|what| cmd[*what].is_object()).collect();
    if let Some(what) = special.first().copied() {
        if special.len() > 1 || !list(&cmd["attachments"]).is_empty() || (!empty && what != "gif") {
            bail!("invalid_command: only one content");
        }
        let v = &cmd[what];
        let content = match what {
            "sticker" => json!({"@type": "inputMessageSticker", "emoji": text(&v["emoji"]), "sticker": {
                "@type": "inputSticker", "sticker": from_collection(v)?, "width": int(&v["width"]), "height": int(&v["height"])}}),
            "gif" => json!({"@type": "inputMessageAnimation", "caption": caption, "animation": {"@type": "inputAnimation",
                "animation": from_collection(v)?, "added_sticker_file_ids": [], "duration": int(&v["duration_ms"]) / 1000,
                "width": int(&v["width"]), "height": int(&v["height"])}}),
            "location" => location(v)?,
            _ => poll(v, core.mirror().limit("poll_answer_count_max", 10) as usize)?,
        };
        return Ok(vec![vec![content]]);
    }
    let attachments = list(&cmd["attachments"]).to_vec();
    if attachments.is_empty() {
        if empty {
            bail!("invalid_command: empty message");
        }
        return Ok(vec![vec![json!({"@type": "inputMessageText", "text": caption, "clear_draft": true})]]);
    }
    let previews = core.config.previews_dir();
    // Reading pictures takes a moment.
    let read = move || attachments.iter().map(|a| content(a, &previews)).collect::<Result<Vec<_>>>();
    let mut albums = albums(tokio::task::spawn_blocking(read).await.context("cannot read the files")??);
    if let Some(first) = albums.first_mut().and_then(|a| a.first_mut()).filter(|_| !empty) {
        first["caption"] = caption;
    }
    Ok(albums)
}

/// What a content is in `thread.can`.
fn sendable(content: &Value) -> &'static str {
    match kind(content) {
        "inputMessagePhoto" => "image",
        "inputMessageVideo" => "video",
        "inputMessageAudio" => "audio",
        "inputMessageVoiceNote" => "voice",
        "inputMessageDocument" => "file",
        "inputMessageSticker" => "sticker",
        "inputMessageAnimation" => "gif",
        "inputMessagePoll" => "poll",
        "inputMessageLocation" => "location",
        _ => "text",
    }
}

/// Refuses what the chat does not allow before anything of it is sent.
fn check(core: &Core, t: Thread, albums: &[Vec<Value>]) -> Result<()> {
    let mirror = core.mirror();
    // TDLib knows whether an unknown one exists.
    let Some(c) = mirror.chat(t.chat) else { return Ok(()) };
    let channel = mirror.chat_kind(c) == "channel";
    for content in albums.iter().flatten() {
        let what = sendable(content);
        let (_, permission) = SENDABLE.iter().find(|(name, _)| *name == what).expect("every kind is listed");
        if !mirror.may_send(t, c, permission) || (channel && what == "poll" && !flag(&content["is_anonymous"])) {
            bail!("forbidden");
        }
    }
    Ok(())
}

/// The scheduling state for `send_at` or `when_online`; null: at once.
fn schedule(core: &Core, chat: i64, cmd: &Value) -> Result<Value> {
    if flag(&cmd["when_online"]) {
        let mirror = core.mirror();
        if !mirror.chat(chat).is_some_and(|c| mirror.when_online(c)) {
            bail!("forbidden");
        }
        return Ok(json!({"@type": "messageSchedulingStateSendWhenOnline"}));
    }
    let at = int(&cmd["send_at"]);
    let ahead = at.saturating_sub(now_ms());
    if ahead > SCHEDULE_DAYS * 86_400_000 {
        bail!("too_far");
    }
    if at <= 0 || ahead < AT_ONCE_MS {
        return Ok(Value::Null);
    }
    Ok(json!({"@type": "messageSchedulingStateSendAtDate", "send_date": at / 1000, "repeat_period": 0}))
}

/// `messageSendOptions` of a command.
fn options(core: &Core, chat: i64, cmd: &Value) -> Result<Value> {
    let mut options = json!({"@type": "messageSendOptions", "disable_notification": flag(&cmd["silent"]),
        "update_order_of_installed_sticker_sets": cmd["sticker"].is_object()});
    let state = schedule(core, chat, cmd)?;
    if state.is_object() {
        options["scheduling_state"] = state;
    }
    Ok(options)
}

/// Command `send`. The messages themselves come as updates.
pub async fn send(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.require_registered()?;
    let _turn = core.send_turn.lock().await;
    let t = Thread::of(&cmd["thread"]);
    let options = options(core, t.chat, cmd)?;
    let albums = contents(core, cmd).await?;
    let reply_to = int(&cmd["reply_to"]);
    let sent = send_albums(core, t, albums, reply_to, &options).await?;
    if options["scheduling_state"].is_null() {
        bots::sent(core, t, reply_to, cmd["location"].is_object()).await;
    }
    Ok(json!({"ids": sent}))
}

/// Sends one message that does not come from a command `send`, in turn with those that do.
pub async fn send_one(core: &Rc<Core>, t: Thread, content: Value, reply_to: i64) -> Result<Vec<i64>> {
    let _turn = core.send_turn.lock().await;
    send_albums(core, t, vec![vec![content]], reply_to, &json!({"@type": "messageSendOptions"})).await
}

/// The first one is the reply.
async fn send_albums(core: &Rc<Core>, t: Thread, albums: Vec<Vec<Value>>, reply_to: i64, options: &Value) -> Result<Vec<i64>> {
    check(core, t, &albums)?;
    let mut sent = Vec::new();
    for (i, mut album) in albums.into_iter().enumerate() {
        let mut request = json!({"chat_id": t.chat, "topic_id": t.message_topic(), "options": options});
        if i == 0 && reply_to != 0 {
            request["reply_to"] = json!({"@type": "inputMessageReplyToMessage", "message_id": reply_to,
                "checklist_task_id": 0, "poll_option_id": ""});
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
    Ok(sent)
}

pub async fn scheduled_load(core: &Rc<Core>, t: Thread) -> Result<Value> {
    let hook: Hook = Box::new(move |m, found| m.set_scheduled(t.chat, list(&found["messages"])));
    core.request_with(json!({"@type": "getChatScheduledMessages", "chat_id": t.chat}), hook).await?;
    Ok(json!({"messages": core.mirror().scheduled_json(t)}))
}

async fn set_schedule(core: &Rc<Core>, chat: i64, id: i64, state: Value) -> Result<()> {
    let mut request = json!({"@type": "editMessageSchedulingState", "chat_id": chat, "message_id": id});
    if state.is_object() {
        request["scheduling_state"] = state;
    }
    core.request(request).await.map(|_| ())
}

/// Reports a change even if TDLib has nothing to say about it.
fn scheduled_changed(core: &Rc<Core>, t: Thread) {
    core.update(|_| vec![Effect::Scheduled(t)]);
}

pub async fn scheduled_send(core: &Rc<Core>, t: Thread, cmd: &Value) -> Result<Value> {
    let mut wanted: Vec<(i64, i64)> = {
        let mirror = core.mirror();
        let album = |id: i64| mirror.message(t.chat, id).map_or(0, |m| int(&m["media_album_id"]));
        list(&cmd["ids"]).iter().map(int).map(|id| (id, album(id))).collect()
    };
    // TDLib sends the whole album with its first part.
    let mut albums = std::collections::HashSet::new();
    wanted.retain(|(_, album)| *album == 0 || albums.insert(*album));
    for (id, _) in wanted {
        set_schedule(core, t.chat, id, Value::Null).await?;
    }
    scheduled_changed(core, t);
    Ok(json!({}))
}

pub async fn scheduled_move(core: &Rc<Core>, t: Thread, id: i64, cmd: &Value) -> Result<Value> {
    if int(&cmd["send_at"]) <= 0 && !flag(&cmd["when_online"]) {
        bail!("invalid_command: no time");
    }
    let state = schedule(core, t.chat, cmd)?;
    set_schedule(core, t.chat, id, state).await?;
    scheduled_changed(core, t);
    Ok(json!({}))
}

pub async fn resend(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let request = json!({"@type": "resendMessages", "chat_id": Thread::of(&cmd["thread"]).chat, "message_ids": [int(&cmd["id"])],
        "paid_message_star_count": 0});
    let sent = ids(&core.request(request).await?);
    if sent.is_empty() {
        bail!("forbidden");
    }
    Ok(json!({"ids": sent}))
}

pub async fn edit(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let (chat, id) = (Thread::of(&cmd["thread"]).chat, int(&cmd["id"]));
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
    core.request(json!({"@type": "deleteMessages", "chat_id": Thread::of(&cmd["thread"]).chat, "message_ids": ids, "revoke": everyone}))
        .await?;
    Ok(json!({}))
}

pub async fn forward(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let _turn = core.send_turn.lock().await;
    let to = Thread::of(&cmd["to"]);
    let options = options(core, to.chat, cmd)?;
    let mut messages: Vec<i64> = list(&cmd["ids"]).iter().map(int).collect();
    // TDLib wants them in order.
    messages.sort_unstable();
    let request = json!({"@type": "forwardMessages", "chat_id": to.chat, "topic_id": to.message_topic(),
        "from_chat_id": Thread::of(&cmd["thread"]).chat, "message_ids": messages, "options": options, "send_copy": false, "remove_caption": false});
    let sent = ids(&core.request(request).await?);
    if sent.is_empty() {
        bail!("forbidden");
    }
    Ok(json!({"ids": sent}))
}

pub async fn react(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let mut request = json!({"chat_id": Thread::of(&cmd["thread"]).chat, "message_id": int(&cmd["id"]),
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
    fn polls_and_places() {
        let of = |v: Value| poll(&v, 3).map_err(|e| text(&json!(e.to_string())).split(':').next().unwrap().to_owned());
        let p = of(json!({"question": " When? ", "options": ["Today", "Tomorrow"]})).unwrap();
        assert_eq!((text(&p["question"]["text"]), &p["is_anonymous"], kind(&p["type"])), ("When?", &json!(true), "inputPollTypeRegular"));
        let quiz = |correct: Value, multiple: bool| {
            of(json!({"question": "?", "options": ["a", "b"], "quiz": true, "correct": correct, "multiple": multiple}))
        };
        assert_eq!(quiz(json!([1, 0]), true).unwrap()["type"]["correct_option_ids"], json!([0, 1]));
        for wrong in [quiz(json!([]), false), quiz(json!([2]), false), quiz(json!([0, 1]), false),
            of(json!({"question": "?", "options": []})), of(json!({"question": "?", "options": ["a", " "]})),
            of(json!({"question": "?", "options": ["a", "b", "c", "d"]}))]
        {
            assert_eq!(wrong.unwrap_err(), "invalid_command");
        }
        assert_eq!(of(json!({"question": "x".repeat(256), "options": ["a"]})).unwrap_err(), "too_long");
        let l = location(&json!({"lat": 51.8, "lon": 10.62, "accuracy": 9000})).unwrap();
        assert_eq!(l["location"]["horizontal_accuracy"], 1500.0);
        assert!(location(&json!({"lat": 91, "lon": 0})).is_err() && location(&json!({"lat": 1})).is_err());
    }

    #[test]
    fn files() {
        let dir = tempfile::tempdir().unwrap();
        let path = |n: &str| dir.path().join(n);
        std::fs::write(path("a.jpg"), "no picture").unwrap();
        image::RgbImage::new(40, 30).save(path("b.png")).unwrap();
        image::RgbImage::new(4000, 10).save(path("c.png")).unwrap();
        let previews = path("previews");
        let content = |v: &Value| content(v, &previews);
        let class = |v: Value| content(&v).unwrap();
        assert_eq!(class(json!({"path": path("a.jpg")})).0, Class::Document);
        let (photo, v) = class(json!({"path": path("b.png")}));
        assert_eq!((photo, int(&v["photo"]["width"])), (Class::Visual, 40));
        assert_eq!(class(json!({"path": path("c.png")})).0, Class::Document);
        assert_eq!(class(json!({"path": path("b.png"), "as_file": true})).0, Class::Document);
        // The original, untouched, with a preview picture of its own.
        let (_, v) = class(json!({"path": path("b.png"), "as_file": true}));
        assert_eq!(v["document"]["document"]["path"], json!(path("b.png")));
        assert_eq!((&v["document"]["disable_content_type_detection"], &v["document"]["thumbnail"]["width"]), (&json!(true), &json!(40)));
        std::fs::write(path("d.mp4"), "film").unwrap();
        let film = |as_file: bool| class(json!({"path": path("d.mp4"), "as_file": as_file, "thumb": path("b.png")}));
        assert_eq!((film(true).0, &film(true).1["document"]["thumbnail"]["height"]), (Class::Document, &json!(30)));
        assert_eq!((film(false).0, &film(false).1["video"]["thumbnail"]["height"]), (Class::Visual, &json!(30)));
        let (_, voice) = class(json!({"path": path("a.jpg"), "voice_note": true, "duration_ms": 3100}));
        assert_eq!(voice["voice_note"]["duration"], 3);
        assert!(content(&json!({"path": path("missing")})).unwrap_err().to_string().starts_with("not_found"));
    }
}
