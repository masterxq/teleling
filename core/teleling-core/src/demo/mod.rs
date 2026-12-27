// SPDX-License-Identifier: GPL-3.0-or-later
//! Demo mode: a stand-in for TDLib and Telegram together, with a sample account and without network. It answers
//! the requests of the core like TDLib does, so everything above the transport is the real code.

mod account;
mod ads;
mod bots;
mod fixtures;
mod forums;
mod media;
mod push;
mod requests;
mod stickers;
mod world;

use std::collections::BTreeMap;
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, Arc, Mutex};
use std::time::{Duration, Instant};

use anyhow::{bail, Context, Result};
use serde_json::{json, Value};
use tokio::sync::mpsc::{unbounded_channel, UnboundedSender};

use crate::core::Config;
use crate::json::{flag, int, kind, list, set, text};
use crate::thread::Thread;
use crate::transport::{Connector, Opened, Transport};
use world::{now, World, ME};

/// Marks a data directory as belonging to the demo mode.
const MARKER: &str = ".teleling-demo";
const CODE: &str = "12345";
const PASSWORD: &str = "demo";
/// Text of messages that cannot be sent.
const FAILING: &str = "fail";

#[derive(Debug, Clone)]
pub struct Options {
    /// Start with the sample account (`state` "registered", the default) or before signing in ("unregistered").
    pub registered: bool,
    /// How long until the QR code counts as scanned.
    pub link_delay: Duration,
    /// How long everything that needs the server takes.
    pub delay: Duration,
    /// Incoming messages and typing every few seconds while connected.
    pub simulate: bool,
    /// The account has a password with a recovery address.
    pub password: bool,
    /// Additional contacts and chats, for measurements.
    pub people: u64,
    pub chats: u64,
}

impl Options {
    pub fn parse(options: &str) -> Result<Self> {
        let v: Value = if options.trim().is_empty() { json!({}) } else { serde_json::from_str(options)? };
        if !v.is_object() {
            bail!("not an object");
        }
        let number = |name: &str, default: u64| v[name].as_u64().unwrap_or(default);
        let ms = |name: &str, default: u64| Duration::from_millis(number(name, default));
        let registered = match v["state"].as_str() {
            None | Some("registered") => true,
            Some("unregistered") => false,
            Some(_) => bail!("unknown state"),
        };
        Ok(Self {
            registered,
            link_delay: ms("link_delay_ms", 8000),
            delay: ms("delay_ms", 300),
            simulate: flag(&v["simulate"]),
            password: flag(&v["password"]),
            people: number("people", 0).min(100_000),
            chats: number("chats", 0).min(100_000),
        })
    }
}

/// Takes an empty directory or that of an earlier demo; never one with a real account.
pub fn claim_dir(dir: &Path) -> Result<()> {
    std::fs::create_dir_all(dir).context("cannot create data directory")?;
    let marker = dir.join(MARKER);
    if marker.exists() {
        return Ok(());
    }
    if std::fs::read_dir(dir)?.next().is_some() {
        bail!("the directory is in use and not one of the demo mode");
    }
    std::fs::write(marker, "").context("cannot write to the data directory")
}

pub struct Demo {
    options: Options,
    config: Config,
    kept: Kept,
}

/// Survives the instance.
#[derive(Clone, Default)]
pub struct Kept {
    /// Whether the next one starts with the account.
    registered: Arc<AtomicBool>,
    /// Options the core stores for itself.
    pub options: Arc<Mutex<BTreeMap<String, Value>>>,
}

impl Demo {
    pub fn new(options: Options, config: Config) -> Self {
        let kept = Kept::default();
        kept.registered.store(options.registered, Ordering::Relaxed);
        Self { options, config, kept }
    }

    /// Goes on with what an earlier one kept.
    #[cfg(test)]
    pub fn again(options: Options, config: Config, kept: Kept) -> Self {
        Self { options, config, kept }
    }

    #[cfg(test)]
    pub fn kept(&self) -> Kept {
        self.kept.clone()
    }
}

struct Client(mpsc::Sender<Value>);

impl Transport for Client {
    fn send(&self, request: &Value) {
        let _ = self.0.send(request.clone());
    }
}

impl Connector for Demo {
    fn open(&self) -> Result<Opened> {
        let (requests, incoming) = mpsc::channel();
        let (out, updates) = unbounded_channel();
        let mut world = World::new(&self.config.files_dir());
        let (options, kept) = (self.options.clone(), self.kept.clone());
        std::thread::Builder::new().name("teleling-demo".into()).stack_size(8 << 20).spawn(move || {
            fixtures::fill(&mut world, options.people, options.chats);
            Server::new(options, kept, world, out).run(&incoming);
        })?;
        Ok((Box::new(Client(requests)), updates))
    }
}

