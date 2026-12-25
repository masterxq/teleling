// SPDX-License-Identifier: GPL-3.0-or-later
//! Tests of the whole core on the demo account.

mod account;
mod ads;
mod bots;
mod forums;
mod push;
mod robustness;
mod schema;
mod sending;
mod tdlib;

use std::path::Path;
use std::sync::mpsc::{channel, Receiver, Sender};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

use serde_json::{json, Value};
use tokio::sync::mpsc::unbounded_channel;

use crate::core::{start_with, Config, CoreHandle, EventSink};
use crate::demo::{claim_dir, Demo, Kept, Options};
use crate::json::{flag, int, kind, list, now_ms, text};
use crate::transport::{Connector, Opened, Transport};

const MIA: &str = "1001";
const HIKERS: &str = "-1000000002001";
const FAMILY: &str = "-3001";
const NEWS: &str = "-1000000002002";

struct Sink(Mutex<Sender<Value>>);

impl EventSink for Sink {
    fn deliver(&self, json: &str) {
        let _ = self.0.lock().unwrap().send(serde_json::from_str(json).unwrap());
    }
}

/// Everything that passes the transport.
type Log = Arc<Mutex<Vec<Value>>>;

/// Records requests and what comes back.
struct Recorder {
    inner: Demo,
    requests: Log,
    incoming: Log,
}

struct RecordingTransport(Box<dyn Transport>, Log);

impl Transport for RecordingTransport {
    fn send(&self, request: &Value) {
        self.1.lock().unwrap().push(request.clone());
        self.0.send(request);
    }
}

impl Connector for Recorder {
    fn open(&self) -> anyhow::Result<Opened> {
        let (transport, mut from) = self.inner.open()?;
        let (tx, rx) = unbounded_channel();
        let log = self.incoming.clone();
        std::thread::spawn(move || {
            while let Some(v) = from.blocking_recv() {
                log.lock().unwrap().push(v.clone());
                let _ = tx.send(v);
            }
        });
        Ok((Box::new(RecordingTransport(transport, self.requests.clone())), rx))
    }
}

struct Rig {
    core: CoreHandle,
    events: Receiver<Value>,
    /// Received and not waited for yet.
    seen: Vec<Value>,
    requests: Log,
    incoming: Log,
    kept: Kept,
    dir: tempfile::TempDir,
}

fn start(options: &str) -> Rig {
    start_again(options, None)
}

/// `kept`: goes on with what an earlier core stored.
fn start_again(options: &str, kept: Option<Kept>) -> Rig {
    let dir = tempfile::tempdir().unwrap();
    let config = Config::new(dir.path(), "");
    claim_dir(dir.path()).unwrap();
    let mut options = Options::parse(options).unwrap();
    options.delay = Duration::from_millis(5);
    options.link_delay = Duration::from_millis(60);
    let (requests, incoming) = (Log::default(), Log::default());
    let demo = match kept {
        Some(kept) => Demo::again(options, config.clone(), kept),
        None => Demo::new(options, config.clone()),
    };
    let kept = demo.kept();
    let connector = Recorder { inner: demo, requests: requests.clone(), incoming: incoming.clone() };
    let (tx, events) = channel();
    let core = start_with(config, Box::new(connector), true, Box::new(Sink(Mutex::new(tx)))).unwrap();
    Rig { core, events, seen: Vec::new(), requests, incoming, kept, dir }
}

fn connected() -> Rig {
    let mut rig = start("");
    rig.ok(json!({"cmd": "connect", "mode": "persistent"}));
    rig.event("queue_empty");
    rig
}

impl Rig {
    /// The first event that fits, among those not waited for yet; earlier ones stay.
    fn wait(&mut self, what: &str, fits: impl Fn(&Value) -> bool) -> Value {
        let mut next = 0;
        let end = Instant::now() + Duration::from_secs(10);
        loop {
            while next < self.seen.len() {
                if fits(&self.seen[next]) {
                    return self.seen.remove(next);
                }
                next += 1;
            }
            match self.events.recv_timeout(end.saturating_duration_since(Instant::now())) {
                Ok(v) => self.seen.push(v),
                Err(_) => panic!("no {what}; seen: {:?}", self.names()),
            }
        }
    }

    fn event(&mut self, name: &str) -> Value {
        self.wait(name, |e| e["ev"] == name)
    }

    fn names(&self) -> Vec<String> {
        self.seen.iter().map(|e| format!("{}:{}", text(&e["ev"]), text(&e["state"]))).collect()
    }

    /// All events not waited for up to the first that fits, in their order.
    fn until(&mut self, what: &str, fits: impl Fn(&Value) -> bool) -> Vec<Value> {
        let mut next = 0;
        let end = Instant::now() + Duration::from_secs(10);
        loop {
            if let Some(i) = self.seen.iter().skip(next).position(&fits) {
                return self.seen.drain(..=next + i).collect();
            }
            next = self.seen.len();
            match self.events.recv_timeout(end.saturating_duration_since(Instant::now())) {
                Ok(v) => self.seen.push(v),
                Err(_) => panic!("no {what}; seen: {:?}", self.names()),
            }
        }
    }

    /// Takes all events not waited for that are here already; those of a command are when its result is.
    fn take(&mut self) -> Vec<Value> {
        self.seen.extend(self.events.try_iter());
        std::mem::take(&mut self.seen)
    }

    /// Only to see that something does not come: takes everything that arrives within `ms` and returns all events not
    /// waited for. What is expected is waited for, however long it takes.
    fn settle(&mut self, ms: u64) -> Vec<Value> {
        let end = Instant::now() + Duration::from_millis(ms);
        while let Ok(v) = self.events.recv_timeout(end.saturating_duration_since(Instant::now())) {
            self.seen.push(v);
        }
        std::mem::take(&mut self.seen)
    }

    fn result(&mut self, cmd: Value) -> Value {
        let id = self.core.command(&cmd.to_string());
        self.wait(&format!("result of {cmd}"), |e| e["ev"] == "result" && int(&e["id"]) as u64 == id)
    }

    fn ok(&mut self, cmd: Value) -> Value {
        let r = self.result(cmd.clone());
        assert_eq!(r["ok"], true, "{cmd}: {r}");
        r["data"].clone()
    }

    fn error(&mut self, cmd: Value) -> String {
        let r = self.result(cmd.clone());
        assert_eq!(r["ok"], false, "{cmd}: {r}");
        text(&r["error"]).split(':').next().unwrap().to_owned()
    }

