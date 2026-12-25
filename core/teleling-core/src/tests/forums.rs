// SPDX-License-Identifier: GPL-3.0-or-later
//! Topics of forums.

use super::*;
use crate::mirror::{Effect, Mirror};
use crate::thread::Thread;

const FORUM: &str = "-1000000002100";

/// The topic of the sample forum with this name.
fn topic(rig: &Rig, name: &str) -> Value {
    let topics = rig.query(json!({"q": "topics", "thread": FORUM}));
    list(&topics).iter().find(|t| t["title"] == name).cloned().unwrap_or_default()
}

fn id_of(rig: &Rig, name: &str) -> String {
    text(&topic(rig, name)["id"]).to_owned()
}

#[test]
fn list_of_topics() {
    let mut rig = connected();
    assert!(!list(&rig.query(json!({"q": "threads", "archived": false}))).iter().any(|t| t["forum"] == true), "not on the first page");
    rig.ok(json!({"cmd": "threads_load", "archived": false, "limit": 50}));
    let group = rig.thread(FORUM);
    assert_eq!((&group["forum"], &group["can_send"], &group["can"]["image"]), (&json!(true), &json!(false), &json!(false)));
    assert_eq!((&group["parent"], &group["topic"], &group["unread"]), (&json!(""), &Value::Null, &json!(2)));
    assert_eq!(rig.query(json!({"q": "topics", "thread": FORUM})), json!([]));
    // Page by page
    let first = rig.ok(json!({"cmd": "topics_load", "thread": FORUM, "limit": 2}));
    assert_eq!(first, json!({"count": 2, "end": false}));
    let titles = |rig: &Rig| -> Vec<String> {
        list(&rig.query(json!({"q": "topics", "thread": FORUM}))).iter().map(|t| text(&t["title"]).to_owned()).collect()
    };
    assert_eq!(titles(&rig), ["Announcements", "Help"]);
    assert_eq!(rig.ok(json!({"cmd": "topics_load", "thread": FORUM}))["count"], 3);
    assert_eq!(rig.ok(json!({"cmd": "topics_load", "thread": FORUM})), json!({"count": 0, "end": true}));
    assert_eq!(titles(&rig), ["Announcements", "Help", "General", "Off-topic", "Hardware"]);
    assert_eq!(rig.ok(json!({"cmd": "topics_load", "thread": FORUM, "limit": 1, "restart": true}))["count"], 1);

    let help = topic(&rig, "Help");
    assert_eq!((&help["kind"], &help["parent"], &help["listed"]), (&json!("group"), &json!(FORUM), &json!(false)));
    assert_eq!((&help["unread"], &help["unread_mentions"], &help["forum"]), (&json!(2), &json!(1), &json!(false)));
    assert_eq!(help["topic"], json!({"color": "#ff93b2", "emoji": "", "general": false, "closed": false, "hidden": false}));
    assert_eq!(help["last_snippet"], "@alexberg do you know?");
    assert_eq!(rig.thread(text(&help["id"])), help);
    let news = topic(&rig, "Announcements");
    assert_eq!((&news["pinned"], &news["topic"]["closed"], &news["can_send"]), (&json!(true), &json!(true), &json!(false)));
    assert_eq!(topic(&rig, "Off-topic")["muted_until"], -1);
    assert_eq!((&topic(&rig, "General")["topic"]["general"], id_of(&rig, "General")), (&json!(true), format!("{FORUM}:1")));

    assert_eq!(rig.error(json!({"cmd": "topics_load", "thread": MIA})), "not_supported");
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(rig.error(json!({"cmd": "topics_load", "thread": FORUM})), "offline");
}

// ------------------------------------------------------------------------------------- the mirror on its own

const CHAT: i64 = -1_000_000_000_007;

fn message(id: i64, topic: i64) -> Value {
    json!({"@type": "message", "id": id << 20, "chat_id": CHAT, "date": id, "is_outgoing": false,
        "topic_id": {"@type": "messageTopicForum", "forum_topic_id": topic}, "sender_id": {"@type": "messageSenderUser", "user_id": 5},
        "content": {"@type": "messageText", "text": {"text": "x"}}})
}

