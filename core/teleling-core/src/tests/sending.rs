// SPDX-License-Identifier: GPL-3.0-or-later
//! Files as they are, silent and scheduled messages, the collection of stickers and GIFs, places and polls.

use super::*;
use crate::json::now_ms;

const LENA: &str = "1002";
const TEXT_ONLY: &str = "-1000000002006";
const HOUR: i64 = 3_600_000;

fn scheduled(rig: &mut Rig, thread: &str) -> Vec<Value> {
    list(&rig.ok(json!({"cmd": "scheduled_load", "thread": thread}))["messages"]).to_vec()
}

/// The last request of a kind.
fn request(rig: &Rig, name: &str) -> Value {
    rig.requests.lock().unwrap().iter().rev().find(|r| kind(r) == name).cloned().unwrap_or_default()
}

/// The scheduled messages once none is on its way to the server any more.
fn stored(rig: &mut Rig, thread: &str) -> Vec<Value> {
    loop {
        let found = scheduled(rig, thread);
        if found.iter().all(|m| m["status"] == "scheduled") {
            return found;
        }
        rig.event("scheduled_changed");
    }
}

/// Every new command once; also feeds the schema check.
pub fn everything(rig: &mut Rig) {
    files_as_they_are(rig);
    scheduling(rig);
    collection(rig);
    places_and_polls(rig);
}

fn files_as_they_are(rig: &mut Rig) {
    let outbox = rig.dir.path().join("outbox");
    let photo = outbox.join("My picture (1).jpg");
    image::RgbImage::new(900, 600).save(&photo).unwrap();
    std::fs::write(outbox.join("Film.mp4"), "film").unwrap();
    let before = std::fs::read(&photo).unwrap();
    let attachments = json!([{"path": photo, "as_file": true}, {"path": outbox.join("Film.mp4"), "as_file": true, "thumb": photo}]);
    let ids = rig.ok(json!({"cmd": "send", "thread": LENA, "body": "Unchanged", "silent": true, "attachments": attachments}));
    assert_eq!(list(&ids["ids"]).len(), 2);
    let asked = request(rig, "sendMessageAlbum");
    assert_eq!(asked["options"]["disable_notification"], true);
    let contents = list(&asked["input_message_contents"]);
    assert_eq!(contents[0]["document"]["document"]["path"], json!(photo));
    assert!(contents.iter().all(|c| c["document"]["disable_content_type_detection"] == true));
    assert_eq!(std::fs::read(&photo).unwrap(), before);
    for _ in 0..2 {
        rig.event("message_id_changed");
    }
    let messages = rig.messages(LENA);
    let [first, second] = &messages[messages.len() - 2..] else { panic!() };
    assert!(!text(&first["album"]).is_empty() && first["album"] == second["album"]);
    for (m, name) in [(first, "My picture (1).jpg"), (second, "Film.mp4")] {
        let part = &m["attachments"][0];
        assert_eq!((text(&part["kind"]), text(&part["name"])), ("file", name));
        let thumb = image::open(text(&part["thumb"])).unwrap();
        assert_eq!((thumb.width(), thumb.height()), (320, 213));
    }
}

