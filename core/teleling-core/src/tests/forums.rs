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

/// Connected and with the sample forum in the list, all of its topics loaded.
fn with_topics() -> Rig {
    let mut rig = with_forum();
    while rig.ok(json!({"cmd": "topics_load", "thread": FORUM}))["end"] != true {}
    rig
}

fn with_forum() -> Rig {
    let mut rig = connected();
    rig.ok(json!({"cmd": "threads_load", "archived": false, "limit": 50}));
    rig
}

/// Requests of one kind so far.
fn asked(rig: &Rig, name: &str) -> Vec<Value> {
    rig.requests.lock().unwrap().iter().filter(|r| kind(r) == name).cloned().collect()
}

/// Somebody writes something, and the core has got it.
fn write(rig: &mut Rig, thread: &str, words: &str) {
    rig.ok(json!({"cmd": "demo", "action": "incoming", "thread": thread, "from": 1002, "text": words}));
    rig.wait("message", |e| e["ev"] == "message_new" && e["message"]["body"] == words);
}

/// Part of the session that is compared with the interface of TDLib.
pub fn everything(rig: &mut Rig) {
    rig.ok(json!({"cmd": "threads_load", "archived": false, "limit": 50}));
    rig.ok(json!({"cmd": "topics_load", "thread": FORUM}));
    let hardware = id_of(rig, "Hardware");
    rig.ok(json!({"cmd": "demo", "action": "forum", "thread": FORUM, "on": true, "admin": true}));
    rig.wait("admin", |e| e["ev"] == "thread_updated" && e["thread"]["title"] == "Announcements" && e["thread"]["can_send"] == true);
    rig.ok(json!({"cmd": "thread_open", "thread": hardware}));
    rig.ok(json!({"cmd": "history_load", "thread": hardware, "limit": 30}));
    rig.ok(json!({"cmd": "typing", "thread": hardware, "started": true}));
    let sent = rig.send(json!({"cmd": "send", "thread": hardware, "body": "Mine is slow"}));
    rig.ok(json!({"cmd": "forward", "thread": hardware, "ids": [sent], "to": id_of(rig, "General")}));
    rig.ok(json!({"cmd": "set_draft", "thread": hardware, "text": "And"}));
    assert_eq!(rig.thread(&hardware)["draft"], "And");
    rig.ok(json!({"cmd": "thread_mute", "thread": hardware, "until": -1}));
    assert_eq!(rig.thread(&hardware)["muted_until"], -1);
    rig.ok(json!({"cmd": "thread_pin", "thread": hardware, "pinned": true}));
    assert_eq!(rig.thread(&hardware)["pinned"], true);
    rig.ok(json!({"cmd": "mark_read", "thread": hardware}));
    rig.ok(json!({"cmd": "mark_read", "thread": FORUM}));
    rig.ok(json!({"cmd": "search", "thread": hardware, "text": "battery"}));
    rig.ok(json!({"cmd": "thread_close", "thread": hardware}));
}

#[test]
fn all_commands_for_topics() {
    everything(&mut connected());
}

#[test]
fn who_takes_what() {
    let mut rig = with_topics();
    let hardware = id_of(&rig, "Hardware");
    for cmd in ["send", "history_load", "set_draft", "typing", "keyboard_press"] {
        assert_eq!(rig.error(json!({"cmd": cmd, "thread": FORUM, "body": "x", "text": "x"})), "not_supported", "{cmd}");
    }
    let to_group = json!({"cmd": "forward", "thread": MIA, "ids": [1 << 20], "to": FORUM});
    assert_eq!(rig.error(to_group), "not_supported");
    for cmd in ["thread_archive", "thread_delete", "thread_join", "group_load", "block", "topics_load", "bot_load",
        "ads_load"]
    {
        assert_eq!(rig.error(json!({"cmd": cmd, "thread": hardware})), "not_supported", "{cmd}");
    }
    // Neither a topic of a group without topics nor an identifier that makes no sense; nothing falls back to the chat.
    for wrong in [format!("{HIKERS}:1"), format!("{MIA}:1"), format!("{FORUM}:x"), format!("{FORUM}:0"), format!("{FORUM}:")] {
        for cmd in ["thread_open", "send", "mark_read", "thread_delete", "search", "thread_mute"] {
            assert_eq!(rig.error(json!({"cmd": cmd, "thread": wrong, "body": "x", "text": "x"})), "not_found", "{cmd} {wrong}");
        }
    }
    // A topic that does not exist
    for cmd in ["thread_open", "history_load", "mark_read", "thread_mute"] {
        assert_eq!(rig.error(json!({"cmd": cmd, "thread": format!("{FORUM}:999")})), "not_found", "{cmd}");
    }
    assert_eq!(rig.error(json!({"cmd": "thread_pin", "thread": hardware, "pinned": true})), "forbidden");
    assert!(asked(&rig, "toggleForumTopicIsPinned").is_empty());
    rig.ok(json!({"cmd": "group_load", "thread": FORUM}));
}

