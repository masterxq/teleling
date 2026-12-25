// SPDX-License-Identifier: GPL-3.0-or-later
//! Buttons and keyboards of bots.

use super::*;

const BOT: &str = "1050";

fn buttons(rig: &Rig) -> Value {
    rig.message(BOT, 1 << 20)["buttons"].clone()
}

/// Sends a text and waits for the answer of the bot.
fn say(rig: &mut Rig, body: &str) -> Value {
    rig.send(json!({"cmd": "send", "thread": BOT, "body": body}));
    answer(rig, BOT)
}

fn answer(rig: &mut Rig, bot: &str) -> Value {
    let answer = rig.wait("answer", |e| e["ev"] == "message_new" && e["message"]["author"] == bot);
    // The keyboard and the state of the chat follow the message.
    rig.ok(json!({"cmd": "keepalive"}));
    answer["message"].clone()
}

#[test]
fn objects() {
    let mut rig = connected();
    let all = buttons(&rig);
    let kinds: Vec<&str> = list(&all).iter().flat_map(list).map(|b| text(&b["kind"])).collect();
    assert_eq!(kinds, ["callback", "callback", "callback", "callback", "url", "url", "callback", "user", "copy", "unsupported",
        "callback", "callback", "callback"]);
    assert_eq!(all[0][0], json!({"text": "Short notice", "kind": "callback", "style": "primary", "url": "", "user": "", "copy": ""}));
    assert_eq!((&all[3][1]["user"], &all[4][0]["copy"], &all[5][2]["style"]), (&json!(MIA), &json!("TUX-2026"), &json!("danger")));
    assert_eq!(rig.message(MIA, 1 << 20)["buttons"], json!([]));
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    let id = say(&mut rig, "/start")["id"].clone();
    let keyboard = rig.thread(BOT)["keyboard"].clone();
    assert_eq!((&keyboard["message_id"], &keyboard["one_time"], &keyboard["placeholder"]), (&id, &json!(false), &json!("Write a note")));
    let kinds: Vec<&str> = list(&keyboard["rows"]).iter().flat_map(list).map(|b| text(&b["kind"])).collect();
    assert_eq!(kinds, ["text", "text", "phone", "location", "unsupported"]);
    // Another message leaves it alone, its own end does not.
    say(&mut rig, "A note");
    assert_eq!(rig.thread(BOT)["keyboard"], keyboard);
    rig.ok(json!({"cmd": "delete", "thread": BOT, "ids": [id], "scope": "me"}));
    rig.ok(json!({"cmd": "keepalive"}));
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
}

fn press(row: i64, column: i64) -> Value {
    json!({"cmd": "button_press", "thread": BOT, "id": 1 << 20, "row": row, "column": column})
}

fn key(id: &Value, row: i64, column: i64) -> Value {
    json!({"cmd": "keyboard_press", "thread": BOT, "message_id": id, "row": row, "column": column})
}

fn last_request(rig: &Rig, name: &str) -> Value {
    rig.requests.lock().unwrap().iter().rev().find(|r| kind(r) == name).cloned().unwrap_or_default()
}