fn scheduling(rig: &mut Rig) {
    let sample = scheduled(rig, MIA);
    assert_eq!((sample.len(), &rig.thread(MIA)["scheduled"], &rig.thread(LENA)["scheduled"]), (1, &json!(true), &json!(false)));
    assert_eq!(sample[0]["scheduled"]["when_online"], false);
    let (last, unread) = (rig.thread(LENA)["last_id"].clone(), rig.thread(LENA)["unread"].clone());
    rig.take();
    let at = now_ms() + HOUR;
    let send = |body: &str, at: i64| json!({"cmd": "send", "thread": LENA, "body": body, "silent": true, "send_at": at});
    rig.ok(send("later", at + HOUR));
    rig.ok(send("earlier", at));
    let found = stored(rig, LENA);
    assert_eq!(found.iter().map(|m| text(&m["body"])).collect::<Vec<_>>(), ["earlier", "later"]);
    assert_eq!(int(&found[0]["scheduled"]["ts"]), at / 1000 * 1000);
    let options = request(rig, "sendMessage")["options"].clone();
    assert_eq!((&options["disable_notification"], int(&options["scheduling_state"]["send_date"])), (&json!(true), at / 1000));
    // Nowhere else.
    let events = rig.settle(50);
    // Earlier messages may still be reported as read.
    let wrong = |e: &&Value| match text(&e["ev"]) {
        "message_updated" => matches!(text(&e["message"]["body"]), "earlier" | "later"),
        "notify" => e["thread"] == LENA,
        name => name.starts_with("message_") && (e["thread"] == LENA || e["message"]["thread"] == LENA),
    };
    assert_eq!(events.iter().find(wrong), None);
    assert!(!rig.messages(LENA).iter().any(|m| !m["scheduled"].is_null()));
    assert_eq!((&rig.thread(LENA)["last_id"], &rig.thread(LENA)["unread"]), (&last, &unread));
    assert_eq!(rig.thread(LENA)["scheduled"], true);
    // Changing the text and the time
    let id = found[0]["id"].clone();
    let p = rig.ok(json!({"cmd": "message_properties", "thread": LENA, "id": id}));
    assert_eq!((&p["can_reschedule"], &p["can_edit"]), (&json!(true), &json!(true)));
    rig.ok(json!({"cmd": "edit", "thread": LENA, "id": id, "body": "changed"}));
    rig.ok(json!({"cmd": "scheduled_move", "thread": LENA, "id": id, "send_at": at + 3 * HOUR}));
    rig.event("scheduled_changed");
    let found = scheduled(rig, LENA);
    assert_eq!(found.iter().map(|m| text(&m["body"])).collect::<Vec<_>>(), ["later", "changed"]);
    assert_eq!(rig.error(json!({"cmd": "scheduled_move", "thread": LENA, "id": id})), "invalid_command");
    // Deleting, sending now
    rig.take();
    rig.ok(json!({"cmd": "delete", "thread": LENA, "ids": [found[0]["id"]], "scope": "me"}));
    rig.ok(json!({"cmd": "scheduled_send", "thread": LENA, "ids": [found[1]["id"]]}));
    let new = rig.event("message_new")["message"].clone();
    assert_eq!((text(&new["body"]), &new["scheduled"], text(&new["status"])), ("changed", &Value::Null, "sent"));
    assert_ne!(new["id"], found[1]["id"]);
    assert!(!rig.settle(50).iter().any(|e| e["ev"] == "message_removed"));
    assert!(scheduled(rig, LENA).is_empty());
    assert_eq!(rig.thread(LENA)["scheduled"], false);
    // An album moves and goes as a whole.
    let path = rig.dir.path().join("outbox/plan.png");
    image::RgbImage::new(20, 20).save(&path).unwrap();
    rig.ok(json!({"cmd": "send", "thread": LENA, "attachments": [{"path": path}, {"path": path}], "send_at": at}));
    let id = stored(rig, LENA)[0]["id"].clone();
    rig.ok(json!({"cmd": "scheduled_move", "thread": LENA, "id": id, "send_at": at + HOUR}));
    let found = scheduled(rig, LENA);
    assert!(found.len() == 2 && found.iter().all(|m| int(&m["scheduled"]["ts"]) == (at + HOUR) / 1000 * 1000));
    let ids: Vec<Value> = found.iter().map(|m| m["id"].clone()).collect();
    rig.ok(json!({"cmd": "scheduled_send", "thread": LENA, "ids": ids}));
    assert!(scheduled(rig, LENA).is_empty());
    // When the person is online; the time of the next one comes by itself.
    assert_eq!((&rig.thread(MIA)["can"]["when_online"], &rig.thread(LENA)["can"]["when_online"]), (&json!(true), &json!(false)));
    let photo = rig.find(MIA, |m| m["attachments"][0]["kind"] == "image");
    rig.ok(json!({"cmd": "forward", "thread": MIA, "ids": [photo], "to": MIA, "when_online": true, "silent": true}));
    let options = request(rig, "forwardMessages")["options"].clone();
    assert_eq!((&options["disable_notification"], kind(&options["scheduling_state"])), (&json!(true), "messageSchedulingStateSendWhenOnline"));
    let found = stored(rig, MIA);
    assert_eq!((found.len(), &found[1]["scheduled"]["when_online"]), (2, &json!(true)));
    rig.take();
    rig.ok(json!({"cmd": "demo", "action": "send_scheduled", "thread": MIA}));
    assert_eq!(rig.event("message_new")["message"]["body"], sample[0]["body"]);
    assert_eq!(scheduled(rig, MIA).len(), 1);
    // Times that are none
    assert_eq!(rig.error(json!({"cmd": "send", "thread": LENA, "body": "x", "when_online": true})), "forbidden");
    assert_eq!(rig.error(send("x", now_ms() + 400 * 24 * HOUR)), "too_far");
    let id = rig.send(send("at once", now_ms() + 2000));
    assert_eq!(rig.message(LENA, id)["body"], "at once");
}