fn group(forum: bool) -> Value {
    json!({"@type": "updateSupergroup", "supergroup": {"@type": "supergroup", "id": 7, "is_forum": forum,
        "status": {"@type": "chatMemberStatusMember"}}})
}

fn forum_topic(id: i64, last: i64, unread: i64) -> Value {
    json!({"@type": "forumTopic", "info": {"forum_topic_id": id, "chat_id": CHAT, "name": format!("Topic {id}")},
        "last_message": message(last, id), "unread_count": unread, "last_read_inbox_message_id": (last - unread) << 20,
        "notification_settings": {"use_default_mute_for": true}})
}

fn forum() -> Mirror {
    let mut m = Mirror::default();
    m.caught_up = true;
    m.apply(&group(true));
    m.apply(&json!({"@type": "updateNewChat", "chat": {"id": CHAT, "title": "Forum",
        "type": {"@type": "chatTypeSupergroup", "supergroup_id": 7}, "last_message": message(20, 2)}}));
    m.set_topic(CHAT, &forum_topic(2, 20, 0));
    m.set_topic(CHAT, &forum_topic(3, 19, 1));
    m
}

const TWO: Thread = Thread { chat: CHAT, topic: 2 };
const THREE: Thread = Thread { chat: CHAT, topic: 3 };

fn new(m: &mut Mirror, message: Value) -> Vec<Effect> {
    m.apply(&json!({"@type": "updateNewMessage", "message": message}))
}

fn emitted<'a>(effects: &'a [Effect], event: &str) -> Vec<&'a Value> {
    effects.iter().filter_map(|e| if let Effect::Emit(name, v) = e { (*name == event).then_some(v) } else { None }).collect()
}

fn unread(m: &Mirror, t: Thread) -> i64 {
    int(&m.state(t)["unread_count"])
}

#[test]
fn messages_belong_to_their_topic() {
    let mut m = forum();
    let effects = new(&mut m, message(21, 3));
    assert_eq!(emitted(&effects, "message_new")[0]["message"]["thread"], THREE.to_string());
    assert_eq!((unread(&m, TWO), unread(&m, THREE)), (0, 2));
    assert_eq!(int(&m.state(THREE)["last_message"]["id"]), 21 << 20);
    // Without a topic: the general one.
    let mut general = message(22, 1);
    general.as_object_mut().unwrap().remove("topic_id");
    let effects = new(&mut m, general);
    assert_eq!(emitted(&effects, "message_new")[0]["message"]["thread"], format!("{CHAT}:1"));
    // A name alone is enough to show it.
    assert_eq!(list(&m.topics_json(CHAT)).len(), 2);
    m.apply(&json!({"@type": "updateForumTopicInfo", "info": {"chat_id": CHAT, "forum_topic_id": 1, "name": "General", "is_general": true}}));
    assert_eq!(list(&m.topics_json(CHAT)).len(), 3);
}

#[test]
fn reading_a_topic() {
    let mut m = forum();
    m.show(THREE, true);
    m.merge_newest(THREE, &[message(19, 3), message(18, 3), message(10, 3)]);
    new(&mut m, message(21, 3));
    new(&mut m, message(22, 3));
    assert_eq!(unread(&m, THREE), 3);
    let read = |m: &mut Mirror, id: i64| m.apply(&json!({"@type": "updateForumTopic", "chat_id": CHAT, "forum_topic_id": 3,
        "last_read_inbox_message_id": id << 20, "notification_settings": {"use_default_mute_for": true}}));
    // Counted from the messages; the topic was notified, and not all of it is read.
    let effects = read(&mut m, 21);
    assert_eq!(unread(&m, THREE), 1);
    assert!(!effects.contains(&Effect::NotifyClear(THREE)));
    let effects = read(&mut m, 22);
    assert_eq!(unread(&m, THREE), 0);
    assert!(effects.contains(&Effect::NotifyClear(THREE)));
    assert!(m.stale_topics(CHAT).is_empty());
    // Without the messages the number is not known: asked for as long as somebody looks.
    m.show(THREE, false);
    m.set_topic(CHAT, &forum_topic(2, 30, 9));
    let update = json!({"@type": "updateForumTopic", "chat_id": CHAT, "forum_topic_id": 2, "last_read_inbox_message_id": 25 << 20});
    assert!(!m.apply(&update).contains(&Effect::RefreshTopics(CHAT)));
    assert!(m.show(CHAT.into(), true).contains(&Effect::RefreshTopics(CHAT)));
    assert_eq!(m.stale_topics(CHAT), [2]);
}