    fn query(&self, q: Value) -> Value {
        serde_json::from_str(&self.core.query(&q.to_string())).unwrap()
    }

    fn messages(&self, thread: &str) -> Vec<Value> {
        list(&self.query(json!({"q": "messages", "thread": thread, "limit": 2000}))).to_vec()
    }

    fn message(&self, thread: &str, id: i64) -> Value {
        self.query(json!({"q": "message", "thread": thread, "id": id}))
    }

    fn thread(&self, thread: &str) -> Value {
        self.query(json!({"q": "thread", "thread": thread}))
    }

    /// Id of a loaded message.
    fn find(&self, thread: &str, fits: impl Fn(&Value) -> bool) -> i64 {
        self.messages(thread).iter().find(|m| fits(m)).map(|m| int(&m["id"])).expect("a message of the demo")
    }

    /// Sends and returns the final id.
    fn send(&mut self, cmd: Value) -> i64 {
        let old = int(&self.ok(cmd)["ids"][0]);
        let sent = self.wait("message_id_changed", |e| e["ev"] == "message_id_changed" && int(&e["old_id"]) == old);
        int(&sent["message"]["id"])
    }
}

fn sorted(messages: &[Value]) -> bool {
    messages.windows(2).all(|w| int(&w[0]["id"]) < int(&w[1]["id"]))
}

// ---------------------------------------------------------------------------------------------------------- start

#[test]
fn sample_account_is_there_after_the_start() {
    let rig = start("");
    assert_eq!(rig.query(json!({"q": "account"}))["state"], "registered");
    let threads = rig.query(json!({"q": "threads", "archived": false}));
    let threads = list(&threads);
    assert_eq!(threads.len(), 30);
    assert_eq!(threads[0]["title"], "Hiking group");
    assert!(threads.windows(2).all(|w| text(&w[0]["order"]) >= text(&w[1]["order"])));
    assert!(threads.iter().all(|t| text(&t["order"]).len() == 20));
    let of = |title: &str| threads.iter().find(|t| t["title"] == title).unwrap();
    assert_eq!((&of("Hiking group")["pinned"], &of("Hiking group")["unread_mentions"]), (&json!(true), &json!(1)));
    assert_eq!(of("Mia Sommer")["unread"], 2);
    assert_eq!(of("Mia Sommer")["online"], true);
    assert_eq!(of("Robert Klein")["last_status"], "failed");
    assert_eq!(of("Family")["muted_until"], -1);
    assert_eq!((&of("Tuxling News")["can_send"], &of("Tuxling News")["kind"]), (&json!(false), &json!("channel")));
    assert_eq!(of("View-only pictures")["can_save"], false);
    assert_eq!(of("Notepad")["kind"], "bot");
    assert!(threads.iter().any(|t| t["kind"] == "self"));
    let archive = rig.query(json!({"q": "threads", "archived": true}));
    assert_eq!(archive[0]["title"], "Jonas Winter");
    assert_eq!(list(&rig.query(json!({"q": "threads"}))).len(), 31);
    // Without the muted group.
    assert_eq!(rig.query(json!({"q": "unread_total"})), json!(4));
    assert!(text(&of("Mia Sommer")["avatar"]).starts_with('/') && Path::new(text(&of("Mia Sommer")["avatar"])).exists());
    let messages = rig.messages(HIKERS);
    assert_eq!(messages.len(), 30);
    assert!(sorted(&messages));
}

#[test]
fn directories() {
    let dir = tempfile::tempdir().unwrap();
    std::fs::write(dir.path().join("something"), "").unwrap();
    assert!(claim_dir(dir.path()).is_err());
    let rig = start("");
    let sink = || Box::new(Sink(Mutex::new(channel().0)));
    let second = crate::start_demo(rig.dir.path(), "", sink()).err().unwrap().to_string();
    assert!(second.starts_with("core_running:"), "{second}");
    assert!(rig.core.shutdown());
    assert!(rig.core.shutdown());
    let again = crate::start_demo(rig.dir.path(), "", sink()).unwrap();
    assert!(again.shutdown());
    assert!(crate::start_demo(rig.dir.path(), "[]", sink()).is_err());
}