fn collection(rig: &mut Rig) {
    let sets = rig.ok(json!({"cmd": "sticker_sets_load", "offset": 0, "limit": 1}));
    assert_eq!((list(&sets["sets"]).len(), &sets["total"]), (1, &json!(2)));
    let set = sets["sets"][0].clone();
    assert_eq!((&set["count"], list(&set["covers"]).len(), &set["installed"]), (&json!(130), 5, &json!(true)));
    // Page by page
    let page = |rig: &mut Rig, offset: i64| {
        rig.ok(json!({"cmd": "sticker_set_load", "set": set["id"], "offset": offset, "limit": 500}))
    };
    let (first, second) = (page(rig, 0), page(rig, 100));
    assert_eq!((list(&first["stickers"]).len(), list(&second["stickers"]).len(), &second["total"]), (100, 30, &json!(130)));
    // Nothing is loaded before it is asked for, then each file once.
    let sticker = first["stickers"][0].clone();
    assert_eq!((text(&sticker["file"]), text(&sticker["thumb"]), text(&sticker["format"])), ("", "", "webp"));
    let files = [&sticker["thumb_id"], &sticker["file_id"], &sticker["thumb_id"], &json!(999_999)];
    rig.ok(json!({"cmd": "files_load", "files": files}));
    let ready: Vec<Value> = (0..3).map(|_| rig.event("file_ready")).collect();
    let of = |id: &Value| ready.iter().find(|e| e["id"] == *id).map(|e| text(&e["path"]).to_owned()).unwrap();
    assert!(Path::new(&of(&sticker["thumb_id"])).exists() && Path::new(&of(&sticker["file_id"])).exists());
    assert_eq!(of(&json!(999_999)), "");
    assert!(!rig.settle(30).iter().any(|e| e["ev"] == "file_ready"));
    assert_eq!(page(rig, 0)["stickers"][0]["file"], of(&sticker["file_id"]));
    // A set behind a link
    let link = rig.ok(json!({"cmd": "link_resolve", "url": "https://t.me/addstickers/tuxling_demo"}));
    assert_eq!((text(&link["type"]), text(&link["title"])), ("sticker_set", "tuxling_demo"));
    let set = rig.ok(json!({"cmd": "sticker_set_load", "name": link["title"]}));
    assert_eq!((&set["set"]["installed"], text(&set["stickers"][0]["format"])), (&json!(false), "webm"));
    rig.take();
    for (installed, total) in [(true, 3), (false, 2)] {
        rig.ok(json!({"cmd": "sticker_set_install", "set": set["set"]["id"], "installed": installed}));
        assert_eq!(rig.event("stickers_changed")["list"], "installed");
        assert_eq!(rig.ok(json!({"cmd": "sticker_sets_load"}))["total"], total);
    }
    // Searching
    let count = |v: &Value, field: &str| list(&v[field]).len();
    let found = rig.ok(json!({"cmd": "sticker_sets_search", "text": "clip"}));
    assert_eq!(count(&found, "sets"), 1);
    let own = rig.ok(json!({"cmd": "stickers_search", "text": "👍", "offset": 5, "limit": 50}));
    assert_eq!(count(&own, "stickers"), 7);
    let all = rig.ok(json!({"cmd": "stickers_search", "text": "Clips", "online": true}));
    assert_eq!(count(&all, "stickers"), 6);
    assert_eq!(count(&rig.ok(json!({"cmd": "stickers_search", "text": "👍", "online": true, "offset": 90})), "stickers"), 0);
    // Sending, favourites and recent ones
    let id = rig.send(json!({"cmd": "send", "thread": LENA, "sticker": all["stickers"][2], "silent": true}));
    assert_eq!(request(rig, "sendMessage")["options"]["disable_notification"], true);
    let part = rig.message(LENA, id)["attachments"][0].clone();
    assert_eq!((text(&part["kind"]), text(&part["format"]), &part["sticker_set"]), ("sticker", "webm", &all["stickers"][2]["set"]));
    assert_eq!(rig.event("stickers_changed")["list"], "recent");
    let load = |rig: &mut Rig, list: &str| rig.ok(json!({"cmd": "stickers_load", "list": list}));
    assert_eq!(load(rig, "recent")["stickers"][0]["file_id"], part["file_id"]);
    rig.ok(json!({"cmd": "sticker_recent_remove", "file_id": part["file_id"]}));
    assert_eq!(load(rig, "recent")["total"], 3);
    rig.ok(json!({"cmd": "sticker_recent_remove"}));
    assert_eq!(load(rig, "recent")["total"], 0);
    rig.ok(json!({"cmd": "sticker_favorite", "file_id": part["file_id"], "favorite": true}));
    assert_eq!((&load(rig, "favorite")["total"], &load(rig, "favorite")["stickers"][0]["file_id"]), (&json!(3), &part["file_id"]));
    rig.ok(json!({"cmd": "sticker_favorite", "file_id": part["file_id"], "favorite": false}));
    assert_eq!(load(rig, "favorite")["total"], 2);
    assert_eq!(rig.error(json!({"cmd": "stickers_load", "list": "x"})), "invalid_command");
    // GIFs
    let gifs = rig.ok(json!({"cmd": "gifs_load", "offset": 1, "limit": 1}));
    assert_eq!((count(&gifs, "gifs"), &gifs["total"], text(&gifs["gifs"][0]["mime"])), (1, &json!(3), "video/mp4"));
    let id = rig.send(json!({"cmd": "send", "thread": LENA, "gif": gifs["gifs"][0], "body": "Look"}));
    let m = rig.message(LENA, id);
    assert_eq!((text(&m["body"]), text(&m["attachments"][0]["kind"])), ("Look", "animation"));
    let file = m["attachments"][0]["file_id"].clone();
    for (saved, total) in [(false, 2), (true, 3)] {
        rig.ok(json!({"cmd": "gif_save", "file_id": file, "saved": saved}));
        assert_eq!(rig.ok(json!({"cmd": "gifs_load"}))["total"], total);
    }
}

