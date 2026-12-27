// SPDX-License-Identifier: GPL-3.0-or-later
//! Core thread: takes commands and everything from TDLib in turn, keeps the mirror current and sends events.
//! Commands run concurrently on it; queries are answered on the calling thread from the mirror.

use std::cell::{Cell, RefCell};
use std::collections::{BTreeSet, HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::rc::Rc;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex, RwLock, RwLockReadGuard, RwLockWriteGuard};
use std::time::Duration;

use anyhow::{anyhow, bail, Context, Result};
use serde_json::{json, Value};
use tokio::sync::mpsc::{self, UnboundedReceiver};
use tokio::sync::oneshot;
use tracing::{debug, info, warn};

use crate::json::{int, kind, set, text};
use crate::mirror::{Effect, Mirror};
use crate::thread::Thread;
use crate::transport::{Connector, Transport};
use crate::{commands, connection, demo, push, session, tdjson, topics, translate};

/// Objects of TDLib handled before the events are sent and commands get their turn.
const BATCH: usize = 500;
/// Requests end before the application gives up on the command.
const REQUEST_TIMEOUT: Duration = Duration::from_secs(50);

/// How long changes are collected while the account is loading, and those of the contacts always.
const COLLECT: Duration = Duration::from_millis(200);

/// Receives events as JSON objects with an "ev" field. Called from the core thread.
pub trait EventSink: Send + Sync + 'static {
    fn deliver(&self, json: &str);
}

/// Start parameters.
#[derive(Debug, Clone)]
pub struct Config {
    pub data_dir: PathBuf,
    pub db_key: String,
}

impl Config {
    pub fn new(data_dir: impl Into<PathBuf>, db_key: impl Into<String>) -> Self {
        let dir = data_dir.into();
        // Events contain absolute paths.
        Self { data_dir: std::path::absolute(&dir).unwrap_or(dir), db_key: db_key.into() }
    }

    pub fn database_dir(&self) -> PathBuf {
        self.data_dir.join("tdlib")
    }

    pub fn files_dir(&self) -> PathBuf {
        self.data_dir.join("files")
    }

    /// Preview pictures made for files that are being sent.
    pub fn previews_dir(&self) -> PathBuf {
        self.outbox_dir().join("previews")
    }

    /// Where the application puts files it is about to send.
    pub fn outbox_dir(&self) -> PathBuf {
        self.data_dir.join("outbox")
    }
}

enum Msg {
    Command(u64, Value),
    Shutdown,
}

/// Passes events on until it is closed; after `close` returns, no delivery is running and none follows.
struct Gate {
    sink: Box<dyn EventSink>,
    open: RwLock<bool>,
}

impl Gate {
    fn close(&self) {
        *self.open.write().unwrap_or_else(|p| p.into_inner()) = false;
    }

    fn emit(&self, ev: &str, mut v: Value) {
        set(&mut v, "ev", json!(ev));
        let open = self.open.read().unwrap_or_else(|p| p.into_inner());
        if *open {
            self.sink.deliver(&v.to_string());
        }
    }
}

/// Data directories with a running core thread (one core per directory and process).
static RUNNING_DIRS: Mutex<Vec<PathBuf>> = Mutex::new(Vec::new());

/// Registration of a data directory in `RUNNING_DIRS`, released when the core thread ends.
struct DirLock(PathBuf);

impl DirLock {
    fn acquire(dir: &Path) -> Result<Self> {
        let dir = dir.canonicalize().unwrap_or_else(|_| dir.to_owned());
        let mut running = RUNNING_DIRS.lock().unwrap_or_else(|p| p.into_inner());
        if running.contains(&dir) {
            bail!("core_running: a core for this data directory is still running");
        }
        running.push(dir.clone());
        Ok(Self(dir))
    }
}

impl Drop for DirLock {
    fn drop(&mut self) {
        RUNNING_DIRS.lock().unwrap_or_else(|p| p.into_inner()).retain(|d| d != &self.0);
    }
}

type SharedMirror = Arc<RwLock<Mirror>>;