#[test]
fn commands_that_make_no_sense() {
    let mut rig = start("");
    assert_eq!(rig.error(json!({"cmd": "no_such_command"})), "unknown_command");
    let id = rig.core.command("nonsense");
    assert_eq!(rig.wait("result", |e| e["id"] == id)["error"], "invalid_command");
    assert_eq!(rig.error(json!({"cmd": "send", "thread": MIA, "body": "  "})), "invalid_command");
    assert_eq!(rig.error(json!({"cmd": "send", "thread": "99", "body": "x"})), "not_found");
    assert_eq!(rig.error(json!({"cmd": "keepalive"})), "not_connected");
    assert_eq!(rig.error(json!({"cmd": "auth_start"})), "not_supported");
    assert!(rig.query(json!({"q": "nothing"}))["error"].is_string());
    let mut rig = start(r#"{"state":"unregistered"}"#);
    assert_eq!(rig.error(json!({"cmd": "connect"})), "not_registered");
    assert_eq!(rig.error(json!({"cmd": "thread_open", "thread": MIA})), "not_registered");
}

// -------------------------------------------------------------------------------------------------------- sign-in

#[test]
fn sign_in() {
    let mut rig = start(r#"{"state":"unregistered"}"#);
    assert_eq!(rig.query(json!({"q": "auth"}))["step"], "phone");
    let step = |rig: &mut Rig, name: &str| rig.wait(name, |e| e["ev"] == "auth" && e["step"] == name);
    assert_eq!(rig.error(json!({"cmd": "auth_phone", "phone": "+49 1519"})), "invalid_phone");
    assert_eq!(rig.error(json!({"cmd": "auth_phone", "phone": ""})), "invalid_phone");
    // E-mail
    rig.ok(json!({"cmd": "auth_phone", "phone": "+49 151 4"}));
    step(&mut rig, "email");
    assert_eq!(rig.error(json!({"cmd": "auth_email", "email": "nobody"})), "invalid_email");
    rig.ok(json!({"cmd": "auth_email", "email": "alex@example.org"}));
    assert_eq!(step(&mut rig, "email_code")["hint"], "a***@example.org");
    assert_eq!(rig.error(json!({"cmd": "auth_code", "code": "1"})), "wrong_code");
    rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
    step(&mut rig, "code");
    // Back, then a password
    rig.take();
    rig.ok(json!({"cmd": "auth_start"}));
    step(&mut rig, "phone");
    rig.ok(json!({"cmd": "auth_phone", "phone": "+49 151 2"}));
    let code = step(&mut rig, "code");
    assert_eq!((&code["code_type"], &code["phone"]), (&json!("app"), &json!("+491512")));
    rig.ok(json!({"cmd": "auth_resend"}));
    assert_eq!(step(&mut rig, "code")["code_type"], "sms");
    assert_eq!(rig.error(json!({"cmd": "auth_code", "code": "00000"})), "wrong_code");
    rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
    step(&mut rig, "password");
    assert_eq!(rig.error(json!({"cmd": "auth_password", "password": "x"})), "wrong_password");
    rig.ok(json!({"cmd": "auth_password", "password": "demo"}));
    step(&mut rig, "ready");
    let account = rig.wait("account", |e| e["ev"] == "account_state" && e["state"] == "registered");
    assert_eq!(account["user"], "1000");
    rig.ok(json!({"cmd": "connect"}));
    rig.event("queue_empty");
    // Out and in again, with the QR code
    rig.ok(json!({"cmd": "logout"}));
    let account = rig.wait("account", |e| e["ev"] == "account_state" && e["state"] == "unregistered" && e["reason"] != Value::Null);
    assert_eq!(account["reason"], "logout");
    assert_eq!(rig.query(json!({"q": "threads"})), json!([]));
    step(&mut rig, "phone");
    rig.ok(json!({"cmd": "auth_qr"}));
    assert!(text(&step(&mut rig, "qr")["url"]).starts_with("tg://login"));
    rig.ok(json!({"cmd": "auth_start"}));
    step(&mut rig, "phone");
    rig.ok(json!({"cmd": "auth_qr"}));
    step(&mut rig, "ready");
}

#[test]
fn sign_up() {
    let mut rig = start(r#"{"state":"unregistered"}"#);
    rig.ok(json!({"cmd": "auth_phone", "phone": "+491513"}));
    rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
    let step = rig.wait("register", |e| e["step"] == "register");
    assert!(!text(&step["terms"]).is_empty());
    rig.ok(json!({"cmd": "auth_register", "first_name": "Kim", "last_name": "Newman"}));
    rig.wait("account", |e| e["state"] == "registered");
    assert_eq!(rig.query(json!({"q": "profile"}))["first_name"], "Kim");
}

/// Numbers whose code only comes to the application: no other way but the QR code.
#[test]
fn code_only_in_the_application() {
    for with_code in [true, false] {
        let mut rig = start(r#"{"state":"unregistered"}"#);
        rig.ok(json!({"cmd": "auth_phone", "phone": "+491517"}));
        let step = rig.wait("code", |e| e["ev"] == "auth" && e["step"] == "code");
        assert_eq!((&step["code_type"], &step["next_type"], &step["resend_in"]), (&json!("app"), &json!(""), &json!(0)));
        assert_eq!(rig.error(json!({"cmd": "auth_resend"})), "telegram");
        assert_eq!(rig.query(json!({"q": "auth"}))["step"], "code");
        if with_code {
            rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
        } else {
            rig.ok(json!({"cmd": "auth_qr"}));
            rig.wait("qr", |e| e["ev"] == "auth" && e["step"] == "qr");
        }
        rig.wait("ready", |e| e["ev"] == "auth" && e["step"] == "ready");
    }
}

#[test]
fn session_ended_elsewhere() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "demo", "action": "session_ended"}));
    let account = rig.wait("account", |e| e["ev"] == "account_state" && e["state"] == "unregistered");
    assert_eq!(account["reason"], "session_ended");
    assert_eq!(rig.query(json!({"q": "unread_total"})), json!(0));
}

// ----------------------------------------------------------------------------------------------------- connection

fn states(events: &[Value]) -> Vec<&str> {
    let shown = events.iter().filter(|e| e["ev"] == "connection" || e["ev"] == "queue_empty");
    shown.map(|e| if e["ev"] == "queue_empty" { "queue_empty" } else { text(&e["state"]) }).collect()
}

fn queue_empty(e: &Value) -> bool {
    e["ev"] == "queue_empty"
}

#[test]
fn connection_states() {
    let mut rig = start("");
    rig.ok(json!({"cmd": "connect"}));
    assert_eq!(states(&rig.until("queue_empty", queue_empty)), ["connecting", "online", "queue_empty"]);
    let pong = rig.ok(json!({"cmd": "keepalive"}));
    assert!(pong["rtt_ms"].is_u64());
    rig.ok(json!({"cmd": "keepalive", "ping": false}));
    // Again on an open connection
    rig.ok(json!({"cmd": "connect"}));
    assert_eq!(states(&rig.until("queue_empty", queue_empty)), ["connecting", "online", "queue_empty"]);
    rig.ok(json!({"cmd": "demo", "action": "drop_connection"}));
    assert_eq!(states(&rig.until("queue_empty", queue_empty)), ["connecting", "online", "queue_empty"]);
    rig.ok(json!({"cmd": "network", "type": "wifi", "metered": false}));
    assert_eq!(states(&rig.until("queue_empty", queue_empty)), ["connecting", "online", "queue_empty"]);
    rig.ok(json!({"cmd": "network", "type": "wifi", "metered": true}));
    assert!(states(&rig.settle(100)).is_empty());
    rig.ok(json!({"cmd": "network", "reconnect": true}));
    assert_eq!(states(&rig.until("queue_empty", queue_empty)), ["connecting", "online", "queue_empty"]);
    rig.ok(json!({"cmd": "disconnect"}));
    rig.ok(json!({"cmd": "disconnect"}));
    assert_eq!(states(&rig.take()), ["offline", "offline"]);
    rig.ok(json!({"cmd": "connect", "mode": "drain"}));
    assert_eq!(states(&rig.until("offline", |e| e["state"] == "offline")), ["connecting", "draining", "queue_empty", "offline"]);
    assert!(states(&rig.settle(100)).is_empty());
}

