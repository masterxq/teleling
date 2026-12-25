// SPDX-License-Identifier: GPL-3.0-or-later
//! Topics of forums. Each has its own window, numbers and mute time; the group itself only holds them. TDLib keeps a
//! topic current as long as it has messages of it in memory, and never reports how many are unread, which is the
//! newest message or the order. So these are kept here from the messages, and a topic whose numbers cannot be known
//! that way is marked `stale` and loaded again once somebody looks at it.

use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::ops::Bound;
use std::time::{Duration, Instant};

use serde_json::{json, Value};

use super::{own_mute, Chat, Effect, Mirror, View, Window};
use crate::json::{flag, int, kind, list, now_ms, set};
use crate::thread::Thread;
use crate::translate;

/// Every forum has it; messages without a topic are in there.
pub const GENERAL: i64 = 1;
/// After this time what is known about a topic that TDLib may have forgotten is asked for again before a notification,
/// and after the shorter one a topic that could not be loaded.
const TRUSTED: Duration = Duration::from_secs(15 * 60);
const RETRY: Duration = Duration::from_secs(60);
const MOMENT: Duration = Duration::from_secs(5);
/// Fields of `updateForumTopic`.
const UPDATED: [&str; 8] = [
    "is_pinned", "last_read_inbox_message_id", "last_read_outbox_message_id", "unread_mention_count", "unread_reaction_count",
    "unread_poll_vote_count", "notification_settings", "draft_message",
];

pub struct Topic {
    /// `forumTopic`; only parts of it until it is `known`.
    pub raw: Value,
    /// It was loaded: numbers and settings are there.
    pub known: bool,
    /// Loaded since the forum is shown, so TDLib still has it.
    pub fresh: bool,
    /// Something about the numbers is uncertain.
    pub stale: bool,
    /// How many are unread is not known, only that some are: for a topic that was never read the server says 0. New
    /// are messages after this one, up to which the group was read.
    uncounted: Option<i64>,
    /// Own mute time as in `Chat::mute`; `None` = that of the group.
    pub(super) mute: Option<i64>,
    pub view: View,
    /// When it was asked for or reported last.
    pub(super) asked: Option<Instant>,
    /// Newest message that was notified.
    pub(super) notified: i64,
}

impl Default for Topic {
    fn default() -> Self {
        Self {
            raw: json!({}),
            known: false,
            fresh: false,
            stale: false,
            uncounted: None,
            mute: None,
            view: View::default(),
            asked: None,
            notified: 0,
        }
    }
}

impl Topic {
    /// Its name is known, so it can be shown.
    pub fn named(&self) -> bool {
        self.raw["info"].is_object()
    }

    /// Like `forumTopic.order` of TDLib, which is only told when the topic is loaded.
    pub fn order(&self) -> i64 {
        let (last, draft) = (&self.raw["last_message"], &self.raw["draft_message"]);
        let by_message = (int(&last["date"]) << 32).saturating_add(int(&last["id"]) >> 20);
        match by_message.max(int(&draft["date"]) << 32) {
            0 => int(&self.raw["order"]),
            order => order,
        }
    }

    /// How many messages are unread; `None`: some.
    pub fn unread(&self) -> Option<i64> {
        let Some(floor) = self.uncounted else { return Some(int(&self.raw["unread_count"])) };
        self.view.window.as_ref().filter(|w| w.complete).map(|w| new_after(w, floor))
    }

    /// Counts the unread messages again after the read state has changed.
    fn count_unread(&mut self) {
        let read = int(&self.raw["last_read_inbox_message_id"]);
        let covers = |w: &&Window| w.complete || (!w.messages.is_empty() && w.oldest() <= read);
        let unread = if int(&self.raw["last_message"]["id"]) <= read {
            0
        } else if let Some(w) = self.view.window.as_ref().filter(covers) {
            new_after(w, read)
        } else {
            self.stale = true;
            return;
        };
        self.uncounted = None;
        set(&mut self.raw, "unread_count", json!(unread));
    }
}

/// Whether somebody else has written something, not only changed the topic.
fn is_news(m: &Value) -> bool {
    m.is_object() && !flag(&m["is_outgoing"]) && translate::content_kind(&m["content"]) != "system"
}

fn new_after(w: &Window, id: i64) -> i64 {
    w.messages.range((Bound::Excluded(id), Bound::Unbounded)).filter(|(_, m)| is_news(m)).count() as i64
}

