// SPDX-License-Identifier: GPL-3.0-or-later
//! The registration for a push service.

use super::*;

/// Keys of the right form; not of anything.
const POINT: &str = "BAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8gISIjJCUmJygpKissLS4vMDEyMzQ1Njc4OTo7PD0-P0A";
const AUTH: &str = "AAECAwQFBgcICQoLDA0ODw";
const DAY: i64 = 24 * 3600 * 1000;

fn endpoint(name: &str) -> String {
    format!("https://push.example.org/wpush/v2/{name}")
}

fn set(name: &str) -> Value {
    json!({"cmd": "push_set", "endpoint": endpoint(name), "p256dh": POINT, "auth": AUTH})
}

fn state(rig: &Rig) -> Value {
    rig.query(json!({"q": "push"}))
}

fn becomes(rig: &mut Rig, state: &str) -> Value {
    rig.wait(state, |e| e["ev"] == "push_state" && e["state"] == state)
}

/// The endpoints sent to TDLib so far.
fn registered(rig: &Rig) -> Vec<String> {
    let requests = rig.requests.lock().unwrap();
    let ours = requests.iter().filter(|r| kind(r) == "registerDevice");
    ours.map(|r| text(&r["device_token"]["endpoint"]).to_owned()).collect()
}

/// What the core stored, and a change of it.
fn stored(rig: &Rig, change: impl Fn(&mut Value)) {
    let mut options = rig.kept.options.lock().unwrap();
    let option = options.get_mut("x_push").expect("a stored registration");
    let mut v: Value = serde_json::from_str(text(&option["value"])).unwrap();
    change(&mut v);
    option["value"] = json!(v.to_string());
}

fn restart(rig: Rig) -> Rig {
    assert!(rig.core.shutdown());
    start_again("", Some(rig.kept.clone()))
}

fn connect(rig: &mut Rig, mode: &str) {
    rig.ok(json!({"cmd": "connect", "mode": mode}));
}

pub fn everything(rig: &mut Rig) {
    rig.ok(set("a"));
    becomes(rig, "registered");
    rig.ok(json!({"cmd": "push_clear"}));
    becomes(rig, "off");
    rig.ok(json!({"cmd": "demo", "action": "push", "error": "not_supported"}));
    rig.ok(set("b"));
    becomes(rig, "rejected");
}

#[test]
fn registering_and_taking_back() {
    let mut rig = connected();
    assert_eq!(state(&rig), json!({"state": "off", "since": 0}));
    rig.ok(set("a"));
    assert_eq!(becomes(&mut rig, "pending")["since"], 0);
    let since = int(&becomes(&mut rig, "registered")["since"]);
    assert!((0..60_000).contains(&(now_ms() - since)));
    assert_eq!(state(&rig), json!({"state": "registered", "since": since}));
    // Nothing to do for the same values, also with padding.
    let mut padded = set("a");
    padded["auth"] = json!(format!("{AUTH}=="));
    rig.ok(padded);
    assert!(!rig.settle(50).iter().any(|e| e["ev"] == "push_state"));
    assert_eq!(registered(&rig), ["".to_owned(), endpoint("a")]);
    rig.ok(set("b"));
    becomes(&mut rig, "registered");
    rig.ok(json!({"cmd": "push_clear"}));
    becomes(&mut rig, "off");
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(registered(&rig)[2..], ["".to_owned(), endpoint("b"), "".to_owned()]);
    assert_eq!(kind(&rig.kept.options.lock().unwrap()["x_push"]), "optionValueEmpty");
}

#[test]
fn waits_for_the_connection_and_a_restart() {
    let mut rig = start("");
    rig.ok(set("a"));
    becomes(&mut rig, "pending");
    assert!(registered(&rig).is_empty());
    let mut rig = restart(rig);
    assert_eq!(state(&rig)["state"], "pending");
    // Fetching is enough, and it lasts until the registration is done.
    connect(&mut rig, "drain");
    let events = rig.until("the end", |e| e["state"] == "offline");
    let at = |fits: &dyn Fn(&Value) -> bool| events.iter().position(fits).unwrap();
    assert!(at(&|e| e["ev"] == "queue_empty") < at(&|e| e["ev"] == "push_state" && e["state"] == "registered"));
    // Known after a restart, and nothing to do.
    let mut rig = restart(rig);
    assert_eq!(state(&rig)["state"], "registered");
    connect(&mut rig, "drain");
    rig.wait("the end", |e| e["state"] == "offline");
    assert!(registered(&rig).is_empty());
    // Taking it back waits as well.
    rig.ok(json!({"cmd": "push_clear"}));
    assert_eq!(state(&rig)["state"], "off");
    let mut rig = restart(rig);
    assert_eq!(state(&rig)["state"], "off");
    connect(&mut rig, "drain");
    rig.wait("the end", |e| e["state"] == "offline");
    assert_eq!(registered(&rig), [""]);
}