#[test]
fn writing_in_a_topic() {
    let mut rig = with_topics();
    let (hardware, news) = (id_of(&rig, "Hardware"), id_of(&rig, "Announcements"));
    let first = int(&rig.ok(json!({"cmd": "send", "thread": hardware, "body": "One"}))["ids"][0]);
    let sent = rig.wait("sent", |e| e["ev"] == "message_id_changed" && int(&e["old_id"]) == first);
    assert_eq!((text(&sent["thread"]), text(&sent["message"]["thread"])), (hardware.as_str(), hardware.as_str()));
    assert_eq!(rig.thread(&hardware)["last_snippet"], "One");
    assert_eq!((&rig.thread(&hardware)["unread"], text(&topic(&rig, "Help")["last_snippet"])), (&json!(0), "@alexberg do you know?"));
    assert_eq!(rig.error(json!({"cmd": "send", "thread": news, "body": "x"})), "forbidden");
    assert_eq!(rig.error(json!({"cmd": "forward", "thread": hardware, "ids": [sent["message"]["id"]], "to": news})), "forbidden");
    let copy = int(&rig.ok(json!({"cmd": "forward", "thread": hardware, "ids": [sent["message"]["id"]], "to": id_of(&rig, "Help")}))["ids"][0]);
    let copy = rig.wait("copy", |e| e["ev"] == "message_id_changed" && int(&e["old_id"]) == copy);
    assert_eq!(copy["thread"], id_of(&rig, "Help"));
    // Scheduled ones are told apart, too.
    let at = crate::json::now_ms() + 3_600_000;
    rig.ok(json!({"cmd": "send", "thread": hardware, "body": "Later", "send_at": at}));
    rig.wait("scheduled", |e| e["ev"] == "scheduled_changed" && e["thread"] == hardware.as_str());
    let of = |rig: &mut Rig, thread: &str| list(&rig.ok(json!({"cmd": "scheduled_load", "thread": thread}))["messages"]).len();
    let help = id_of(&rig, "Help");
    assert_eq!((of(&mut rig, &hardware), of(&mut rig, &help), of(&mut rig, FORUM)), (1, 0, 1));
    assert_eq!((&rig.thread(&hardware)["scheduled"], &topic(&rig, "Help")["scheduled"]), (&json!(true), &json!(false)));
}

#[test]
fn history_of_a_topic() {
    let mut rig = with_topics();
    let hardware = id_of(&rig, "Hardware");
    rig.ok(json!({"cmd": "thread_open", "thread": hardware}));
    assert_eq!(rig.ok(json!({"cmd": "history_load", "thread": hardware, "limit": 40})), json!({"count": 40, "end": false}));
    let before = int(&rig.messages(&hardware)[0]["id"]);
    let r = rig.ok(json!({"cmd": "history_load", "thread": hardware, "before_id": before, "limit": 100}));
    // 120 and the one that made the topic; TDLib is asked for one more than wanted, so 41 were there.
    assert_eq!(r, json!({"count": 80, "end": true}));
    let all = rig.messages(&hardware);
    assert!(all.len() == 121 && sorted(&all) && all.iter().all(|m| m["thread"] == hardware.as_str()));
    // Shut and opened as often as TDLib is told
    rig.ok(json!({"cmd": "thread_open", "thread": hardware}));
    rig.ok(json!({"cmd": "thread_close", "thread": hardware}));
    rig.ok(json!({"cmd": "thread_close", "thread": hardware}));
    assert_eq!((asked(&rig, "openChat").len(), asked(&rig, "closeChat").len()), (1, 1));
    assert_eq!(rig.messages(&hardware).len(), 30);
    rig.ok(json!({"cmd": "disconnect"}));
    rig.ok(json!({"cmd": "history_load", "thread": hardware, "limit": 20}));
    assert_eq!(rig.error(json!({"cmd": "history_load", "thread": id_of(&rig, "Help")})), "offline");
}

