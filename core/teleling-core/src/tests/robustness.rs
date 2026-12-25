// SPDX-License-Identifier: GPL-3.0-or-later
//! Objects of unexpected shape must not end the application.

use super::*;
use crate::mirror::{Effect, Mirror};
use crate::thread::Thread;
use crate::translate;

/// Every place in an object, as a path of keys.
fn paths(v: &Value, at: &str, out: &mut Vec<String>) {
    let mut each = |key: String, v: &Value| {
        let path = format!("{at}/{}", key.replace('~', "~0").replace('/', "~1"));
        out.push(path.clone());
        paths(v, &path, out);
    };
    match v {
        Value::Object(o) => o.iter().for_each(|(k, v)| each(k.clone(), v)),
        Value::Array(a) => a.iter().enumerate().for_each(|(i, v)| each(i.to_string(), v)),
        _ => {}
    }
}

fn look_at_everything(m: &mut Mirror, chat: i64) {
    for q in ["account", "auth", "threads", "contacts", "profile", "unread_total"] {
        let _ = m.query(&json!({"q": q}));
    }
    for q in ["thread", "group", "messages"] {
        let _ = m.query(&json!({"q": q, "thread": chat.to_string()}));
    }
    let _ = m.query(&json!({"q": "topics", "thread": chat.to_string()}));
    let topics: Vec<i64> = m.chat(chat).map_or(Vec::new(), |c| c.topics.keys().copied().collect());
    for topic in topics {
        let t = Thread { chat, topic };
        for q in ["thread", "messages"] {
            let _ = m.query(&json!({"q": q, "thread": t.to_string()}));
        }
        m.want_for_chat(t);
    }
    m.want_for_chat(chat.into());
    m.release_held();
}

#[test]
fn damaged_objects() {
    let mut rig = connected();
    everything(&mut rig);
    let log = rig.incoming.lock().unwrap().clone();
    let updates: Vec<Value> = log.into_iter().filter(|v| v.get("@extra").is_none()).collect();
    let mut mirror = Mirror::default();
    mirror.set_auth(json!({"step": "phone"}));
    let mut tried = std::collections::HashSet::new();
    let mut count = 0;
    for update in &updates {
        let chat = [&update["chat_id"], &update["chat"]["id"], &update["message"]["chat_id"]].map(int);
        let chat = chat.into_iter().find(|id| *id != 0).unwrap_or(1001);
        let mut places = Vec::new();
        paths(update, "", &mut places);
        for place in places {
            // Once per kind of place is enough.
            let content = kind(&update["message"]["content"]);
            if !tried.insert(format!("{}{content}{place}", kind(update))) {
                continue;
            }
            for wrong in [Value::Null, json!(-1), json!(i64::MAX), json!("x"), json!([7, {}]), json!({"@type": "new"}), json!(true)] {
                let mut damaged = update.clone();
                *damaged.pointer_mut(&place).unwrap() = wrong;
                let effects = mirror.apply(&damaged);
                assert!(effects.len() < 10_000);
                count += 1;
            }
            look_at_everything(&mut mirror, chat);
        }
        mirror.apply(update);
        if let Some(m) = update.get("message") {
            let t = mirror.thread_of(m);
            mirror.merge_newest(t, std::slice::from_ref(m));
            let _: Vec<Effect> = mirror.merge_older(t, int(&m["id"]), &[json!(3), json!({"id": 5}), Value::Null]).1;
        }
        look_at_everything(&mut mirror, chat);
    }
    assert!(count > 5000, "only {count}");
    for v in [Value::Null, json!([]), json!("text"), json!({"@type": 5})] {
        mirror.apply(&v);
        translate::message(&mirror, &v);
        translate::properties(&v, &v, &v);
    }
}

/// Contents the sample account does not have.
#[test]
fn unknown_and_rare_contents() {
    let mirror = Mirror::default();
    let of = |content: Value| translate::message(&mirror, &json!({"id": 1, "chat_id": 1, "content": content}));
    let new = of(json!({"@type": "messageSomethingNew", "x": 1}));
    assert_eq!(new["kind"], "unsupported");
    assert_eq!(of(Value::Null)["kind"], "unsupported");
    let system = |content: Value| {
        let m = of(content);
        assert_eq!(m["kind"], "system");
        text(&m["body"]).to_owned()
    };
    assert_eq!(system(json!({"@type": "messageContactRegistered"})), "contact_joined");
    assert_eq!(system(json!({"@type": "messageScreenshotTaken"})), "screenshot");
    assert_eq!(system(json!({"@type": "messageExpiredPhoto"})), "expired:image");
    assert_eq!(system(json!({"@type": "messageChatChangeTitle", "title": "New"})), "group_title:New");
    assert_eq!(system(json!({"@type": "messageChatSetMessageAutoDeleteTime", "message_auto_delete_time": 60})), "auto_delete:60");
    let poll = of(json!({"@type": "messagePoll", "poll": {"question": {"text": "Ja?"}, "options": [{}, 3]}}));
    assert_eq!((text(&poll["kind"]), list(&poll["poll"]["options"]).len()), ("poll", 2));
}