#[test]
fn deleting_in_several_topics() {
    let mut m = forum();
    m.merge_newest(TWO, &[message(20, 2), message(17, 2)]);
    m.merge_newest(THREE, &[message(19, 3), message(18, 3)]);
    let effects = m.apply(&json!({"@type": "updateDeleteMessages", "chat_id": CHAT, "message_ids": [17 << 20, 19 << 20, 99 << 20]}));
    assert_eq!(emitted(&effects, "message_removed"), [
        &json!({"thread": TWO.to_string(), "ids": [17 << 20]}), &json!({"thread": THREE.to_string(), "ids": [19 << 20]})]);
    assert_eq!((unread(&m, THREE), int(&m.state(THREE)["last_message"]["id"])), (0, 18 << 20));
    // The message that made the topic goes with it.
    let effects = m.apply(&json!({"@type": "updateDeleteMessages", "chat_id": CHAT, "message_ids": [3 << 20]}));
    assert!(effects.contains(&Effect::ThreadGone(THREE)));
    assert_eq!(list(&m.topics_json(CHAT)).len(), 1);
}

#[test]
fn gap_in_a_forum() {
    let mut m = forum();
    m.merge_newest(TWO, &[message(20, 2)]);
    m.show(THREE, true);
    m.merge_newest(THREE, &[message(19, 3)]);
    let last = |id: i64, topic: i64| json!({"@type": "updateChatLastMessage", "chat_id": CHAT, "last_message": message(id, topic), "positions": []});
    // Announced before: nothing is missing.
    new(&mut m, message(21, 3));
    assert!(emitted(&m.apply(&last(21, 3)), "history_reset").is_empty());
    let effects = m.apply(&last(25, 4));
    assert!(effects.contains(&Effect::Reload(THREE)) && effects.contains(&Effect::RefreshTopics(CHAT)));
    assert_eq!(emitted(&effects, "history_reset"), [&json!({"thread": TWO.to_string()})]);
    assert!(m.window(TWO).is_none() && m.window(THREE).is_some());
    assert_eq!(m.stale_topics(CHAT), [2, 3]);
}

#[test]
fn becoming_a_forum_and_back() {
    let mut m = forum();
    new(&mut m, message(21, 3));
    let effects = m.apply(&group(false));
    assert!(effects.contains(&Effect::ThreadGone(TWO)) && effects.contains(&Effect::NotifyClear(THREE)));
    assert_eq!(emitted(&effects, "history_reset"), [&json!({"thread": CHAT.to_string()})]);
    assert_eq!(m.topics_json(CHAT), json!([]));
    // Late answers do not bring them back.
    assert!(m.set_topic(CHAT, &forum_topic(3, 21, 0)).is_empty());
    assert!(m.merge_newest(THREE, &[message(21, 3)]).is_empty());
    let effects = new(&mut m, message(22, 3));
    assert_eq!(emitted(&effects, "message_new")[0]["message"]["thread"], CHAT.to_string());
    m.merge_newest(CHAT.into(), &[message(22, 3)]);
    let effects = m.apply(&group(true));
    assert!(m.window(CHAT.into()).is_none() && !emitted(&effects, "history_reset").is_empty());
}

#[test]
fn deleted_topics_leave_the_list() {
    let mut m = forum();
    let page = |topics: Value| json!({"@type": "forumTopics", "topics": topics, "next_offset_forum_topic_id": 2});
    let (count, end, _) = m.add_topics(CHAT, &page(json!([forum_topic(2, 20, 0)])), true);
    assert_eq!((count, end), (1, false));
    // Loaded in another way meanwhile: that one stays.
    m.set_topic(CHAT, &forum_topic(9, 23, 0));
    let (count, end, effects) = m.add_topics(CHAT, &page(json!([])), false);
    assert_eq!((count, end), (0, true));
    assert_eq!(effects, [Effect::ThreadGone(THREE)]);
}