#[test]
fn connecting_while_draining_stays_online() {
    // At every moment of the draining, also while it closes.
    for delay in (0..60).step_by(6).chain((400..460).step_by(6)) {
        let mut rig = start("");
        rig.ok(json!({"cmd": "connect", "mode": "drain"}));
        std::thread::sleep(Duration::from_millis(delay));
        rig.ok(json!({"cmd": "connect", "mode": "persistent"}));
        let mut events = rig.until("online", |e| e["state"] == "online");
        events.extend(rig.until("queue_empty", queue_empty));
        // Nothing of the first one may close it any more.
        events.extend(rig.settle(100));
        let states = states(&events);
        let last = states.iter().rposition(|s| *s == "connecting").unwrap();
        assert_eq!(states[last..], ["connecting", "online", "queue_empty"], "{delay} ms: {states:?}");
    }
}

#[test]
fn draining_waits_for_messages() {
    let mut rig = start("");
    let old = int(&rig.ok(json!({"cmd": "send", "thread": MIA, "body": "on the way"}))["ids"][0]);
    assert_eq!(rig.message(MIA, old)["status"], "pending");
    rig.ok(json!({"cmd": "connect", "mode": "drain"}));
    rig.wait("offline", |e| e["state"] == "offline");
    assert_eq!(rig.message(MIA, old), Value::Null);
    assert!(matches!(text(&rig.messages(MIA).last().unwrap()["status"]), "sent" | "read"));
}

/// TDLib may call itself ready before it has what was missed.
#[test]
fn connecting_fetches_what_was_missed() {
    for (mode, last, expected) in [
        ("drain", "offline", vec!["connecting", "draining", "queue_empty", "offline"]),
        ("persistent", "queue_empty", vec!["connecting", "online", "queue_empty"]),
    ] {
        for time in [50, 700] {
            let mut rig = start("");
            rig.ok(json!({"cmd": "demo", "action": "incoming", "thread": MIA, "text": "late", "late_ms": time}));
            rig.take();
            rig.ok(json!({"cmd": "connect", "mode": mode}));
            let mut events = rig.until(last, |e| e["ev"] == last || e["state"] == last);
            events.extend(rig.settle(500));
            assert_eq!(states(&events), expected, "{mode}, {time} ms");
            let notified = events.iter().position(|e| e["ev"] == "notify" && e["body"] == "late").expect("a notification");
            assert!(notified < events.iter().position(queue_empty).unwrap(), "{mode}, {time} ms");
        }
    }
}

#[test]
fn notifications_wait_for_the_connection() {
    let mut rig = start("");
    for (thread, text) in [(MIA, "one"), (MIA, "two"), (FAMILY, "muted")] {
        rig.ok(json!({"cmd": "demo", "action": "incoming", "thread": thread, "text": text}));
    }
    assert!(!rig.settle(30).iter().any(|e| e["ev"] == "message_new" || e["ev"] == "notify"));
    rig.ok(json!({"cmd": "connect"}));
    let mut events = rig.until("queue_empty", queue_empty);
    events.extend(rig.settle(50));
    let at = |name: &str| events.iter().position(|e| e["ev"] == name).unwrap();
    let online = events.iter().position(|e| e["state"] == "online").unwrap();
    assert!(at("message_new") < online && online < at("notify") && at("notify") < at("queue_empty"));
    let notified: Vec<&str> = events.iter().filter(|e| e["ev"] == "notify").map(|e| text(&e["body"])).collect();
    assert_eq!(notified, ["one", "two"]);
}

// ------------------------------------------------------------------------------------------------------- messages

#[test]
fn sending_changes_the_id() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "thread_open", "thread": MIA}));
    rig.take();
    let id = rig.core.command(&json!({"cmd": "send", "thread": MIA, "body": "Hello 👋 you",
        "styles": [{"start": 9, "length": 3, "style": "bold"}]}).to_string());
    let events = rig.until("the message as read", |e| {
        e["ev"] == "thread_updated" && e["thread"]["last_snippet"] == "Hello 👋 you" && e["thread"]["last_status"] == "read"
    });
    let new = events.iter().position(|e| e["ev"] == "message_new").unwrap();
    let result = events.iter().position(|e| e["ev"] == "result" && int(&e["id"]) as u64 == id).unwrap();
    let changed = events.iter().position(|e| e["ev"] == "message_id_changed").unwrap();
    assert!(new < result && result < changed);
    let old = &events[new]["message"]["id"];
    assert_eq!(events[new]["message"]["status"], "pending");
    assert_eq!((&events[result]["data"]["ids"][0], &events[changed]["old_id"]), (old, old));
    let m = rig.messages(MIA).last().unwrap().clone();
    assert_eq!((text(&m["body"]), text(&m["status"])), ("Hello 👋 you", "read"));
    assert_eq!(m["styles"], json!([{"start": 9, "length": 3, "style": "bold", "url": ""}]));
    assert_eq!(rig.message(MIA, int(old)), Value::Null);
    assert_eq!(rig.thread(MIA)["last_status"], "read");
}

#[test]
fn a_reply_to_a_pending_message_follows_its_id() {
    let mut rig = connected();
    let first = int(&rig.ok(json!({"cmd": "send", "thread": MIA, "body": "one"}))["ids"][0]);
    let second = rig.send(json!({"cmd": "send", "thread": MIA, "body": "two", "reply_to": first}));
    let reply = rig.message(MIA, second)["reply_to"].clone();
    assert_ne!(int(&reply["id"]), first);
    assert_eq!((text(&reply["body"]), text(&reply["author"])), ("one", "1000"));
}

#[test]
fn failing_and_sending_again() {
    let mut rig = connected();
    let id = int(&rig.ok(json!({"cmd": "send", "thread": MIA, "body": "fail"}))["ids"][0]);
    let failed = rig.wait("failed", |e| e["ev"] == "message_updated" && e["message"]["status"] == "failed");
    assert_eq!(failed["message"]["id"], id);
    assert!(!text(&failed["message"]["error"]).is_empty());
    assert_eq!(rig.event("error")["scope"], "send");
    let again = int(&rig.ok(json!({"cmd": "resend", "thread": MIA, "id": id}))["ids"][0]);
    assert_eq!(rig.wait("removed", |e| e["ev"] == "message_removed")["ids"], json!([id]));
    rig.wait("failed", |e| e["ev"] == "message_updated" && e["message"]["id"] == again && e["message"]["status"] == "failed");
}