fn places_and_polls(rig: &mut Rig) {
    let id = rig.send(json!({"cmd": "send", "thread": LENA, "location": {"lat": 51.8, "lon": 10.62, "accuracy": 12.5}}));
    let place = rig.message(LENA, id)["location"].clone();
    assert_eq!((&place["lat"], &place["accuracy"], &place["live"]), (&json!(51.8), &json!(12.5), &json!(false)));
    let limits = rig.query(json!({"q": "limits"}));
    assert_eq!((&limits["poll_options"], &limits["message_length"]), (&json!(12), &json!(4096)));
    let quiz = json!({"question": "What is Tux?", "options": ["A penguin", "A bear"], "quiz": true, "correct": [0],
        "explanation": "Since 1996", "anonymous": false});
    let id = rig.send(json!({"cmd": "send", "thread": HIKERS, "poll": quiz}));
    let poll = rig.message(HIKERS, id)["poll"].clone();
    assert_eq!((&poll["quiz"], &poll["correct"], text(&poll["explanation"])), (&json!(true), &json!([0]), "Since 1996"));
    assert_eq!((&poll["anonymous"], &poll["ended"]), (&json!(false), &json!(false)));
    let p = rig.ok(json!({"cmd": "message_properties", "thread": HIKERS, "id": id}));
    assert_eq!((&p["can_stop_poll"], &p["can_edit"]), (&json!(true), &json!(false)));
    rig.ok(json!({"cmd": "poll_stop", "thread": HIKERS, "id": id}));
    assert_eq!(rig.message(HIKERS, id)["poll"]["ended"], true);
    assert_eq!(rig.ok(json!({"cmd": "message_properties", "thread": HIKERS, "id": id}))["can_stop_poll"], false);
    rig.send(json!({"cmd": "send", "thread": HIKERS, "poll": {"question": "When?", "options": ["Today", "Tomorrow"], "multiple": true}}));
    let many: Vec<String> = (0..13).map(|i| i.to_string()).collect();
    let poll = json!({"question": "?", "options": many});
    assert_eq!(rig.error(json!({"cmd": "send", "thread": HIKERS, "poll": poll})), "invalid_command");
}