/// An `error` of TDLib.
pub struct Fail(i64, String);

fn fail<T>(code: i64, message: &str) -> Result<T, Fail> {
    Err(Fail(code, message.into()))
}

type Answer = Result<Value, Fail>;
type Job = Box<dyn FnOnce(&mut Server)>;

fn ok() -> Value {
    json!({"@type": "ok"})
}

#[derive(Clone, Copy, PartialEq)]
enum Link {
    Off,
    Connecting,
    Updating,
    Ready,
}

struct Server {
    options: Options,
    kept: Kept,
    w: World,
    out: UnboundedSender<Value>,
    jobs: BTreeMap<(Instant, u64), Job>,
    next_job: u64,
    /// Waits for the connection.
    waiting: Vec<Job>,
    link: Link,
    /// Counts changes of the connection; jobs of an earlier one do nothing.
    link_generation: u64,
    auth: Value,
    phone: String,
    /// Counts the steps of the sign-in, so an outdated QR code does nothing.
    auth_generation: u64,
    simulated: u32,
    /// Of the last request to start a bot.
    start_parameter: String,
    closed: bool,
    /// Happened while there was no connection, but the server only tells when asked for it.
    missed: Vec<Job>,
    account: account::Account,
    push: push::Push,
}

impl Server {
    fn new(options: Options, kept: Kept, w: World, out: UnboundedSender<Value>) -> Self {
        Self {
            account: account::Account::new(options.password),
            options,
            kept,
            w,
            out,
            jobs: BTreeMap::new(),
            next_job: 0,
            waiting: Vec::new(),
            link: Link::Off,
            link_generation: 0,
            auth: Value::Null,
            phone: "4915100000000".into(),
            auth_generation: 0,
            simulated: 0,
            start_parameter: String::new(),
            closed: false,
            missed: Vec::new(),
            push: push::Push::default(),
        }
    }

    fn run(mut self, incoming: &mpsc::Receiver<Value>) {
        self.set_auth(json!({"@type": "authorizationStateWaitTdlibParameters"}));
        while !self.closed {
            let wait = match self.jobs.keys().next() {
                Some((when, _)) => when.saturating_duration_since(Instant::now()),
                None => Duration::from_secs(3600),
            };
            match incoming.recv_timeout(wait) {
                Ok(request) => self.receive(request),
                Err(mpsc::RecvTimeoutError::Timeout) => {}
                Err(mpsc::RecvTimeoutError::Disconnected) => return,
            }
            while let Some(entry) = self.jobs.first_entry().filter(|e| e.key().0 <= Instant::now() && !self.closed) {
                entry.remove()(&mut self);
            }
        }
    }

    // --------------------------------------------------------------------------------------------------- timing

    fn after(&mut self, delay: Duration, job: impl FnOnce(&mut Self) + 'static) {
        self.next_job += 1;
        self.jobs.insert((Instant::now() + delay, self.next_job), Box::new(job));
    }

    /// Does something that involves the server: after the delay, or once there is a connection.
    fn online(&mut self, job: impl FnOnce(&mut Self) + 'static) {
        if self.link == Link::Ready {
            self.after(self.options.delay, job);
        } else {
            self.waiting.push(Box::new(job));
        }
    }

    /// Something happens at the server: seen now or when the connection is back.
    fn happens(&mut self, job: impl FnOnce(&mut Self) + 'static) {
        if self.link == Link::Ready { job(self) } else { self.waiting.push(Box::new(job)) }
    }

    // -------------------------------------------------------------------------------------------------- sending

    fn emit(&self, update: Value) {
        let _ = self.out.send(update);
    }

    fn answer(&self, extra: &Value, answer: Answer) {
        let mut v = answer.unwrap_or_else(|Fail(code, m)| json!({"@type": "error", "code": code, "message": m}));
        set(&mut v, "@extra", extra.clone());
        self.emit(v);
    }

    fn receive(&mut self, request: Value) {
        if requests::needs_server(self, &request) {
            self.online(move |s| {
                let answer = s.perform(&request);
                s.answer(&request["@extra"], answer);
            });
        } else {
            let answer = self.perform(&request);
            self.answer(&request["@extra"], answer);
        }
    }

