// SPDX-License-Identifier: GPL-3.0-or-later
//! Loading topics of forums. The server is asked as rarely as possible: several topics together, and uncertain
//! numbers only while somebody looks at them.

use std::cell::{Cell, RefCell};
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};
use std::rc::Rc;
use std::time::{Duration, Instant};

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::commands::{mark_unread, simple};
use crate::core::{td_code, td_message, Core, Hook};
use crate::json::{flag, int, list};
use crate::thread::Thread;
use crate::{ads, send};

/// Most topics TDLib returns at once.
const PAGE: i64 = 100;
/// From this number on topics are loaded as a page instead of one by one.
const MANY: usize = 4;
/// Topics that are not among the latest ones and still loaded one by one.
const REST: usize = 10;
/// Changes are collected this long, and a forum is not asked for again before `PAUSE`.
const SOON: Duration = Duration::from_millis(300);
const PAUSE: Duration = Duration::from_secs(5);
/// The topics of a forum are not loaded again before this for its number in the list of chats, and of this many at once.
const LIST_PAUSE: Duration = Duration::from_secs(60);
const LISTED: usize = 5;
/// How long notifications and search results wait for the topics they belong to.
const PATIENCE: Duration = Duration::from_secs(5);
/// Most topics loaded for the results of a search.
const HITS: usize = 20;

/// Commands that take a forum itself but none of its topics.
const NOT_FOR_TOPICS: &[&str] = &["topics_load", "thread_archive", "thread_delete", "thread_mark_unread", "thread_join", "group_load",
    "block", "bot_load", "bot_start"];
/// Commands that take a topic but not the forum itself: it has no messages of its own.
const NOT_FOR_FORUMS: &[&str] = &["send", "history_load", "set_draft", "typing", "keyboard_press"];

pub struct Topics {
    /// The application is visible.
    active: Cell<bool>,
    /// The application has said so. Until then nothing is loaded that is only for its list.
    visible: Cell<bool>,
    /// `topics_load` goes page by page, also when it is called twice.
    turn: tokio::sync::Mutex<()>,
    /// Forums being brought up to date, and when that was done last.
    refreshing: RefCell<HashSet<i64>>,
    refreshed: RefCell<HashMap<i64, Instant>>,
    /// Forums whose topics are asked for because of notifications.
    asking: RefCell<HashSet<i64>>,
    /// Signalled when notifications no longer wait.
    answered: tokio::sync::Notify,
}

impl Default for Topics {
    fn default() -> Self {
        Self {
            active: Cell::new(true),
            visible: Cell::new(false),
            turn: tokio::sync::Mutex::new(()),
            refreshing: RefCell::default(),
            refreshed: RefCell::default(),
            asking: RefCell::default(),
            answered: tokio::sync::Notify::new(),
        }
    }
}