/// Topics are loaded page by page.
#[derive(Default)]
pub struct Paging {
    /// The `next_offset_…` fields of the last answer.
    pub next: Value,
    /// On the pages since the last start from the top.
    pub seen: HashSet<i64>,
    /// Loaded in another way meanwhile.
    pub others: HashSet<i64>,
    /// When the latest topics were loaded last, whatever for, and how many there are in all.
    pub latest: Option<Instant>,
    total: usize,
}

impl Chat {
    /// Somebody looks at the list of topics or at one of them.
    pub fn shown(&self) -> bool {
        self.view.open || self.topics.values().any(|t| t.view.open)
    }

    pub(super) fn windows(&self) -> impl Iterator<Item = &Window> {
        self.view.window.iter().chain(self.topics.values().filter_map(|t| t.view.window.as_ref()))
    }

    /// The newest message of the chat and those of its topics.
    pub(super) fn newest(&self) -> impl Iterator<Item = &Value> {
        std::iter::once(&self.raw["last_message"]).chain(self.topics.values().map(|t| &t.raw["last_message"]))
    }
}

impl Mirror {
    pub fn is_forum(&self, c: &Chat) -> bool {
        flag(&self.group_of(c)["is_forum"])
    }

    /// The chat is a forum: nothing but a list of topics.
    pub fn holds_topics(&self, chat: i64) -> bool {
        self.chat(chat).is_some_and(|c| self.is_forum(c))
    }

    /// Where a message belongs: the topic in a forum, else its chat.
    pub fn thread_of(&self, m: &Value) -> Thread {
        let chat = int(&m["chat_id"]);
        self.thread_in(chat, &m["topic_id"])
    }

    /// `topic`: a `MessageTopic`.
    pub fn thread_in(&self, chat: i64, topic: &Value) -> Thread {
        if !self.holds_topics(chat) {
            return chat.into();
        }
        let id = if kind(topic) == "messageTopicForum" { int(&topic["forum_topic_id"]) } else { 0 };
        Thread { chat, topic: if id > 0 { id } else { GENERAL } }
    }

    pub fn topic(&self, t: Thread) -> Option<&Topic> {
        self.chat(t.chat)?.topics.get(&t.topic)
    }

    pub fn topic_mut(&mut self, t: Thread) -> Option<&mut Topic> {
        self.chat_mut(t.chat)?.topics.get_mut(&t.topic)
    }

    pub fn topic_name(&self, t: Thread) -> &str {
        self.topic(t).map_or("", |topic| crate::json::text(&topic.raw["info"]["name"]))
    }

    pub fn view(&self, t: Thread) -> Option<&View> {
        if t.topic == 0 { self.chat(t.chat).map(|c| &c.view) } else { self.topic(t).map(|topic| &topic.view) }
    }

    pub fn view_mut(&mut self, t: Thread) -> Option<&mut View> {
        let c = self.chat_mut(t.chat)?;
        if t.topic == 0 { Some(&mut c.view) } else { c.topics.get_mut(&t.topic).map(|topic| &mut topic.view) }
    }

    pub fn window(&self, t: Thread) -> Option<&Window> {
        self.view(t)?.window.as_ref()
    }

    pub fn window_mut(&mut self, t: Thread) -> Option<&mut Window> {
        self.view_mut(t)?.window.as_mut()
    }

    /// The object with the numbers of a thread: `chat` or `forumTopic`, which name them alike.
    pub fn state(&self, t: Thread) -> &Value {
        let state = if t.topic == 0 { self.chat(t.chat).map(|c| &c.raw) } else { self.topic(t).map(|topic| &topic.raw) };
        state.unwrap_or(&super::NULL)
    }

    /// Whether the user may send to a thread what needs this field of `chatPermissions`.
    pub fn may_send(&self, t: Thread, c: &Chat, permission: &str) -> bool {
        if self.is_forum(c) && !(t.topic != 0 && self.may_write(t, c)) {
            return false;
        }
        self.allowed(c, permission)
    }

    fn may_write(&self, t: Thread, c: &Chat) -> bool {
        let info = &self.state(t)["info"];
        let closed = flag(&info["is_closed"]) || flag(&info["is_hidden"]);
        !closed || flag(&info["is_outgoing"]) || self.manages_topics(c)
    }