    // ----------------------------------------------------------------------------------------------- connection

    fn set_link(&mut self, link: Link) {
        self.link = link;
        let name = match link {
            Link::Off => "connectionStateWaitingForNetwork",
            Link::Connecting => "connectionStateConnecting",
            Link::Updating => "connectionStateUpdating",
            Link::Ready => "connectionStateReady",
        };
        self.emit(json!({"@type": "updateConnectionState", "state": {"@type": name}}));
    }

    fn set_network(&mut self, on: bool) {
        self.link_generation += 1;
        if !on {
            if self.link != Link::Off {
                self.set_link(Link::Off);
            }
            return;
        }
        self.set_link(Link::Connecting);
        let generation = self.link_generation;
        self.after(self.options.delay, move |s| {
            if s.link_generation != generation {
                return;
            }
            s.set_link(Link::Updating);
            s.after(s.options.delay, move |s| {
                if s.link_generation == generation {
                    // What happened meanwhile comes before TDLib calls itself ready.
                    s.link = Link::Ready;
                    for job in std::mem::take(&mut s.waiting) {
                        job(s);
                    }
                    s.set_link(Link::Ready);
                    if s.options.simulate {
                        s.after(Duration::from_secs(4), move |s| s.simulate(generation));
                    }
                }
            });
        });
    }

    /// One step of an endless conversation.
    fn simulate(&mut self, generation: u64) {
        if self.link_generation != generation || !self.signed_in() {
            return;
        }
        let texts = ["Are you on your way yet?", "I'm bringing cake.", "Look out of the window!", "See you soon."];
        let step = self.simulated;
        self.simulated += 1;
        let (chat, sender) = if step % 3 == 2 { (fixtures::FAMILY, fixtures::PAPA) } else { (fixtures::MIA, fixtures::MIA) };
        self.show_action(chat, sender, true);
        self.after(Duration::from_secs(3), move |s| {
            if s.link_generation == generation {
                let content = world::text_content(world::formatted(texts[step as usize % texts.len()]));
                s.incoming(chat, sender, content);
            }
        });
        self.after(Duration::from_secs(15), move |s| s.simulate(generation));
    }

    // ---------------------------------------------------------------------------------------------- the account

    fn signed_in(&self) -> bool {
        kind(&self.auth) == "authorizationStateReady"
    }

    fn set_auth(&mut self, state: Value) {
        self.auth_generation += 1;
        self.auth = state.clone();
        self.emit(json!({"@type": "updateAuthorizationState", "authorization_state": state}));
    }

    fn wait_for_phone(&mut self) {
        self.set_auth(json!({"@type": "authorizationStateWaitPhoneNumber"}));
    }

    fn wait_for_code(&mut self, code_type: Value) {
        let mut info = json!({"@type": "authenticationCodeInfo", "phone_number": self.phone, "type": code_type, "timeout": 0});
        // For some numbers the code only comes to the application.
        if !self.phone.ends_with('7') {
            info["timeout"] = json!(30);
            info["next_type"] = json!({"@type": "authenticationCodeTypeSms", "length": 5});
        }
        self.set_auth(json!({"@type": "authorizationStateWaitCode", "code_info": info}));
    }

    fn sign_in(&mut self) {
        self.kept.registered.store(true, Ordering::Relaxed);
        self.emit(json!({"@type": "updateOption", "name": "my_id",
            "value": {"@type": "optionValueInteger", "value": ME.to_string()}}));
        for (name, value) in [("poll_answer_count_max", 12), ("message_text_length_max", 4096), ("message_caption_length_max", 1024)] {
            self.emit(json!({"@type": "updateOption", "name": name,
                "value": {"@type": "optionValueInteger", "value": value.to_string()}}));
        }
        for (scope, mute) in [("PrivateChats", 0), ("GroupChats", 0), ("ChannelChats", 0)] {
            self.emit(json!({"@type": "updateScopeNotificationSettings",
                "scope": {"@type": format!("notificationSettingsScope{scope}")},
                "notification_settings": {"@type": "scopeNotificationSettings", "mute_for": mute}}));
        }
        let users: Vec<i64> = self.w.users.keys().copied().collect();
        for id in users {
            self.show_user(id);
        }
        self.set_auth(json!({"@type": "authorizationStateReady"}));
    }

    fn show_qr(&mut self) {
        let token = format!("tg://login?token=demo-{}", self.auth_generation);
        self.set_auth(json!({"@type": "authorizationStateWaitOtherDeviceConfirmation", "link": token}));
    }