/// Every command once; also feeds the schema check.
pub fn everything(rig: &mut Rig) {
    rig.take();
    let info = rig.ok(json!({"cmd": "bot_load", "thread": BOT}));
    assert!(text(&info["description"]).starts_with("Write something"));
    assert_eq!((list(&info["commands"]).len(), &info["commands"][0]), (4, &json!({"command": "start", "description": "Show the keyboard"})));
    // Buttons
    assert_eq!(rig.ok(press(0, 0)), json!({"text": "Noted.", "alert": false, "url": ""}));
    assert_eq!(rig.ok(press(0, 1))["alert"], true);
    assert_eq!(rig.ok(press(3, 0)), json!({"text": "", "alert": false, "url": "https://notes.example.org/list"}));
    assert_eq!(rig.ok(press(5, 2)), json!({"text": "", "alert": false, "url": ""}));
    assert_eq!(rig.error(press(1, 1)), "timeout");
    for (row, column) in [(2, 0), (3, 1), (4, 0), (4, 1)] {
        assert_eq!(rig.error(press(row, column)), "not_supported");
    }
    for (row, column) in [(0, 2), (6, 0), (-1, 0)] {
        assert_eq!(rig.error(press(row, column)), "not_found");
    }
    // The message and its buttons change, there and back.
    let before = buttons(rig);
    rig.ok(press(1, 0));
    let changed = |rows: usize| move |e: &Value| e["ev"] == "message_updated" && list(&e["message"]["buttons"]).len() == rows && e["message"]["edited"] == true;
    let m = rig.wait("changed", changed(1))["message"].clone();
    assert_eq!((text(&m["body"]), text(&m["buttons"][0][0]["text"])), ("This message was changed.", "Change it back"));
    assert_eq!(rig.error(press(0, 1)), "not_found");
    rig.ok(press(0, 0));
    rig.wait("changed back", changed(6));
    assert_eq!(buttons(rig), before);
    // The other bot, by a link that says where it was found
    let r = rig.ok(json!({"cmd": "link_resolve", "url": before[2][1]["url"]}));
    assert_eq!((text(&r["type"]), text(&r["title"]), text(&r["start"])), ("thread", "Sample weather", "from_notepad"));
    let weather = text(&r["thread"]).to_owned();
    let t = rig.thread(&weather);
    assert_eq!((&t["kind"], &t["last_id"], &t["listed"]), (&json!("bot"), &json!(0), &json!(false)));
    assert_eq!(rig.ok(json!({"cmd": "link_resolve", "url": "https://t.me/sample_weather_bot"}))["start"], Value::Null);
    // Only a bot can be started.
    assert_eq!(rig.ok(json!({"cmd": "link_resolve", "url": "https://t.me/miasommer?start=x"}))["start"], Value::Null);
    rig.ok(json!({"cmd": "bot_start", "thread": weather, "parameter": r["start"]}));
    assert_eq!(answer(rig, &weather)["body"], "Hello! You were sent here by \"from_notepad\".");
    rig.ok(json!({"cmd": "history_load", "thread": weather, "limit": 10}));
    assert_eq!((&rig.thread(&weather)["listed"], &rig.messages(&weather)[0]["body"]), (&json!(true), &json!("/start")));
    // Keyboard
    rig.ok(json!({"cmd": "bot_start", "thread": BOT}));
    let id = answer(rig, BOT)["id"].clone();
    rig.ok(key(&id, 0, 0));
    assert_eq!(answer(rig, BOT)["body"], "I made a note of that.");
    let sent = last_request(rig, "sendMessage");
    assert_eq!((&sent["input_message_content"]["text"]["text"], &sent["reply_to"]), (&json!("New note"), &Value::Null));
    rig.ok(key(&id, 1, 0));
    answer(rig, BOT);
    let contact = rig.messages(BOT).iter().rev().find(|m| m["kind"] == "contact").unwrap()["contact"].clone();
    let me = rig.query(json!({"q": "profile"}));
    assert_eq!((&contact["number"], &contact["user"]), (&me["number"], &me["user"]));
    assert!(text(&contact["name"]).starts_with(text(&me["first_name"])) && !text(&me["number"]).is_empty());
    for (row, column) in [(1, 1), (2, 0)] {
        assert_eq!(rig.error(key(&id, row, column)), "not_supported");
    }
    assert_eq!(rig.error(key(&id, 3, 0)), "not_found");
    assert_eq!(rig.error(key(&json!(1), 0, 0)), "not_found");
    assert_eq!(rig.thread(BOT)["keyboard"]["message_id"], id);
    // TDLib refuses to delete this kind.
    rig.take();
    rig.ok(json!({"cmd": "keyboard_hide", "thread": BOT, "message_id": id}));
    rig.wait("gone", |e| e["ev"] == "thread_updated" && e["thread"]["id"] == BOT && e["thread"]["keyboard"].is_null());
    rig.ok(json!({"cmd": "keyboard_hide", "thread": BOT, "message_id": id}));
    assert_eq!(rig.error(key(&id, 0, 0)), "not_found");
    // For one use
    let once = |rig: &mut Rig| {
        let id = say(rig, "/confirm")["id"].clone();
        let keyboard = rig.thread(BOT)["keyboard"].clone();
        assert_eq!((&keyboard["message_id"], &keyboard["one_time"]), (&id, &json!(true)));
        id
    };
    let id = once(rig);
    rig.ok(key(&id, 0, 1));
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    assert_eq!(rig.error(key(&id, 0, 1)), "not_found");
    answer(rig, BOT);
    once(rig);
    rig.ok(json!({"cmd": "send", "thread": BOT, "location": {"lat": 51.8, "lon": 10.6}}));
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    answer(rig, BOT);
    // A forced reply is over when it was given.
    let id = say(rig, "/note")["id"].clone();
    let keyboard = rig.thread(BOT)["keyboard"].clone();
    assert_eq!((&keyboard["force_reply"], &keyboard["rows"], &keyboard["placeholder"]), (&json!(true), &json!([]), &json!("Your note")));
    say(rig, "Something else");
    assert_eq!(rig.thread(BOT)["keyboard"]["message_id"], id);
    rig.ok(json!({"cmd": "send", "thread": BOT, "body": "Buy milk", "reply_to": id}));
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    answer(rig, BOT);
    // The bot removes it.
    say(rig, "/start");
    assert!(rig.thread(BOT)["keyboard"].is_object());
    say(rig, "/close");
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    // Others than bots
    for name in ["bot_load", "bot_start"] {
        assert_eq!(rig.error(json!({"cmd": name, "thread": MIA})), "not_supported");
        assert_eq!(rig.error(json!({"cmd": name, "thread": "99"})), "not_found");
    }
}