    /// Whether scheduled messages are waiting. TDLib tells that for the whole chat; which topics have some is known
    /// once they are loaded.
    pub fn has_scheduled(&self, t: Thread, c: &Chat) -> bool {
        match t.topic {
            0 => flag(&c.raw["has_scheduled_messages"]),
            _ => c.scheduled.values().any(|m| self.thread_of(m) == t),
        }
    }

    pub fn manages_topics(&self, c: &Chat) -> bool {
        let status = &self.group_of(c)["status"];
        kind(status) == "chatMemberStatusCreator" || flag(&status["rights"]["can_manage_topics"])
    }

    /// Topics that can be shown: pinned ones first, then the latest.
    pub fn topics_json(&self, chat: i64) -> Value {
        let Some(c) = self.chat(chat) else { return json!([]) };
        let mut found: Vec<_> = c.topics.iter().filter(|(_, t)| t.named()).collect();
        found.sort_by_key(|(id, t)| std::cmp::Reverse((flag(&t.raw["is_pinned"]), t.order(), **id)));
        found.into_iter().map(|(id, _)| translate::thread(self, Thread { chat, topic: *id }, c)).collect()
    }

    /// Reports every topic, after something changed that they take from the group.
    pub(super) fn topics_changed(&self, chat: i64) -> Vec<Effect> {
        let Some(c) = self.chat(chat) else { return Vec::new() };
        c.topics.keys().map(|topic| Effect::Thread(Thread { chat, topic: *topic })).collect()
    }

    /// Takes back the notifications of a chat; `following`: only of topics without a mute time of their own.
    pub(super) fn clear_notes(&mut self, chat: i64, following: bool) -> Vec<Effect> {
        if !self.holds_topics(chat) {
            return vec![Effect::NotifyClear(chat.into())];
        }
        let Some(c) = self.chat_mut(chat) else { return Vec::new() };
        let notified = c.topics.iter_mut().filter(|(_, t)| t.notified != 0 && !(following && t.mute.is_some()));
        notified
            .map(|(topic, t)| {
                t.notified = 0;
                Effect::NotifyClear(Thread { chat, topic: *topic })
            })
            .collect()
    }

    /// Somebody looks at a thread or leaves it.
    pub fn show(&mut self, t: Thread, open: bool) -> Vec<Effect> {
        if let Some(v) = self.view_mut(t) {
            v.open = open;
        }
        if let Some(topic) = self.topic_mut(t).filter(|topic| open && !topic.fresh) {
            // TDLib may have forgotten it, and then does not report changes; not one that it had a moment ago.
            topic.fresh = topic.known && topic.asked.is_some_and(|at| at.elapsed() < MOMENT);
            topic.stale |= !topic.fresh;
        }
        if let Some(c) = self.chat_mut(t.chat).filter(|c| !c.shown()) {
            // TDLib may forget the topics from now on.
            c.topics.values_mut().for_each(|topic| topic.fresh = false);
        }
        if open {
            let mut effects = self.want_for_chat(t);
            effects.extend(self.refresh(t.chat));
            effects
        } else {
            self.trim(t);
            Vec::new()
        }
    }

    /// The scheduled messages of a forum were loaded: reports the topics that have some.
    pub fn topics_scheduled(&self, chat: i64) -> Vec<Effect> {
        let scheduled = self.chat(chat).into_iter().flat_map(|c| c.scheduled.values());
        scheduled.map(|m| Effect::Thread(self.thread_of(m))).collect()
    }

    // ------------------------------------------------------------------------------------------- notifications

    /// Whether a topic has to be asked for before one of its messages is notified: neither its name nor its mute time
    /// is known, or the user may have muted it on another device meanwhile.
    pub(super) fn doubtful(&self, t: Thread) -> bool {
        if t.topic == 0 {
            return false;
        }
        let Some(topic) = self.topic(t) else { return true };
        let trusted = if topic.known { TRUSTED } else { RETRY };
        let settled = topic.known && (topic.fresh || self.muted(t));
        !settled && topic.asked.is_none_or(|at| at.elapsed() > trusted)
    }

    #[cfg(test)]
    pub fn forget_when_asked(&mut self, t: Thread, at: Option<Instant>) {
        if let Some(topic) = self.topic_mut(t) {
            topic.asked = at;
        }
    }