/// Refuses commands for what they are not made for; afterwards a topic named by the command belongs to a forum.
pub async fn admit(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<()> {
    for field in ["thread", "to"] {
        if Thread::is_wrong(&cmd[field]) {
            bail!("not_found");
        }
        let t = Thread::of(&cmd[field]);
        if t.topic != 0 && core.mirror().chat(t.chat).is_none() {
            core.request(json!({"@type": "getChat", "chat_id": t.chat})).await?;
        }
        let forum = core.mirror().holds_topics(t.chat);
        if t.topic != 0 && !forum {
            bail!("not_found");
        }
        let refused = match t.topic {
            0 => forum && (field == "to" || NOT_FOR_FORUMS.contains(&name)),
            _ if name == "thread_mark_unread" => flag(&cmd["marked"]),
            _ => NOT_FOR_TOPICS.contains(&name) || ads::COMMANDS.contains(&name),
        };
        if refused {
            bail!("not_supported");
        }
    }
    Ok(())
}

fn page(chat: i64, offsets: &Value, limit: i64) -> Value {
    let from = |field: &str| int(&offsets[field]);
    json!({"@type": "getForumTopics", "chat_id": chat, "query": "", "offset_date": from("offset_date"),
        "offset_message_id": from("offset_message_id"), "offset_forum_topic_id": from("offset_forum_topic_id"), "limit": limit})
}

/// Command `topics_load`.
pub async fn load(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let chat = Thread::of(&cmd["thread"]).chat;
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

fn take_over(chat: i64) -> Hook {
    Box::new(move |m, answer| m.latest_topics(chat, answer))
}

/// Loads some topics of a forum as far as possible.
async fn load_some(core: &Rc<Core>, chat: i64, mut wanted: Vec<i64>, timeout: Duration) {
    if wanted.len() >= MANY {
        let Ok(answer) = core.request_with_for(page(chat, &Value::Null, PAGE), take_over(chat), timeout).await else { return };
        let found: HashSet<i64> = list(&answer["topics"]).iter().map(|raw| int(&raw["info"]["forum_topic_id"])).collect();
        wanted.retain(|topic| !found.contains(topic));
        wanted.truncate(REST);
    }
    for topic in wanted {
        let _ = load_one(core, Thread { chat, topic }, timeout).await;
    }
}

/// Makes sure that TDLib has a topic: without it, reading, drafts and mute times have no effect or fail.
pub async fn ensure(core: &Rc<Core>, t: Thread) -> Result<()> {
    if t.topic == 0 || core.mirror().topic(t).is_some_and(|topic| topic.fresh) {
        return Ok(());
    }
    if !core.connection.ready() {
        bail!("offline");
    }
    load_one(core, t, Duration::from_secs(20)).await
}

/// Command `thread_open` for a topic.
pub async fn open(core: &Rc<Core>, t: Thread) -> Result<Value> {
    if !core.mirror().topic(t).is_some_and(|topic| topic.named()) {
        ensure(core, t).await?;
    }
    let mut opened = false;
    let mut waiting = false;
    core.update(|m| {
        opened = !m.view(t).is_some_and(|v| v.open);
        // Which topics scheduled messages belong to only shows once they are loaded.
        waiting = m.chat(t.chat).is_some_and(|c| flag(&c.raw["has_scheduled_messages"]) && c.scheduled.is_empty());
        m.show(t, true)
    });
    if waiting {
        let core = core.clone();
        tokio::task::spawn_local(async move {
            if send::scheduled_load(&core, t).await.is_ok() {
                core.update(|m| m.topics_scheduled(t.chat));
            }
        });
    }
    if opened {
        simple(core, json!({"@type": "openChat", "chat_id": t.chat})).await?;
    }
    Ok(json!({}))
}

/// Command `thread_pin` for a topic: it is pinned for everybody.
pub async fn pin(core: &Rc<Core>, t: Thread, pinned: bool) -> Result<Value> {
    let may = {
        let mirror = core.mirror();
        mirror.chat(t.chat).is_some_and(|c| mirror.manages_topics(c))
    };
    if !may {
        bail!("forbidden");
    }
    // Otherwise TDLib would not report the change.
    ensure(core, t).await?;
    simple(core, json!({"@type": "toggleForumTopicIsPinned", "chat_id": t.chat, "forum_topic_id": t.topic, "is_pinned": pinned})).await
}

/// Command `mark_read` for a forum: reads its latest topics, each up to its newest message.
pub async fn mark_all_read(core: &Rc<Core>, chat: i64) -> Result<Value> {
    if !core.connection.ready() {
        bail!("offline");
    }
    let answer = core.request_with(page(chat, &Value::Null, PAGE), take_over(chat)).await?;
    let new = |topic: &&Value| {
        let t = Thread { chat, topic: int(&topic["info"]["forum_topic_id"]) };
        core.mirror().topic(t).is_some_and(|topic| topic.unread() != Some(0))
    };
    let new: Vec<&Value> = list(&answer["topics"]).iter().filter(new).collect();
    for topic in new {
        let last = int(&topic["last_message"]["id"]);
        if last != 0 {
            // Never of several topics at once: TDLib takes them all for the same one.
            simple(core, json!({"@type": "viewMessages", "chat_id": chat, "message_ids": [last],
                "source": {"@type": "messageSourceForumTopicHistory"}, "force_read": true})).await?;
        }
    }
    let marked = core.mirror().chat(chat).is_some_and(|c| flag(&c.raw["is_marked_as_unread"]));
    if marked {
        mark_unread(core, chat, false).await?;
    }
    read_group(core, chat).await
}

/// Reads the group itself once all of its topics are read, so that Telegram's number for it falls as well.
pub async fn read_group(core: &Rc<Core>, chat: i64) -> Result<Value> {
    let last = core.mirror().read_but_counted(chat);
    if let Some(last) = last {
        simple(core, json!({"@type": "viewMessages", "chat_id": chat, "message_ids": [last],
            "source": {"@type": "messageSourceChatHistory"}, "force_read": true})).await?;
    }
    Ok(json!({}))
}

/// Loads the topics that messages found by a search belong to, as far as their names are not known.
pub async fn name_hits(core: &Rc<Core>, messages: &[Value]) {
    let mut unknown: BTreeMap<i64, Vec<i64>> = BTreeMap::new();
    {
        let mirror = core.mirror();
        let topics: BTreeSet<Thread> = messages.iter().map(|m| mirror.thread_of(m)).filter(|t| t.topic != 0).collect();
        let nameless = topics.into_iter().filter(|t| !mirror.topic(*t).is_some_and(|topic| topic.named()));
        for t in nameless.take(HITS) {
            unknown.entry(t.chat).or_default().push(t.topic);
        }
    }
    if unknown.is_empty() || !core.connection.ready() {
        return;
    }
    let load = async {
        for (chat, topics) in unknown {
            load_some(core, chat, topics, PATIENCE).await;
        }
    };
    let _ = tokio::time::timeout(PATIENCE, load).await;
}

/// Asks for the topics whose notifications wait, all of a forum together. They come in any case: without an answer
/// by the settings of the group.
pub fn ask(core: &Rc<Core>, chat: i64) {
    if !core.topics.asking.borrow_mut().insert(chat) {
        return;
    }
    let core = core.clone();
    tokio::task::spawn_local(async move {
        while core.mirror().waits_for_topics(Some(chat)) {
            tokio::time::sleep(SOON).await;
            let mut topics = Vec::new();
            core.update(|m| {
                topics = m.ask_topics(chat);
                Vec::new()
            });
            if core.connection.ready() && !topics.is_empty() {
                let _ = tokio::time::timeout(PATIENCE, load_some(&core, chat, topics.clone(), PATIENCE)).await;
            }
            core.update(|m| m.release_asked(chat, &topics));
        }
        core.topics.asking.borrow_mut().remove(&chat);
        core.topics.answered.notify_waiters();
    });
}

/// Returns when no notification waits for its topic.
pub async fn settled(core: &Core) {
    let answered = async {
        loop {
            let done = core.topics.answered.notified();
            if !core.mirror().waits_for_topics(None) {
                return;
            }
            done.await;
        }
    };
    let _ = tokio::time::timeout(2 * PATIENCE, answered).await;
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
    if !core.topics.visible.get() || !core.connection.ready() {
        return;
    }
    // Only the topics tell how much is unread in a forum, also what was read on another device.
    for chat in core.mirror().outdated_forums(LIST_PAUSE).into_iter().take(LISTED) {
        let core = core.clone();
        tokio::task::spawn_local(async move {
            if core.request_with(page(chat, &Value::Null, PAGE), take_over(chat)).await.is_ok() {
                let _ = read_group(&core, chat).await;
            }
        });
    }
}

pub fn set_active(core: &Rc<Core>, active: bool) {
    core.topics.active.set(active);
    core.topics.visible.set(active);
    if active {
        refresh_shown(core);
    }
}
