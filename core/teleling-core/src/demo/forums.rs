// SPDX-License-Identifier: GPL-3.0-or-later
//! Forums of the sample account. Like TDLib, changes of a topic are only reported once it was asked for.

use std::collections::BTreeMap;

use serde_json::{json, Value};

use super::fixtures::{LENA, MIA, ROBERT};
use super::world::{formatted, marked, member, now, status, text_content, user_sender, Chat, World, ME};
use super::{fail, ok, Answer, Server};
use crate::json::{flag, int, kind, set};

pub const REQUESTS: &[&str] = &["getForumTopics", "getForumTopic", "getForumTopicHistory", "setForumTopicNotificationSettings",
    "toggleForumTopicIsPinned"];

pub const FORUM: i64 = -1_000_000_002_100;
/// Id of the topic for everything without one.
const GENERAL: i64 = 1;
/// Older than every other chat of the sample account, so that it is not on the first page of the list.
const LONG_AGO: i64 = 75_000;

pub struct Topic {
    /// `forumTopic` without the last message and the order.
    pub raw: Value,
    /// It was asked for.
    pub loaded: bool,
}

/// The topic of a message, 0 without one.
pub fn topic_of(m: &Value) -> i64 {
    int(&m["topic_id"]["forum_topic_id"])
}

pub fn topic_id(topic: i64) -> Value {
    json!({"@type": "messageTopicForum", "forum_topic_id": topic})
}

fn icon(color: i64) -> Value {
    json!({"@type": "forumTopicIcon", "color": color, "custom_emoji_id": "0"})
}

fn topic(chat: i64, id: i64, name: &str, color: i64) -> Topic {
    let info = json!({"@type": "forumTopicInfo", "chat_id": chat, "forum_topic_id": id, "name": name, "icon": icon(color),
        "creation_date": now() - 80_000 * 60, "creator_id": user_sender(LENA), "is_general": id == GENERAL, "is_outgoing": false,
        "is_closed": false, "is_hidden": false, "is_name_implicit": false});
    let raw = json!({"@type": "forumTopic", "info": info, "is_pinned": false, "unread_count": 0, "last_read_inbox_message_id": 0,
        "last_read_outbox_message_id": 0, "unread_mention_count": 0, "unread_reaction_count": 0, "unread_poll_vote_count": 0,
        "notification_settings": {"@type": "chatNotificationSettings", "use_default_mute_for": true, "mute_for": 0,
            "use_default_disable_mention_notifications": true}});
    Topic { raw, loaded: false }
}

impl Chat {
    fn last_in(&self, topic: i64) -> Option<&Value> {
        self.messages.values().rev().find(|m| topic_of(m) == topic)
    }

    /// Counts what is unread by topic. Like at Telegram the group has a number of its own, of everything since it was
    /// read as a whole; reading topics does not change it.
    pub fn count_topics(&mut self) {
        let mut mentions = 0;
        for (id, t) in &mut self.topics {
            let read = int(&t.raw["last_read_inbox_message_id"]);
            let new: Vec<&Value> = self.messages.range(read + 1..).map(|(_, m)| m).filter(|m| topic_of(m) == *id).collect();
            let count = new.iter().filter(|m| !flag(&m["is_outgoing"])).count();
            let mentioned = self.messages.values().filter(|m| topic_of(m) == *id && flag(&m["contains_unread_mention"])).count();
            t.raw["unread_count"] = json!(count);
            t.raw["unread_mention_count"] = json!(mentioned);
            mentions += mentioned;
        }
        let read = int(&self.raw["last_read_inbox_message_id"]);
        let unread = self.messages.range(read + 1..).filter(|(_, m)| !flag(&m["is_outgoing"])).count();
        self.raw["unread_count"] = json!(unread);
        self.raw["unread_mention_count"] = json!(mentions);
    }
}