    /// The instance ends; `forget`: with the account.
    fn close(&mut self, forget: bool) {
        if forget {
            self.kept.registered.store(false, Ordering::Relaxed);
            self.kept.options.lock().unwrap_or_else(|p| p.into_inner()).clear();
        }
        self.set_auth(json!({"@type": "authorizationStateClosing"}));
        self.set_auth(json!({"@type": "authorizationStateClosed"}));
        self.closed = true;
    }

    fn log_out(&mut self) {
        self.set_auth(json!({"@type": "authorizationStateLoggingOut"}));
        self.after(self.options.delay, |s| s.close(true));
    }

    // ------------------------------------------------------------------------------------------------- updates

    fn show_user(&mut self, id: i64) {
        let Some(mut user) = self.w.users.get(&id).cloned() else { return };
        self.w.refresh(&mut user);
        self.emit(json!({"@type": "updateUser", "user": user}));
    }

    fn show_group(&self, chat: i64) {
        let Some(g) = self.w.groups.get(&chat) else { return };
        let (update, field) =
            if kind(&g.value) == "basicGroup" { ("updateBasicGroup", "basic_group") } else { ("updateSupergroup", "supergroup") };
        self.emit(json!({"@type": update, field: g.value}));
    }

    /// Makes a chat known to the core, like TDLib before it mentions one.
    fn announce(&mut self, chat: i64) {
        match self.w.chats.get_mut(&chat) {
            Some(c) if !c.announced => c.announced = true,
            _ => return,
        }
        self.show_group(chat);
        let value = self.w.chat_value(chat);
        self.emit(json!({"@type": "updateNewChat", "chat": value}));
    }

    fn show_last(&mut self, chat: i64) {
        self.announce(chat);
        let Some(c) = self.w.chats.get(&chat) else { return };
        let mut update = json!({"@type": "updateChatLastMessage", "chat_id": chat, "positions": c.positions()});
        if let Some(m) = c.last() {
            update["last_message"] = self.w.message_value(chat, int(&m["id"])).unwrap_or_default();
        }
        self.emit(update);
    }

    fn show_position(&self, chat: i64, archived: bool) {
        let position = self.w.chats[&chat].position(archived);
        self.emit(json!({"@type": "updateChatPosition", "chat_id": chat, "position": position}));
    }

    fn show_read(&mut self, chat: i64) {
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        c.count_unread();
        let update = json!({"@type": "updateChatReadInbox", "chat_id": chat,
            "last_read_inbox_message_id": c.raw["last_read_inbox_message_id"], "unread_count": c.raw["unread_count"]});
        self.emit(update);
        self.show_unread();
    }

    fn show_unread(&self) {
        let (mut all, mut unmuted) = (0, 0);
        // The forum is so far down that its unread messages only count once it was loaded.
        let counts = |c: &&world::Chat| c.archived == Some(false) && (c.announced || c.topics.is_empty());
        for c in self.w.chats.values().filter(counts) {
            let count = int(&c.raw["unread_count"]);
            all += count;
            if int(&c.raw["notification_settings"]["mute_for"]) == 0 {
                unmuted += count;
            }
        }
        self.emit(json!({"@type": "updateUnreadMessageCount", "chat_list": {"@type": "chatListMain"},
            "unread_count": all, "unread_unmuted_count": unmuted}));
    }

    fn show_file(&self, id: i64) {
        if let Some(f) = self.w.files.get(&id) {
            self.emit(json!({"@type": "updateFile", "file": f.value}));
        }
    }

    fn show_action(&mut self, chat: impl Into<Thread>, sender: i64, started: bool) {
        let Thread { chat, topic } = chat.into();
        self.announce(chat);
        let action = if started { "chatActionTyping" } else { "chatActionCancel" };
        let mut update = json!({"@type": "updateChatAction", "chat_id": chat, "sender_id": world::user_sender(sender),
            "action": {"@type": action}});
        let topic = self.topic_for(chat, topic);
        if topic.is_object() {
            update["topic_id"] = topic;
        }
        self.emit(update);
    }

    fn show_reactions(&self, chat: i64, id: i64) {
        if let Some(m) = self.w.message_value(chat, id) {
            self.emit(json!({"@type": "updateMessageInteractionInfo", "chat_id": chat, "message_id": id,
                "interaction_info": m["interaction_info"]}));
        }
    }

    // ----------------------------------------------------------------------------------------- what others do

    fn incoming(&mut self, chat: impl Into<Thread>, sender: i64, content: Value) {
        self.incoming_with(chat, sender, content, Value::Null);
    }