    /// Whether notifications wait for a topic of this forum, or of any.
    pub fn waits_for_topics(&self, chat: Option<i64>) -> bool {
        self.asking.iter().any(|m| chat.is_none_or(|chat| chat == int(&m["chat_id"])))
    }

    /// The topics that notifications wait for. They are not asked for again soon, whatever the answer.
    pub fn ask_topics(&mut self, chat: i64) -> Vec<i64> {
        let waiting = self.asking.iter().filter(|m| int(&m["chat_id"]) == chat).map(|m| self.thread_of(m));
        let topics: BTreeSet<i64> = waiting.map(|t| t.topic).filter(|topic| *topic != 0).collect();
        for topic in &topics {
            if let Some(topic) = self.topic_mut(Thread { chat, topic: *topic }) {
                topic.asked = Some(Instant::now());
            }
        }
        topics.into_iter().collect()
    }

    /// Notifies the messages of these topics by what is known now.
    pub fn release_asked(&mut self, chat: i64, topics: &[i64]) -> Vec<Effect> {
        let (ready, waiting): (Vec<Value>, Vec<Value>) = std::mem::take(&mut self.asking).into_iter().partition(|m| {
            let t = self.thread_of(m);
            t.chat == chat && (t.topic == 0 || topics.contains(&t.topic))
        });
        self.asking = waiting;
        ready.iter().filter_map(|m| self.notify_now(m)).collect()
    }

    // -------------------------------------------------------------------------------------------------- reading

    /// What is unread in a forum: the number of its topics with something new, and whether there is something although
    /// the number is 0. Muted topics only count when there are no others. Telegram's own number for the group
    /// counts all messages and does not fall when topics are read.
    pub fn forum_unread(&self, chat: i64) -> (usize, bool) {
        let Some(c) = self.chat(chat) else { return (0, false) };
        let new = c.topics.iter().filter(|(_, t)| t.unread() != Some(0)).map(|(id, _)| Thread { chat, topic: *id });
        let (muted, loud): (Vec<Thread>, Vec<Thread>) = new.partition(|t| self.muted(*t));
        let count = if loud.is_empty() { muted.len() } else { loud.len() };
        (count, count == 0 && c.paging.latest.is_none() && int(&c.raw["unread_count"]) > 0)
    }

    /// The unread messages of all topics that are not muted. What cannot be counted counts as one.
    fn forum_messages(&self, chat: i64, c: &Chat) -> i64 {
        let loud = c.topics.iter().filter(|(id, _)| !self.muted(Thread { chat, topic: **id }));
        let count: i64 = loud.map(|(_, t)| t.unread().unwrap_or(1)).sum();
        let unknown = c.paging.latest.is_none() && int(&c.raw["unread_count"]) > 0 && self.muted_until(c) == 0;
        count.max(unknown.into())
    }

    /// Unread messages without muted ones: the number of TDLib, with the topics of forums instead of the groups.
    pub fn unread_total(&self) -> i64 {
        let mut total = self.unread;
        for (id, c) in self.chats.iter().filter(|(_, c)| self.is_forum(c)) {
            let (archived, order, _) = c.position();
            if archived || order == 0 {
                continue;
            }
            if self.muted_until(c) == 0 {
                total -= int(&c.raw["unread_count"]);
            }
            total += self.forum_messages(*id, c);
        }
        total.max(0)
    }

    /// Forums in the lists with something unread whose topics were not loaded for `pause`, best first.
    pub fn outdated_forums(&self, pause: Duration) -> Vec<i64> {
        let ids = [false, true].into_iter().flat_map(|archived| self.listed(archived));
        let outdated = |c: &Chat| {
            self.is_forum(c)
                && c.paging.latest.is_none_or(|at| at.elapsed() > pause)
                && (int(&c.raw["unread_count"]) > 0 || c.topics.values().any(|t| t.unread() != Some(0)))
        };
        ids.filter(|id| self.chat(*id).is_some_and(outdated)).collect()
    }

    /// The newest message of a forum when the group can be read up to it: every topic is known and read, only
    /// Telegram still counts messages for the group. After a restart that number is all there is at first.
    pub fn read_but_counted(&self, chat: i64) -> Option<i64> {
        let c = self.chat(chat).filter(|c| self.is_forum(c) && int(&c.raw["unread_count"]) > 0)?;
        let known = c.topics.values().filter(|t| t.known).count();
        let read = c.paging.latest.is_some() && known >= c.paging.total && c.topics.values().all(|t| t.unread() == Some(0));
        let last = &c.raw["last_message"];
        (read && last.is_object() && last["sending_state"].is_null()).then(|| int(&last["id"]))
    }