pub fn fill(w: &mut World) {
    let members = vec![member(LENA, "owner"), member(MIA, "member"), member(ROBERT, "member"), member(ME, "member")];
    w.supergroup(2100, false, "Tuxling Forum", "tuxling_forum", "Everything about Tuxling, by topic.", 340, "member", members, Value::Null);
    if let Some(g) = w.groups.get_mut(&FORUM) {
        g.value["is_forum"] = json!(true);
    }
    if let Some(c) = w.chats.get_mut(&FORUM) {
        c.topics.insert(GENERAL, topic(FORUM, GENERAL, "General", 0x6f_b9f0));
    }
    // As in real groups: the first message, whose id is that of the general topic.
    let created = w.say(FORUM, LENA, 80_001, json!({"@type": "messageSupergroupChatCreate", "title": "Tuxling Forum"}));
    w.change(FORUM, created, |m| m["topic_id"] = topic_id(GENERAL));
    let mut topics = BTreeMap::new();
    for (name, color) in [("Announcements", 0xff_d67e), ("Hardware", 0xcb_86db), ("Off-topic", 0x8e_ee98), ("Help", 0xff_93b2)] {
        let root = w.say(FORUM, LENA, 80_000, json!({"@type": "messageForumTopicCreated", "name": name, "is_name_implicit": false,
            "icon": icon(color)}));
        let id = root >> 20;
        w.change(FORUM, root, |m| m["topic_id"] = topic_id(id));
        if let Some(c) = w.chats.get_mut(&FORUM) {
            c.topics.insert(id, topic(FORUM, id, name, color));
        }
        topics.insert(name, id);
    }
    let mut add = |topic: i64, sender: i64, ago: i64, content: Value| {
        let id = w.say(FORUM, sender, LONG_AGO + ago, content);
        w.change(FORUM, id, |m| m["topic_id"] = topic_id(topic));
        id
    };
    let (news, hardware, fun, help) = (topics["Announcements"], topics["Hardware"], topics["Off-topic"], topics["Help"]);
    let edited = |name: &str| json!({"@type": "messageForumTopicEdited", "name": name, "edit_icon_custom_emoji_id": name.is_empty(),
        "icon_custom_emoji_id": "0"});
    let closed = |is: bool| json!({"@type": "messageForumTopicIsClosedToggled", "is_closed": is});
    let hidden = |is: bool| json!({"@type": "messageForumTopicIsHiddenToggled", "is_hidden": is});
    for (topic, content) in [(fun, edited("Off-topic: music")), (fun, edited("")), (fun, edited("Off-topic")), (news, closed(true)),
        (help, closed(true)), (help, closed(false)), (GENERAL, hidden(true)), (GENERAL, hidden(false))]
    {
        add(topic, LENA, 1000, content);
    }
    let mut say = |topic: i64, sender: i64, ago: i64, text: Value| add(topic, sender, ago, text_content(text));
    say(news, LENA, 900, formatted("Version 1.0 is out. Thanks to everybody who tested it!"));
    let lines = ["Which phone do you use?", "One with a good battery.", "The camera works by now.", "Mine gets warm while charging.",
        "Have you tried another cable?", "Yes, much better.", "Does the compass work?"];
    let who = [MIA, LENA, ROBERT, ME, 1100, 1105];
    for i in 0..120 {
        say(hardware, who[i % who.len()], 800 - i as i64 * 5, formatted(lines[i % lines.len()]));
    }
    say(fun, ROBERT, 150, formatted("What are you listening to?"));
    say(GENERAL, MIA, 120, formatted("Hello everyone!"));
    let mut read = say(GENERAL, ME, 110, formatted("Hello Mia!"));
    let question = say(help, MIA, 60, formatted("How do I change the ringtone?"));
    let mention = json!({"@type": "textEntityTypeMention"});
    let asked = say(help, ROBERT, 50, marked("@alexberg do you know?", "@alexberg", mention));
    w.change(FORUM, asked, |m| m["contains_unread_mention"] = json!(true));
    let Some(c) = w.chats.get_mut(&FORUM) else { return };
    for (id, t) in &mut c.topics {
        if *id == help {
            read = question - 1;
        }
        t.raw["last_read_inbox_message_id"] = json!(read);
        t.raw["last_read_outbox_message_id"] = json!(read);
    }
    if let Some(t) = c.topics.get_mut(&news) {
        t.raw["is_pinned"] = json!(true);
        t.raw["info"]["is_closed"] = json!(true);
    }
    if let Some(t) = c.topics.get_mut(&fun) {
        t.raw["notification_settings"]["use_default_mute_for"] = json!(false);
        t.raw["notification_settings"]["mute_for"] = json!(i32::MAX);
    }
    c.raw["last_read_inbox_message_id"] = json!(question - 1);
    if let Some(t) = c.topics.get_mut(&fun) {
        // Never opened.
        t.raw["last_read_inbox_message_id"] = json!(0);
    }
    c.count_topics();
}