    fn incoming_with(&mut self, thread: impl Into<Thread>, sender: i64, content: Value, markup: Value) {
        let thread = thread.into();
        let chat = thread.chat;
        let topic = self.topic_for(chat, thread.topic);
        self.announce(chat);
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        c.archived.get_or_insert(false);
        let id = c.next_id();
        let mut m = self.w.message(chat, id, sender, now(), content);
        if topic.is_object() {
            m["topic_id"] = topic;
        }
        let keyboard = markup.is_object() && kind(&markup) != "replyMarkupInlineKeyboard";
        if markup.is_object() {
            m["reply_markup"] = markup;
        }
        if let Some(c) = self.w.chats.get_mut(&chat) {
            c.messages.insert(id, m);
        }
        self.show_action(thread, sender, false);
        let m = self.w.message_value(chat, id);
        self.emit(json!({"@type": "updateNewMessage", "message": m}));
        if keyboard {
            self.show_keyboard(chat, id);
        }
        self.show_last(chat);
        self.show_read(chat);
    }

    fn others_read(&mut self, thread: impl Into<Thread>) {
        let Thread { chat, topic } = thread.into();
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        if topic != 0 {
            let own = c.messages.values().rev().find(|m| flag(&m["is_outgoing"]) && forums::topic_of(m) == topic);
            let last = own.map_or(0, |m| int(&m["id"]));
            return self.change_topic(chat, topic, "last_read_outbox_message_id", json!(last));
        }
        let sent = |m: &&Value| flag(&m["is_outgoing"]) && m["sending_state"].is_null();
        let Some(last) = c.messages.values().rev().find(sent).map(|m| int(&m["id"])) else { return };
        if last > int(&c.raw["last_read_outbox_message_id"]) {
            c.raw["last_read_outbox_message_id"] = json!(last);
            self.emit(json!({"@type": "updateChatReadOutbox", "chat_id": chat, "last_read_outbox_message_id": last}));
        }
    }

    fn change_content(&mut self, chat: i64, id: i64, new: &Value) {
        self.w.change(chat, id, |m| {
            let field = if m["content"]["text"].is_object() { "text" } else { "caption" };
            m["content"][field] = new.clone();
            m["edit_date"] = json!(now());
        });
        let Some(m) = self.w.message_value(chat, id) else { return };
        self.emit(json!({"@type": "updateMessageContent", "chat_id": chat, "message_id": id, "new_content": m["content"]}));
        let mut edited = json!({"@type": "updateMessageEdited", "chat_id": chat, "message_id": id, "edit_date": m["edit_date"]});
        if m["reply_markup"].is_object() {
            edited["reply_markup"] = m["reply_markup"].clone();
        }
        self.emit(edited);
    }

    fn remove_messages(&mut self, chat: i64, ids: &[i64]) {
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        let last = c.last().map(|m| int(&m["id"]));
        ids.iter().for_each(|id| {
            c.messages.remove(id);
            c.scheduled.remove(id);
        });
        let last_gone = last.is_some_and(|id| ids.contains(&id));
        self.emit(json!({"@type": "updateDeleteMessages", "chat_id": chat, "message_ids": ids, "is_permanent": true,
            "from_cache": false}));
        if last_gone {
            self.show_last(chat);
        }
        if ids.contains(&int(&self.w.chats[&chat].raw["reply_markup_message_id"])) {
            self.show_keyboard(chat, 0);
        }
        self.show_scheduled(chat);
        self.show_read(chat);
    }

    /// The person or a member who acts in a chat when nobody was named.
    fn someone(&self, chat: i64) -> i64 {
        if chat > 0 {
            return chat;
        }
        let members = self.w.groups.get(&chat).map(|g| g.members.as_slice()).unwrap_or_default();
        members.iter().map(|m| int(&m["member_id"]["user_id"])).find(|u| *u != ME).unwrap_or(fixtures::MIA)
    }

    /// Command `demo`.
    fn act(&mut self, r: &Value) -> Answer {
        let action = text(&r["action"]).to_owned();
        if action == "drop_connection" {
            if self.link != Link::Off {
                self.set_network(true);
            }
            return Ok(ok());
        }
        let message = text(&r["text"]).to_owned();
        match action.as_str() {
            "push" => self.push.next(text(&r["error"])),
            "session_ended" => self.happens(Self::log_out),
            "new_session" => self.happens(Self::new_session),
            "new_sessions_gone" => self.new_sessions_gone(),
            "terms" => self.happens(|s| s.new_terms()),
            "service_notice" => {
                self.happens(move |s| s.service_notice(if message.is_empty() { "Notice from Telegram" } else { &message }));
            }
            _ => return self.act_in_chat(r, &action),
        }
        Ok(ok())
    }