#[test]
fn files_and_albums() {
    let mut rig = connected();
    let outbox = rig.query(json!({"q": "paths"}))["outbox"].clone();
    let path = |n: &str| Path::new(text(&outbox)).join(n);
    for i in 0..12 {
        image::RgbImage::new(40, 30).save(path(&format!("{i}.png"))).unwrap();
    }
    std::fs::write(path("note.txt"), "text").unwrap();
    std::fs::write(path("voice.ogg"), "ogg").unwrap();
    let mut attachments: Vec<Value> = (0..12).map(|i| json!({"path": path(&format!("{i}.png"))})).collect();
    attachments.push(json!({"path": path("note.txt")}));
    let ids = rig.ok(json!({"cmd": "send", "thread": MIA, "body": "Pictures", "attachments": attachments}))["ids"].clone();
    assert_eq!(list(&ids).len(), 13);
    for _ in 0..13 {
        rig.event("message_id_changed");
    }
    let sent: Vec<Value> = rig.messages(MIA).into_iter().rev().take(13).rev().collect();
    let album = |i: usize| text(&sent[i]["album"]).to_owned();
    assert!(!album(0).is_empty() && album(0) == album(9) && album(9) != album(10) && album(10) == album(11));
    assert_eq!(album(12), "");
    assert_eq!((text(&sent[0]["body"]), text(&sent[1]["body"])), ("Pictures", ""));
    let part = &sent[0]["attachments"][0];
    assert_eq!((text(&part["kind"]), &part["width"], text(&part["state"])), ("image", &json!(40), "ready"));
    assert_eq!((text(&sent[12]["attachments"][0]["kind"]), text(&sent[12]["attachments"][0]["name"])), ("file", "note.txt"));
    let voice = json!([{"path": path("voice.ogg"), "voice_note": true, "duration_ms": 2400}]);
    let id = rig.send(json!({"cmd": "send", "thread": MIA, "attachments": voice}));
    let part = rig.message(MIA, id)["attachments"][0].clone();
    assert_eq!((&part["voice_note"], &part["duration_ms"]), (&json!(true), &json!(2000)));
}

#[test]
fn loading_older_messages() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "thread_open", "thread": HIKERS}));
    let mut before = int(&rig.messages(HIKERS)[0]["id"]);
    let mut pages = 0;
    loop {
        let r = rig.ok(json!({"cmd": "history_load", "thread": HIKERS, "before_id": before, "limit": 40}));
        let messages = rig.messages(HIKERS);
        assert!(sorted(&messages));
        let older = messages.iter().filter(|m| int(&m["id"]) < before).count();
        assert_eq!(int(&r["count"]) as usize, older.min(40));
        assert!(older > 0 || flag(&r["end"]));
        before = int(&messages[0]["id"]);
        pages += 1;
        if flag(&r["end"]) {
            break;
        }
        assert!(pages < 10);
    }
    assert!(rig.messages(HIKERS).len() > 130);
    assert_eq!(rig.messages(HIKERS)[0]["body"], "group_created");
    assert!(!rig.settle(20).iter().any(|e| e["ev"] == "message_new"));
    // Not shown any more: only the newest are kept, the rest is loaded again.
    rig.ok(json!({"cmd": "thread_close", "thread": HIKERS}));
    assert_eq!(rig.messages(HIKERS).len(), 30);
    let target = 5 << 20;
    rig.ok(json!({"cmd": "history_load", "thread": HIKERS, "until_id": target}));
    assert_eq!(rig.messages(HIKERS).iter().filter(|m| int(&m["id"]) == target).count(), 1);
    assert_eq!(rig.error(json!({"cmd": "history_load", "thread": HIKERS, "until_id": target + 1})), "not_found");
}

#[test]
fn older_messages_without_a_connection() {
    let mut rig = start("");
    let mut before = int(&rig.messages(HIKERS)[0]["id"]);
    let mut loaded = 0;
    // The newer part is on the device, the rest is not.
    let error = loop {
        let r = rig.result(json!({"cmd": "history_load", "thread": HIKERS, "before_id": before, "limit": 20}));
        if r["ok"] == false {
            break r["error"].clone();
        }
        assert_eq!(r["data"]["end"], false);
        loaded += int(&r["data"]["count"]);
        before = int(&rig.messages(HIKERS)[0]["id"]);
        assert!(loaded < 100);
    };
    assert_eq!(error, "offline");
    assert!(loaded > 20);
}

#[test]
fn others_act() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "demo", "action": "typing", "thread": MIA, "started": true}));
    assert_eq!(rig.event("typing")["started"], true);
    assert_eq!(list(&rig.thread(MIA)["typing"]).len(), 1);
    rig.ok(json!({"cmd": "demo", "action": "incoming", "thread": MIA, "text": "Well?"}));
    assert_eq!(rig.event("typing")["started"], false);
    let id = int(&rig.event("message_new")["message"]["id"]);
    let note = rig.event("notify");
    assert_eq!((&note["message_id"], text(&note["title"]), text(&note["body"])), (&json!(id), "Mia Sommer", "Well?"));
    assert_eq!(note["at"], rig.message(MIA, id)["ts"]);
    assert!((0..60_000).contains(&(now_ms() - int(&note["at"]))));
    assert_eq!(rig.thread(MIA)["unread"], 3);
    rig.ok(json!({"cmd": "demo", "action": "react", "thread": MIA, "id": id, "emoji": "🔥"}));
    let m = rig.wait("reaction", |e| e["ev"] == "message_updated" && e["message"]["id"] == id && e["message"]["reactions"] != json!([]));
    assert_eq!(m["message"]["reactions"][0], json!({"emoji": "🔥", "custom": "", "count": 1, "mine": false, "authors": [MIA]}));
    rig.ok(json!({"cmd": "demo", "action": "edit", "thread": MIA, "id": id, "text": "All right"}));
    let m = rig.wait("edit", |e| e["ev"] == "message_updated" && e["message"]["edited"] == true && e["message"]["id"] == id);
    assert_eq!(m["message"]["body"], "All right");
    assert_eq!(rig.thread(MIA)["last_snippet"], "All right");
    rig.ok(json!({"cmd": "demo", "action": "delete", "thread": MIA, "id": id}));
    assert_eq!(rig.event("message_removed")["ids"], json!([id]));
    assert_eq!((&rig.thread(MIA)["unread"], &rig.thread(MIA)["last_snippet"]), (&json!(2), &json!("Will you bring the camera?")));
}

