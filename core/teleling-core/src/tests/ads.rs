// SPDX-License-Identifier: GPL-3.0-or-later
//! Sponsored messages.

use super::*;

const PHOTOS: &str = "-1000000002003";
const BOT: &str = "1050";

fn load(rig: &mut Rig, thread: &str) -> Value {
    rig.ok(json!({"cmd": "ads_load", "thread": thread}))["ad"].clone()
}

fn asked(rig: &Rig, name: &str) -> Vec<Value> {
    rig.requests.lock().unwrap().iter().filter(|r| kind(r) == name).cloned().collect()
}

fn channel_without_ad(rig: &Rig) -> String {
    let threads = rig.query(json!({"q": "threads"}));
    let quiet = list(&threads).iter().find(|t| t["title"] == "Quiet channel");
    quiet.map(|t| text(&t["id"]).to_owned()).unwrap_or("-1000000002007".into())
}

/// Every command once; also feeds the schema check.
pub fn everything(rig: &mut Rig) {
    rig.ok(json!({"cmd": "threads_load", "limit": 100}));
    // Everything it shows is there, also where nothing else loads by itself.
    rig.ok(json!({"cmd": "network", "metered": true, "auto_download_max_bytes": 0}));
    let before = rig.thread(NEWS);
    rig.take();
    let ad = load(rig, NEWS);
    let media = &ad["media"];
    assert_eq!((text(&media["kind"]), text(&media["state"])), ("image", "ready"));
    assert!(Path::new(text(&media["file"])).exists() && Path::new(text(&ad["photo"])).exists());
    assert_eq!((&ad["trusted"], &ad["can_report"], &ad["recommended"]), (&json!(true), &json!(true), &json!(false)));
    assert!(!text(&ad["sponsor_info"]).is_empty() && list(&ad["styles"]).len() == 1 && ad["thread"] == NEWS);
    let id = ad["id"].clone();
    // Seen once, however often it is reported.
    for _ in 0..2 {
        assert_eq!(load(rig, NEWS), ad);
        rig.ok(json!({"cmd": "ad_viewed", "thread": NEWS, "id": id}));
    }
    assert_eq!(asked(rig, "getChatSponsoredMessages").len(), 1);
    let views = asked(rig, "viewMessages").into_iter().filter(|r| int(&r["message_ids"][0]) == int(&id)).count();
    assert_eq!(views, 1);
    assert_eq!(rig.error(json!({"cmd": "ad_viewed", "thread": NEWS, "id": "5"})), "not_found");
    rig.ok(json!({"cmd": "ad_clicked", "thread": NEWS, "id": id, "media": true}));
    assert_eq!(asked(rig, "clickChatSponsoredMessage")[0]["is_media_click"], true);
    // It is no message.
    let events = rig.settle(50);
    // Pictures of real messages may still be loading.
    let wrong = |e: &&Value| match text(&e["ev"]) {
        "message_updated" => int(&e["message"]["id"]) == int(&id),
        "notify" => e["thread"] == NEWS,
        name => name.starts_with("message_") && (e["thread"] == NEWS || e["message"]["thread"] == NEWS),
    };
    assert_eq!(events.iter().find(wrong), None);
    let after = rig.thread(NEWS);
    for field in ["last_id", "last_snippet", "unread", "order", "last_read_inbox_id"] {
        assert_eq!(before[field], after[field], "{field}");
    }
    assert!(!rig.messages(NEWS).iter().any(|m| int(&m["id"]) == int(&id)));
    assert_eq!(rig.message(NEWS, int(&id)), Value::Null);
    // The others
    let ad = load(rig, PHOTOS);
    assert_eq!((&ad["trusted"], &ad["media"], text(&ad["photo"])), (&json!(false), &Value::Null, ""));
    assert_eq!(load(rig, BOT)["recommended"], true);
    let quiet = channel_without_ad(rig);
    for thread in [MIA, HIKERS, &quiet] {
        assert_eq!(load(rig, thread), Value::Null);
    }
    assert_eq!(asked(rig, "getChatSponsoredMessages").len(), 4);
    assert_eq!(rig.error(json!({"cmd": "ads_load", "thread": "99"})), "not_found");
    // The search
    let search = |rig: &mut Rig, text: &str| rig.ok(json!({"cmd": "ads_search", "text": text}))["ads"].clone();
    assert_eq!((search(rig, " "), search(rig, "hiking")), (json!([]), json!([])));
    let found = search(rig, "Tuxling");
    assert_eq!((list(&found).len(), text(&found[0]["thread"]["title"])), (1, "Tuxling Community"));
    let id = found[0]["id"].clone();
    for _ in 0..2 {
        rig.ok(json!({"cmd": "ad_viewed", "id": id}));
    }
    assert_eq!(asked(rig, "viewSponsoredChat").len(), 1);
    rig.ok(json!({"cmd": "ad_clicked", "id": id}));
    // Reporting
    let report = |rig: &mut Rig, thread: &str, id: &Value, option: &Value| {
        let mut cmd = json!({"cmd": "ad_report", "id": id});
        if !thread.is_empty() {
            cmd["thread"] = json!(thread);
        }
        if !option.is_null() {
            cmd["option"] = option.clone();
        }
        rig.ok(cmd)
    };
    let option = |r: &Value, text: &str| list(&r["options"]).iter().find(|o| o["text"] == text).map(|o| o["id"].clone()).unwrap();
    let id = load(rig, NEWS)["id"].clone();
    let first = report(rig, NEWS, &id, &Value::Null);
    assert_eq!((text(&first["state"]), list(&first["options"]).len()), ("choose", 4));
    assert_eq!(report(rig, NEWS, &id, &option(&first, "Fewer adverts"))["state"], "premium_required");
    let second = report(rig, NEWS, &id, &option(&first, "Something else"));
    assert_eq!(second["state"], "choose");
    assert_eq!(report(rig, NEWS, &id, &option(&second, "False claims"))["state"], "reported");
    assert_eq!(load(rig, NEWS), Value::Null);
    assert_eq!(report(rig, NEWS, &id, &Value::Null)["state"], "expired");
    let id = found[0]["id"].clone();
    let first = report(rig, "", &id, &Value::Null);
    assert_eq!(report(rig, "", &id, &option(&first, "Show no more adverts"))["state"], "hidden");
    assert_eq!((load(rig, BOT), search(rig, "demo")), (Value::Null, json!([])));
}

