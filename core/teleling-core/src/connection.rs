// SPDX-License-Identifier: GPL-3.0-or-later
//! The network connection. TDLib connects and reconnects by itself while its network type is not "none"; the
//! application decides when that is (docs/interface.md, "Start, connection").

use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::time::{Duration, Instant};

use anyhow::{bail, Result};
use serde_json::{json, Value};
use tracing::{debug, info};

use crate::core::Core;
use crate::json::{flag, int, text};
use crate::{push, session, topics};

/// How long an open connection may finish sending: when it is closed, and when it was opened to fetch only.
const DISCONNECT_WAIT: Duration = Duration::from_millis(1800);
const DRAIN_WAIT: Duration = Duration::from_secs(20);
/// TDLib tells after 300 ms that it is getting what was missed; when it is faster, not at all.
const UPDATING_SHOWN: Duration = Duration::from_millis(400);
/// How long it stays open for the push registration.
const PUSH_WAIT: Duration = Duration::from_secs(20);

#[derive(Clone, Copy, PartialEq, Debug, Default)]
enum Mode {
    #[default]
    Off,
    /// Signing in or out, without events.
    Login,
    Persistent,
    Drain,
}

pub struct Connection {
    mode: Cell<Mode>,
    /// TDLib has caught up with the server.
    caught_up: Cell<bool>,
    /// Last reported state.
    reported: Cell<&'static str>,
    network: RefCell<String>,
    /// Counts `connect` and `disconnect`; what belongs to an earlier one ends.
    generation: Cell<u64>,
    /// Counts how often the connection was established; what belongs to an earlier time ends.
    round: Cell<u64>,
    /// The `round` that is asking for what was missed, 0 without one.
    fetching: Cell<u64>,
    /// Signalled when `caught_up`, `generation` or `round` changed.
    moved: tokio::sync::Notify,
    /// `connect`, `disconnect` and the end of fetching take turns.
    turn: tokio::sync::Mutex<()>,
    fetched_people: Cell<bool>,
}

impl Default for Connection {
    fn default() -> Self {
        Self {
            mode: Cell::default(),
            caught_up: Cell::new(false),
            reported: Cell::new("offline"),
            network: RefCell::new("other".into()),
            generation: Cell::new(0),
            round: Cell::new(0),
            fetching: Cell::new(0),
            moved: tokio::sync::Notify::new(),
            turn: tokio::sync::Mutex::new(()),
            fetched_people: Cell::new(false),
        }
    }
}

impl Connection {
    /// Whether requests reach the server now.
    pub fn ready(&self) -> bool {
        self.mode.get() != Mode::Off && self.caught_up.get()
    }

    fn next_generation(&self) {
        self.generation.set(self.generation.get() + 1);
        self.moved.notify_waiters();
    }
}

fn network_request(core: &Core) -> Value {
    let name = match core.connection.network.borrow().as_str() {
        "none" => "networkTypeNone",
        "wifi" => "networkTypeWiFi",
        "mobile" => "networkTypeMobile",
        "roaming" => "networkTypeMobileRoaming",
        _ => "networkTypeOther",
    };
    json!({"@type": "setNetworkType", "type": {"@type": name}})
}

fn report(core: &Core, state: &'static str) {
    if core.connection.reported.replace(state) != state {
        info!(state, "connection");
        core.emit("connection", json!({"state": state}));
    }
}

/// The instance is gone, and its connection with it.
pub fn reset(core: &Core) {
    let c = &core.connection;
    c.next_generation();
    c.mode.set(Mode::Off);
    c.caught_up.set(false);
    c.fetched_people.set(false);
    report(core, "offline");
}

/// Signing in and out needs the network whatever the application asked for.
pub fn go_online_for_login(core: &Rc<Core>) {
    if core.connection.mode.get() == Mode::Off {
        core.connection.mode.set(Mode::Login);
        core.send(network_request(core));
    }
}

/// TDLib reports the state of its connection.
pub fn on_state(core: &Rc<Core>, state: &str) {
    debug!(state, "TDLib connection");
    let c = &core.connection;
    // A late "ready" of a connection that was closed meanwhile does not count.
    c.caught_up.set(state == "connectionStateReady" && c.mode.get() != Mode::Off);
    c.moved.notify_waiters();
    if c.caught_up.get() {
        established(core);
    } else {
        // Closing it is reported by who closes it.
        let own = c.mode.get() == Mode::Drain || c.fetching.get() == c.round.get();
        // That it is getting what we asked for is no new connection.
        let fetching = own && state == "connectionStateUpdating";
        if c.mode.get() != Mode::Off && !fetching && matches!(c.reported.get(), "online" | "draining") {
            report(core, "connecting");
        }
        core.set_caught_up(false);
    }
}

/// The connection has caught up: reports it, once per "connecting".
fn established(core: &Rc<Core>) {
    let c = &core.connection;
    let drain = match c.mode.get() {
        Mode::Persistent => false,
        Mode::Drain => true,
        Mode::Off | Mode::Login => return,
    };
    if c.reported.get() != "connecting" {
        return;
    }
    report(core, if drain { "draining" } else { "online" });
    crate::account::spawn_check_new_login(core);
    c.round.set(c.round.get() + 1);
    c.moved.notify_waiters();
    let (core, generation, round) = (core.clone(), c.generation.get(), c.round.get());
    tokio::task::spawn_local(async move {
        let c = &core.connection;
        let current = || c.generation.get() == generation && c.round.get() == round;
        // In every mode: a phone woken by a push opens a connection to stay, and sleeps again after `queue_empty`.
        c.fetching.set(round);
        fetch_missed(&core, current).await;
        if c.fetching.get() == round {
            c.fetching.set(0);
        }
        if !current() || !c.caught_up.get() {
            return;
        }
        core.set_caught_up(true);
        topics::refresh_shown(&core);
        topics::settled(&core).await;
        if c.generation.get() != generation {
            return;
        }
        core.emit("queue_empty", json!({}));
        // Here too: a sleeping phone only ever fetches.
        push::spawn_sync(&core);
        if drain {
            wait_sent(&core, DRAIN_WAIT).await;
            push::settled(&core, PUSH_WAIT).await;
            let _turn = c.turn.lock().await;
            if c.generation.get() == generation {
                go_offline(&core).await;
                report(&core, "offline");
            }
        } else if !c.fetched_people.replace(true) {
            fetch_people(&core).await;
        }
    });
}

