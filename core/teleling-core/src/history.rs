// SPDX-License-Identifier: GPL-3.0-or-later
//! Loading messages into the windows of the mirror.

use std::rc::Rc;
use std::time::Duration;

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::core::{Core, Hook};
use crate::json::{int, list};
use crate::mirror::CLOSED_WINDOW;
use crate::thread::Thread;

/// Most messages TDLib returns at once.
const PAGE: i64 = 100;
/// How far `until_id` may be away.
const FAR: usize = 2000;

/// Asks TDLib for messages before `from` (0 = the newest). `stored`: without asking the server.
fn request(chat: i64, from: i64, limit: i64, stored: bool) -> Value {
    json!({"@type": "getChatHistory", "chat_id": chat, "from_message_id": from, "offset": 0,
        "limit": limit.clamp(1, PAGE), "only_local": stored})
}

async fn newest(core: &Core, chat: i64, limit: i64, stored: bool) -> Result<()> {
    let hook: Hook = Box::new(move |m, answer| {
        let messages = list(&answer["messages"]);
        let effects = m.merge_newest(chat, messages);
        if messages.is_empty() && !stored {
            if let Some(w) = m.chat_mut(chat).and_then(|c| c.window.as_mut()) {
                w.complete = true;
            }
        }
        effects
    });
    core.request_with(request(chat, 0, limit, stored), hook).await.map(|_| ())
}

/// Loads messages before the oldest loaded one; false when there are none (or none stored).
async fn older(core: &Core, chat: i64, limit: i64, stored: bool) -> Result<bool> {
    let from = window(core, chat).0;
    let count = window(core, chat).1;
    let hook: Hook = Box::new(move |m, answer| {
        let (added, effects) = m.merge_older(chat, from, list(&answer["messages"]));
        if added == Some(0) && !stored {
            if let Some(w) = m.chat_mut(chat).and_then(|c| c.window.as_mut()) {
                w.complete = true;
            }
        }
        effects
    });
    core.request_with(request(chat, from, limit, stored), hook).await?;
    Ok(window(core, chat).1 > count)
}

/// Oldest loaded message, their number and whether the first of the chat is included.
fn window(core: &Core, chat: i64) -> (i64, usize, bool) {
    let mirror = core.mirror();
    let window = mirror.chat(chat).and_then(|c| c.window.as_ref());
    window.map_or((0, 0, false), |w| (w.oldest(), w.messages.len(), w.complete))
}

/// Loads the newest messages again, after a gap.
pub async fn load_newest(core: &Rc<Core>, chat: i64) -> Result<()> {
    newest(core, chat, CLOSED_WINDOW as i64, !core.connection.ready()).await
}

/// Loads the newest messages as far as they are stored on this device.
pub async fn load_stored(core: &Rc<Core>, chat: i64) -> Result<()> {
    newest(core, chat, CLOSED_WINDOW as i64, true).await?;
    while (1..CLOSED_WINDOW).contains(&window(core, chat).1) {
        let missing = CLOSED_WINDOW - window(core, chat).1;
        if !older(core, chat, missing as i64, true).await? {
            break;
        }
    }
    Ok(())
}

/// Command `history_load`.
pub async fn load(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.require_registered()?;
    let (chat, before, until) = (Thread::of(&cmd["thread"]).whole(), int(&cmd["before_id"]), int(&cmd["until_id"]));
    let limit = match int(&cmd["limit"]) {
        l if l <= 0 => 50,
        l => l.min(PAGE),
    } as usize;
    if core.mirror().chat(chat).is_none() {
        core.request(json!({"@type": "getChat", "chat_id": chat})).await?;
    }
    if before == 0 || window(core, chat).1 == 0 {
        newest(core, chat, limit as i64, !core.connection.ready()).await?;
        if window(core, chat).1 == 0 && !core.connection.ready() {
            bail!("offline");
        }
    }
    // Messages before `before`, or all of the window.
    let available = || {
        let mirror = core.mirror();
        let end = if before > 0 { before } else { i64::MAX };
        mirror.chat(chat).and_then(|c| c.window.as_ref()).map_or(0, |w| w.messages.range(..end).count())
    };
    let enough = || {
        let (oldest, count, complete) = window(core, chat);
        complete || if until > 0 { oldest <= until && count > 0 } else { available() >= limit }
    };
    while !enough() {
        if window(core, chat).1 > FAR {
            bail!("too_far");
        }
        let missing = if until > 0 { PAGE } else { (limit - available()) as i64 };
        // Stored messages also come without a connection.
        let stored = !core.connection.ready();
        if older(core, chat, missing, stored).await? {
            continue;
        }
        if stored {
            if available() == 0 || until > 0 {
                bail!("offline");
            }
            break;
        }
        if !window(core, chat).2 {
            // The window was replaced meanwhile; goes on with the new one.
            tokio::time::sleep(Duration::from_millis(50)).await;
        }
    }
    if until > 0 && core.mirror().message(chat, until).is_none() {
        bail!("not_found");
    }
    let count = if until > 0 { available() } else { available().min(limit) };
    Ok(json!({"count": count, "end": window(core, chat).2 && available() <= count}))
}