#[test]
fn reading_topics() {
    let mut rig = with_topics();
    let (help, general) = (id_of(&rig, "Help"), id_of(&rig, "General"));
    write(&mut rig, &general, "Good morning");
    assert_eq!((&rig.thread(&help)["unread"], &rig.thread(&general)["unread"], &rig.thread(FORUM)["unread"]),
        (&json!(2), &json!(1), &json!(2)));
    rig.ok(json!({"cmd": "mark_read", "thread": help}));
    assert_eq!((&rig.thread(&help)["unread"], &rig.thread(&general)["unread"], &rig.thread(FORUM)["unread"]),
        (&json!(0), &json!(1), &json!(1)));
    write(&mut rig, &help, "Found it");
    let before = asked(&rig, "viewMessages").len();
    rig.ok(json!({"cmd": "mark_read", "thread": FORUM}));
    for thread in [help.as_str(), &general, FORUM] {
        assert_eq!(rig.thread(thread)["unread"], 0, "{thread}");
    }
    // One topic each, and only those with something new; at last the group.
    let read = asked(&rig, "viewMessages").split_off(before);
    let sources: Vec<&str> = read.iter().map(|r| kind(&r["source"])).collect();
    assert_eq!(sources, ["messageSourceForumTopicHistory", "messageSourceForumTopicHistory", "messageSourceChatHistory"]);
    assert!( read.iter().all(|r| list(&r["message_ids"]).len() == 1), "{read:?}");
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(rig.error(json!({"cmd": "mark_read", "thread": FORUM})), "offline");
}

/// Nobody has looked at the forum: its topics are asked for because of the notification, but only once and together.
#[test]
fn notifications_of_unknown_topics() {
    let mut rig = with_forum();
    // The ids of the topics, without the core having asked for them.
    let ids: Vec<(String, String)> = {
        let other = with_topics();
        ["Hardware", "Off-topic", "Help", "General"].iter().map(|n| ((*n).to_owned(), id_of(&other, n))).collect()
    };
    let id = |name: &str| ids.iter().find(|(n, _)| n == name).unwrap().1.clone();
    for i in 0..5 {
        write(&mut rig, &id("Hardware"), &format!("Message {i}"));
        write(&mut rig, &id("Off-topic"), &format!("Joke {i}"));
    }
    // Before the device may sleep again
    rig.ok(json!({"cmd": "keepalive"}));
    let notes: Vec<Value> = rig.seen.iter().filter(|e| e["ev"] == "notify").cloned().collect();
    let bodies: Vec<&str> = notes.iter().map(|n| text(&n["body"])).collect();
    assert_eq!(bodies, ["Message 0", "Message 1", "Message 2", "Message 3", "Message 4"], "Off-topic is muted");
    assert_eq!((text(&notes[0]["title"]), text(&notes[0]["topic"]), text(&notes[0]["thread"])),
        ("Tuxling Forum", "Hardware", id("Hardware").as_str()));
    assert_eq!((asked(&rig, "getForumTopic").len(), asked(&rig, "getForumTopics").len()), (2, 0));
    // Known now; the background asks for nothing else.
    write(&mut rig, &id("Hardware"), "Again");
    rig.wait("notify", |e| e["ev"] == "notify" && e["body"] == "Again");
    rig.settle(400);
    assert_eq!((asked(&rig, "getForumTopic").len(), asked(&rig, "getForumTopics").len()), (2, 0));
    rig.ok(json!({"cmd": "mark_read", "thread": id("Hardware")}));
    rig.wait("clear", |e| e["ev"] == "notify_clear" && e["thread"] == id("Hardware").as_str());
}