#[test]
fn renewed_after_a_day() {
    let mut rig = connected();
    rig.ok(set("a"));
    becomes(&mut rig, "registered");
    let old = now_ms() - DAY - 1000;
    stored(&rig, |v| v["since"] = json!(old));
    let mut rig = restart(rig);
    assert_eq!(state(&rig), json!({"state": "registered", "since": old}));
    rig.take();
    connect(&mut rig, "drain");
    let events = rig.until("the end", |e| e["ev"] == "connection" && e["state"] == "offline");
    let changes: Vec<&Value> = events.iter().filter(|e| e["ev"] == "push_state").collect();
    // Only the new time is told.
    assert_eq!((changes.len(), &changes[0]["state"]), (1, &json!("registered")));
    assert!(int(&changes[0]["since"]) > old);
    // The same token alone would not reach the server.
    assert_eq!(registered(&rig), ["".to_owned(), endpoint("a")]);
}

#[test]
fn refused() {
    let mut rig = connected();
    let refuse = |rig: &mut Rig, error: &str| {
        rig.ok(json!({"cmd": "demo", "action": "push", "error": error}));
    };
    for error in ["invalid_endpoint", "not_supported", "rate_limited:600"] {
        refuse(&mut rig, error);
        rig.ok(set(error));
        assert_eq!(becomes(&mut rig, "rejected")["error"], error);
        assert_eq!(state(&rig), json!({"state": "rejected", "error": error, "since": 0}));
    }
    // Not before the time the server named, and then by itself.
    let count = registered(&rig).len();
    rig.ok(set("rate_limited:600"));
    rig.ok(json!({"cmd": "keepalive"}));
    assert_eq!(registered(&rig).len(), count);
    stored(&rig, |v| v["retry_at"] = json!(now_ms() - 1));
    let mut rig = restart(rig);
    rig.take();
    connect(&mut rig, "persistent");
    becomes(&mut rig, "registered");
    // What does not suit the server is only tried again on request.
    refuse(&mut rig, "invalid_endpoint");
    rig.ok(set("a"));
    becomes(&mut rig, "rejected");
    let count = registered(&rig).len();
    rig.ok(json!({"cmd": "keepalive"}));
    assert_eq!(registered(&rig).len(), count);
    rig.ok(set("a"));
    becomes(&mut rig, "registered");
}

#[test]
fn signing_out_forgets_it() {
    let mut rig = connected();
    rig.ok(set("a"));
    becomes(&mut rig, "registered");
    rig.ok(json!({"cmd": "logout"}));
    becomes(&mut rig, "off");
    assert_eq!(rig.error(set("a")), "not_registered");
    assert!(!rig.kept.options.lock().unwrap().contains_key("x_push"));
    assert_eq!(registered(&rig).last().unwrap(), "");
}

#[test]
fn closed_in_the_middle() {
    let mut rig = connected();
    rig.ok(set("a"));
    rig.ok(set("b"));
    rig.ok(json!({"cmd": "push_clear"}));
    rig.ok(set("c"));
    // The last one counts, and closing waits for it.
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(state(&rig)["state"], "registered");
    assert_eq!(registered(&rig).last().unwrap(), &endpoint("c"));
}

/// The endpoint can wake the phone, so nobody but Telegram learns it.
#[test]
fn nothing_secret_leaves_the_core() {
    let mut rig = connected();
    let mut said = Vec::new();
    let run = |rig: &mut Rig, said: &mut Vec<String>, cmd: Value| {
        said.push(rig.result(cmd).to_string());
        said.push(state(rig).to_string());
    };
    run(&mut rig, &mut said, set("hush"));
    becomes(&mut rig, "registered");
    for (field, value) in [
        ("endpoint", json!("hush")),
        ("endpoint", json!("https://push.example.org/hush,hush")),
        ("endpoint", json!("https://")),
        ("p256dh", json!("hushhush")),
        ("auth", json!(POINT)),
        ("auth", Value::Null),
    ] {
        let mut cmd = set("hush");
        cmd[field] = value;
        assert_eq!(rig.error(cmd.clone()), "invalid_endpoint");
        run(&mut rig, &mut said, cmd);
    }
    for error in ["invalid_endpoint", "rate_limited:1", "SOMETHING"] {
        run(&mut rig, &mut said, json!({"cmd": "demo", "action": "push", "error": error}));
        run(&mut rig, &mut said, set(&format!("hush-{error}")));
        said.push(becomes(&mut rig, "rejected").to_string());
    }
    run(&mut rig, &mut said, json!({"cmd": "logout"}));
    said.extend(rig.settle(50).iter().map(Value::to_string));
    for secret in ["hush", "push.example.org", POINT, AUTH] {
        assert!(!said.iter().any(|s| s.contains(secret)), "{secret}");
    }
}