    fn act_in_chat(&mut self, r: &Value, action: &str) -> Answer {
        let thread = Thread::of(&r["thread"]);
        let chat = thread.chat;
        if !self.w.chats.get(&chat).is_some_and(|c| thread.topic == 0 || c.topics.contains_key(&thread.topic)) {
            return fail(400, "Chat not found");
        }
        let sender = match int(&r["from"]) {
            0 => self.someone(chat),
            user => user,
        };
        let id = match int(&r["id"]) {
            0 => self.w.chats[&chat].last().map_or(0, |m| int(&m["id"])),
            id => id,
        };
        let content = world::formatted(match text(&r["text"]) {
            "" => "Hello!",
            text => text,
        });
        let r = r.clone();
        match action {
            // For tests: with this time to get it.
            "incoming" if r["late_ms"].is_u64() => {
                let time = Duration::from_millis(int(&r["late_ms"]) as u64);
                self.missed.push(Box::new(move |s| {
                    s.after(time, move |s| {
                        s.incoming(thread, sender, world::text_content(content));
                        if s.link == Link::Updating {
                            s.set_link(Link::Ready);
                        }
                    });
                    if time > Duration::from_millis(300) {
                        s.after(Duration::from_millis(300), |s| s.set_link(Link::Updating));
                    }
                }));
            }
            "incoming" => self.happens(move |s| s.incoming(thread, sender, world::text_content(content))),
            "typing" => self.happens(move |s| s.show_action(thread, sender, flag(&r["started"]))),
            "read" => self.happens(move |s| s.others_read(thread)),
            "react" => self.happens(move |s| {
                let emoji = if text(&r["emoji"]).is_empty() { "👍" } else { text(&r["emoji"]) };
                s.w.react(chat, id, sender, emoji, true);
                s.show_reactions(chat, id);
            }),
            "edit" => self.happens(move |s| s.change_content(chat, id, &content)),
            "send_scheduled" => self.happens(move |s| s.send_next_scheduled(chat)),
            "delete" => self.happens(move |s| s.remove_messages(chat, &[id])),
            "forum" => self.happens(move |s| s.set_forum(chat, flag(&r["on"]), r["admin"].as_bool())),
            _ => return fail(400, "UNKNOWN_ACTION"),
        }
        Ok(ok())
    }

    // ------------------------------------------------------------------------------------------- own messages

    /// Adds messages of the user, shows them as pending and sends them.
    fn post(&mut self, chat: i64, contents: Vec<Value>, options: &Value) -> Answer {
        if !self.w.chats.contains_key(&chat) {
            return fail(400, "Chat not found");
        }
        self.announce(chat);
        let state = &options["scheduling_state"];
        let album = if contents.len() > 1 { (now() << 20) + self.next_job as i64 } else { 0 };
        let mut posted = Vec::new();
        for content in contents {
            let id = if state.is_object() { self.w.next_scheduled_id() } else { self.w.chats[&chat].next_pending_id() };
            let mut m = self.w.message(chat, id, ME, now(), content);
            m["is_outgoing"] = json!(true);
            m["media_album_id"] = json!(album.to_string());
            m["sending_state"] = json!({"@type": "messageSendingStatePending", "sending_id": 0});
            for field in ["reply_to", "forward_info", "topic_id"] {
                if options[field].is_object() {
                    m[field] = options[field].clone();
                }
            }
            if state.is_object() {
                self.post_scheduled(chat, id, &mut m, state);
                posted.push(m);
                continue;
            }
            if let Some(c) = self.w.chats.get_mut(&chat) {
                c.messages.insert(id, m.clone());
                c.archived.get_or_insert(false);
            }
            self.emit(json!({"@type": "updateNewMessage", "message": m}));
            self.online(move |s| s.deliver(chat, id));
            posted.push(m);
        }
        self.show_last(chat);
        Ok(json!({"@type": "messages", "total_count": posted.len(), "messages": posted}))
    }