impl Server {
    pub fn is_forum(&self, chat: i64) -> bool {
        self.w.groups.get(&chat).is_some_and(|g| flag(&g.value["is_forum"]))
    }

    /// Whether something may be written there.
    pub fn is_closed(&self, chat: i64, topic: i64) -> bool {
        self.is_forum(chat) && self.w.chats[&chat].topics.get(&topic).is_some_and(|t| flag(&t.raw["info"]["is_closed"]))
    }

    /// The topic a message of a chat belongs to: null outside of forums, else the general one unless another is named.
    pub fn topic_for(&self, chat: i64, topic: i64) -> Value {
        match topic {
            _ if !self.is_forum(chat) => Value::Null,
            0 => topic_id(GENERAL),
            topic => topic_id(topic),
        }
    }

    fn topic_value(&mut self, chat: i64, id: i64) -> Option<Value> {
        let c = self.w.chats.get_mut(&chat)?;
        let last = c.last_in(id).map(|m| int(&m["id"]));
        let t = c.topics.get_mut(&id)?;
        let new = !std::mem::replace(&mut t.loaded, true);
        let mut v = t.raw.clone();
        if int(&v["last_read_inbox_message_id"]) == 0 {
            // Telegram does not count what was never read.
            v["unread_count"] = json!(0);
        }
        if let Some(m) = last.and_then(|last| self.w.message_value(chat, last)) {
            v["order"] = json!(((int(&m["date"]) << 32) + (int(&m["id"]) >> 20)).to_string());
            v["last_message"] = m;
        }
        if new {
            self.emit(json!({"@type": "updateForumTopicInfo", "info": v["info"]}));
        }
        Some(v)
    }

    /// Reports the read state and settings of a topic.
    pub fn show_topic(&mut self, chat: i64, id: i64) {
        let Some(t) = self.w.chats.get(&chat).and_then(|c| c.topics.get(&id)).filter(|t| t.loaded) else { return };
        let mut u = json!({"@type": "updateForumTopic", "chat_id": chat, "forum_topic_id": id});
        for field in ["is_pinned", "last_read_inbox_message_id", "last_read_outbox_message_id", "unread_mention_count",
            "unread_reaction_count", "unread_poll_vote_count", "notification_settings", "draft_message"]
        {
            if !t.raw[field].is_null() {
                u[field] = t.raw[field].clone();
            }
        }
        self.emit(u);
    }

    pub fn change_topic(&mut self, chat: i64, id: i64, field: &str, value: Value) {
        if let Some(t) = self.w.chats.get_mut(&chat).and_then(|c| c.topics.get_mut(&id)) {
            set(&mut t.raw, field, value);
        }
        self.show_topic(chat, id);
    }

    /// `messageSourceForumTopicHistory`; false when TDLib would ignore it.
    pub fn view_topic(&mut self, chat: i64, seen: &[i64]) -> bool {
        let last = seen.iter().max().copied().unwrap_or(0);
        let Some(c) = self.w.chats.get_mut(&chat) else { return false };
        let Some(id) = c.messages.get(&last).map(topic_of) else { return false };
        let Some(t) = c.topics.get_mut(&id).filter(|t| t.loaded) else { return false };
        if last > int(&t.raw["last_read_inbox_message_id"]) {
            t.raw["last_read_inbox_message_id"] = json!(last);
            c.count_topics();
            self.show_topic(chat, id);
        }
        true
    }