/// Handle owned by the embedding application.
pub struct CoreHandle {
    tx: mpsc::UnboundedSender<Msg>,
    next_id: AtomicU64,
    mirror: SharedMirror,
    done: Mutex<Option<std::sync::mpsc::Receiver<()>>>,
    thread: Mutex<Option<std::thread::JoinHandle<()>>>,
    sink: Arc<Gate>,
    config: Config,
    /// `shutdown` was called (dropping the handle then does not wait again).
    stopping: AtomicBool,
}

impl CoreHandle {
    /// Queues a command and returns its id. The outcome arrives as event "result" with this id.
    pub fn command(&self, json: &str) -> u64 {
        let id = self.next_id.fetch_add(1, Ordering::Relaxed);
        match serde_json::from_str::<Value>(json) {
            Ok(v) if v["cmd"].is_string() => {
                if self.tx.send(Msg::Command(id, v)).is_err() {
                    self.sink.emit("result", json!({"id": id, "ok": false, "error": "core_stopped"}));
                }
            }
            _ => self.sink.emit("result", json!({"id": id, "ok": false, "error": "invalid_command"})),
        }
        id
    }

    /// Answers a query from the mirror (`storage`, `paths`: from the data directory).
    pub fn query(&self, json: &str) -> String {
        let q: Value = match serde_json::from_str(json) {
            Ok(q) => q,
            Err(e) => return json!({"error": format!("invalid query: {e}")}).to_string(),
        };
        let answer = match text(&q["q"]) {
            "storage" => Ok(json!({"db_bytes": disk_usage(&self.config.database_dir()),
                "files_bytes": disk_usage(&self.config.files_dir()) + disk_usage(&self.config.outbox_dir())})),
            "paths" => Ok(json!({"data": self.config.data_dir, "files": self.config.files_dir(),
                "outbox": self.config.outbox_dir()})),
            _ => self.mirror.read().unwrap_or_else(|p| p.into_inner()).query(&q),
        };
        answer.unwrap_or_else(|e| json!({"error": e})).to_string()
    }

    /// Stops the core. Waits at most two seconds; messages not sent yet are kept by TDLib. From the call on no
    /// events are delivered any more. Returns whether TDLib is closed and the core thread has ended; after `false`
    /// the database may still be open, the process must not end yet, and `start` for the same data directory fails
    /// (calling `shutdown` again waits once more).
    pub fn shutdown(&self) -> bool {
        self.stopping.store(true, Ordering::Relaxed);
        self.sink.close();
        let _ = self.tx.send(Msg::Shutdown);
        let mut done = self.done.lock().unwrap_or_else(|p| p.into_inner());
        let Some(rx) = done.as_ref() else { return true };
        match rx.recv_timeout(Duration::from_secs(2)) {
            Ok(()) | Err(std::sync::mpsc::RecvTimeoutError::Disconnected) => {
                done.take();
                if let Some(t) = self.thread.lock().unwrap_or_else(|p| p.into_inner()).take() {
                    let _ = t.join();
                }
                true
            }
            Err(std::sync::mpsc::RecvTimeoutError::Timeout) => {
                warn!("core thread did not stop in time");
                false
            }
        }
    }
}

impl Drop for CoreHandle {
    fn drop(&mut self) {
        if self.stopping.load(Ordering::Relaxed) {
            // Already asked to stop; a thread that is still running ends on its own.
            self.sink.close();
            let _ = self.tx.send(Msg::Shutdown);
        } else {
            self.shutdown();
        }
    }
}

/// Bytes of a file or of all files below a directory (0 when missing).
fn disk_usage(path: &Path) -> u64 {
    let Ok(meta) = std::fs::symlink_metadata(path) else { return 0 };
    if !meta.is_dir() {
        return meta.len();
    }
    std::fs::read_dir(path)
        .map(|entries| entries.filter_map(|e| e.ok()).map(|e| disk_usage(&e.path())).sum())
        .unwrap_or(0)
}