#[test]
fn others_read() {
    let mut rig = connected();
    let id = rig.send(json!({"cmd": "send", "thread": FAMILY, "body": "I am here"}));
    assert_eq!(rig.message(FAMILY, id)["status"], "sent");
    rig.ok(json!({"cmd": "demo", "action": "read", "thread": FAMILY}));
    rig.wait("read", |e| e["ev"] == "thread_updated" && int(&e["thread"]["last_read_outbox_id"]) == id);
    assert_eq!((&rig.message(FAMILY, id)["status"], &rig.thread(FAMILY)["last_status"]), (&json!("read"), &json!("read")));
}

#[test]
fn reading() {
    let mut rig = connected();
    rig.ok(json!({"cmd": "thread_open", "thread": HIKERS}));
    let first = rig.find(HIKERS, |m| m["mentions_me"] == true);
    rig.ok(json!({"cmd": "mark_read", "thread": HIKERS, "up_to_id": first}));
    let t = rig.thread(HIKERS);
    assert_eq!((&t["unread"], &t["unread_mentions"], &t["last_read_inbox_id"]), (&json!(1), &json!(0), &json!(first)));
    rig.ok(json!({"cmd": "mark_read", "thread": MIA}));
    assert_eq!(rig.thread(MIA)["unread"], 0);
    assert_eq!(rig.query(json!({"q": "unread_total"})), json!(1));
    rig.ok(json!({"cmd": "thread_mark_unread", "thread": MIA, "marked": true}));
    assert_eq!(rig.thread(MIA)["marked_unread"], true);
    rig.ok(json!({"cmd": "mark_read", "thread": MIA}));
    assert_eq!(rig.thread(MIA)["marked_unread"], false);
}

#[test]
fn downloads() {
    let mut rig = connected();
    let id = rig.find(FAMILY, |m| m["attachments"][0]["kind"] == "video");
    assert_eq!(rig.message(FAMILY, id)["attachments"][0]["state"], "remote");
    let state = |s: &'static str| move |e: &Value| e["ev"] == "message_updated" && e["message"]["attachments"][0]["state"] == s;
    rig.ok(json!({"cmd": "download", "thread": FAMILY, "id": id, "index": 0}));
    rig.wait("loading", state("loading"));
    rig.ok(json!({"cmd": "download_cancel", "thread": FAMILY, "id": id, "index": 0}));
    rig.wait("remote", state("remote"));
    rig.ok(json!({"cmd": "download", "thread": FAMILY, "id": id, "index": 0}));
    let done = rig.wait("ready", state("ready"));
    assert!(Path::new(text(&done["message"]["attachments"][0]["file"])).exists());
    assert_eq!(rig.error(json!({"cmd": "download", "thread": FAMILY, "id": id, "index": 7})), "not_found");
}