#[test]
fn what_happened_to_topics() {
    let mut rig = with_topics();
    let mut told = |name: &str| {
        let thread = id_of(&rig, name);
        rig.ok(json!({"cmd": "history_load", "thread": thread, "limit": 50}));
        let system = rig.messages(&thread).into_iter().filter(|m| m["kind"] == "system");
        system.map(|m| text(&m["body"]).to_owned()).collect::<Vec<_>>()
    };
    assert_eq!(told("Off-topic"), ["topic_created:Off-topic", "topic_edited:Off-topic: music", "topic_edited:", "topic_edited:Off-topic"]);
    assert_eq!(told("Announcements"), ["topic_created:Announcements", "topic_closed"]);
    assert_eq!(told("Help"), ["topic_created:Help", "topic_closed", "topic_reopened"]);
    assert_eq!(told("General"), ["group_created", "topic_hidden", "topic_shown"]);
}

#[test]
fn the_right_to_manage_topics() {
    let mut rig = with_topics();
    let hardware = id_of(&rig, "Hardware");
    assert_eq!(rig.thread(FORUM)["can_manage_topics"], false);
    for may in [true, false] {
        rig.ok(json!({"cmd": "demo", "action": "forum", "thread": FORUM, "on": true, "admin": may}));
        for thread in [FORUM, &hardware] {
            rig.wait("right", |e| {
                e["ev"] == "thread_updated" && e["thread"]["id"] == thread && e["thread"]["can_manage_topics"] == may
            });
        }
        let pin = json!({"cmd": "thread_pin", "thread": hardware, "pinned": true});
        if may { drop(rig.ok(pin)) } else { assert_eq!(rig.error(pin), "forbidden") }
    }
    assert_eq!(rig.thread(HIKERS)["can_manage_topics"], false);
}

/// Only the right itself counts, not being an administrator.
#[test]
fn who_manages_topics() {
    let mut m = forum();
    let mut may = |status: Value| {
        m.apply(&json!({"@type": "updateSupergroup", "supergroup": {"id": 7, "is_forum": true, "status": status}}));
        m.query(&json!({"q": "thread", "thread": CHAT.to_string()})).unwrap()["can_manage_topics"] == true
    };
    assert!(may(json!({"@type": "chatMemberStatusCreator", "is_member": true})));
    assert!(may(json!({"@type": "chatMemberStatusAdministrator", "rights": {"can_manage_topics": true}})));
    assert!(!may(json!({"@type": "chatMemberStatusAdministrator", "rights": {"can_pin_messages": true}})));
    assert!(!may(json!({"@type": "chatMemberStatusMember"})));
}

#[test]
fn finding_topics() {
    let mut rig = with_forum();
    let found = rig.ok(json!({"cmd": "search", "thread": FORUM, "text": "ringtone"}));
    let help = text(&found["messages"][0]["thread"]).to_owned();
    // Its name comes along.
    assert_eq!(rig.thread(&help)["title"], "Help");
    let count = |rig: &mut Rig, thread: &str| {
        list(&rig.ok(json!({"cmd": "search", "thread": thread, "text": "battery", "limit": 100}))["messages"]).len()
    };
    assert_eq!((count(&mut rig, FORUM), count(&mut rig, &help)), (17, 0));
    rig.ok(json!({"cmd": "topics_load", "thread": FORUM}));
    let hardware = id_of(&rig, "Hardware");
    assert_eq!(count(&mut rig, &hardware), 17);
    let id = int(&found["messages"][0]["id"]);
    let link = rig.ok(json!({"cmd": "link_resolve", "url": format!("https://t.me/tuxling_forum/{}", id >> 20)}));
    assert_eq!((text(&link["type"]), text(&link["thread"]), int(&link["id"])), ("thread", help.as_str(), id));
}