/// Starts a core in demo mode (see `crate::demo`): sample account and data, no network. `data_dir` has to be
/// empty or the directory of an earlier demo core; `options` is the JSON object of `demo::Options`.
pub fn start_demo(data_dir: impl Into<PathBuf>, options: &str, sink: Box<dyn EventSink>) -> Result<CoreHandle> {
    let config = Config::new(data_dir, "");
    let options = demo::Options::parse(options).map_err(|e| anyhow!("io: invalid demo options: {e:#}"))?;
    demo::claim_dir(&config.data_dir).map_err(|e| anyhow!("io: {e:#}"))?;
    start_with(config.clone(), Box::new(demo::Demo::new(options, config)), true, sink)
}

/// Starts the core with TDLib. Errors start with a machine-readable class, see docs/interface.md.
pub fn start(config: Config, sink: Box<dyn EventSink>) -> Result<CoreHandle> {
    session::Credentials::find()
        .and_then(|_| start_with(config, Box::new(tdjson::Tdlib), false, sink))
        .inspect_err(|e| warn!(class = e.to_string().split(':').next().unwrap_or_default(), "core start failed"))
}

/// Gives a start error its class unless it has one.
fn classified(e: anyhow::Error) -> anyhow::Error {
    const CLASSES: [&str; 7] =
        ["no_api_credentials", "tdlib_missing", "wrong_key", "db_corrupt", "storage_full", "io", "core_running"];
    let message = format!("{e:#}");
    if CLASSES.contains(&message.split(':').next().unwrap_or_default()) {
        return anyhow!(message);
    }
    let full = e.chain().any(|c| {
        c.downcast_ref::<std::io::Error>().is_some_and(|io| io.kind() == std::io::ErrorKind::StorageFull)
    });
    anyhow!("{}: {message}", if full { "storage_full" } else { "io" })
}

/// Starts a core on any transport; `demo` allows the command `demo`.
pub(crate) fn start_with(
    config: Config,
    connector: Box<dyn Connector>,
    demo: bool,
    sink: Box<dyn EventSink>,
) -> Result<CoreHandle> {
    start_inner(config, connector, demo, sink).map_err(classified)
}

fn start_inner(
    config: Config,
    connector: Box<dyn Connector>,
    demo: bool,
    sink: Box<dyn EventSink>,
) -> Result<CoreHandle> {
    for dir in [config.data_dir.clone(), config.database_dir(), config.files_dir(), config.outbox_dir()] {
        std::fs::create_dir_all(&dir).context("cannot create data directory")?;
    }
    let dir_lock = DirLock::acquire(&config.data_dir)?;
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        let _ = std::fs::set_permissions(&config.data_dir, std::fs::Permissions::from_mode(0o700));
    }
    let sink = Arc::new(Gate { sink, open: RwLock::new(true) });
    let mirror = SharedMirror::default();
    let (tx, rx) = mpsc::unbounded_channel();
    let (ready_tx, ready_rx) = std::sync::mpsc::channel::<Result<()>>();
    let (done_tx, done_rx) = std::sync::mpsc::channel::<()>();
    let (thread_sink, thread_mirror, thread_config) = (sink.clone(), mirror.clone(), config.clone());
    let thread = std::thread::Builder::new()
        .name("teleling-core".into())
        // Reserve only; unoptimized builds keep large futures on the stack.
        .stack_size(8 << 20)
        .spawn(move || {
            let rt = match tokio::runtime::Builder::new_current_thread().enable_all().build() {
                Ok(rt) => rt,
                Err(e) => {
                    let _ = ready_tx.send(Err(e.into()));
                    return;
                }
            };
            let local = tokio::task::LocalSet::new();
            local.block_on(&rt, async move {
                let core = Rc::new(Core::new(thread_config, thread_mirror, thread_sink, connector, demo));
                match session::open(&core).await {
                    Ok(()) => {
                        let _ = ready_tx.send(Ok(()));
                        info!(version = env!("CARGO_PKG_VERSION"), demo, "core started");
                        run(&core, rx).await;
                        session::close(&core).await;
                    }
                    Err(e) => {
                        session::close(&core).await;
                        let _ = ready_tx.send(Err(e));
                    }
                }
            });
            drop(local);
            drop(rt);
            drop(dir_lock);
            let _ = done_tx.send(());
        })?;
    match ready_rx.recv() {
        Ok(Ok(())) => {}
        Ok(Err(e)) => {
            let _ = thread.join();
            return Err(e);
        }
        Err(_) => {
            let _ = thread.join();
            bail!("core thread failed to start");
        }
    }
    Ok(CoreHandle {
        tx,
        next_id: AtomicU64::new(1),
        mirror,
        done: Mutex::new(Some(done_rx)),
        thread: Mutex::new(Some(thread)),
        sink,
        config,
        stopping: AtomicBool::new(false),
    })
}