    /// The server takes a pending message or refuses it.
    fn deliver(&mut self, chat: i64, old: i64) {
        // Deleted while it waited.
        let Some(mut m) = self.w.message_value(chat, old) else { return };
        self.finish_uploads(&mut m);
        if text(&m["content"]["text"]["text"]).trim().eq_ignore_ascii_case(FAILING) {
            let error = json!({"@type": "error", "code": 400, "message": "DEMO_FAILED"});
            m["sending_state"] = json!({"@type": "messageSendingStateFailed", "error": error, "can_retry": true,
                "need_another_sender": false, "need_another_reply_quote": false, "need_drop_reply": false, "retry_after": 0.0});
            self.w.change(chat, old, |v| *v = m.clone());
            self.emit(json!({"@type": "updateMessageSendFailed", "message": m, "old_message_id": old, "error": error}));
            return self.show_last(chat);
        }
        if let Some(o) = m.as_object_mut() {
            o.remove("sending_state");
        }
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        c.messages.remove(&old);
        let id = c.next_id();
        m["id"] = json!(id);
        c.messages.insert(id, m.clone());
        if chat == ME {
            c.raw["last_read_outbox_message_id"] = json!(id);
        }
        // Replies to it that still wait follow its id.
        for other in c.messages.values_mut().filter(|o| int(&o["reply_to"]["message_id"]) == old) {
            other["reply_to"]["message_id"] = json!(id);
        }
        self.emit(json!({"@type": "updateMessageSendSucceeded", "message": m, "old_message_id": old}));
        self.show_last(chat);
        if self.w.is_bot(chat) {
            self.after(self.options.delay, move |s| {
                s.others_read(chat);
                s.bot_answers(chat, &m["content"]);
            });
        } else if chat > 0 {
            self.after(self.options.delay * 4, move |s| s.happens(move |s| s.others_read(chat)));
        }
    }

    fn finish_uploads(&mut self, m: &mut Value) {
        for file in requests::uploads(m) {
            if let Some(f) = self.w.files.get_mut(&file) {
                let size = f.value["size"].clone();
                let remote = &mut f.value["remote"];
                remote["is_uploading_active"] = json!(false);
                remote["is_uploading_completed"] = json!(true);
                remote["uploaded_size"] = size;
            }
            self.show_file(file);
        }
        self.w.refresh(m);
    }

    // ---------------------------------------------------------------------------------------------- scheduled

    /// Reports whether a chat has scheduled messages, when that changed.
    fn show_scheduled(&mut self, chat: i64) {
        let Some(c) = self.w.chats.get_mut(&chat) else { return };
        let has = !c.scheduled.is_empty();
        if flag(&c.raw["has_scheduled_messages"]) != has {
            c.raw["has_scheduled_messages"] = json!(has);
            self.emit(json!({"@type": "updateChatHasScheduledMessages", "chat_id": chat, "has_scheduled_messages": has}));
        }
    }

    fn post_scheduled(&mut self, chat: i64, id: i64, m: &mut Value, state: &Value) {
        m["scheduling_state"] = state.clone();
        if state["send_date"].is_i64() {
            m["date"] = state["send_date"].clone();
        }
        if let Some(c) = self.w.chats.get_mut(&chat) {
            c.scheduled.insert(id, m.clone());
        }
        self.emit(json!({"@type": "updateNewMessage", "message": m}));
        self.show_scheduled(chat);
        self.online(move |s| {
            // Deleted while it waited.
            let Some(mut m) = s.w.chats.get_mut(&chat).and_then(|c| c.scheduled.remove(&id)) else { return };
            s.finish_uploads(&mut m);
            let new = s.w.next_scheduled_id();
            m["id"] = json!(new);
            m.as_object_mut().map(|o| o.remove("sending_state"));
            if let Some(c) = s.w.chats.get_mut(&chat) {
                c.scheduled.insert(new, m.clone());
            }
            s.emit(json!({"@type": "updateMessageSendSucceeded", "message": m, "old_message_id": id}));
            s.await_time(chat, new);
        });
    }

    /// Sends a scheduled message when its time has come.
    fn await_time(&mut self, chat: i64, id: i64) {
        let Some(date) = self.w.chats[&chat].find(id).map(|m| int(&m["scheduling_state"]["send_date"])).filter(|d| *d > 0) else { return };
        let left = Duration::from_secs((date - now()).max(0) as u64);
        self.after(left, move |s| s.happens(move |s| s.send_scheduled(chat, &[id])));
    }

