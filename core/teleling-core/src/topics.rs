// SPDX-License-Identifier: GPL-3.0-or-later
//! Loading topics of forums. The server is asked as rarely as possible: several topics together, and uncertain
//! numbers only while somebody looks at them.

use std::cell::{Cell, RefCell};
use std::collections::{HashMap, HashSet};
use std::rc::Rc;
use std::time::{Duration, Instant};

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::core::{td_code, td_message, Core, Hook};
use crate::json::{flag, int, list};
use crate::thread::Thread;

/// Most topics TDLib returns at once.
const PAGE: i64 = 100;
/// From this number on topics are loaded as a page instead of one by one.
const MANY: usize = 4;
/// Topics that are not among the latest ones and still loaded one by one.
const REST: usize = 10;
/// Changes are collected this long, and a forum is not asked for again before `PAUSE`.
const SOON: Duration = Duration::from_millis(300);
const PAUSE: Duration = Duration::from_secs(5);

pub struct Topics {
    /// The application is visible.
    active: Cell<bool>,
    /// `topics_load` goes page by page, also when it is called twice.
    turn: tokio::sync::Mutex<()>,
    /// Forums being brought up to date, and when that was done last.
    refreshing: RefCell<HashSet<i64>>,
    refreshed: RefCell<HashMap<i64, Instant>>,
}

impl Default for Topics {
    fn default() -> Self {
        Self { active: Cell::new(true), turn: tokio::sync::Mutex::new(()), refreshing: RefCell::default(), refreshed: RefCell::default() }
    }
}

fn page(chat: i64, offsets: &Value, limit: i64) -> Value {
    let from = |field: &str| int(&offsets[field]);
    json!({"@type": "getForumTopics", "chat_id": chat, "query": "", "offset_date": from("offset_date"),
        "offset_message_id": from("offset_message_id"), "offset_forum_topic_id": from("offset_forum_topic_id"), "limit": limit})
}

/// Command `topics_load`.
pub async fn load(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let chat = Thread::of(&cmd["thread"]).whole();
    if core.mirror().chat(chat).is_none() {
        core.request(json!({"@type": "getChat", "chat_id": chat})).await?;
    }
    if !core.mirror().holds_topics(chat) {
        bail!("not_supported");
    }
    if !core.connection.ready() {
        bail!("offline");
    }
    let limit = match int(&cmd["limit"]) {
        l if l <= 0 => PAGE,
        l => l.min(PAGE),
    };
    let _turn = core.topics.turn.lock().await;
    let offsets = match core.mirror().chat(chat) {
        Some(c) if !flag(&cmd["restart"]) => c.paging.next.clone(),
        _ => Value::Null,
    };
    let start = offsets.is_null();
    let found = Rc::new(Cell::new((0, true)));
    let result = found.clone();
    let hook: Hook = Box::new(move |m, answer| {
        let (count, end, effects) = m.add_topics(chat, answer, start);
        result.set((count, end));
        effects
    });
    core.request_with(page(chat, &offsets, limit), hook).await?;
    let (count, end) = found.get();
    Ok(json!({"count": count, "end": end}))
}

/// Loads one topic.
async fn load_one(core: &Rc<Core>, t: Thread, timeout: Duration) -> Result<()> {
    let request = json!({"@type": "getForumTopic", "chat_id": t.chat, "forum_topic_id": t.topic});
    let hook: Hook = Box::new(move |m, raw| m.set_topic(t.chat, raw));
    let answer = core.request_with_for(request, hook, timeout).await;
    if let Err(e) = &answer {
        if td_code(e) == 404 || matches!(td_message(e), "TOPIC_ID_INVALID" | "TOPIC_DELETED") {
            core.update(|m| m.drop_topic(t));
            bail!("not_found");
        }
    }
    answer.map(|_| ())
}

/// Loads some topics of a forum as far as possible.
async fn load_some(core: &Rc<Core>, chat: i64, mut wanted: Vec<i64>, timeout: Duration) {
    if wanted.len() >= MANY {
        let hook: Hook = Box::new(move |m, answer| list(&answer["topics"]).iter().flat_map(|raw| m.set_topic(chat, raw)).collect());
        let Ok(answer) = core.request_with_for(page(chat, &Value::Null, PAGE), hook, timeout).await else { return };
        let found: HashSet<i64> = list(&answer["topics"]).iter().map(|raw| int(&raw["info"]["forum_topic_id"])).collect();
        wanted.retain(|topic| !found.contains(topic));
        wanted.truncate(REST);
    }
    for topic in wanted {
        let _ = load_one(core, Thread { chat, topic }, timeout).await;
    }
}

/// Brings the uncertain topics of a forum up to date that somebody looks at.
pub fn refresh(core: &Rc<Core>, chat: i64) {
    let wanted = |core: &Core| core.topics.active.get() && core.connection.ready();
    if !wanted(core) || !core.topics.refreshing.borrow_mut().insert(chat) {
        return;
    }
    let core = core.clone();
    tokio::task::spawn_local(async move {
        loop {
            let last = core.topics.refreshed.borrow().get(&chat).map(|at| PAUSE.saturating_sub(at.elapsed()));
            tokio::time::sleep(last.unwrap_or_default().max(SOON)).await;
            let topics = core.mirror().stale_topics(chat);
            if topics.is_empty() || !wanted(&core) {
                break;
            }
            core.topics.refreshed.borrow_mut().insert(chat, Instant::now());
            load_some(&core, chat, topics.clone(), Duration::from_secs(20)).await;
            core.update(|m| {
                // Those that could not be loaded are not tried again before they change.
                for topic in topics {
                    if let Some(topic) = m.topic_mut(Thread { chat, topic }) {
                        topic.stale = false;
                    }
                }
                Vec::new()
            });
        }
        core.topics.refreshing.borrow_mut().remove(&chat);
    });
}

/// Somebody may look again: what became uncertain meanwhile is loaded.
pub fn refresh_shown(core: &Rc<Core>) {
    for chat in core.mirror().shown_forums() {
        refresh(core, chat);
    }
}

pub fn set_active(core: &Rc<Core>, active: bool) {
    core.topics.active.set(active);
    if active {
        refresh_shown(core);
    }
}
