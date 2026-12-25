// SPDX-License-Identifier: GPL-3.0-or-later
//! Chats with bots: starting them, pressing buttons and keys. What a button sends and what a bot answers never goes
//! to the log.

use std::rc::Rc;

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::commands::simple;
use crate::core::{td_code, Core};
use crate::json::{flag, int, kind, list, set, text};
use crate::mirror::dropped_keyboard;
use crate::thread::Thread;
use crate::{send, translate};

pub const COMMANDS: &[&str] = &["bot_load", "bot_start", "button_press", "keyboard_press", "keyboard_hide"];

/// Error code of TDLib when a bot does not answer in time.
const NO_ANSWER: i64 = 502;

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    let t = Thread::of(&cmd["thread"]);
    let chat = t.chat;
    if core.mirror().chat(chat).is_none() {
        bail!("not_found");
    }
    match name {
        "bot_load" => load(core, bot(core, chat)?).await,
        "bot_start" => {
            let bot = bot(core, chat)?;
            let _turn = core.send_turn.lock().await;
            simple(core, json!({"@type": "sendBotStartMessage", "bot_user_id": bot, "chat_id": chat,
                "parameter": text(&cmd["parameter"])})).await
        }
        "button_press" => press_button(core, chat, cmd).await,
        "keyboard_press" => press_key(core, t, cmd).await,
        _ => {
            let id = int(&cmd["message_id"]);
            // Another one has taken its place: nothing left to drop.
            if id != 0 && core.mirror().chat(chat).is_some_and(|c| c.keyboard_message(t.topic) == id) {
                drop_keyboard(core, t, id).await?;
            }
            Ok(json!({}))
        }
    }
}

/// The bot of a private chat.
fn bot(core: &Core, chat: i64) -> Result<i64> {
    let mirror = core.mirror();
    match mirror.chat(chat) {
        Some(c) if mirror.chat_kind(c) == "bot" => Ok(mirror.private_user(c).unwrap_or(0)),
        Some(_) => bail!("not_supported"),
        None => bail!("not_found"),
    }
}

async fn load(core: &Rc<Core>, bot: i64) -> Result<Value> {
    let full = core.request(json!({"@type": "getUserFullInfo", "user_id": bot})).await?;
    let info = &full["bot_info"];
    let commands: Vec<Value> = list(&info["commands"])
        .iter()
        .map(|c| json!({"command": text(&c["command"]).trim_start_matches('/'), "description": text(&c["description"])}))
        .collect();
    Ok(json!({"description": text(&info["description"]), "commands": commands}))
}

/// The button a command names by `row` and `column`.
fn at<'a>(markup: &'a Value, cmd: &Value) -> Option<&'a Value> {
    let index = |field: &str| cmd[field].as_u64().and_then(|i| usize::try_from(i).ok());
    list(&markup["rows"]).get(index("row")?).and_then(|row| list(row).get(index("column")?))
}

async fn press_button(core: &Rc<Core>, chat: i64, cmd: &Value) -> Result<Value> {
    let id = int(&cmd["id"]);
    let data = {
        let mirror = core.mirror();
        let markup = mirror.message(chat, id).map_or(&Value::Null, |m| &m["reply_markup"]);
        match at(markup, cmd).map(|b| &b["type"]) {
            Some(t) if translate::inline_kind(t) == "callback" => t["data"].clone(),
            Some(_) => bail!("not_supported"),
            None => bail!("not_found"),
        }
    };
    if !core.connection.ready() {
        bail!("offline");
    }
    let request = json!({"@type": "getCallbackQueryAnswer", "chat_id": chat, "message_id": id,
        "payload": {"@type": "callbackQueryPayloadData", "data": data}});
    let answer = match core.request(request).await {
        Err(e) if td_code(&e) == NO_ANSWER => bail!("timeout"),
        answer => answer?,
    };
    Ok(json!({"text": text(&answer["text"]), "alert": flag(&answer["show_alert"]), "url": text(&answer["url"])}))
}

async fn press_key(core: &Rc<Core>, t: Thread, cmd: &Value) -> Result<Value> {
    let id = int(&cmd["message_id"]);
    let (content, group) = {
        let mirror = core.mirror();
        let Some(c) = mirror.chat(t.chat).filter(|c| id != 0 && c.keyboard_message(t.topic) == id) else { bail!("not_found") };
        let Some(key) = at(&c.keyboard, cmd) else { bail!("not_found") };
        let content = match translate::key_kind(&key["type"]) {
            "text" => json!({"@type": "inputMessageText", "clear_draft": false,
                "text": {"@type": "formattedText", "text": text(&key["text"]), "entities": []}}),
            "phone" => {
                let me = mirror.user(mirror.me());
                json!({"@type": "inputMessageContact", "contact": {"@type": "contact", "phone_number": text(&me["phone_number"]),
                    "first_name": text(&me["first_name"]), "last_name": text(&me["last_name"]), "vcard": "", "user_id": mirror.me()}})
            }
            _ => bail!("not_supported"),
        };
        (content, mirror.private_user(c).is_none())
    };
    let ids = send::send_one(core, t, content, if group { id } else { 0 }).await?;
    if core.mirror().chat(t.chat).is_some_and(|c| flag(&c.keyboard["one_time"])) {
        used(core, t, id).await;
    }
    Ok(json!({"ids": ids}))
}

/// Something was sent: is it what the keyboard of the chat waited for? A forced reply was given, or a location when a
/// keyboard for one use asked for it.
pub async fn sent(core: &Rc<Core>, t: Thread, reply_to: i64, location: bool) {
    let id = {
        let mirror = core.mirror();
        let Some(c) = mirror.chat(t.chat) else { return };
        let keyboard = &c.keyboard;
        let asks = |b: &Value| translate::key_kind(&b["type"]) == "location";
        let done = match kind(keyboard) {
            "replyMarkupForceReply" => reply_to == c.keyboard_message(t.topic),
            _ => location && flag(&keyboard["one_time"]) && list(&keyboard["rows"]).iter().flat_map(list).any(asks),
        };
        if done { c.keyboard_message(t.topic) } else { 0 }
    };
    if id != 0 {
        used(core, t, id).await;
    }
}

/// The message is on its way; that the keyboard stays is no reason to report it as failed.
async fn used(core: &Rc<Core>, t: Thread, id: i64) {
    let _ = drop_keyboard(core, t, id).await;
}

/// TDLib only lets go of keyboards for one use and forced replies, so the chat gets a note about every dropped one.
async fn drop_keyboard(core: &Rc<Core>, t: Thread, id: i64) -> Result<()> {
    let note = dropped_keyboard(id);
    let mut passing = false;
    core.update(|m| {
        let Some(c) = m.chat_mut(t.chat) else { return Vec::new() };
        passing = flag(&c.keyboard["one_time"]) || kind(&c.keyboard) == "replyMarkupForceReply";
        set(&mut c.raw, "client_data", json!(note));
        vec![crate::mirror::Effect::Thread(t)]
    });
    core.request(json!({"@type": "setChatClientData", "chat_id": t.chat, "client_data": note})).await?;
    if passing {
        core.request(json!({"@type": "deleteChatReplyMarkup", "chat_id": t.chat, "message_id": id})).await?;
    }
    Ok(())
}