#[test]
fn turning_a_group_into_a_forum() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "history_load", "thread": HIKERS}));
    rig.ok(json!({"cmd": "demo", "action": "forum", "thread": HIKERS, "on": true}));
    rig.wait("reset", |e| e["ev"] == "history_reset" && e["thread"] == HIKERS);
    rig.wait("forum", |e| e["ev"] == "thread_updated" && e["thread"]["forum"] == true);
    assert!(rig.messages(HIKERS).is_empty());
    assert_eq!(rig.ok(json!({"cmd": "topics_load", "thread": HIKERS}))["count"], 1);
    let general = format!("{HIKERS}:1");
    rig.ok(json!({"cmd": "thread_open", "thread": general}));
    rig.ok(json!({"cmd": "history_load", "thread": general, "limit": 10}));
    rig.ok(json!({"cmd": "demo", "action": "forum", "thread": HIKERS, "on": false}));
    rig.wait("removed", |e| e["ev"] == "thread_removed" && e["thread"] == general.as_str());
    assert_eq!(rig.error(json!({"cmd": "thread_close", "thread": general})), "not_found");
    // The core has closed it by itself.
    assert_eq!(asked(&rig, "closeChat").len(), 1);
    rig.ok(json!({"cmd": "history_load", "thread": HIKERS, "limit": 10}));
    rig.send(json!({"cmd": "send", "thread": HIKERS, "body": "Back again"}));
}