    /// Takes over an answer to `getForumTopics` for the latest topics that is not part of the list of `topics_load`.
    pub fn latest_topics(&mut self, chat: i64, answer: &Value) -> Vec<Effect> {
        let mut effects: Vec<Effect> = list(&answer["topics"]).iter().flat_map(|raw| self.set_topic(chat, raw)).collect();
        if let Some(c) = self.chat_mut(chat) {
            c.paging.latest = Some(Instant::now());
            c.paging.total = int(&answer["total_count"]).max(0) as usize;
            effects.push(Effect::Thread(chat.into()));
        }
        effects
    }

    /// Asks for the uncertain topics of a forum that is shown.
    pub fn refresh(&self, chat: i64) -> Option<Effect> {
        (!self.stale_topics(chat).is_empty()).then_some(Effect::RefreshTopics(chat))
    }

    pub fn stale_topics(&self, chat: i64) -> Vec<i64> {
        let shown = self.chat(chat).filter(|c| c.shown());
        shown.map_or(Vec::new(), |c| c.topics.iter().filter(|(_, t)| t.stale).map(|(id, _)| *id).collect())
    }

    /// Forums that are shown.
    pub fn shown_forums(&self) -> Vec<i64> {
        self.chats.iter().filter(|(_, c)| !c.topics.is_empty() && c.shown()).map(|(id, _)| *id).collect()
    }

    // ------------------------------------------------------------------------------------------------- changes

    /// Takes over a loaded topic.
    pub fn set_topic(&mut self, chat: i64, raw: &Value) -> Vec<Effect> {
        let t = Thread { chat, topic: int(&raw["info"]["forum_topic_id"]) };
        if t.topic <= 0 || !self.holds_topics(chat) {
            return Vec::new();
        }
        let Some(c) = self.chat_mut(chat) else { return Vec::new() };
        let shown = c.shown();
        let read_in_group = int(&c.raw["last_read_inbox_message_id"]);
        c.paging.others.insert(t.topic);
        let topic = c.topics.entry(t.topic).or_default();
        let counted = if topic.uncounted.is_none() { int(&topic.raw["unread_count"]) } else { 0 };
        topic.raw = raw.clone();
        topic.uncounted = None;
        let never_read = int(&raw["last_read_inbox_message_id"]) == 0 && int(&raw["unread_count"]) == 0;
        if never_read && int(&raw["last_message"]["id"]) > read_in_group {
            if counted > 0 {
                // By the messages as they came.
                set(&mut topic.raw, "unread_count", json!(counted));
            } else if is_news(&raw["last_message"]) {
                topic.uncounted = Some(read_in_group);
            }
        }
        topic.asked = Some(Instant::now());
        (topic.known, topic.fresh, topic.stale) = (true, shown, false);
        topic.mute = own_mute(&raw["notification_settings"]);
        let last = &raw["last_message"];
        let gap = topic.view.window.as_ref().is_some_and(|w| w.misses(last));
        let mut effects = vec![Effect::Thread(t)];
        if gap {
            effects.push(self.lose_window(t));
        }
        effects.extend(self.read_notes(t));
        effects
    }

    /// A topic does not exist any more.
    pub fn drop_topic(&mut self, t: Thread) -> Vec<Effect> {
        let Some(topic) = self.chat_mut(t.chat).and_then(|c| c.topics.remove(&t.topic)) else { return Vec::new() };
        self.drop_message_files(t.chat, |_| true);
        let mut waiting = std::mem::take(&mut self.asking);
        waiting.retain(|m| self.thread_of(m) != t);
        self.asking = waiting;
        let mut effects = Vec::new();
        if topic.view.open {
            effects.push(Effect::Close(t.chat));
        }
        if topic.notified != 0 {
            effects.push(Effect::NotifyClear(t));
        }
        if topic.named() {
            effects.push(Effect::ThreadGone(t));
        }
        effects
    }

    /// `updateForumTopicInfo`
    pub(super) fn topic_info(&mut self, info: &Value) -> Vec<Effect> {
        let t = Thread { chat: int(&info["chat_id"]), topic: int(&info["forum_topic_id"]) };
        if t.topic <= 0 || !self.holds_topics(t.chat) {
            return Vec::new();
        }
        let Some(c) = self.chat_mut(t.chat) else { return Vec::new() };
        set(&mut c.topics.entry(t.topic).or_default().raw, "info", info.clone());
        vec![Effect::Thread(t)]
    }