/// Runs every command that `with_account` knows and that is not covered above; also feeds the schema check.
fn everything(rig: &mut Rig) {
    rig.ok(json!({"cmd": "app_active", "active": true}));
    rig.ok(json!({"cmd": "thread_open", "thread": MIA}));
    rig.ok(json!({"cmd": "typing", "thread": MIA, "started": true}));
    rig.ok(json!({"cmd": "typing", "thread": MIA, "started": false}));
    // Draft, mute, pin, archive
    rig.ok(json!({"cmd": "set_draft", "thread": MIA, "text": "Draft"}));
    assert_eq!(rig.thread(MIA)["draft"], "Draft");
    let id = rig.send(json!({"cmd": "send", "thread": MIA, "body": "Text"}));
    assert_eq!(rig.thread(MIA)["draft"], "");
    rig.ok(json!({"cmd": "thread_mute", "thread": MIA, "until": -1}));
    assert_eq!(rig.thread(MIA)["muted_until"], -1);
    let until = crate::json::now_ms() + 3_600_000;
    rig.ok(json!({"cmd": "thread_mute", "thread": MIA, "until": until}));
    assert!((int(&rig.thread(MIA)["muted_until"]) - until).abs() < 5000);
    rig.ok(json!({"cmd": "thread_mute", "thread": MIA, "until": 0}));
    assert_eq!(rig.thread(MIA)["muted_until"], 0);
    rig.ok(json!({"cmd": "thread_pin", "thread": MIA, "pinned": true}));
    assert_eq!(rig.thread(MIA)["pinned"], true);
    rig.ok(json!({"cmd": "thread_archive", "thread": MIA, "archived": true}));
    assert_eq!(rig.thread(MIA)["archived"], true);
    rig.ok(json!({"cmd": "thread_archive", "thread": MIA, "archived": false}));
    assert_eq!(rig.thread(MIA)["archived"], false);
    // Changing messages
    let p = rig.ok(json!({"cmd": "message_properties", "thread": MIA, "id": id}));
    assert!(flag(&p["can_edit"]) && flag(&p["can_delete_all"]) && !list(&p["reactions"]).is_empty());
    rig.ok(json!({"cmd": "edit", "thread": MIA, "id": id, "body": "New text"}));
    assert_eq!((text(&rig.message(MIA, id)["body"]), &rig.message(MIA, id)["edited"]), ("New text", &json!(true)));
    rig.ok(json!({"cmd": "react", "thread": MIA, "id": id, "emoji": "👍"}));
    assert_eq!(rig.message(MIA, id)["reactions"][0]["mine"], true);
    rig.ok(json!({"cmd": "react", "thread": MIA, "id": id, "emoji": "👍", "remove": true}));
    assert_eq!(rig.message(MIA, id)["reactions"], json!([]));
    let photo = rig.find(MIA, |m| m["attachments"][0]["kind"] == "image");
    let copy = int(&rig.ok(json!({"cmd": "forward", "thread": MIA, "ids": [id, photo], "to": "1000"}))["ids"][0]);
    let sent = rig.wait("forwarded", |e| e["ev"] == "message_id_changed" && int(&e["old_id"]) == copy);
    assert_eq!(sent["message"]["forwarded_from"], "Mia Sommer");
    rig.ok(json!({"cmd": "delete", "thread": MIA, "ids": [id], "scope": "everyone"}));
    assert_eq!(rig.message(MIA, id), Value::Null);
    let voice = rig.find("1002", |m| m["attachments"][0]["voice_note"] == true);
    assert_eq!(rig.message("1002", voice)["unopened"], true);
    rig.ok(json!({"cmd": "content_open", "thread": "1002", "id": voice}));
    assert_eq!(rig.message("1002", voice)["unopened"], false);
    let poll = rig.find(HIKERS, |m| m["kind"] == "poll");
    rig.ok(json!({"cmd": "poll_vote", "thread": HIKERS, "id": poll, "options": [1]}));
    let p = rig.message(HIKERS, poll)["poll"].clone();
    assert_eq!((&p["options"][1]["mine"], &p["options"][1]["votes"], &p["voters"]), (&json!(true), &json!(4), &json!(11)));
    rig.ok(json!({"cmd": "poll_vote", "thread": HIKERS, "id": poll, "options": []}));
    assert_eq!(rig.message(HIKERS, poll)["poll"]["voters"], 10);
    // Search
    let found = rig.ok(json!({"cmd": "search", "text": "CAFÉ", "limit": 5}));
    assert_eq!(list(&found["messages"]).len(), 5);
    let more = rig.ok(json!({"cmd": "search", "text": "CAFÉ", "limit": 50, "from": found["next"]}));
    assert!(!list(&more["messages"]).is_empty() && more["next"] == "");
    let here = rig.ok(json!({"cmd": "search", "text": "CAFÉ", "thread": HIKERS, "limit": 5}));
    let next = rig.ok(json!({"cmd": "search", "text": "CAFÉ", "thread": HIKERS, "limit": 5, "from": here["next"]}));
    assert!(int(&next["messages"][0]["id"]) < int(&here["messages"][4]["id"]));
    let found = rig.ok(json!({"cmd": "search", "text": "tuxling"}));
    let kinds: Vec<&str> = list(&found["threads"]).iter().map(|t| text(&t["title"])).collect();
    assert!(kinds.contains(&"Tuxling News") && kinds.contains(&"Tuxling Community"), "{kinds:?}");
    // People
    let found = rig.ok(json!({"cmd": "contact_lookup", "phone": "+4915100000002"}));
    assert_eq!((text(&found["user"]), text(&found["name"])), ("1002", "Lena Vogt"));
    assert_eq!(rig.ok(json!({"cmd": "contact_lookup", "username": "@miasommer"}))["thread"], MIA);
    assert_eq!(rig.error(json!({"cmd": "contact_lookup", "username": "nobody"})), "not_found");
    assert_eq!(rig.ok(json!({"cmd": "chat_with", "user": "1005"}))["thread"], "1005");
    rig.ok(json!({"cmd": "user_load", "user": MIA}));
    assert_eq!(rig.query(json!({"q": "user", "user": MIA}))["bio"], "Always up for a coffee");
    rig.ok(json!({"cmd": "block", "user": "1003", "blocked": true}));
    assert_eq!(rig.thread("1003")["blocked"], true);
    rig.ok(json!({"cmd": "block", "user": "1003", "blocked": false}));
    assert_eq!(rig.thread("1003")["blocked"], false);
    assert_eq!(list(&rig.query(json!({"q": "contacts", "filter": "mia"}))).len(), 1);
    // Groups
    let r = rig.ok(json!({"cmd": "group_load", "thread": HIKERS, "offset": 0}));
    assert_eq!((&r["count"], &r["end"]), (&json!(32), &json!(false)));
    let r = rig.ok(json!({"cmd": "group_load", "thread": HIKERS, "offset": 32}));
    assert_eq!((&r["count"], &r["end"]), (&json!(0), &json!(true)));
    let g = rig.query(json!({"q": "group", "thread": HIKERS}));
    assert_eq!((list(&g["members"]).len(), &g["members"][0]["role"]), (32, &json!("owner")));
    assert_eq!((&g["members_complete"], &g["description"]), (&json!(true), &json!("Out every other Sunday.")));
    assert_eq!(rig.ok(json!({"cmd": "group_load", "thread": FAMILY}))["end"], true);
    assert_eq!(list(&rig.query(json!({"q": "group", "thread": FAMILY}))["members"]).len(), 3);
    rig.ok(json!({"cmd": "group_load", "thread": NEWS}));
    assert_eq!(rig.query(json!({"q": "group", "thread": NEWS}))["can_get_members"], false);
    assert_eq!(rig.error(json!({"cmd": "group_load", "thread": MIA})), "not_supported");
    // Links
    let link = |rig: &mut Rig, url: &str| rig.ok(json!({"cmd": "link_resolve", "url": url}));
    let r = link(rig, "https://t.me/tuxling_community");
    assert_eq!((text(&r["type"]), text(&r["title"])), ("thread", "Tuxling Community"));
    let community = text(&r["thread"]).to_owned();
    assert_eq!((&rig.thread(&community)["joined"], &rig.thread(&community)["listed"]), (&json!(false), &json!(false)));
    assert_eq!(rig.ok(json!({"cmd": "thread_join", "thread": community}))["thread"], community.as_str());
    assert_eq!((&rig.thread(&community)["joined"], &rig.thread(&community)["listed"]), (&json!(true), &json!(true)));
    assert_eq!(int(&link(rig, "https://t.me/tuxling_demo/2")["id"]), 2 << 20);
    let r = link(rig, "https://t.me/+DemoInvite");
    assert_eq!((text(&r["type"]), int(&r["member_count"])), ("join", 23));
    let joined = rig.ok(json!({"cmd": "link_join", "url": "https://t.me/+DemoInvite"}));
    assert_eq!(rig.thread(text(&joined["thread"]))["joined"], true);
    assert_eq!(link(rig, "https://t.me/+DemoInvite")["type"], "thread");
    assert_eq!(link(rig, "https://t.me/a/b/c")["type"], "unsupported");
    // Leaving and deleting
    rig.ok(json!({"cmd": "thread_delete", "thread": community}));
    rig.wait("gone", |e| e["ev"] == "thread_removed" && e["thread"] == community.as_str());
    rig.ok(json!({"cmd": "thread_delete", "thread": "1100", "scope": "everyone"}));
    rig.wait("gone", |e| e["ev"] == "thread_removed" && e["thread"] == "1100");
    assert!(rig.messages("1100").is_empty());
    // The own profile
    let picture = rig.dir.path().join("outbox/me.png");
    image::RgbImage::new(20, 20).save(&picture).unwrap();
    rig.ok(json!({"cmd": "profile_set", "first_name": "Sascha", "bio": "New here", "avatar": picture}));
    let p = rig.query(json!({"q": "profile"}));
    assert_eq!((text(&p["first_name"]), text(&p["last_name"]), text(&p["bio"])), ("Sascha", "Berg", "New here"));
    assert_eq!(p["avatar"], json!(picture));
    rig.ok(json!({"cmd": "profile_set", "avatar": ""}));
    assert_eq!(rig.query(json!({"q": "profile"}))["avatar"], "");
    assert_eq!(rig.ok(json!({"cmd": "threads_load", "archived": false, "limit": 50}))["end"], true);
    assert!(int(&rig.query(json!({"q": "storage"}))["files_bytes"]) > 0);
    let bot = "1050";
    rig.send(json!({"cmd": "send", "thread": bot, "body": "Remember this"}));
    rig.wait("answer", |e| e["ev"] == "message_new" && e["message"]["author"] == bot);
}

