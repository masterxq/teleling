// SPDX-License-Identifier: GPL-3.0-or-later
//! Waking by a push service (Web Push): the registration of this device with Telegram (docs/interface.md, "Push").
//!
//! TDLib keeps the token it registered, but neither tells it nor renews it: the same token again is answered without
//! the server. So the core keeps the values itself, in an option of its own in TDLib's encrypted database, which goes
//! with the account; and every registration starts with taking the earlier one back.

use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::time::Duration;

use anyhow::{bail, Result};
use base64::engine::general_purpose::URL_SAFE_NO_PAD;
use base64::Engine;
use serde_json::{json, Value};
use tracing::{info, warn};

use crate::core::{Core, TdError};
use crate::json::{int, now_ms, text};

pub const COMMANDS: &[&str] = &["push_set", "push_clear"];

/// TDLib keeps options of the application when their names start with "x".
const OPTION: &str = "x_push";
/// Telegram may drop a registration without telling.
const RENEW_AFTER: i64 = 24 * 3600 * 1000;
/// Before a refusal that may pass is tried again, unless the server names a time.
const RETRY_AFTER: i64 = 15 * 60 * 1000;
const TIMEOUT: Duration = Duration::from_secs(10);

#[derive(Clone, Copy, PartialEq, Default)]
enum State {
    #[default]
    Off,
    /// Off, but Telegram does not know yet.
    Clearing,
    Pending,
    Registered,
    Rejected,
}

const STATES: [(State, &str); 5] = [
    (State::Off, "off"),
    (State::Clearing, "clearing"),
    (State::Pending, "pending"),
    (State::Registered, "registered"),
    (State::Rejected, "rejected"),
];

/// Without `Debug`: the values are secret.
#[derive(Clone, Default, PartialEq)]
struct Token {
    endpoint: String,
    p256dh: String,
    auth: String,
}

#[derive(Clone, Default)]
struct Registration {
    token: Token,
    state: State,
    error: String,
    since: i64,
    /// When a refusal is tried again; 0: only on request.
    retry_at: i64,
}

impl Registration {
    fn to_json(&self) -> Value {
        let state = STATES.iter().find(|(s, _)| *s == self.state).map_or("", |(_, name)| name);
        json!({"endpoint": self.token.endpoint, "p256dh": self.token.p256dh, "auth": self.token.auth, "state": state,
            "error": self.error, "since": self.since, "retry_at": self.retry_at})
    }

    fn from_json(v: &Value) -> Self {
        let field = |name: &str| text(&v[name]).to_owned();
        Self {
            token: Token { endpoint: field("endpoint"), p256dh: field("p256dh"), auth: field("auth") },
            state: STATES.iter().find(|(_, name)| v["state"] == *name).map_or(State::Off, |(s, _)| *s),
            error: field("error"),
            since: int(&v["since"]),
            retry_at: int(&v["retry_at"]),
        }
    }

    /// What the application may know.
    fn public(&self) -> Value {
        match self.state {
            State::Off | State::Clearing => off(),
            State::Pending => json!({"state": "pending", "since": self.since}),
            State::Registered => json!({"state": "registered", "since": self.since}),
            State::Rejected => json!({"state": "rejected", "error": self.error, "since": self.since}),
        }
    }

    /// Whether the server has to be asked.
    fn due(&self, now: i64) -> bool {
        match self.state {
            State::Off => false,
            State::Clearing | State::Pending => true,
            // Also when the clock was set back.
            State::Registered => !(0..RENEW_AFTER).contains(&(now - self.since)),
            State::Rejected => self.retry_at != 0 && now >= self.retry_at,
        }
    }
}

pub fn off() -> Value {
    json!({"state": "off", "since": 0})
}

#[derive(Default)]
pub struct Push {
    registration: RefCell<Registration>,
    /// Counts what the application asked for, and accounts; an answer to something earlier does not count.
    generation: Cell<u64>,
    /// One conversation with the server at a time.
    turn: tokio::sync::Mutex<()>,
    /// Signalled when the connection was closed: TDLib would keep the request for the next one.
    cut: tokio::sync::Notify,
}

impl Push {
    fn replace(&self, r: Registration) {
        *self.registration.borrow_mut() = r;
        self.generation.set(self.generation.get() + 1);
    }

    pub fn connection_closed(&self) {
        self.cut.notify_waiters();
    }
}

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    if name == "push_set" { set(core, cmd).await } else { clear(core).await }
}

fn token(cmd: &Value) -> Result<Token> {
    let endpoint = text(&cmd["endpoint"]).trim();
    let http = endpoint.strip_prefix("https://").or_else(|| endpoint.strip_prefix("http://"));
    // TDLib refuses commas.
    let fits = |c: char| c.is_ascii_graphic() && c != ',';
    if !http.is_some_and(|rest| !rest.is_empty() && rest.chars().all(fits)) {
        bail!("invalid_endpoint: not a web address");
    }
    let key = |name: &str| text(&cmd[name]).trim().trim_end_matches('=').to_owned();
    let token = Token { endpoint: endpoint.to_owned(), p256dh: key("p256dh"), auth: key("auth") };
    let bytes = |key: &str| URL_SAFE_NO_PAD.decode(key).unwrap_or_default();
    // An uncompressed point of the curve P-256, and 16 bytes.
    let point = bytes(&token.p256dh);
    if point.len() != 65 || point[0] != 4 || bytes(&token.auth).len() != 16 {
        bail!("invalid_endpoint: not the keys of a Web Push subscription");
    }
    Ok(token)
}