    /// `updateForumTopic`
    pub(super) fn topic_update(&mut self, u: &Value) -> Vec<Effect> {
        let t = Thread { chat: int(&u["chat_id"]), topic: int(&u["forum_topic_id"]) };
        // Of one that is not known the numbers would be missing.
        let Some(topic) = self.topic_mut(t).filter(|topic| topic.known) else { return Vec::new() };
        let before = |raw: &Value, field: &str| int(&raw[field]);
        let read = before(&topic.raw, "last_read_inbox_message_id");
        let sent = before(&topic.raw, "last_read_outbox_message_id");
        for field in UPDATED {
            set(&mut topic.raw, field, u[field].clone());
        }
        topic.mute = own_mute(&u["notification_settings"]);
        topic.asked = Some(Instant::now());
        if int(&u["last_read_inbox_message_id"]) != read {
            topic.count_unread();
        }
        let mut effects = vec![Effect::Thread(t)];
        effects.extend(self.read_by_others(t, sent));
        effects.extend(self.read_notes(t));
        if self.muted(t) {
            effects.extend(self.clear_note(t));
        }
        effects.extend(self.refresh(t.chat));
        effects
    }

    /// Takes back the notifications of a topic when all of them are read.
    fn read_notes(&mut self, t: Thread) -> Option<Effect> {
        let read = int(&self.state(t)["last_read_inbox_message_id"]);
        if self.topic(t)?.notified > read { None } else { self.clear_note(t) }
    }

    fn clear_note(&mut self, t: Thread) -> Option<Effect> {
        let notified = &mut self.topic_mut(t)?.notified;
        (std::mem::take(notified) != 0).then_some(Effect::NotifyClear(t))
    }

    /// A message has arrived in a topic or was changed on its way to the server (`old`).
    pub(super) fn topic_message(&mut self, t: Thread, m: &Value, new: bool, old: i64) -> Vec<Effect> {
        let Some(c) = self.chat_mut(t.chat) else { return Vec::new() };
        let id = int(&m["id"]);
        if m["sending_state"].is_null() {
            c.seen = c.seen.max(id);
        }
        let shown = c.shown();
        let topic = c.topics.entry(t.topic).or_default();
        let last = int(&topic.raw["last_message"]["id"]);
        if id >= last || last == old {
            set(&mut topic.raw, "last_message", m.clone());
        }
        let count = |raw: &mut Value, field: &str| {
            let one_more = int(&raw[field]).saturating_add(1);
            set(raw, field, json!(one_more));
        };
        if new && is_news(m) && id > int(&topic.raw["last_read_inbox_message_id"]) {
            if topic.uncounted.is_none() {
                count(&mut topic.raw, "unread_count");
            }
            if flag(&m["contains_unread_mention"]) {
                count(&mut topic.raw, "unread_mention_count");
            }
        }
        if !topic.known && shown {
            topic.stale = true;
        }
        let mut effects = vec![Effect::Thread(t)];
        effects.extend(self.refresh(t.chat));
        effects
    }

    /// Messages of a forum that were deleted, by topic. Only TDLib's ids are told, so it depends on what is loaded
    /// where a message was; an unknown one can only concern the notifications.
    pub(super) fn split_by_topic(&self, chat: i64, ids: &[i64]) -> BTreeMap<Thread, Vec<i64>> {
        let mut found: BTreeMap<Thread, Vec<i64>> = BTreeMap::new();
        let Some(c) = self.chat(chat) else { return found };
        for id in ids {
            match self.message(chat, *id) {
                Some(m) => found.entry(self.thread_of(m)).or_default().push(*id),
                None => {
                    for (topic, _) in c.topics.iter().filter(|(_, t)| t.notified != 0) {
                        found.entry(Thread { chat, topic: *topic }).or_default().push(*id);
                    }
                }
            }
        }
        found
    }