async fn run(core: &Rc<Core>, mut rx: UnboundedReceiver<Msg>) {
    while let Some(Msg::Command(id, cmd)) = rx.recv().await {
        let core = core.clone();
        tokio::task::spawn_local(async move {
            let name = text(&cmd["cmd"]).to_owned();
            debug!(id, cmd = %name, "command");
            // Boxed: some command futures are large, too much for the stack of debug builds.
            let ev = match Box::pin(commands::dispatch(&core, &name, &cmd)).await {
                Ok(data) => json!({"id": id, "ok": true, "cmd": name, "data": data}),
                Err(e) => {
                    let error = format!("{e:#}");
                    // Only the code: the text may come from the server.
                    warn!(id, cmd = %name, error = error.split(':').next().unwrap_or_default(), "command failed");
                    json!({"id": id, "ok": false, "cmd": name, "error": error})
                }
            };
            core.emit("result", ev);
        });
    }
}

/// An `error` of TDLib; shown as the code of docs/interface.md.
#[derive(Debug)]
pub struct TdError(pub Value);

impl std::fmt::Display for TdError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&crate::errors::code(&self.0))
    }
}

impl std::error::Error for TdError {}

/// Text of a TDLib error.
pub fn td_message(e: &anyhow::Error) -> &str {
    e.downcast_ref::<TdError>().map_or("", |e| text(&e.0["message"]))
}

/// Numeric code of a TDLib error.
pub fn td_code(e: &anyhow::Error) -> i64 {
    e.downcast_ref::<TdError>().map_or(0, |e| int(&e.0["code"]))
}

/// Takes an answer over into the mirror. It runs in the order in which TDLib sent answers and updates; the waiting
/// command only continues later.
pub type Hook = Box<dyn FnOnce(&mut Mirror, &Value) -> Vec<Effect>>;

struct Pending {
    answer: oneshot::Sender<Result<Value>>,
    hook: Option<Hook>,
}

/// State of the core thread. Lives in an `Rc`; borrows and locks are never held across `.await`.
pub struct Core {
    pub config: Config,
    pub demo: bool,
    pub connector: Box<dyn Connector>,
    pub transport: RefCell<Option<Box<dyn Transport>>>,
    mirror: SharedMirror,
    sink: Arc<Gate>,
    pending: RefCell<HashMap<u64, Pending>>,
    next_request: Cell<u64>,
    /// Events that are sent once per batch.
    changed: RefCell<Changed>,
    /// Numbers of the forums, and of all chats, as they were reported last.
    forums: RefCell<HashMap<i64, (usize, bool)>>,
    unread: Cell<i64>,
    /// They are sent a little later.
    flushing: Cell<bool>,
    contacts_due: Cell<bool>,
    /// Files of the collection of stickers and GIFs on their way.
    pub collecting: RefCell<HashSet<i64>>,
    /// Session of the new login to be confirmed, empty without one.
    pub new_login: RefCell<String>,
    pub ads: crate::ads::Ads,
    pub topics: topics::Topics,
    pub push: push::Push,
    pub session: session::Session,
    pub connection: connection::Connection,
    /// Messages are handed to TDLib in the order of the commands, also when preparing a file takes a moment.
    pub send_turn: tokio::sync::Mutex<()>,
    /// Signalled when a message was sent or failed.
    pub sending_done: tokio::sync::Notify,
}

#[derive(Default)]
struct Changed {
    threads: BTreeSet<Thread>,
    users: BTreeSet<i64>,
    groups: BTreeSet<i64>,
    scheduled: BTreeSet<Thread>,
    unread: bool,
    contacts: bool,
    profile: bool,
}