#[test]
fn all_other_commands() {
    let mut rig = connected();
    everything(&mut rig);
    // The address book of the phone never goes to Telegram.
    assert!(!rig.requests.lock().unwrap().iter().any(|r| kind(r).to_lowercase().contains("importcontact")));
}

/// What TDLib leaves out for a chat that is not shown.
#[test]
fn a_gap_empties_the_window() {
    let rig = start("");
    let mut mirror = crate::mirror::Mirror::default();
    for v in rig.incoming.lock().unwrap().iter().filter(|v| v.get("@extra").is_none()) {
        mirror.apply(v);
    }
    let chat: i64 = MIA.parse().unwrap();
    let message = |id: i64| json!({"@type": "message", "chat_id": chat, "id": id << 20, "date": 1, "content": {}});
    mirror.merge_newest(chat.into(), &[message(3), message(2)]);
    let last = |id: i64| json!({"@type": "updateChatLastMessage", "chat_id": chat, "last_message": message(id), "positions": []});
    let reset = |effects: Vec<crate::mirror::Effect>| {
        effects.iter().any(|e| matches!(e, crate::mirror::Effect::Emit("history_reset", _)))
    };
    mirror.apply(&json!({"@type": "updateNewMessage", "message": message(4)}));
    assert!(!reset(mirror.apply(&last(4))));
    assert!(reset(mirror.apply(&last(9))));
    // A gap found while loading
    mirror.merge_newest(chat.into(), &[message(9)]);
    assert!(!reset(mirror.merge_newest(chat.into(), &[message(10), message(9)])));
    assert!(reset(mirror.merge_newest(chat.into(), &[message(20), message(19)])));
    assert_eq!(kind(mirror.message(chat, 20 << 20).unwrap()), "message");
    assert!(mirror.message(chat, 10 << 20).is_none());
}

#[test]
fn large_accounts() {
    let mut rig = start(r#"{"people": 1000, "chats": 300}"#);
    let mut events = rig.until("contacts_changed", |e| e["ev"] == "contacts_changed");
    // Neither again nor one by one
    events.extend(rig.settle(400));
    let count = |name: &str| events.iter().filter(|e| e["ev"] == name).count();
    assert_eq!(count("contacts_changed"), 1);
    // Each of the first chats once; again only when something was missing at the first time.
    assert!(count("thread_updated") <= 60, "{}", count("thread_updated"));
    assert!(events.len() < 100, "{}", events.len());
    let page = |offset: i64, filter: &str| {
        list(&rig.query(json!({"q": "contacts", "offset": offset, "limit": 50, "filter": filter}))).to_vec()
    };
    let (first, second) = (page(0, ""), page(50, ""));
    assert_eq!((first.len(), second.len()), (50, 50));
    assert!(text(&first[49]["name"]) <= text(&second[0]["name"]) && first[49] != second[0]);
    assert!(page(0, "ext").iter().all(|c| text(&c["name"]).ends_with("Extra")));
    assert_eq!(page(0, "+4915100000001").len(), 1);
    assert!(page(5000, "").is_empty());
    assert_eq!(list(&rig.query(json!({"q": "contacts"}))).len(), 1034);
}

/// Stickers of every format come by themselves, the preview first; not when large or on a metered connection.
#[test]
fn stickers_load_by_themselves() {
    use crate::mirror::{Effect, Mirror};
    let file = |id: i64, size: i64| json!({"@type": "file", "id": id, "size": size, "local": {"can_be_downloaded": true}});
    let wanted = |format: &str, size: i64, metered: bool| {
        let mut mirror = Mirror::default();
        mirror.policy.metered = metered;
        mirror.apply(&json!({"@type": "updateNewChat", "chat": {"id": 5, "type": {"@type": "chatTypePrivate", "user_id": 5}}}));
        mirror.chat_mut(5).unwrap().view.open = true;
        let content = json!({"@type": "messageSticker", "sticker": {"format": {"@type": format},
            "thumbnail": {"file": file(1, 100)}, "sticker": file(2, size)}});
        let mut found: Vec<(i64, i64)> = mirror
            .merge_newest(5.into(), &[json!({"@type": "message", "chat_id": 5, "id": 9, "content": content})])
            .iter()
            .filter_map(|e| if let Effect::Download(id, priority) = e { Some((-priority, *id)) } else { None })
            .collect();
        found.sort_unstable();
        found.into_iter().map(|(_, id)| id).collect::<Vec<_>>()
    };
    for format in ["stickerFormatWebp", "stickerFormatTgs", "stickerFormatWebm"] {
        assert_eq!(wanted(format, 50_000, false), [1, 2], "{format}");
        assert_eq!(wanted(format, 50_000, true), [1], "{format}");
        assert_eq!(wanted(format, 50 << 20, false), [1], "{format}");
    }
}

#[test]
fn pictures_only_on_request() {
    let mut mirror = crate::mirror::Mirror::default();
    let photo = json!({"small": {"@type": "file", "id": 7, "size": 5, "local": {"can_be_downloaded": true}}});
    let user = json!({"@type": "updateUser", "user": {"id": 5, "first_name": "A", "is_contact": true, "profile_photo": photo}});
    let downloads = |effects: Vec<crate::mirror::Effect>| {
        effects.iter().filter(|e| matches!(e, crate::mirror::Effect::Download(7, _))).count()
    };
    assert_eq!(downloads(mirror.apply(&user)), 0);
    assert_eq!(downloads(mirror.want_photo_of(5)), 1);
    assert_eq!(downloads(mirror.want_photo_of(5)), 0);
    let mut rig = connected();
    rig.ok(json!({"cmd": "avatar_load", "ids": ["1001", "chat:-3001", "nonsense", 7]}));
}