#[test]
fn all_commands() {
    let mut rig = connected();
    everything(&mut rig);
}

#[test]
fn without_a_connection() {
    let mut rig = connected();
    let ad = load(&mut rig, BOT);
    rig.ok(json!({"cmd": "disconnect"}));
    // The kept answer still counts.
    assert_eq!(load(&mut rig, BOT), ad);
    assert_eq!(rig.error(json!({"cmd": "ads_load", "thread": NEWS})), "offline");
    assert_eq!(rig.error(json!({"cmd": "ads_search", "text": "demo"})), "offline");
}

/// An ad whose picture cannot be loaded does not exist, and the next time is a new try.
#[test]
fn never_without_its_files() {
    let mut rig = connected();
    // The files are written into this directory.
    let dir = rig.dir.path().join("files/demo");
    let aside = rig.dir.path().join("aside");
    std::fs::rename(&dir, &aside).unwrap();
    std::fs::write(&dir, "").unwrap();
    assert_eq!(load(&mut rig, NEWS), Value::Null);
    std::fs::remove_file(&dir).unwrap();
    std::fs::rename(&aside, &dir).unwrap();
    let ad = load(&mut rig, NEWS);
    assert_eq!(ad["media"]["state"], "ready");
    assert_eq!(asked(&rig, "getChatSponsoredMessages").len(), 2);
}