#[test]
fn all_commands() {
    let mut rig = connected();
    everything(&mut rig);
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(rig.error(press(0, 0)), "offline");
}

/// A demo whose bot has sent a keyboard before the start.
struct Earlier(Demo);

impl Connector for Earlier {
    fn open(&self) -> anyhow::Result<Opened> {
        let (transport, mut from) = self.0.open()?;
        let (tx, rx) = unbounded_channel();
        std::thread::spawn(move || {
            while let Some(mut v) = from.blocking_recv() {
                if kind(&v) == "updateNewChat" && int(&v["chat"]["id"]) == 1050 {
                    v["chat"]["reply_markup_message_id"] = json!(1 << 20);
                } else if kind(&v) == "message" && int(&v["id"]) == 1 << 20 {
                    v["reply_markup"] = json!({"@type": "replyMarkupForceReply", "is_personal": true});
                }
                let _ = tx.send(v);
            }
        });
        Ok((transport, rx))
    }
}

#[test]
fn opening_a_chat_loads_its_keyboard() {
    let dir = tempfile::tempdir().unwrap();
    let config = Config::new(dir.path(), "");
    claim_dir(dir.path()).unwrap();
    let demo = Demo::new(Options::parse("").unwrap(), config.clone());
    let kept = demo.kept();
    let (tx, events) = channel();
    let core = start_with(config, Box::new(Earlier(demo)), true, Box::new(Sink(Mutex::new(tx)))).unwrap();
    let mut rig = Rig { core, events, seen: Vec::new(), requests: Log::default(), incoming: Log::default(), kept, dir };
    assert_eq!(rig.thread(BOT)["keyboard"], Value::Null);
    rig.ok(json!({"cmd": "thread_open", "thread": BOT}));
    rig.wait("keyboard", |e| e["ev"] == "thread_updated" && e["thread"]["keyboard"]["force_reply"] == true);
}

fn with_keyboard(message: i64, dropped: &str) -> Value {
    json!({"@type": "updateNewChat", "chat": {"id": -5, "type": {"@type": "chatTypeBasicGroup", "basic_group_id": 5},
        "positions": [{"list": {"@type": "chatListMain"}, "order": "1"}], "reply_markup_message_id": message, "client_data": dropped}})
}

/// After a start only the id of the message with the keyboard is known.
#[test]
fn keyboards_of_earlier() {
    use crate::mirror::{dropped_keyboard, Effect, Mirror};
    let mut mirror = Mirror::default();
    mirror.apply(&with_keyboard(7, ""));
    let shown = |m: &Mirror| m.query(&json!({"q": "thread", "thread": "-5"})).unwrap()["keyboard"]["message_id"].clone();
    let message = |id: i64, personal: bool| json!({"@type": "message", "id": id, "chat_id": -5, "reply_markup": {
        "@type": "replyMarkupShowKeyboard", "rows": [], "is_personal": personal}});
    assert_eq!(mirror.want_for_chat((-5).into()), [Effect::FetchKeyboard(-5, 7)]);
    // Replaced meanwhile
    assert!(mirror.add_keyboard(-5, &message(6, true)).is_empty());
    assert_eq!(shown(&mirror), Value::Null);
    assert_eq!(mirror.add_keyboard(-5, &message(7, true)), [Effect::Thread((-5).into())]);
    assert_eq!(shown(&mirror), 7);
    assert!(mirror.want_for_chat((-5).into()).is_empty());
    // Not for this member of the group
    mirror.add_keyboard(-5, &message(7, false));
    assert_eq!(shown(&mirror), Value::Null);
    // Dropped before the last start; a new one is shown.
    mirror.apply(&with_keyboard(7, &dropped_keyboard(7)));
    assert!(mirror.want_for_chat((-5).into()).is_empty());
    mirror.add_keyboard(-5, &message(7, true));
    assert_eq!(shown(&mirror), Value::Null);
    mirror.apply(&json!({"@type": "updateChatReplyMarkup", "chat_id": -5, "reply_markup_message": message(8, true)}));
    assert_eq!(shown(&mirror), 8);
}