    /// Corrects a topic before the messages leave its window.
    pub(super) fn before_deletion(&mut self, t: Thread, ids: &[i64]) {
        let Some(topic) = self.topic_mut(t) else { return };
        let read = int(&topic.raw["last_read_inbox_message_id"]);
        let last = int(&topic.raw["last_message"]["id"]);
        let mut unread = 0;
        if let Some(w) = &mut topic.view.window {
            unread = ids.iter().filter(|id| **id > read && w.messages.get(id).is_some_and(is_news)).count();
            ids.iter().for_each(|id| {
                w.messages.remove(id);
            });
        }
        let left = int(&topic.raw["unread_count"]).saturating_sub(unread as i64).max(0);
        set(&mut topic.raw, "unread_count", json!(left));
        if ids.contains(&last) {
            let newest = topic.view.window.as_ref().and_then(|w| w.messages.values().next_back()).cloned();
            topic.stale |= newest.is_none();
            set(&mut topic.raw, "last_message", newest.unwrap_or(Value::Null));
        }
    }

    /// Messages of a forum are missing: what is loaded does not reach the newest one any more.
    pub(super) fn forum_gap(&mut self, chat: i64) -> Vec<Effect> {
        let Some(c) = self.chat_mut(chat) else { return Vec::new() };
        c.topics.values_mut().filter(|t| t.known).for_each(|t| t.stale = true);
        let loaded: Vec<i64> = c.topics.iter().filter(|(_, t)| t.view.window.is_some()).map(|(id, _)| *id).collect();
        let mut effects: Vec<Effect> = loaded.into_iter().map(|topic| self.lose_window(Thread { chat, topic })).collect();
        effects.extend(self.refresh(chat));
        effects
    }

    /// `is_forum` of a group has changed.
    pub(super) fn forum_toggled(&mut self, chat: i64) -> Vec<Effect> {
        let topics: Vec<i64> = self.chat(chat).map_or(Vec::new(), |c| c.topics.keys().copied().collect());
        let mut effects: Vec<Effect> = topics.into_iter().flat_map(|topic| self.drop_topic(Thread { chat, topic })).collect();
        let forum = self.holds_topics(chat);
        if let Some(c) = self.chat_mut(chat) {
            c.view.window = None;
            c.paging = Paging::default();
            c.seen = int(&c.raw["last_message"]["id"]);
            // Its message has to tell the topic.
            (c.keyboard, c.keyboard_topic) = (Value::Null, 0);
        }
        self.drop_message_files(chat, |_| true);
        if forum {
            effects.push(Effect::NotifyClear(chat.into()));
        }
        effects.push(Effect::Emit("history_reset", json!({"thread": chat.to_string()})));
        effects
    }

    /// Takes over an answer to `getForumTopics`; `start`: of the first page. Returns how many there were, whether
    /// these were the last ones and what follows.
    pub fn add_topics(&mut self, chat: i64, answer: &Value, start: bool) -> (usize, bool, Vec<Effect>) {
        let topics = list(&answer["topics"]);
        let Some(c) = self.chat_mut(chat) else { return (0, true, Vec::new()) };
        if start {
            c.paging = Paging { latest: Some(Instant::now()), ..Paging::default() };
        }
        c.paging.total = int(&answer["total_count"]).max(0) as usize;
        let new = topics.iter().filter(|raw| c.paging.seen.insert(int(&raw["info"]["forum_topic_id"]))).count();
        c.paging.next = json!({"offset_date": answer["next_offset_date"], "offset_message_id": answer["next_offset_message_id"],
            "offset_forum_topic_id": answer["next_offset_forum_topic_id"]});
        if new > 0 {
            return (new, false, topics.iter().flat_map(|raw| self.set_topic(chat, raw)).collect());
        }
        // What was not among them was deleted, except for one that came just now.
        let gone = |(id, t): (&i64, &Topic)| (t.known && !c.paging.seen.contains(id) && !c.paging.others.contains(id)).then_some(*id);
        let gone: Vec<i64> = c.topics.iter().filter_map(gone).collect();
        (0, true, gone.into_iter().flat_map(|topic| self.drop_topic(Thread { chat, topic })).collect())
    }

    /// Without a mute time of its own a topic follows the group.
    pub fn thread_muted_until(&self, t: Thread, c: &Chat) -> i64 {
        match self.topic(t).and_then(|topic| topic.mute) {
            Some(end) if end > 0 && end <= now_ms() => 0,
            Some(end) => end,
            None => self.muted_until(c),
        }
    }

    fn muted(&self, t: Thread) -> bool {
        self.chat(t.chat).is_some_and(|c| self.thread_muted_until(t, c) != 0)
    }
}