impl Core {
    fn new(config: Config, mirror: SharedMirror, sink: Arc<Gate>, connector: Box<dyn Connector>, demo: bool) -> Self {
        Self {
            config,
            demo,
            connector,
            transport: RefCell::new(None),
            mirror,
            sink,
            pending: RefCell::default(),
            next_request: Cell::new(1),
            changed: RefCell::default(),
            forums: RefCell::default(),
            unread: Cell::new(0),
            flushing: Cell::new(false),
            contacts_due: Cell::new(false),
            collecting: RefCell::default(),
            new_login: RefCell::default(),
            ads: crate::ads::Ads::default(),
            topics: topics::Topics::default(),
            push: push::Push::default(),
            session: session::Session::default(),
            connection: connection::Connection::default(),
            send_turn: tokio::sync::Mutex::new(()),
            sending_done: tokio::sync::Notify::new(),
        }
    }

    pub fn mirror(&self) -> RwLockReadGuard<'_, Mirror> {
        self.mirror.read().unwrap_or_else(|p| p.into_inner())
    }

    fn mirror_mut(&self) -> RwLockWriteGuard<'_, Mirror> {
        self.mirror.write().unwrap_or_else(|p| p.into_inner())
    }

    /// Changes the mirror and carries out what follows.
    pub fn update(self: &Rc<Self>, change: impl FnOnce(&mut Mirror) -> Vec<Effect>) {
        self.change(change);
        self.flush();
    }

    fn change(self: &Rc<Self>, change: impl FnOnce(&mut Mirror) -> Vec<Effect>) {
        let effects = change(&mut self.mirror_mut());
        for e in effects {
            self.carry_out(e);
        }
    }

    pub fn emit(&self, ev: &str, v: Value) {
        self.sink.emit(ev, v);
    }

    fn carry_out(self: &Rc<Self>, effect: Effect) {
        match effect {
            Effect::Emit(ev, v) => self.emit(ev, v),
            Effect::NewLogin(login) => crate::account::show_new_login(self, login),
            Effect::ThreadGone(id) => {
                self.changed.borrow_mut().threads.remove(&id);
                self.emit("thread_removed", json!({"thread": id.to_string()}));
            }
            Effect::NotifyClear(id) => self.emit("notify_clear", json!({"thread": id.to_string()})),
            Effect::Thread(id) => {
                self.changed.borrow_mut().threads.insert(id);
            }
            Effect::User(id) => {
                self.changed.borrow_mut().users.insert(id);
            }
            Effect::Group(id) => {
                self.changed.borrow_mut().groups.insert(id);
            }
            Effect::Scheduled(id) => {
                let mut changed = self.changed.borrow_mut();
                changed.scheduled.insert(id);
                if id.topic != 0 {
                    changed.threads.insert(id);
                }
            }
            Effect::UnreadTotal => self.changed.borrow_mut().unread = true,
            Effect::Contacts => self.changed.borrow_mut().contacts = true,
            Effect::Profile => self.changed.borrow_mut().profile = true,
            Effect::SendingDone => self.sending_done.notify_waiters(),
            Effect::Authorization(state) => session::on_authorization(self, state),
            Effect::Connection(state) => connection::on_state(self, &state),
            Effect::Download(file, priority) => {
                let core = self.clone();
                tokio::task::spawn_local(async move {
                    if commands::download_file(&core, file, priority).await.is_err() {
                        core.update(|m| m.download_ended(file, false));
                    }
                });
            }
            Effect::FetchReply(chat, id) => {
                let core = self.clone();
                tokio::task::spawn_local(async move {
                    let request = json!({"@type": "getRepliedMessage", "chat_id": chat, "message_id": id});
                    let hook: Hook = Box::new(move |m, original| m.add_reply(chat, id, original.clone()));
                    // Fails for deleted messages.
                    let _ = core.request_with(request, hook).await;
                });
            }
            Effect::FetchKeyboard(chat, id) => {
                let core = self.clone();
                tokio::task::spawn_local(async move {
                    let request = json!({"@type": "getMessage", "chat_id": chat, "message_id": id});
                    let hook: Hook = Box::new(move |m, message| m.add_keyboard(chat, message));
                    let _ = core.request_with(request, hook).await;
                });
            }
            Effect::RefreshTopics(chat) => topics::refresh(self, chat),
            Effect::Close(chat) => self.send(json!({"@type": "closeChat", "chat_id": chat})),
            Effect::AskTopics(chat) => topics::ask(self, chat),
            Effect::Reload(thread) => {
                let core = self.clone();
                tokio::task::spawn_local(async move {
                    if let Err(e) = crate::history::load_newest(&core, thread).await {
                        debug!(chat = thread.chat, error = %e, "cannot reload the newest messages");
                    }
                });
            }
        }
    }

    /// Sends the events collected since the last time; while the account is loading only now and then, since the same
    /// chats and people change again and again.
    pub fn flush(self: &Rc<Self>) {
        if self.session.loaded() {
            self.send_changes();
        } else if !self.flushing.replace(true) {
            let core = self.clone();
            tokio::task::spawn_local(async move {
                tokio::time::sleep(COLLECT).await;
                core.flushing.set(false);
                core.send_changes();
            });
        }
    }

    /// Reports changed contacts, collected: the application reads the list again each time.
    fn contacts_changed(self: &Rc<Self>) {
        if !self.contacts_due.replace(true) {
            let core = self.clone();
            tokio::task::spawn_local(async move {
                let loaded = async {
                    while !core.session.loaded() {
                        tokio::time::sleep(COLLECT).await;
                    }
                };
                let _ = tokio::time::timeout(Duration::from_secs(20), loaded).await;
                tokio::time::sleep(COLLECT).await;
                core.contacts_due.set(false);
                core.emit("contacts_changed", json!({}));
            });
        }
    }

    fn send_changes(self: &Rc<Self>) {
        let mut changed = std::mem::take(&mut *self.changed.borrow_mut());
        if changed.contacts {
            self.contacts_changed();
        }
        let mirror = self.mirror();
        if changed.profile && mirror.me() != 0 {
            self.emit("profile_updated", json!({"profile": translate::profile(&mirror)}));
        }
        // Topics change the numbers of their group.
        let forums: BTreeSet<i64> = changed.threads.iter().map(|t| t.chat).filter(|chat| mirror.holds_topics(*chat)).collect();
        for chat in forums {
            let unread = mirror.forum_unread(chat);
            changed.unread = true;
            if self.forums.borrow_mut().insert(chat, unread) != Some(unread) {
                changed.threads.insert(chat.into());
            }
        }
        for id in changed.threads {
            let thread = mirror.chat(id.chat).map_or(Value::Null, |c| translate::thread(&mirror, id, c));
            if thread.is_object() {
                self.emit("thread_updated", json!({"thread": thread}));
            }
        }
        for id in changed.users {
            self.emit("user_updated", json!({"user": translate::contact(&mirror, id)}));
        }
        for id in changed.groups {
            self.emit("group_updated", json!({"thread": id.to_string()}));
        }
        for id in changed.scheduled {
            self.emit("scheduled_changed", json!({"thread": id.to_string()}));
        }
        if changed.unread {
            let unread = mirror.unread_total();
            if self.unread.replace(unread) != unread {
                self.emit("unread_total", json!({"count": unread}));
            }
        }
    }

    /// Passes on what an instance of TDLib sends until it is closed.
    pub async fn receive(self: Rc<Self>, mut incoming: UnboundedReceiver<Value>) {
        while let Some(first) = incoming.recv().await {
            self.take(first);
            for _ in 1..BATCH {
                match incoming.try_recv() {
                    Ok(v) => self.take(v),
                    Err(_) => break,
                }
            }
            self.flush();
            // Lets the commands continue whose answers came.
            tokio::task::yield_now().await;
        }
    }

    fn take(self: &Rc<Self>, v: Value) {
        let Some(extra) = v.get("@extra").map(int) else {
            self.change(|m| m.apply(&v));
            return;
        };
        let Some(p) = self.pending.borrow_mut().remove(&(extra as u64)) else { return };
        if kind(&v) == "error" {
            let _ = p.answer.send(Err(anyhow!(TdError(v))));
            return;
        }
        if let Some(hook) = p.hook {
            self.change(|m| hook(m, &v));
        }
        let _ = p.answer.send(Ok(v));
    }

    /// Forgets the requests of an instance that is gone.
    pub fn drop_requests(&self) {
        self.pending.borrow_mut().clear();
    }

    /// Sends a request whose answer does not matter.
    pub fn send(&self, request: Value) {
        if let Some(t) = &*self.transport.borrow() {
            t.send(&request);
        }
    }

    /// Sends a request to TDLib and waits for the answer.
    pub async fn request(&self, request: Value) -> Result<Value> {
        self.send_request(request, None, REQUEST_TIMEOUT).await
    }

    pub async fn request_with(&self, request: Value, hook: Hook) -> Result<Value> {
        self.send_request(request, Some(hook), REQUEST_TIMEOUT).await
    }

    pub async fn request_with_for(&self, request: Value, hook: Hook, timeout: Duration) -> Result<Value> {
        self.send_request(request, Some(hook), timeout).await
    }

    pub async fn request_for(&self, request: Value, timeout: Duration) -> Result<Value> {
        self.send_request(request, None, timeout).await
    }

    async fn send_request(&self, mut request: Value, hook: Option<Hook>, timeout: Duration) -> Result<Value> {
        let extra = self.next_request.get();
        self.next_request.set(extra + 1);
        set(&mut request, "@extra", json!(extra));
        let (tx, rx) = oneshot::channel();
        self.pending.borrow_mut().insert(extra, Pending { answer: tx, hook });
        match &*self.transport.borrow() {
            Some(t) => t.send(&request),
            None => bail!("not_registered"),
        }
        match tokio::time::timeout(timeout, rx).await {
            Ok(Ok(answer)) => answer,
            Ok(Err(_)) => bail!("not_registered"),
            Err(_) => {
                debug!(request = kind(&request), "no answer from TDLib");
                // A late answer is still taken over by its hook.
                bail!(if self.connection.ready() { "timeout" } else { "offline" })
            }
        }
    }

    pub fn emit_account(&self) {
        let account = self.mirror().account.clone();
        self.emit("account_state", account);
    }

    pub fn emit_auth(&self) {
        let auth = self.mirror().auth();
        self.emit("auth", auth);
    }

    /// Fails with `not_registered` without an account.
    pub fn require_registered(&self) -> Result<()> {
        if self.mirror().account["state"] != "registered" {
            bail!("not_registered");
        }
        Ok(())
    }
}