    /// Scheduled messages leave their list and come back as new ones.
    fn send_scheduled(&mut self, chat: i64, ids: &[i64]) {
        for id in ids {
            let Some(mut m) = self.w.chats.get_mut(&chat).and_then(|c| c.scheduled.remove(id)) else { continue };
            self.emit(json!({"@type": "updateDeleteMessages", "chat_id": chat, "message_ids": [id], "is_permanent": true,
                "from_cache": false}));
            let Some(c) = self.w.chats.get_mut(&chat) else { return };
            let new = c.next_id();
            m["id"] = json!(new);
            m["date"] = json!(now());
            m.as_object_mut().map(|o| o.remove("scheduling_state"));
            c.messages.insert(new, m.clone());
            c.archived.get_or_insert(false);
            self.emit(json!({"@type": "updateNewMessage", "message": m}));
            self.show_last(chat);
        }
        self.show_scheduled(chat);
    }

    fn send_next_scheduled(&mut self, chat: i64) {
        let due = |m: &Value| match int(&m["scheduling_state"]["send_date"]) {
            0 => i64::MAX,
            date => date,
        };
        let next = self.w.chats[&chat].scheduled.iter().min_by_key(|(_, m)| due(m)).map(|(id, _)| *id);
        self.send_scheduled(chat, &next.map(|id| self.scheduled_album(chat, id)).unwrap_or_default());
    }

    /// The scheduled messages that belong together with one.
    fn scheduled_album(&self, chat: i64, id: i64) -> Vec<i64> {
        let all = &self.w.chats[&chat].scheduled;
        match all.get(&id).map(|m| int(&m["media_album_id"])) {
            None => Vec::new(),
            Some(0) => vec![id],
            Some(album) => all.iter().filter(|(_, m)| int(&m["media_album_id"]) == album).map(|(id, _)| *id).collect(),
        }
    }

    fn reschedule(&mut self, chat: i64, id: i64, state: &Value) -> Answer {
        let ids = self.scheduled_album(chat, id);
        if ids.is_empty() {
            return fail(400, "Message not found");
        }
        if state.is_null() {
            self.send_scheduled(chat, &ids);
            return Ok(ok());
        }
        for old in ids {
            // The time is part of the id.
            let new = self.w.next_scheduled_id();
            let Some(c) = self.w.chats.get_mut(&chat) else { break };
            let Some(mut m) = c.scheduled.remove(&old) else { continue };
            m["id"] = json!(new);
            m["scheduling_state"] = state.clone();
            m["date"] = json!(int(&state["send_date"]));
            c.scheduled.insert(new, m.clone());
            self.emit(json!({"@type": "updateDeleteMessages", "chat_id": chat, "message_ids": [old], "is_permanent": true,
                "from_cache": false}));
            self.emit(json!({"@type": "updateNewMessage", "message": m}));
            self.await_time(chat, new);
        }
        Ok(ok())
    }

    // ---------------------------------------------------------------------------------------------- downloads

    fn download(&mut self, id: i64) -> Answer {
        let Some(f) = self.w.files.get_mut(&id) else { return fail(400, "Invalid file identifier") };
        let local = &mut f.value["local"];
        if !flag(&local["is_downloading_completed"]) && !flag(&local["is_downloading_active"]) {
            local["is_downloading_active"] = json!(true);
            self.show_file(id);
            self.online(move |s| s.download_part(id, 1));
        }
        Ok(self.w.files[&id].value.clone())
    }

    /// Large files take more steps.
    fn download_part(&mut self, id: i64, part: i64) {
        let Some(f) = self.w.files.get_mut(&id).filter(|f| flag(&f.value["local"]["is_downloading_active"])) else { return };
        let size = int(&f.value["expected_size"]);
        let parts = if size > 1_000_000 { 10 } else { 1 };
        if part >= parts {
            self.w.finish_download(id);
        } else {
            let local = &mut f.value["local"];
            local["downloaded_size"] = json!(size * part / parts);
            local["downloaded_prefix_size"] = json!(size * part / parts);
            self.online(move |s| s.download_part(id, part + 1));
        }
        self.show_file(id);
    }
}

/// Ids of the chats of a list as they are shown, best first.
fn ordered(w: &World, archived: bool) -> Vec<i64> {
    let mut found: Vec<(i64, i64)> = w
        .chats
        .iter()
        .filter(|(_, c)| c.archived == Some(archived))
        .map(|(id, c)| (int(&c.position(archived)["order"]), *id))
        .collect();
    found.sort_unstable_by(|a, b| b.cmp(a));
    found.into_iter().map(|(_, id)| id).collect()
}

/// Ids in a list of a request.
fn ids(v: &Value) -> Vec<i64> {
    list(v).iter().map(int).collect()
}