#[test]
fn all_ways_to_send() {
    let mut rig = connected();
    everything(&mut rig);
}

#[test]
fn what_a_chat_allows() {
    let mut rig = connected();
    let can = |rig: &Rig, thread: &str| {
        let can = rig.thread(thread)["can"].clone();
        let mut allowed: Vec<String> = can.as_object().unwrap().iter().filter(|(_, v)| flag(v)).map(|(k, _)| k.clone()).collect();
        allowed.sort();
        allowed.join(" ")
    };
    assert_eq!(can(&rig, HIKERS), "audio file gif image location poll sticker text video voice");
    assert_eq!(can(&rig, LENA), "audio file gif image location sticker text video voice");
    assert_eq!(can(&rig, "1000"), can(&rig, HIKERS));
    assert_eq!(can(&rig, TEXT_ONLY), "location text");
    assert_eq!(can(&rig, NEWS), "");
    let poll = json!({"question": "?", "options": ["a", "b"]});
    let path = rig.dir.path().join("outbox/x.txt");
    std::fs::write(&path, "x").unwrap();
    for (thread, field, value) in [
        (LENA, "poll", poll),
        (TEXT_ONLY, "attachments", json!([{"path": path}])),
        (TEXT_ONLY, "sticker", json!({"file_id": 1})),
        (NEWS, "location", json!({"lat": 1, "lon": 1})),
        (NEWS, "body", json!("x")),
    ] {
        assert_eq!(rig.error(json!({"cmd": "send", "thread": thread, field: value})), "forbidden", "{thread} {field}");
    }
    for both in [json!({"location": {"lat": 1, "lon": 1}, "sticker": {"file_id": 1}}), json!({"location": {"lat": 1, "lon": 1}, "body": "x"})] {
        let mut cmd = both.clone();
        cmd["cmd"] = json!("send");
        cmd["thread"] = json!(LENA);
        assert_eq!(rig.error(cmd), "invalid_command");
    }
}

/// Text sent right after a picture must not overtake it.
#[test]
fn messages_keep_their_order() {
    let mut rig = connected();
    let path = rig.dir.path().join("outbox/large.png");
    image::RgbImage::new(1500, 1500).save(&path).unwrap();
    let first = rig.core.command(&json!({"cmd": "send", "thread": LENA, "attachments": [{"path": path, "as_file": true}]}).to_string());
    let text_id = int(&rig.ok(json!({"cmd": "send", "thread": LENA, "body": "after that"}))["ids"][0]);
    let picture = rig.wait("result", |e| e["ev"] == "result" && int(&e["id"]) as u64 == first);
    assert!(int(&picture["data"]["ids"][0]) < text_id);
}

/// A scheduled message reaches the server before a short connection ends.
#[test]
fn draining_waits_for_scheduled_messages() {
    let mut rig = start("");
    rig.ok(json!({"cmd": "send", "thread": LENA, "body": "later", "send_at": now_ms() + HOUR}));
    assert_eq!(scheduled(&mut rig, LENA)[0]["status"], "pending");
    rig.ok(json!({"cmd": "connect", "mode": "drain"}));
    rig.wait("offline", |e| e["state"] == "offline");
    assert_eq!(scheduled(&mut rig, LENA)[0]["status"], "scheduled");
}