#[test]
fn list_of_topics() {
    let mut rig = connected();
    assert!(!list(&rig.query(json!({"q": "threads", "archived": false}))).iter().any(|t| t["forum"] == true), "not on the first page");
    rig.ok(json!({"cmd": "threads_load", "archived": false, "limit": 50}));
    let group = rig.thread(FORUM);
    assert_eq!((&group["forum"], &group["can_send"], &group["can"]["image"]), (&json!(true), &json!(false), &json!(false)));
    assert_eq!((&group["parent"], &group["topic"], &group["marked_unread"]), (&json!(""), &Value::Null, &json!(true)));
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

#[test]
fn notifications_that_wait() {
    let mut m = Mirror::default();
    m.caught_up = true;
    m.apply(&group(true));
    m.apply(&json!({"@type": "updateNewChat", "chat": {"id": CHAT, "title": "Forum",
        "type": {"@type": "chatTypeSupergroup", "supergroup_id": 7}}}));
    let bodies = |effects: &[Effect]| emitted(effects, "notify").iter().map(|n| int(&n["message_id"]) >> 20).collect::<Vec<_>>();
    assert!(new(&mut m, message(21, 2)).contains(&Effect::AskTopics(CHAT)));
    new(&mut m, message(22, 3));
    new(&mut m, message(23, 2));
    assert_eq!(m.ask_topics(CHAT), [2, 3]);
    // Answered for one of them; meanwhile a message is deleted and another one comes.
    m.set_topic(CHAT, &json!({"info": {"forum_topic_id": 2, "name": "Two"}, "last_read_inbox_message_id": 0}));
    m.apply(&json!({"@type": "updateDeleteMessages", "chat_id": CHAT, "message_ids": [21 << 20]}));
    let effects = new(&mut m, message(24, 2));
    assert!(bodies(&effects).is_empty(), "does not overtake");
    let effects = m.release_asked(CHAT, &[2, 3]);
    assert_eq!(bodies(&effects), [22, 23, 24]);
    assert!(!m.waits_for_topics(None));
    // Without an answer the settings of the group count, and the topic is left alone for a while.
    let effects = new(&mut m, message(25, 3));
    assert_eq!(bodies(&effects), [25]);
    assert!(!effects.contains(&Effect::AskTopics(CHAT)));
    // Deleted before it could be asked for
    new(&mut m, message(26, 9));
    assert!(m.waits_for_topics(Some(CHAT)));
    m.drop_topic(Thread { chat: CHAT, topic: 9 });
    assert!(!m.waits_for_topics(Some(CHAT)));
}

#[test]
fn a_muted_topic_is_not_asked_for() {
    let mut m = forum();
    let mut muted = forum_topic(3, 19, 0);
    muted["notification_settings"] = json!({"use_default_mute_for": false, "mute_for": i32::MAX});
    m.set_topic(CHAT, &muted);
    let past = std::time::Instant::now().checked_sub(Duration::from_secs(3600));
    for t in [TWO, THREE] {
        m.forget_when_asked(t, past);
    }
    assert!(!new(&mut m, message(30, 3)).contains(&Effect::AskTopics(CHAT)));
    assert!(new(&mut m, message(31, 2)).contains(&Effect::AskTopics(CHAT)));
}

fn never_read(id: i64, last: i64) -> Value {
    let mut raw = forum_topic(id, last, 0);
    raw["last_read_inbox_message_id"] = json!(0);
    raw
}

/// Number and mark for something unread without one.
fn shown(m: &Mirror, topic: i64) -> (i64, bool) {
    let v = crate::translate::thread(m, Thread { chat: CHAT, topic }, m.chat(CHAT).unwrap());
    (int(&v["unread"]), flag(&v["marked_unread"]))
}

fn read_group(m: &mut Mirror, id: i64, unread: i64) {
    m.apply(&json!({"@type": "updateChatReadInbox", "chat_id": CHAT, "last_read_inbox_message_id": id << 20, "unread_count": unread}));
}

/// Telegram answers 0 for a topic that was never read, whatever is in it.
#[test]
fn topics_never_read() {
    let five = Thread { chat: CHAT, topic: 5 };
    let mut m = forum();
    read_group(&mut m, 10, 12);
    // One counted as its messages came, one that was there before, and one older than what was read in the group.
    new(&mut m, message(21, 4));
    new(&mut m, message(22, 4));
    m.set_topic(CHAT, &never_read(4, 22));
    m.set_topic(CHAT, &never_read(5, 15));
    m.set_topic(CHAT, &never_read(6, 9));
    assert_eq!((shown(&m, 4), shown(&m, 5), shown(&m, 6)), ((2, false), (0, true), (0, false)));
    // Topics 3, 4 and 5; not the twelve messages Telegram names.
    assert_eq!(shown(&m, 0), (3, false));
    // Still no number after another one, but once all of them are loaded.
    new(&mut m, message(23, 5));
    assert_eq!(shown(&m, 5), (0, true));
    m.set_topic(CHAT, &never_read(5, 23));
    m.show(five, true);
    m.merge_newest(five, &[message(23, 5), message(15, 5), message(5, 5)]);
    m.window_mut(five).unwrap().complete = true;
    assert_eq!(shown(&m, 5), (2, false));
    m.apply(&json!({"@type": "updateForumTopic", "chat_id": CHAT, "forum_topic_id": 5, "last_read_inbox_message_id": 23 << 20}));
    assert_eq!((shown(&m, 5), shown(&m, 0)), ((0, false), (2, false)));
}

#[test]
fn nothing_new_by_oneself_or_the_system() {
    let mut m = forum();
    m.set_topic(CHAT, &forum_topic(3, 19, 0));
    let mut own = message(21, 4);
    own["is_outgoing"] = json!(true);
    let mut created = message(22, 5);
    created["content"] = json!({"@type": "messageForumTopicCreated", "name": "Topic 5"});
    for (id, last) in [(4, &own), (5, &created)] {
        // As it comes, as the server answers, and both.
        let mut raw = never_read(id, 0);
        raw["last_message"] = last.clone();
        m.set_topic(CHAT, &raw);
        assert_eq!((shown(&m, id), shown(&m, 0)), ((0, false), (0, false)));
        m.drop_topic(Thread { chat: CHAT, topic: id });
        new(&mut m, last.clone());
        m.set_topic(CHAT, &raw);
        assert_eq!((shown(&m, id), shown(&m, 0)), ((0, false), (0, false)));
    }
}

/// Telegram's number for the group stays when its topics are read.
#[test]
fn everything_read() {
    let answer = |topics: &[Value], total: usize| json!({"@type": "forumTopics", "total_count": total, "topics": topics});
    let mut m = forum();
    read_group(&mut m, 5, 8);
    let mut topics = [forum_topic(2, 20, 0), forum_topic(3, 19, 1)];
    m.latest_topics(CHAT, &answer(&topics, 2));
    assert_eq!((shown(&m, 0), m.read_but_counted(CHAT)), ((1, false), None));
    topics[1] = forum_topic(3, 19, 0);
    m.latest_topics(CHAT, &answer(&topics, 2));
    assert_eq!((shown(&m, 0), m.read_but_counted(CHAT)), ((0, false), Some(20 << 20)));
    // Not when there are topics nobody knows anything about.
    m.latest_topics(CHAT, &answer(&topics, 3));
    assert_eq!((shown(&m, 0), m.read_but_counted(CHAT)), ((0, false), None));
    // The next start: nothing is known but the group, which was read as well.
    let start = |read: i64, unread: i64| {
        let mut m = Mirror::default();
        m.apply(&group(true));
        m.apply(&json!({"@type": "updateNewChat", "chat": {"id": CHAT, "title": "Forum", "unread_count": unread,
            "last_read_inbox_message_id": read << 20, "type": {"@type": "chatTypeSupergroup", "supergroup_id": 7},
            "last_message": message(20, 2)}}));
        m
    };
    let mut m = start(20, 0);
    assert_eq!(shown(&m, 0), (0, false));
    m.latest_topics(CHAT, &answer(&[never_read(2, 20), never_read(3, 19)], 2));
    assert_eq!((shown(&m, 0), shown(&m, 2)), ((0, false), (0, false)));
    // Read elsewhere, topic by topic: a mark until the topics tell.
    let mut m = start(5, 8);
    assert_eq!(shown(&m, 0), (0, true));
    m.latest_topics(CHAT, &answer(&[forum_topic(2, 20, 0), forum_topic(3, 19, 0)], 2));
    assert_eq!((shown(&m, 0), m.read_but_counted(CHAT)), ((0, false), Some(20 << 20)));
}

#[test]
fn numbers_of_the_group_come_from_its_topics() {
    let mut rig = with_forum();
    let total = |rig: &Rig| int(&rig.query(json!({"q": "unread_total"})));
    let group = |rig: &Rig| (int(&rig.thread(FORUM)["unread"]), flag(&rig.thread(FORUM)["marked_unread"]));
    // Before the topics are known only that there is something.
    assert_eq!(group(&rig), (0, true));
    let before = total(&rig) - 1;
    // Connecting alone does not load them, only showing the application does.
    for cmd in [json!({"cmd": "app_active", "active": false}), json!({"cmd": "disconnect"}), json!({"cmd": "connect"})] {
        rig.ok(cmd);
    }
    rig.event("queue_empty");
    rig.settle(50);
    assert!(asked(&rig, "getForumTopics").is_empty());
    rig.ok(json!({"cmd": "app_active", "active": true}));
    rig.wait("the number", |e| e["ev"] == "thread_updated" && e["thread"]["id"] == FORUM && e["thread"]["unread"] == 1);
    rig.wait("the total", |e| e["ev"] == "unread_total" && int(&e["count"]) == before + 2);
    rig.ok(json!({"cmd": "app_active", "active": true}));
    assert_eq!((asked(&rig, "getForumTopics").len(), group(&rig)), (1, (1, false)));
    // Muted topics do not count beside others.
    let (help, fun) = (id_of(&rig, "Help"), id_of(&rig, "Off-topic"));
    write(&mut rig, &fun, "La la");
    assert_eq!((group(&rig), total(&rig)), ((1, false), before + 2));
    rig.ok(json!({"cmd": "mark_read", "thread": help}));
    assert_eq!((group(&rig), total(&rig)), ((1, false), before));
    let whole = |rig: &Rig| asked(rig, "viewMessages").iter().filter(|r| kind(&r["source"]) == "messageSourceChatHistory").count();
    assert_eq!(whole(&rig), 0);
    // The last one takes the group along. A topic has no mark but the one that goes by reading.
    assert_eq!(rig.error(json!({"cmd": "thread_mark_unread", "thread": fun, "marked": true})), "not_supported");
    rig.ok(json!({"cmd": "thread_mark_unread", "thread": fun, "marked": false}));
    assert_eq!((group(&rig), total(&rig), whole(&rig)), ((0, false), before, 1));
}
