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
use crate::topics;

/// Most messages TDLib returns at once.
const PAGE: i64 = 100;
/// How far `until_id` may be away.
const FAR: usize = 2000;

/// Asks TDLib for messages before `from` (0 = the newest). `stored`: without asking the server.
fn request(t: Thread, from: i64, limit: i64, stored: bool) -> Value {
    if t.topic != 0 {
        // The answer may include the message it starts from.
        return json!({"@type": "getForumTopicHistory", "chat_id": t.chat, "forum_topic_id": t.topic, "from_message_id": from,
            "offset": 0, "limit": (limit + 1).clamp(2, PAGE)});
    }
    json!({"@type": "getChatHistory", "chat_id": t.chat, "from_message_id": from, "offset": 0,
        "limit": limit.clamp(1, PAGE), "only_local": stored})
}

async fn newest(core: &Core, t: Thread, limit: i64, stored: bool) -> Result<()> {
    if stored && t.topic != 0 {
        // TDLib only gets topics from the server.
        return Ok(());
    }
    let hook: Hook = Box::new(move |m, answer| {
        let messages = list(&answer["messages"]);
        let effects = m.merge_newest(t, messages);
        if messages.is_empty() && !stored {
            if let Some(w) = m.window_mut(t) {
                w.complete = true;
            }
        }
        effects
    });
    core.request_with(request(t, 0, limit, stored), hook).await.map(|_| ())
}

/// Loads messages before the oldest loaded one; false when there are none (or none stored).
async fn older(core: &Core, t: Thread, limit: i64, stored: bool) -> Result<bool> {
    if stored && t.topic != 0 {
        return Ok(false);
    }
    let from = window(core, t).0;
    let count = window(core, t).1;
    let hook: Hook = Box::new(move |m, answer| {
        let (added, effects) = m.merge_older(t, from, list(&answer["messages"]));
        if added == Some(0) && !stored {
            if let Some(w) = m.window_mut(t) {
                w.complete = true;
            }
        }
        effects
    });
    core.request_with(request(t, from, limit, stored), hook).await?;
    Ok(window(core, t).1 > count)
}

/// Oldest loaded message, their number and whether the first of the chat is included.
fn window(core: &Core, t: Thread) -> (i64, usize, bool) {
    let mirror = core.mirror();
    let window = mirror.window(t);
    window.map_or((0, 0, false), |w| (w.oldest(), w.messages.len(), w.complete))
}

/// Loads the newest messages again, after a gap.
pub async fn load_newest(core: &Rc<Core>, t: Thread) -> Result<()> {
    newest(core, t, CLOSED_WINDOW as i64, !core.connection.ready()).await
}

/// Loads the newest messages as far as they are stored on this device.
pub async fn load_stored(core: &Rc<Core>, t: Thread) -> Result<()> {
    newest(core, t, CLOSED_WINDOW as i64, true).await?;
    while (1..CLOSED_WINDOW).contains(&window(core, t).1) {
        let missing = CLOSED_WINDOW - window(core, t).1;
        if !older(core, t, missing as i64, true).await? {
            break;
        }
    }
    Ok(())
}

/// Command `history_load`.
pub async fn load(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.require_registered()?;
    let (t, before, until) = (Thread::of(&cmd["thread"]), int(&cmd["before_id"]), int(&cmd["until_id"]));
    let limit = match int(&cmd["limit"]) {
        l if l <= 0 => 50,
        l => l.min(PAGE),
    } as usize;
    if core.mirror().chat(t.chat).is_none() {
        core.request(json!({"@type": "getChat", "chat_id": t.chat})).await?;
    }
    if core.mirror().view(t).is_none() {
        // A topic nothing is known of yet.
        topics::ensure(core, t).await?;
    }
    if before == 0 || window(core, t).1 == 0 {
        newest(core, t, limit as i64, !core.connection.ready()).await?;
        if window(core, t).1 == 0 && !core.connection.ready() {
            bail!("offline");
        }
    }
    // Messages before `before`, or all of the window.
    let available = || {
        let mirror = core.mirror();
        let end = if before > 0 { before } else { i64::MAX };
        mirror.window(t).map_or(0, |w| w.messages.range(..end).count())
    };
    let enough = || {
        let (oldest, count, complete) = window(core, t);
        complete || if until > 0 { oldest <= until && count > 0 } else { available() >= limit }
    };
    while !enough() {
        if window(core, t).1 > FAR {
            bail!("too_far");
        }
        let missing = if until > 0 { PAGE } else { (limit - available()) as i64 };
        // Stored messages also come without a connection.
        let stored = !core.connection.ready();
        if older(core, t, missing, stored).await? {
            continue;
        }
        if stored {
            if available() == 0 || until > 0 {
                bail!("offline");
            }
            break;
        }
        if core.mirror().view(t).is_none() {
            // The topic was deleted, or the group is no forum any more.
            bail!("not_found");
        }
        if !window(core, t).2 {
            // The window was replaced meanwhile; goes on with the new one.
            tokio::time::sleep(Duration::from_millis(50)).await;
        }
    }
    if until > 0 && core.mirror().message(t.chat, until).is_none() {
        bail!("not_found");
    }
    let count = if until > 0 { available() } else { available().min(limit) };
    Ok(json!({"count": count, "end": window(core, t).2 && available() <= count}))
}