/// Changes of the mirror that do not come from TDLib.
impl Core {
    pub fn set_account(&self, account: Value) {
        self.mirror_mut().account = account;
    }

    /// Returns whether it is another state than before.
    pub fn set_push(&self, state: Value) -> bool {
        let mut m = self.mirror_mut();
        let changed = m.push != state;
        m.push = state;
        changed
    }

    pub fn set_auth(&self, auth: Value) {
        self.mirror_mut().set_auth(auth);
    }

    /// Notifications that waited for the connection are sent when it has caught up.
    pub fn set_caught_up(self: &Rc<Self>, caught_up: bool) {
        self.change(|m| {
            m.caught_up = caught_up;
            if caught_up { m.release_held() } else { Vec::new() }
        });
    }

    pub fn set_policy(&self, metered: Option<bool>, max_bytes: Option<i64>) {
        let mut m = self.mirror_mut();
        m.policy.metered = metered.unwrap_or(m.policy.metered);
        m.policy.max_bytes = max_bytes.unwrap_or(m.policy.max_bytes);
    }

    /// Forgets everything of the account.
    pub fn reset_mirror(&self) {
        self.mirror_mut().reset();
        self.ads.clear();
        *self.changed.borrow_mut() = Changed::default();
        self.forums.borrow_mut().clear();
        self.unread.set(0);
        self.emit("unread_total", json!({"count": 0}));
    }
}
