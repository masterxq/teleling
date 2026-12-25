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