/// Returns when everything that was missed has arrived, or when `current` ends.
///
/// TDLib asks for it by itself only when the server has forgotten the session. After a short time without a connection
/// it has not, and TDLib calls itself ready while the server is still sending. So this asks in any case.
async fn fetch_missed(core: &Core, current: impl Fn() -> bool) {
    let c = &core.connection;
    let shown = tokio::time::sleep(UPDATING_SHOWN);
    // Answered at once; nothing is asked twice when TDLib is at it already.
    let _ = core.request(json!({"@type": "testGetDifference"})).await;
    shown.await;
    loop {
        let moved = c.moved.notified();
        if !current() {
            return;
        }
        if c.caught_up.get() {
            break;
        }
        moved.await;
    }
    // Large groups and channels are asked for one by one after that; these answers come before this one.
    let _ = ping(core, Duration::from_secs(10)).await;
}

/// Contacts and the own profile, once per run.
async fn fetch_people(core: &Core) {
    let me = core.mirror().me();
    let contacts = core.request(json!({"@type": "getContacts"})).await;
    let profile = core.request(json!({"@type": "getUserFullInfo", "user_id": me})).await;
    if contacts.is_err() || profile.is_err() {
        core.connection.fetched_people.set(false);
    }
}

/// Asks the server for a sign of life; everything it sent before has been taken over when this returns.
async fn ping(core: &Core, timeout: Duration) -> Result<()> {
    core.request_for(json!({"@type": "testNetwork"}), timeout).await.map(|_| ())
}

async fn wait_sent(core: &Core, limit: Duration) {
    let all_sent = async {
        loop {
            let done = core.sending_done.notified();
            if !core.mirror().sending() || !core.connection.ready() {
                return;
            }
            done.await;
        }
    };
    let _ = tokio::time::timeout(limit, all_sent).await;
}

async fn go_offline(core: &Rc<Core>) {
    let c = &core.connection;
    c.mode.set(Mode::Off);
    c.caught_up.set(false);
    core.set_caught_up(false);
    core.push.connection_closed();
    let _ = core.request(json!({"@type": "setNetworkType", "type": {"@type": "networkTypeNone"}})).await;
}

pub async fn connect(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.require_registered()?;
    let c = &core.connection;
    let _turn = c.turn.lock().await;
    let mode = if text(&cmd["mode"]) == "drain" { Mode::Drain } else { Mode::Persistent };
    let before = c.mode.replace(mode);
    c.next_generation();
    // An open connection reports like a new one: the application waits for its `queue_empty`.
    c.reported.set("");
    report(core, "connecting");
    if before == Mode::Off {
        core.request(network_request(core)).await?;
    } else if c.caught_up.get() {
        established(core);
    }
    Ok(json!({}))
}

pub async fn disconnect(core: &Rc<Core>) -> Result<Value> {
    let c = &core.connection;
    let _turn = c.turn.lock().await;
    c.next_generation();
    // Without an account the network stays on for signing in.
    if c.mode.get() != Mode::Off && core.require_registered().is_ok() {
        let started = Instant::now();
        wait_sent(core, DISCONNECT_WAIT).await;
        push::settled(core, DISCONNECT_WAIT.saturating_sub(started.elapsed())).await;
        go_offline(core).await;
    }
    // Exactly one per command, also when there was no connection.
    c.reported.set("");
    report(core, "offline");
    Ok(json!({}))
}

pub async fn keepalive(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let started = Instant::now();
    let timeout = match int(&cmd["timeout_ms"]) {
        ms if ms > 0 => Duration::from_millis(ms as u64),
        _ => Duration::from_secs(5),
    };
    if !core.connection.ready() {
        bail!("not_connected");
    }
    if cmd["ping"].as_bool().unwrap_or(true) {
        match ping(core, timeout).await {
            Err(e) if matches!(e.to_string().as_str(), "timeout" | "offline") => bail!("timeout"),
            other => other?,
        }
    }
    let rtt = started.elapsed().as_millis() as u64;
    // A connection that stays open for days has no other occasion.
    push::spawn_sync(core);
    // The device may sleep afterwards.
    topics::settled(core).await;
    wait_sent(core, DISCONNECT_WAIT).await;
    push::settled(core, DISCONNECT_WAIT).await;
    Ok(json!({"rtt_ms": rtt}))
}

pub async fn network(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    core.set_policy(cmd["metered"].as_bool(), cmd["auto_download_max_bytes"].as_i64());
    let name = text(&cmd["type"]);
    let changed = !name.is_empty() && *core.connection.network.borrow() != name;
    if changed {
        *core.connection.network.borrow_mut() = name.to_owned();
    }
    if (changed || flag(&cmd["reconnect"])) && core.connection.mode.get() != Mode::Off {
        core.request(network_request(core)).await?;
    }
    Ok(json!({}))
}

pub async fn app_active(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    topics::set_active(core, flag(&cmd["active"]));
    if flag(&cmd["active"]) {
        crate::account::spawn_check_new_login(core);
    }
    session::set_option(core, "online", flag(&cmd["active"])).await?;
    Ok(json!({}))
}