    pub fn perform_forums(&mut self, chat: i64, r: &Value) -> Answer {
        if !self.is_forum(chat) {
            return fail(400, "The chat is not a forum");
        }
        let id = int(&r["forum_topic_id"]);
        match kind(r) {
            "getForumTopics" => return Ok(self.topics_page(chat, r)),
            _ if !self.w.chats[&chat].topics.contains_key(&id) => return fail(404, "Not Found"),
            "getForumTopic" => return Ok(self.topic_value(chat, id).unwrap_or_default()),
            "getForumTopicHistory" => {
                let from = match int(&r["from_message_id"]) {
                    0 => i64::MAX,
                    id => id,
                };
                let limit = int(&r["limit"]).clamp(1, 50) as usize;
                let all = self.w.chats[&chat].messages.range(..from).rev().filter(|(_, m)| topic_of(m) == id);
                let found: Vec<i64> = all.take(limit).map(|(id, _)| *id).collect();
                let found: Vec<Value> = found.into_iter().filter_map(|id| self.w.message_value(chat, id)).collect();
                return Ok(json!({"@type": "messages", "total_count": found.len(), "messages": found}));
            }
            "toggleForumTopicIsPinned" => {
                let g = &self.w.groups[&chat].value["status"];
                if kind(g) != "chatMemberStatusCreator" && !flag(&g["rights"]["can_manage_topics"]) {
                    return fail(400, "Not enough rights to pin or unpin the topic");
                }
                self.change_topic(chat, id, "is_pinned", r["is_pinned"].clone());
            }
            _ if !self.w.chats[&chat].topics[&id].loaded => return fail(400, "Unknown forum topic identifier specified"),
            _ => self.change_topic(chat, id, "notification_settings", r["notification_settings"].clone()),
        }
        Ok(ok())
    }

    fn topics_page(&mut self, chat: i64, r: &Value) -> Value {
        let c = &self.w.chats[&chat];
        let place = |id: i64, t: &Topic| (flag(&t.raw["is_pinned"]), c.last_in(id).map_or(0, |m| int(&m["id"])), id);
        let mut all: Vec<_> = c.topics.iter().map(|(id, t)| place(*id, t)).collect();
        all.sort_unstable_by(|a, b| b.cmp(a));
        let after = int(&r["offset_forum_topic_id"]);
        let start = all.iter().position(|(_, _, id)| *id == after).map_or(0, |i| i + 1);
        let page: Vec<i64> = all[start..].iter().take(int(&r["limit"]).clamp(1, 100) as usize).map(|(_, _, id)| *id).collect();
        let topics: Vec<Value> = page.into_iter().filter_map(|id| self.topic_value(chat, id)).collect();
        let last = topics.last().cloned().unwrap_or_default();
        json!({"@type": "forumTopics", "total_count": all.len(), "next_offset_date": int(&last["last_message"]["date"]),
            "next_offset_message_id": int(&last["last_message"]["id"]), "next_offset_forum_topic_id": int(&last["info"]["forum_topic_id"]),
            "topics": topics})
    }

    /// Turns a group into a forum or back. Everything said so far is in the general topic then. `admin`: whether
    /// the user may manage the topics from now on.
    pub fn set_forum(&mut self, chat: i64, on: bool, admin: Option<bool>) {
        let Some(g) = self.w.groups.get_mut(&chat).filter(|g| kind(&g.value) == "supergroup") else { return };
        let toggled = flag(&g.value["is_forum"]) != on;
        g.value["is_forum"] = json!(on);
        if let Some(admin) = admin {
            g.value["status"] = status(if admin { "admin" } else { "member" });
            if admin {
                g.value["status"]["rights"]["can_manage_topics"] = json!(true);
            }
        }
        if let Some(c) = self.w.chats.get_mut(&chat).filter(|_| toggled) {
            c.topics.values_mut().for_each(|t| t.loaded = false);
            if on && c.topics.is_empty() {
                let mut general = topic(chat, GENERAL, "General", 0x6f_b9f0);
                for field in ["last_read_inbox_message_id", "last_read_outbox_message_id"] {
                    general.raw[field] = c.raw[field].clone();
                }
                c.topics.insert(GENERAL, general);
                c.messages.values_mut().for_each(|m| m["topic_id"] = topic_id(GENERAL));
            }
        }
        self.show_group(chat);
    }
}