async fn set(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let token = token(cmd)?;
    let old = core.push.registration.borrow().clone();
    let same = old.token == token;
    let settled = match old.state {
        State::Registered => !old.due(now_ms()),
        State::Rejected => old.retry_at > now_ms(),
        _ => false,
    };
    if !(same && settled) {
        // What is under way with the same values goes on.
        if !(same && old.state == State::Pending) {
            let since = if same { old.since } else { 0 };
            core.push.replace(Registration { token, state: State::Pending, since, ..Default::default() });
            save(core).await?;
            publish(core);
        }
        spawn_sync(core);
    }
    Ok(json!({}))
}

async fn clear(core: &Rc<Core>) -> Result<Value> {
    core.push.replace(Registration { state: State::Clearing, ..Default::default() });
    save(core).await?;
    publish(core);
    spawn_sync(core);
    Ok(json!({}))
}

/// Reads what was asked for in an earlier run.
pub async fn load(core: &Rc<Core>) {
    match core.request(json!({"@type": "getOption", "name": OPTION})).await {
        Ok(option) => {
            let stored = serde_json::from_str(text(&option["value"])).unwrap_or(Value::Null);
            core.push.replace(Registration::from_json(&stored));
            publish(core);
        }
        Err(_) => warn!("cannot read the push registration"),
    }
}

/// The account is gone, and what was stored with it.
pub fn reset(core: &Core) {
    core.push.replace(Registration::default());
    core.push.connection_closed();
    publish(core);
}

async fn save(core: &Core) -> Result<()> {
    let value = {
        let r = core.push.registration.borrow();
        match r.state {
            State::Off => json!({"@type": "optionValueEmpty"}),
            _ => json!({"@type": "optionValueString", "value": r.to_json().to_string()}),
        }
    };
    core.request(json!({"@type": "setOption", "name": OPTION, "value": value})).await.map(|_| ())
}

fn publish(core: &Core) {
    let state = core.push.registration.borrow().public();
    if core.set_push(state.clone()) {
        info!(state = text(&state["state"]), error = text(&state["error"]), "push");
        core.emit("push_state", state);
    }
}

/// Takes the registration back while signing out, without waiting for it.
pub fn sign_out(core: &Core) {
    if core.connection.ready() && core.push.registration.borrow().state != State::Off {
        core.send(request(&Token::default()));
    }
}

/// An empty token takes the registered one back.
fn request(token: &Token) -> Value {
    json!({"@type": "registerDevice", "other_user_ids": [], "device_token": {"@type": "deviceTokenWebPush",
        "endpoint": token.endpoint, "p256dh_base64url": token.p256dh, "auth_base64url": token.auth}})
}

/// Does what is due, when there is a connection.
pub fn spawn_sync(core: &Rc<Core>) {
    if core.connection.ready() && core.push.registration.borrow().due(now_ms()) {
        let core = core.clone();
        tokio::task::spawn_local(async move { sync(&core).await });
    }
}

/// Waits until nothing is under way, at most `limit`.
pub async fn settled(core: &Core, limit: Duration) {
    // A task that was only just spawned takes its turn first.
    tokio::task::yield_now().await;
    let _ = tokio::time::timeout(limit, core.push.turn.lock()).await;
}

enum Outcome {
    Done,
    Refused(String),
    /// No connection, or no answer.
    Unknown,
}

async fn sync(core: &Rc<Core>) {
    let _turn = core.push.turn.lock().await;
    while core.connection.ready() && core.push.registration.borrow().due(now_ms()) {
        let wanted = core.push.registration.borrow().clone();
        let generation = core.push.generation.get();
        if wanted.state == State::Registered {
            // From here on nothing is registered, also when the process ends in between. Only told when it fails.
            core.push.registration.borrow_mut().state = State::Pending;
            let _ = save(core).await;
        }
        let outcome = match ask(core, &Token::default()).await {
            // TDLib forgets the earlier token also when the server refuses to.
            Outcome::Unknown => Outcome::Unknown,
            _ if wanted.state == State::Clearing => Outcome::Done,
            _ => ask(core, &wanted.token).await,
        };
        if core.push.generation.get() != generation {
            continue;
        }
        let unknown = matches!(outcome, Outcome::Unknown);
        {
            let mut r = core.push.registration.borrow_mut();
            (r.error, r.retry_at) = (String::new(), 0);
            match outcome {
                Outcome::Done if r.state == State::Clearing => r.state = State::Off,
                Outcome::Done => (r.state, r.since) = (State::Registered, now_ms()),
                Outcome::Refused(error) => {
                    r.state = State::Rejected;
                    r.retry_at = retry_at(&error);
                    r.error = error;
                }
                Outcome::Unknown => {}
            }
        }
        if !unknown {
            // Before it is told: what the application was told outlasts the process.
            let _ = save(core).await;
        }
        publish(core);
        if unknown {
            return;
        }
    }
}

/// When a refusal is worth another try: not when the values or the service do not suit the server.
fn retry_at(error: &str) -> i64 {
    match error.split_once(':') {
        Some(("rate_limited", seconds)) => now_ms() + int(&json!(seconds)).max(1) * 1000,
        _ if matches!(error, "invalid_endpoint" | "not_supported") => 0,
        _ => now_ms() + RETRY_AFTER,
    }
}

async fn ask(core: &Core, token: &Token) -> Outcome {
    let cut = core.push.cut.notified();
    let answer = tokio::select! {
        answer = core.request_for(request(token), TIMEOUT) => answer,
        () = cut => return Outcome::Unknown,
    };
    match answer {
        Ok(_) => Outcome::Done,
        Err(e) if e.is::<TdError>() => Outcome::Refused(e.to_string()),
        Err(_) => Outcome::Unknown,
    }
}
