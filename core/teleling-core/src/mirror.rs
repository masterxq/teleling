// SPDX-License-Identifier: GPL-3.0-or-later
//! What the core knows, in memory: chats, people, files and the loaded messages, as TDLib objects kept current by
//! TDLib's updates. Queries are answered from here. Nothing in this module waits or talks to TDLib: applying an
//! update returns what has to be told or requested (`Effect`).

mod topics;

use std::collections::{BTreeMap, HashMap, HashSet};

use serde_json::{json, Value};

use crate::json::{flag, int, kind, list, now_ms, set, text};
use crate::thread::Thread;
use crate::translate;
pub use topics::GENERAL;
use topics::{Paging, Topic};

static NULL: Value = Value::Null;

/// Messages kept of a chat that is not shown.
pub const CLOSED_WINDOW: usize = 30;
/// Default for pictures and stickers that are downloaded without being asked for.
const AUTO_DOWNLOAD_BYTES: i64 = 2 << 20;
/// Limits of Telegram that TDLib does not name: characters of a question, an answer and an explanation of a poll,
/// and how far ahead a message may be scheduled.
pub const POLL_QUESTION: usize = 255;
pub const POLL_OPTION: usize = 100;
pub const POLL_EXPLANATION: usize = 200;
pub const SCHEDULE_DAYS: i64 = 365;
/// Ids of messages that are at the server are multiples of this; the topic has the id of its first message without it.
const MESSAGE_STEP: i64 = 1 << 20;
/// A mute time beyond this is "for ever".
const FOREVER_SECONDS: i64 = 366 * 86400;

/// What follows from a change.
#[derive(Debug, Clone, PartialEq)]
pub enum Effect {
    /// An event for the application, complete.
    Emit(&'static str, Value),
    /// The new login to be confirmed changed: event `session_unconfirmed`.
    NewLogin(Value),
    /// Something of the chat list entry or of a topic changed.
    Thread(Thread),
    /// The chat left the chat lists, or a topic is gone.
    ThreadGone(Thread),
    /// The notifications of a thread are out of date.
    NotifyClear(Thread),
    UnreadTotal,
    Contacts,
    Profile,
    User(i64),
    Group(i64),
    /// The scheduled messages of a thread changed.
    Scheduled(Thread),
    /// TDLib's authorization or connection state.
    Authorization(Value),
    Connection(String),
    /// Files wanted without being asked for: id and priority.
    Download(i64, i64),
    /// A replied message that is not known: chat and id of the reply.
    FetchReply(i64, i64),
    /// The message with the keyboard of a chat is not known: chat and id.
    FetchKeyboard(i64, i64),
    /// An open topic is gone, so nobody closes the chat for it.
    Close(i64),
    /// The loaded messages do not reach the newest one any more.
    Reload(Thread),
    /// Topics of a forum that is shown are uncertain.
    RefreshTopics(i64),
    /// Notifications of a forum wait until their topics are known.
    AskTopics(i64),
    /// A message was sent, failed or was removed: disconnecting waits for that.
    SendingDone,
}

/// Loaded messages of a thread: without a gap up to the newest one.
#[derive(Default)]
pub struct Window {
    pub messages: BTreeMap<i64, Value>,
    /// The first message of the chat is included.
    pub complete: bool,
}

impl Window {
    pub fn oldest(&self) -> i64 {
        self.messages.keys().next().copied().unwrap_or(0)
    }

    /// The newest message that has reached the server (ids of pending ones are temporary).
    fn newest_sent(&self) -> i64 {
        self.messages.iter().rev().find(|(_, m)| m["sending_state"].is_null()).map_or(0, |(id, _)| *id)
    }

    /// `last`, the newest message, was never announced: some are missing in between.
    fn misses(&self, last: &Value) -> bool {
        last.is_object() && last["sending_state"].is_null() && int(&last["id"]) > self.newest_sent()
    }
}

/// What there is to see of a thread.
#[derive(Default)]
pub struct View {
    pub window: Option<Window>,
    /// Who is doing something: author and kind.
    pub typing: Vec<(String, &'static str)>,
    pub open: bool,
}

/// Loaded members of a group.
#[derive(Default)]
pub struct Members {
    pub list: Vec<Value>,
    pub complete: bool,
}

pub struct Chat {
    pub raw: Value,
    /// Own mute setting: end in ms, 0 = not muted, -1 = for ever; `None` = that of the scope.
    mute: Option<i64>,
    /// Empty in a forum, where each topic has one, except for `open`.
    pub view: View,
    /// Topics of a forum by their id.
    pub topics: BTreeMap<i64, Topic>,
    pub paging: Paging,
    /// Newest message of a forum that has been announced.
    seen: i64,
    /// Scheduled messages as far as they are known; never part of a window.
    pub scheduled: BTreeMap<i64, Value>,
    pub members: Option<Members>,
    /// `reply_markup` of the message named by `reply_markup_message_id`, null until it is known.
    pub keyboard: Value,
    /// The topic of that message in a forum.
    keyboard_topic: i64,
}

impl Chat {
    /// Whether the chat is archived, its order in that list (0 = in none) and whether it is pinned there.
    pub fn position(&self) -> (bool, i64, bool) {
        let mut found = (false, 0, false);
        for p in list(&self.raw["positions"]) {
            let archived = match kind(&p["list"]) {
                "chatListMain" => false,
                "chatListArchive" => true,
                _ => continue,
            };
            let order = int(&p["order"]);
            if order != 0 && (found.1 == 0 || !archived) {
                found = (archived, order, flag(&p["is_pinned"]));
            }
        }
        found
    }

    pub fn listed(&self) -> bool {
        self.position().1 != 0
    }

    /// The message whose keyboard belongs to the thread, 0 for none or when the user has dropped it. There is one per
    /// chat; in a forum it is only known where once it is loaded.
    pub fn keyboard_message(&self, topic: i64) -> i64 {
        let id = int(&self.raw["reply_markup_message_id"]);
        if topic != self.keyboard_topic || text(&self.raw["client_data"]) == dropped_keyboard(id) {
            0
        } else {
            id
        }
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
enum Owner {
    Message(i64, i64),
    Chat(i64),
    User(i64),
}

struct File {
    value: Value,
    owners: HashSet<Owner>,
}

/// Which files are downloaded without being asked for.
pub struct Policy {
    pub max_bytes: i64,
    pub metered: bool,
}

pub struct Mirror {
    me: i64,
    /// Limits TDLib names, by the name of the option.
    options: HashMap<String, i64>,
    chats: HashMap<i64, Chat>,
    users: HashMap<i64, Value>,
    users_full: HashMap<i64, Value>,
    basic_groups: HashMap<i64, Value>,
    basic_full: HashMap<i64, Value>,
    supergroups: HashMap<i64, Value>,
    supergroups_full: HashMap<i64, Value>,
    /// Private chats by user.
    private: HashMap<i64, i64>,
    files: HashMap<i64, File>,
    failed_downloads: HashSet<i64>,
    requested: HashSet<i64>,
    /// Mute time of the private chats, groups and channels (as in `Chat::mute`).
    scopes: [i64; 3],
    unread: i64,
    /// Messages on their way to the server.
    sending: HashSet<(i64, i64)>,
    /// Replied messages outside of the windows; null when they do not exist any more.
    replies: HashMap<(i64, i64), Value>,
    /// Incoming messages whose notification waits until the connection has caught up: they may turn out to be read
    /// on another device.
    held: Vec<Value>,
    /// Those of topics that have to be asked for first.
    asking: Vec<Value>,
    pub caught_up: bool,
    pub policy: Policy,
    /// The last events `account_state` and `auth`.
    pub account: Value,
    /// The last event `push_state`.
    pub push: Value,
    auth: Value,
    auth_at: std::time::Instant,
}

impl Default for Mirror {
    fn default() -> Self {
        Self {
            me: 0,
            options: HashMap::new(),
            chats: HashMap::new(),
            users: HashMap::new(),
            users_full: HashMap::new(),
            basic_groups: HashMap::new(),
            basic_full: HashMap::new(),
            supergroups: HashMap::new(),
            supergroups_full: HashMap::new(),
            private: HashMap::new(),
            files: HashMap::new(),
            failed_downloads: HashSet::new(),
            requested: HashSet::new(),
            scopes: [0; 3],
            unread: 0,
            sending: HashSet::new(),
            replies: HashMap::new(),
            held: Vec::new(),
            asking: Vec::new(),
            caught_up: false,
            policy: Policy { max_bytes: AUTO_DOWNLOAD_BYTES, metered: false },
            account: json!({"state": "starting", "user": "", "number": ""}),
            push: crate::push::off(),
            auth: Value::Null,
            auth_at: std::time::Instant::now(),
        }
    }
}

/// The note about a dropped keyboard that TDLib keeps with the chat. It has no such state itself.
pub fn dropped_keyboard(message: i64) -> String {
    format!("dropped_keyboard:{message}")
}

/// A part of the collection of stickers and GIFs changed.
fn collection(list: &str) -> Vec<Effect> {
    vec![Effect::Emit("stickers_changed", json!({"list": list}))]
}

/// End of a mute time of TDLib (seconds from now).
fn mute_end(seconds: i64) -> i64 {
    match seconds {
        ..=0 => 0,
        s if s > FOREVER_SECONDS => -1,
        s => now_ms() + s * 1000,
    }
}

fn own_mute(settings: &Value) -> Option<i64> {
    // Missing settings are the defaults.
    if flag(&settings["use_default_mute_for"]) || !settings.is_object() {
        None
    } else {
        Some(mute_end(int(&settings["mute_for"])))
    }
}

fn action_kind(action: &Value) -> Option<&'static str> {
    Some(match kind(action) {
        "chatActionCancel" | "" => return None,
        "chatActionRecordingVoiceNote" | "chatActionUploadingVoiceNote" => "voice",
        "chatActionRecordingVideo" | "chatActionUploadingVideo" | "chatActionRecordingVideoNote"
        | "chatActionUploadingVideoNote" => "video",
        "chatActionUploadingPhoto" => "photo",
        "chatActionUploadingDocument" => "file",
        "chatActionChoosingSticker" => "sticker",
        _ => "typing",
    })
}

impl Mirror {
    /// Starts over for another account; what the application sees of this one stays until it is replaced.
    pub fn reset(&mut self) {
        let old = std::mem::take(self);
        self.policy = old.policy;
        self.account = old.account;
        self.push = old.push;
        self.auth = old.auth;
        self.auth_at = old.auth_at;
    }

    pub fn set_auth(&mut self, auth: Value) {
        self.auth = auth;
        self.auth_at = std::time::Instant::now();
    }

    /// The last event `auth`, with the time left until a code can be sent again.
    pub fn auth(&self) -> Value {
        let mut auth = self.auth.clone();
        if auth["resend_in"].is_i64() {
            let left = int(&auth["resend_in"]).saturating_sub(self.auth_at.elapsed().as_secs() as i64);
            auth["resend_in"] = json!(left.max(0));
        }
        auth
    }

    // ------------------------------------------------------------------------------------------------- reading

    pub fn me(&self) -> i64 {
        self.me
    }

    pub fn chat(&self, id: i64) -> Option<&Chat> {
        self.chats.get(&id)
    }

    pub fn chat_mut(&mut self, id: i64) -> Option<&mut Chat> {
        self.chats.get_mut(&id)
    }

    pub fn user(&self, id: i64) -> &Value {
        self.users.get(&id).unwrap_or(&NULL)
    }

    pub fn user_full(&self, id: i64) -> &Value {
        self.users_full.get(&id).unwrap_or(&NULL)
    }

    pub fn user_name(&self, id: i64) -> String {
        let u = self.user(id);
        format!("{} {}", text(&u["first_name"]), text(&u["last_name"])).trim().to_owned()
    }

    pub fn username(&self, id: i64) -> String {
        translate::first_username(self.user(id))
    }

    pub fn title(&self, id: i64) -> String {
        match self.chat(id) {
            Some(c) if self.private_user(c) == Some(self.me) => String::new(),
            Some(c) => text(&c.raw["title"]).to_owned(),
            None => String::new(),
        }
    }

    pub fn author_name(&self, sender: &Value) -> String {
        match kind(sender) {
            "messageSenderUser" => self.user_name(int(&sender["user_id"])),
            "messageSenderChat" => self.title(int(&sender["chat_id"])),
            _ => String::new(),
        }
    }

    /// The other person of a private chat.
    pub fn private_user(&self, c: &Chat) -> Option<i64> {
        let t = &c.raw["type"];
        matches!(kind(t), "chatTypePrivate" | "chatTypeSecret").then(|| int(&t["user_id"]))
    }

    pub fn private_chat(&self, user: i64) -> Option<&Chat> {
        self.private.get(&user).and_then(|id| self.chat(*id))
    }

    pub fn chat_kind(&self, c: &Chat) -> &'static str {
        match self.private_user(c) {
            Some(user) if user == self.me => "self",
            Some(user) if kind(&self.user(user)["type"]) == "userTypeBot" => "bot",
            Some(_) => "contact",
            None if flag(&c.raw["type"]["is_channel"]) => "channel",
            None => "group",
        }
    }

    /// `basicGroup` or `supergroup` of a chat, null for private chats.
    pub fn group_of(&self, c: &Chat) -> &Value {
        let t = &c.raw["type"];
        match kind(t) {
            "chatTypeBasicGroup" => self.basic_groups.get(&int(&t["basic_group_id"])),
            "chatTypeSupergroup" => self.supergroups.get(&int(&t["supergroup_id"])),
            _ => None,
        }
        .unwrap_or(&NULL)
    }

    pub fn group_full(&self, c: &Chat) -> &Value {
        let t = &c.raw["type"];
        match kind(t) {
            "chatTypeBasicGroup" => self.basic_full.get(&int(&t["basic_group_id"])),
            "chatTypeSupergroup" => self.supergroups_full.get(&int(&t["supergroup_id"])),
            _ => None,
        }
        .unwrap_or(&NULL)
    }

    pub fn joined(&self, c: &Chat) -> bool {
        if self.private_user(c).is_some() {
            return true;
        }
        let status = &self.group_of(c)["status"];
        match kind(status) {
            "chatMemberStatusCreator" | "chatMemberStatusRestricted" => flag(&status["is_member"]),
            "chatMemberStatusAdministrator" | "chatMemberStatusMember" => true,
            _ => false,
        }
    }

    /// Whether the user may send what needs this field of `chatPermissions`.
    pub fn allowed(&self, c: &Chat, permission: &str) -> bool {
        if let Some(user) = self.private_user(c) {
            let possible = kind(&self.user(user)["type"]) != "userTypeDeleted" && kind(&c.raw["type"]) != "chatTypeSecret";
            return possible
                && match permission {
                    "can_send_polls" => matches!(self.chat_kind(c), "self" | "bot"),
                    "can_send_voice_notes" => !flag(&self.user_full(user)["has_restricted_voice_and_video_note_messages"]),
                    _ => true,
                };
        }
        let group = self.group_of(c);
        let status = &group["status"];
        let everyone = flag(&c.raw["permissions"][permission]);
        if kind(&c.raw["type"]) == "chatTypeBasicGroup" && !flag(&group["is_active"]) {
            return false;
        }
        match kind(status) {
            "chatMemberStatusCreator" => true,
            "chatMemberStatusAdministrator" => {
                !flag(&c.raw["type"]["is_channel"]) || flag(&status["rights"]["can_post_messages"])
            }
            "chatMemberStatusMember" => !flag(&c.raw["type"]["is_channel"]) && everyone,
            "chatMemberStatusRestricted" => everyone && flag(&status["permissions"][permission]),
            _ => false,
        }
    }

    /// Whether a message can wait until the other person is online: only when Telegram shows that exactly.
    pub fn when_online(&self, c: &Chat) -> bool {
        let status = self.private_user(c).map_or("", |user| kind(&self.user(user)["status"]));
        self.chat_kind(c) == "contact"
            && self.allowed(c, "can_send_basic_messages")
            && matches!(status, "userStatusOnline" | "userStatusOffline")
    }

    /// A limit named by TDLib; `default` as long as it has not been.
    pub fn limit(&self, option: &str, default: i64) -> i64 {
        self.options.get(option).copied().filter(|l| *l > 0).unwrap_or(default)
    }

    fn scope(&self, c: &Chat) -> usize {
        match self.chat_kind(c) {
            "group" => 1,
            "channel" => 2,
            _ => 0,
        }
    }

    /// End of the mute time in ms, 0 = not muted, -1 = for ever.
    pub fn muted_until(&self, c: &Chat) -> i64 {
        let end = c.mute.unwrap_or(self.scopes[self.scope(c)]);
        if end > 0 && end <= now_ms() { 0 } else { end }
    }

    /// The current state of a file that is part of another object.
    pub fn file<'a>(&'a self, embedded: &'a Value) -> &'a Value {
        self.files.get(&int(&embedded["id"])).map_or(embedded, |f| &f.value)
    }

    /// Path of a file when it is complete.
    pub fn path(&self, embedded: &Value) -> String {
        let local = &self.file(embedded)["local"];
        if flag(&local["is_downloading_completed"]) { text(&local["path"]).to_owned() } else { String::new() }
    }

    pub fn download_failed(&self, file: i64) -> bool {
        self.failed_downloads.contains(&file)
    }

    /// A message from the loaded ones, the scheduled ones, the newest of the chat or a replied one.
    pub fn message(&self, chat: i64, id: i64) -> Option<&Value> {
        let c = self.chats.get(&chat);
        c.and_then(|c| c.windows().find_map(|w| w.messages.get(&id)).or_else(|| c.scheduled.get(&id)))
            .or_else(|| c.and_then(|c| c.newest().find(|m| m.is_object() && int(&m["id"]) == id)))
            .or_else(|| self.replies.get(&(chat, id)).filter(|m| m.is_object()))
    }

    pub fn sending(&self) -> bool {
        !self.sending.is_empty()
    }

    /// Ids of the chats in a list, in their order.
    pub fn listed(&self, archived: bool) -> Vec<i64> {
        let mut found: Vec<(i64, i64)> = self
            .chats
            .iter()
            .filter_map(|(id, c)| {
                let (a, order, _) = c.position();
                (order != 0 && a == archived).then_some((order, *id))
            })
            .collect();
        found.sort_unstable_by(|a, b| b.cmp(a));
        found.into_iter().map(|(_, id)| id).collect()
    }

    /// Answers a query of docs/interface.md.
    pub fn query(&self, q: &Value) -> Result<Value, String> {
        let thread = Thread::of(&q["thread"]);
        let chat = thread.whole();
        Ok(match text(&q["q"]) {
            "account" => self.account.clone(),
            "auth" => self.auth(),
            "push" => self.push.clone(),
            "threads" => {
                let lists = match q["archived"].as_bool() {
                    Some(archived) => vec![archived],
                    None => vec![false, true],
                };
                let ids = lists.into_iter().flat_map(|archived| self.listed(archived));
                ids.filter_map(|id| self.chat(id).map(|c| translate::thread(self, id.into(), c))).collect()
            }
            "thread" => self.chat(thread.chat).map_or(Value::Null, |c| translate::thread(self, thread, c)),
            "topics" => self.topics_json(chat),
            "messages" => self.messages_json(thread, int(&q["before_id"]), int(&q["limit"])),
            "message" => self.message(thread.chat, int(&q["id"])).map_or(Value::Null, |m| translate::message(self, m)),
            "unread_total" => json!(self.unread_total()),
            "limits" => json!({
                "message_length": self.limit("message_text_length_max", 4096),
                "caption_length": self.limit("message_caption_length_max", 1024),
                "poll_question": POLL_QUESTION,
                "poll_option": POLL_OPTION,
                "poll_options": self.limit("poll_answer_count_max", 10),
                "poll_explanation": POLL_EXPLANATION,
                "schedule_days": SCHEDULE_DAYS,
            }),
            "contacts" => self.contacts_json(text(&q["filter"]), int(&q["offset"]), int(&q["limit"])),
            "user" => match int(&q["user"]) {
                id if self.users.contains_key(&id) => translate::contact(self, id),
                _ => Value::Null,
            },
            "profile" if self.me == 0 => Value::Null,
            "profile" => translate::profile(self),
            "group" => self.chat(chat).map_or(Value::Null, |c| translate::group(self, chat, c)),
            other => return Err(format!("unknown query: {other}")),
        })
    }

    fn messages_json(&self, t: Thread, before: i64, limit: i64) -> Value {
        let Some(window) = self.window(t) else { return json!([]) };
        let limit = if limit <= 0 { 50 } else { limit.min(2000) } as usize;
        let end = if before > 0 { before } else { i64::MAX };
        let mut found: Vec<Value> =
            window.messages.range(..end).rev().take(limit).map(|(_, m)| translate::message(self, m)).collect();
        found.reverse();
        Value::Array(found)
    }

    fn contacts_json(&self, filter: &str, offset: i64, limit: i64) -> Value {
        let filter = filter.trim().trim_start_matches('@').to_lowercase();
        let fits = |id: i64, u: &Value, name: &str| {
            filter.is_empty()
                || name.contains(&filter)
                || self.username(id).to_lowercase().contains(&filter)
                || translate::number(text(&u["phone_number"])).contains(&filter)
        };
        let contacts = self.users.iter().filter(|(id, u)| flag(&u["is_contact"]) && **id != self.me);
        let mut found: Vec<(String, i64)> = contacts
            .map(|(id, u)| (self.user_name(*id).to_lowercase(), *id, u))
            .filter(|(name, id, u)| fits(*id, u, name))
            .map(|(name, id, _)| (name, id))
            .collect();
        found.sort_unstable();
        let limit = if limit <= 0 { usize::MAX } else { limit as usize };
        let page = found.into_iter().skip(offset.max(0) as usize).take(limit);
        page.map(|(_, id)| translate::contact(self, id)).collect()
    }

    // ------------------------------------------------------------------------------------------------- helpers

    fn message_event(&self, name: &'static str, m: &Value) -> Effect {
        if m["scheduling_state"].is_object() {
            return Effect::Scheduled(self.thread_of(m));
        }
        Effect::Emit(name, json!({"message": translate::message(self, m)}))
    }

    /// Takes over the files of an object and notes whom they belong to.
    fn add_file(&mut self, file: &Value, owner: Owner) {
        let id = int(&file["id"]);
        if id == 0 {
            return;
        }
        let entry = self.files.entry(id).or_insert_with(|| File { value: Value::Null, owners: HashSet::new() });
        entry.value = file.clone();
        entry.owners.insert(owner);
    }

    fn add_message_files(&mut self, m: &Value) {
        let owner = Owner::Message(int(&m["chat_id"]), int(&m["id"]));
        for p in translate::parts(&m["content"]) {
            self.add_file(p.file, owner);
            self.add_file(p.thumb, owner);
        }
        self.add_file(translate::preview_photo(&m["content"]), owner);
    }

    /// Asks for a file unless it is there, on its way or was asked for before.
    fn want(&mut self, file: &Value, priority: i64, effects: &mut Vec<Effect>) {
        let id = int(&file["id"]);
        let local = &self.file(file)["local"];
        let there = flag(&local["is_downloading_completed"]) || flag(&local["is_downloading_active"]);
        if id != 0 && !there && flag(&local["can_be_downloaded"]) && self.requested.insert(id) {
            effects.push(Effect::Download(id, priority));
        }
    }

    /// Requests what is needed to show a message: preview pictures, small files, the message it replies to.
    fn want_for_message(&mut self, m: &Value, effects: &mut Vec<Effect>) {
        for p in translate::parts(&m["content"]) {
            self.want(p.thumb, 8, effects);
            let size = int(&p.file["size"]).max(int(&p.file["expected_size"]));
            let small = size <= self.policy.max_bytes && !self.policy.metered;
            let shown = matches!(p.kind, "image" | "sticker");
            if (p.kind == "voice" && self.policy.max_bytes > 0) || (shown && small) {
                self.want(p.file, 4, effects);
            }
        }
        let preview = translate::preview_photo(&m["content"]).clone();
        self.want(&preview, 2, effects);
        let sender = int(&m["sender_id"]["user_id"]);
        if sender != 0 {
            let photo = self.user(sender)["profile_photo"]["small"].clone();
            self.want(&photo, 3, effects);
        }
        if let Some((chat, id)) = translate::replied(m) {
            if self.message(chat, id).is_none() && !self.replies.contains_key(&(chat, id)) {
                self.replies.insert((chat, id), Value::Null);
                effects.push(Effect::FetchReply(int(&m["chat_id"]), int(&m["id"])));
            }
        }
    }

    /// A thread is shown: requests what its loaded messages need.
    pub fn want_for_chat(&mut self, t: Thread) -> Vec<Effect> {
        let mut effects = Vec::new();
        if let Some(c) = self.chat(t.chat).filter(|c| c.keyboard.is_null()) {
            let id = c.keyboard_message(c.keyboard_topic);
            if id != 0 {
                effects.push(Effect::FetchKeyboard(t.chat, id));
            }
        }
        let messages: Vec<Value> = match self.window(t) {
            Some(w) => w.messages.values().rev().cloned().collect(),
            None => return effects,
        };
        for m in &messages {
            self.want_for_message(m, &mut effects);
        }
        effects
    }

    /// Asks for a profile picture. There may be thousands of contacts, so theirs only come on request.
    pub fn want_photo_of(&mut self, user: i64) -> Vec<Effect> {
        let mut effects = Vec::new();
        let photo = self.user(user)["profile_photo"]["small"].clone();
        self.want(&photo, 2, &mut effects);
        effects
    }

    pub fn want_photo_of_chat(&mut self, chat: i64) -> Vec<Effect> {
        let mut effects = Vec::new();
        if let Some(photo) = self.chat(chat).map(|c| c.raw["photo"]["small"].clone()) {
            self.want(&photo, 2, &mut effects);
        }
        effects
    }

    pub fn download_ended(&mut self, file: i64, ok: bool) -> Vec<Effect> {
        self.requested.remove(&file);
        let changed = if ok { self.failed_downloads.remove(&file) } else { self.failed_downloads.insert(file) };
        if changed { self.file_changed(file) } else { Vec::new() }
    }

    fn file_changed(&self, file: i64) -> Vec<Effect> {
        let Some(f) = self.files.get(&file) else { return Vec::new() };
        f.owners
            .iter()
            .flat_map(|o| match *o {
                Owner::Message(chat, id) => {
                    self.message(chat, id).map(|m| self.message_event("message_updated", m)).into_iter().collect()
                }
                Owner::Chat(id) => {
                    let mut effects = vec![Effect::Thread(id.into())];
                    effects.extend(self.topics_changed(id));
                    effects
                }
                Owner::User(id) if id == self.me => vec![Effect::Profile],
                Owner::User(id) => vec![Effect::User(id)],
            })
            .collect()
    }

    /// Changes a message wherever it is kept.
    fn patch(&mut self, chat: i64, id: i64, change: impl Fn(&mut Value)) -> Vec<Effect> {
        let mut effects = Vec::new();
        if let Some(m) = self.replies.get_mut(&(chat, id)).filter(|m| m.is_object()) {
            change(m);
        }
        let Some(c) = self.chats.get_mut(&chat) else { return effects };
        let is_it = |m: &Value| m.is_object() && int(&m["id"]) == id;
        let last = &mut c.raw["last_message"];
        if is_it(last) {
            change(last);
            effects.push(Effect::Thread(chat.into()));
        }
        for (topic, t) in &mut c.topics {
            let Some(last) = t.raw.get_mut("last_message").filter(|m| is_it(m)) else { continue };
            change(last);
            effects.push(Effect::Thread(Thread { chat, topic: *topic }));
        }
        let views = std::iter::once(&mut c.view).chain(c.topics.values_mut().map(|t| &mut t.view));
        let loaded = views.filter_map(|v| v.window.as_mut()).find_map(|w| w.messages.get_mut(&id));
        if let Some(m) = loaded.or_else(|| c.scheduled.get_mut(&id)) {
            change(m);
            let m = m.clone();
            self.add_message_files(&m);
            effects.push(self.message_event("message_updated", &m));
        }
        effects
    }

    /// Forgets the files of messages, except for those that are still scheduled or in a window.
    fn drop_message_files(&mut self, chat: i64, gone: impl Fn(i64) -> bool) {
        let c = self.chats.get(&chat);
        let kept = |id: &i64| c.is_some_and(|c| c.scheduled.contains_key(id) || c.windows().any(|w| w.messages.contains_key(id)));
        let gone = |id: i64| gone(id) && !kept(&id);
        self.files.retain(|_, f| {
            f.owners.retain(|o| !matches!(o, Owner::Message(c, id) if *c == chat && gone(*id)));
            !f.owners.is_empty()
        });
    }

    // ------------------------------------------------------------------------------------------------- windows

    /// Adds the newest messages of a thread, as TDLib returned them. When they do not meet the ones that are loaded,
    /// those are dropped: there may be messages in between.
    pub fn merge_newest(&mut self, t: Thread, messages: &[Value]) -> Vec<Effect> {
        let mut effects = Vec::new();
        // A group may have become a forum meanwhile, or no longer be one.
        if self.holds_topics(t.chat) != (t.topic != 0) {
            return effects;
        }
        let Some(view) = self.view_mut(t) else { return effects };
        let ids: HashSet<i64> = messages.iter().map(|m| int(&m["id"])).collect();
        let (lowest, highest) = (ids.iter().min().copied().unwrap_or(0), ids.iter().max().copied().unwrap_or(0));
        let window = view.window.get_or_insert_default();
        let had = !window.messages.is_empty();
        if had && !ids.is_empty() {
            if window.messages.keys().any(|id| ids.contains(id)) {
                // Missing between the returned ones: deleted meanwhile.
                let gone: Vec<i64> =
                    window.messages.range(lowest..=highest).map(|(id, _)| *id).filter(|id| !ids.contains(id)).collect();
                for id in &gone {
                    window.messages.remove(id);
                }
                if !gone.is_empty() {
                    effects.push(Effect::Emit("message_removed", json!({"thread": t.to_string(), "ids": gone})));
                }
            } else {
                window.messages.retain(|id, m| *id > highest || !m["sending_state"].is_null());
                window.complete = false;
                effects.push(Effect::Emit("history_reset", json!({"thread": t.to_string()})));
            }
        }
        self.insert(t, messages, &mut effects);
        effects
    }

    /// Adds the messages before `from`, the oldest loaded one. Returns how many are new; `None` when the window
    /// changed meanwhile.
    pub fn merge_older(&mut self, t: Thread, from: i64, messages: &[Value]) -> (Option<usize>, Vec<Effect>) {
        let mut effects = Vec::new();
        if self.window(t).is_none_or(|w| w.oldest() != from) {
            return (None, effects);
        }
        let older: Vec<Value> = messages.iter().filter(|m| (1..from).contains(&int(&m["id"]))).cloned().collect();
        self.insert(t, &older, &mut effects);
        (Some(older.len()), effects)
    }

    fn insert(&mut self, t: Thread, messages: &[Value], effects: &mut Vec<Effect>) {
        for m in messages {
            self.add_message_files(m);
            if let Some(w) = self.window_mut(t) {
                w.messages.insert(int(&m["id"]), m.clone());
            }
        }
        if self.view(t).is_some_and(|v| v.open) {
            // Only now: replies may refer to each other.
            for m in messages {
                self.want_for_message(m, effects);
            }
        }
    }

    /// Keeps only the newest messages of a thread that is not shown.
    fn trim(&mut self, t: Thread) {
        let Some(w) = self.window_mut(t) else { return };
        let Some(first) = w.messages.keys().rev().nth(CLOSED_WINDOW - 1).copied() else { return };
        if w.oldest() == first {
            return;
        }
        w.messages = w.messages.split_off(&first);
        w.complete = false;
        self.drop_message_files(t.chat, |id| id < first);
        // Another topic may still need them.
        if self.chat(t.chat).is_some_and(|c| !c.shown()) {
            self.replies.retain(|(c, _), _| *c != t.chat);
        }
    }

    /// Keeps messages that are not in a window (search results), so that they can be asked for and their files loaded.
    pub fn remember(&mut self, messages: &[Value]) {
        for m in messages {
            self.add_message_files(m);
            self.replies.insert((int(&m["chat_id"]), int(&m["id"])), m.clone());
        }
    }

    /// Takes over all scheduled messages of a chat.
    pub fn set_scheduled(&mut self, chat: i64, messages: &[Value]) -> Vec<Effect> {
        let Some(c) = self.chats.get_mut(&chat) else { return Vec::new() };
        let messages: Vec<Value> = messages.iter().filter(|m| m["scheduling_state"].is_object()).cloned().collect();
        let new = messages.iter().map(|m| (int(&m["id"]), m.clone())).collect();
        let old = std::mem::replace(&mut c.scheduled, new);
        self.drop_message_files(chat, |id| old.contains_key(&id));
        let mut effects = Vec::new();
        for m in &messages {
            self.add_message_files(m);
            self.want_for_message(m, &mut effects);
        }
        effects
    }

    /// The scheduled messages of a thread, the next one first; for a forum those of all topics.
    pub fn scheduled_json(&self, t: Thread) -> Value {
        let Some(c) = self.chat(t.chat) else { return json!([]) };
        let mut found: Vec<&Value> = c.scheduled.values().filter(|m| t.topic == 0 || self.thread_of(m) == t).collect();
        found.sort_by_key(|m| {
            let state = &m["scheduling_state"];
            (kind(state) == "messageSchedulingStateSendWhenOnline", int(&state["send_date"]), int(&m["id"]))
        });
        found.into_iter().map(|m| translate::message(self, m)).collect()
    }

    /// The message with the keyboard of a chat; it may have been replaced while it was loaded.
    pub fn add_keyboard(&mut self, chat: i64, m: &Value) -> Vec<Effect> {
        let known = self.chat(chat).is_some_and(|c| int(&c.raw["reply_markup_message_id"]) == int(&m["id"]));
        if known { self.set_keyboard(chat, m) } else { Vec::new() }
    }

    fn set_keyboard(&mut self, chat: i64, m: &Value) -> Vec<Effect> {
        let topic = if m.is_object() { self.thread_of(m).topic } else { 0 };
        let mut before = 0;
        let mut effects = self.change_chat(chat, |c| {
            before = std::mem::replace(&mut c.keyboard_topic, topic);
            c.keyboard = m["reply_markup"].clone();
        });
        effects.extend([before, topic].into_iter().filter(|t| *t != 0).map(|topic| Effect::Thread(Thread { chat, topic })));
        effects
    }

    pub fn add_reply(&mut self, chat: i64, id: i64, original: Value) -> Vec<Effect> {
        let Some(key) = self.message(chat, id).and_then(translate::replied) else { return Vec::new() };
        self.replies.insert(key, original);
        self.message(chat, id).map(|m| self.message_event("message_updated", m)).into_iter().collect()
    }

    // ------------------------------------------------------------------------------------------------- updates

    /// The connection has delivered what was missed: notifications of messages that are still unread.
    pub fn release_held(&mut self) -> Vec<Effect> {
        std::mem::take(&mut self.held).iter().filter_map(|m| self.notify(m)).collect()
    }

    fn notify(&mut self, m: &Value) -> Option<Effect> {
        let t = self.thread_of(m);
        if t.topic != 0 && self.worth_notifying(m) {
            // One after the other: a message does not overtake those that wait already.
            let waiting = self.asking.iter().any(|w| self.thread_of(w) == t);
            if waiting || self.doubtful(t) {
                self.asking.push(m.clone());
                return Some(Effect::AskTopics(t.chat));
            }
        }
        self.notify_now(m)
    }

    fn notify_now(&mut self, m: &Value) -> Option<Effect> {
        let effect = self.notification(m)?;
        if let Some(topic) = self.topic_mut(self.thread_of(m)) {
            topic.notified = topic.notified.max(int(&m["id"]));
        }
        Some(effect)
    }

    /// Whether a message is one for a notification, unless its thread is muted.
    fn worth_notifying(&self, m: &Value) -> bool {
        let t = self.thread_of(m);
        let system = translate::content_kind(&m["content"]) == "system" && translate::snippet(self, m) != "call_missed";
        !flag(&m["is_outgoing"])
            && !system
            && self.chat(t.chat).is_some_and(|c| self.joined(c))
            && int(&m["id"]) > int(&self.state(t)["last_read_inbox_message_id"])
    }

    fn notification(&self, m: &Value) -> Option<Effect> {
        let t = self.thread_of(m);
        let c = self.chat(t.chat)?;
        let state = self.state(t);
        let (own, group) = (&state["notification_settings"], &c.raw["notification_settings"]);
        let follows = !own.is_object() || flag(&own["use_default_disable_mention_notifications"]);
        let without_mentions = flag(&if follows { group } else { own }["disable_mention_notifications"]);
        let quiet = self.thread_muted_until(t, c) != 0 && (!flag(&m["contains_unread_mention"]) || without_mentions);
        if quiet || !self.worth_notifying(m) {
            return None;
        }
        let kind = if int(&m["media_album_id"]) != 0 { "album" } else { translate::content_kind(&m["content"]) };
        Some(Effect::Emit(
            "notify",
            json!({"thread": t.to_string(), "message_id": int(&m["id"]), "title": self.title(t.chat), "body": translate::snippet(self, m),
                "kind": kind, "author": translate::author(&m["sender_id"]), "sender_name": self.author_name(&m["sender_id"]),
                "avatar": self.path(&c.raw["photo"]["small"]), "topic": self.topic_name(t), "at": crate::json::ms(&m["date"])}),
        ))
    }

    fn new_message(&mut self, m: &Value) -> Vec<Effect> {
        let (t, id) = (self.thread_of(m), int(&m["id"]));
        let chat = t.chat;
        let mut effects = Vec::new();
        if kind(&m["sending_state"]) == "messageSendingStatePending" {
            self.sending.insert((chat, id));
        }
        let Some(c) = self.chats.get_mut(&chat) else { return effects };
        if !m["scheduling_state"].is_null() {
            c.scheduled.insert(id, m.clone());
            self.add_message_files(m);
            return vec![Effect::Scheduled(t)];
        }
        let known = self.window(t).is_some_and(|w| w.messages.contains_key(&id));
        // In a chat that is not shown TDLib may leave out messages; the check is at `updateChatLastMessage`.
        if self.window(t).is_some() {
            self.insert(t, std::slice::from_ref(m), &mut effects);
        }
        if t.topic != 0 {
            effects.extend(self.topic_message(t, m, !known, 0));
        }
        effects.push(self.message_event(if known { "message_updated" } else { "message_new" }, m));
        if !flag(&m["is_outgoing"]) {
            if self.caught_up {
                effects.extend(self.notify(m));
            } else {
                self.held.push(m.clone());
            }
        }
        let long = |v: &View| !v.open && v.window.as_ref().is_some_and(|w| w.messages.len() > 2 * CLOSED_WINDOW);
        if self.view(t).is_some_and(long) {
            self.trim(t);
        }
        effects
    }

    /// A sent message gets its final id, or its sending failed (possibly with another id as well).
    fn sent(&mut self, m: &Value, old: i64) -> Vec<Effect> {
        let (t, id) = (self.thread_of(m), int(&m["id"]));
        let chat = t.chat;
        self.sending.remove(&(chat, old));
        let mut effects = vec![Effect::SendingDone];
        if !m["scheduling_state"].is_null() {
            if let Some(c) = self.chats.get_mut(&chat) {
                c.scheduled.remove(&old);
                c.scheduled.insert(id, m.clone());
            }
            self.drop_message_files(chat, |i| i == old);
            self.add_message_files(m);
            effects.push(Effect::Scheduled(t));
            return effects;
        }
        let mut replies = Vec::new();
        if let Some(w) = self.window_mut(t) {
            w.messages.remove(&old);
            for (i, r) in &mut w.messages {
                let to_chat = int(&r["reply_to"]["chat_id"]);
                if old != id && int(&r["reply_to"]["message_id"]) == old && (to_chat == 0 || to_chat == chat) {
                    set(&mut r["reply_to"], "message_id", json!(id));
                    replies.push(*i);
                }
            }
            self.drop_message_files(chat, |i| i == old);
            self.insert(t, std::slice::from_ref(m), &mut effects);
        } else {
            self.drop_message_files(chat, |i| i == old);
        }
        if t.topic != 0 {
            effects.extend(self.topic_message(t, m, false, old));
        }
        effects.push(if old == id {
            self.message_event("message_updated", m)
        } else {
            Effect::Emit(
                "message_id_changed",
                json!({"thread": t.to_string(), "old_id": old, "message": translate::message(self, m)}),
            )
        });
        for i in replies {
            effects.extend(self.message(chat, i).map(|m| self.message_event("message_updated", m)));
        }
        effects
    }

    fn delete_messages(&mut self, chat: i64, ids: Vec<i64>) -> Vec<Effect> {
        for waiting in [&mut self.held, &mut self.asking] {
            waiting.retain(|m| int(&m["chat_id"]) != chat || !ids.contains(&int(&m["id"])));
        }
        let mut effects = Vec::new();
        let forum = self.holds_topics(chat);
        let waiting: Vec<i64> = match self.chats.get(&chat) {
            Some(c) => ids.iter().copied().filter(|id| c.scheduled.contains_key(id)).collect(),
            None => Vec::new(),
        };
        // Before they are gone: afterwards nothing tells their topic.
        let scheduled: HashSet<Thread> = waiting.iter().filter_map(|id| self.message(chat, *id)).map(|m| self.thread_of(m)).collect();
        effects.extend(scheduled.into_iter().map(Effect::Scheduled));
        let sent: Vec<i64> = ids.iter().copied().filter(|id| !waiting.contains(id)).collect();
        let removed = match forum {
            true => self.split_by_topic(chat, &sent),
            false if sent.is_empty() => BTreeMap::new(),
            false => BTreeMap::from([(chat.into(), sent)]),
        };
        for id in &ids {
            if self.sending.remove(&(chat, *id)) {
                effects.push(Effect::SendingDone);
            }
            if let Some(m) = self.replies.get_mut(&(chat, *id)) {
                *m = Value::Null;
            }
            if let Some(c) = self.chats.get_mut(&chat) {
                c.scheduled.remove(id);
                if let Some(w) = &mut c.view.window {
                    w.messages.remove(id);
                }
            }
        }
        for (t, ids) in removed {
            if forum {
                self.before_deletion(t, &ids);
                effects.push(Effect::Thread(t));
            }
            effects.push(Effect::Emit("message_removed", json!({"thread": t.to_string(), "ids": ids})));
        }
        self.drop_message_files(chat, |id| ids.contains(&id));
        if forum {
            // The first message of a topic is the one that made it; it only goes together with all of it.
            let topics: Vec<i64> = ids.iter().filter(|id| **id % MESSAGE_STEP == 0).map(|id| id / MESSAGE_STEP).collect();
            for topic in topics.into_iter().filter(|topic| *topic != GENERAL) {
                effects.extend(self.drop_topic(Thread { chat, topic }));
            }
            effects.extend(self.refresh(chat));
        }
        effects
    }

    /// Changes a chat and reports it, also when it enters or leaves the lists.
    fn change_chat(&mut self, id: i64, change: impl FnOnce(&mut Chat)) -> Vec<Effect> {
        let Some(c) = self.chats.get_mut(&id) else { return Vec::new() };
        let before = c.listed();
        change(c);
        let (now, open) = (c.listed(), c.view.open);
        let mut effects = Vec::new();
        if before && !now {
            effects.push(Effect::ThreadGone(id.into()));
            effects.extend(self.clear_notes(id, false));
        }
        if now || open {
            effects.push(Effect::Thread(id.into()));
        }
        if now {
            let photo = self.chats[&id].raw["photo"]["small"].clone();
            self.want(&photo, 1, &mut effects);
        }
        effects
    }

    fn chats_of_group(&self, field: &str, id: i64) -> Vec<i64> {
        self.chats.iter().filter(|(_, c)| int(&c.raw["type"][field]) == id).map(|(id, _)| *id).collect()
    }

    fn new_user(&mut self, u: &Value) -> Vec<Effect> {
        let id = int(&u["id"]);
        let old = self.users.insert(id, u.clone());
        self.add_file(&u["profile_photo"]["small"], Owner::User(id));
        let mut effects = Vec::new();
        if id == self.me {
            effects.push(Effect::Profile);
        }
        let old = old.unwrap_or(Value::Null);
        let differs = |fields: &[&str]| fields.iter().any(|f| old[f] != u[f]);
        let contact = flag(&u["is_contact"]);
        let shown = differs(&["first_name", "last_name", "usernames", "profile_photo", "phone_number", "type"]);
        if (contact && shown) || contact != flag(&old["is_contact"]) {
            effects.push(Effect::Contacts);
        }
        if !old.is_null() && shown {
            effects.push(Effect::User(id));
        }
        if let Some(chat) = self.private.get(&id).copied().filter(|_| shown || differs(&["status", "verification_status"])) {
            effects.extend(self.change_chat(chat, |_| {}));
        }
        effects
    }

    fn file_update(&mut self, f: &Value) -> Vec<Effect> {
        let id = int(&f["id"]);
        let state = |f: &Value| {
            let (local, remote) = (&f["local"], &f["remote"]);
            let size = int(&f["size"]).max(int(&f["expected_size"])).max(1);
            (
                flag(&local["is_downloading_completed"]),
                flag(&local["is_downloading_active"]),
                flag(&remote["is_uploading_active"]),
                flag(&remote["is_uploading_completed"]),
                int(&local["downloaded_size"]).saturating_add(int(&remote["uploaded_size"])).saturating_mul(50) / size,
            )
        };
        let Some(entry) = self.files.get_mut(&id) else { return Vec::new() };
        let changed = state(&entry.value) != state(f);
        entry.value = f.clone();
        if flag(&f["local"]["is_downloading_completed"]) {
            self.requested.remove(&id);
            self.failed_downloads.remove(&id);
        }
        if changed { self.file_changed(id) } else { Vec::new() }
    }

    /// Applies an update of TDLib.
    pub fn apply(&mut self, u: &Value) -> Vec<Effect> {
        let chat = int(&u["chat_id"]);
        let id = int(&u["message_id"]);
        // An update that replaces one field of the chat.
        let field = |m: &mut Self, name: &str| m.change_chat(chat, |c| set(&mut c.raw, name, u[name].clone()));
        match kind(u) {
            "updateAuthorizationState" => vec![Effect::Authorization(u["authorization_state"].clone())],
            "updateConnectionState" => vec![Effect::Connection(kind(&u["state"]).to_owned())],
            "updateOption" if text(&u["name"]) == "my_id" => {
                self.me = int(&u["value"]["value"]);
                Vec::new()
            }
            "updateOption" => {
                if kind(&u["value"]) == "optionValueInteger" {
                    self.options.insert(text(&u["name"]).to_owned(), int(&u["value"]["value"]));
                }
                Vec::new()
            }
            "updateInstalledStickerSets" if kind(&u["sticker_type"]) == "stickerTypeRegular" => collection("installed"),
            "updateRecentStickers" if !flag(&u["is_attached"]) => collection("recent"),
            "updateFavoriteStickers" => collection("favorite"),
            "updateSavedAnimations" => collection("gifs"),
            "updateUser" => self.new_user(&u["user"]),
            "updateUserStatus" => {
                let user = int(&u["user_id"]);
                if let Some(known) = self.users.get_mut(&user) {
                    set(known, "status", u["status"].clone());
                }
                match self.private.get(&user).copied() {
                    Some(chat) => self.change_chat(chat, |_| {}),
                    None => Vec::new(),
                }
            }
            "updateUserFullInfo" => {
                let user = int(&u["user_id"]);
                self.users_full.insert(user, u["user_full_info"].clone());
                vec![if user == self.me { Effect::Profile } else { Effect::User(user) }]
            }
            "updateBasicGroup" => {
                let id = int(&u["basic_group"]["id"]);
                self.basic_groups.insert(id, u["basic_group"].clone());
                self.group_changed(self.chats_of_group("basic_group_id", id))
            }
            "updateSupergroup" => {
                let id = int(&u["supergroup"]["id"]);
                let before = self.supergroups.insert(id, u["supergroup"].clone()).unwrap_or(Value::Null);
                let chats = self.chats_of_group("supergroup_id", id);
                let mut effects = Vec::new();
                if flag(&before["is_forum"]) != flag(&u["supergroup"]["is_forum"]) {
                    effects.extend(chats.iter().flat_map(|chat| self.forum_toggled(*chat)));
                }
                effects.extend(self.group_changed(chats));
                effects
            }
            "updateBasicGroupFullInfo" => {
                let id = int(&u["basic_group_id"]);
                self.basic_full.insert(id, u["basic_group_full_info"].clone());
                let chats = self.chats_of_group("basic_group_id", id);
                for chat in &chats {
                    // The members are part of it.
                    if let Some(members) = self.chats.get_mut(chat).and_then(|c| c.members.as_mut()) {
                        members.list = list(&u["basic_group_full_info"]["members"]).to_vec();
                    }
                }
                self.group_changed(chats)
            }
            "updateSupergroupFullInfo" => {
                let id = int(&u["supergroup_id"]);
                self.supergroups_full.insert(id, u["supergroup_full_info"].clone());
                self.group_changed(self.chats_of_group("supergroup_id", id))
            }
            "updateNewChat" => self.new_chat(&u["chat"]),
            "updateChatTitle" => {
                let mut effects = field(self, "title");
                effects.extend(self.group_effect(chat));
                effects
            }
            "updateChatPhoto" => {
                self.add_file(&u["photo"]["small"], Owner::Chat(chat));
                let mut effects = field(self, "photo");
                effects.extend(self.group_effect(chat));
                effects.extend(self.topics_changed(chat));
                effects
            }
            "updateChatHasScheduledMessages" => field(self, "has_scheduled_messages"),
            "updateChatPermissions" => {
                let mut effects = field(self, "permissions");
                effects.extend(self.topics_changed(chat));
                effects
            }
            "updateChatHasProtectedContent" => field(self, "has_protected_content"),
            "updateChatAvailableReactions" => field(self, "available_reactions"),
            "updateChatIsMarkedAsUnread" => field(self, "is_marked_as_unread"),
            "updateChatUnreadMentionCount" => field(self, "unread_mention_count"),
            "updateChatUnreadReactionCount" => field(self, "unread_reaction_count"),
            "updateMessageMentionRead" => {
                let mut effects = field(self, "unread_mention_count");
                effects.extend(self.patch(chat, id, |m| set(m, "contains_unread_mention", json!(false))));
                effects
            }
            "updateMessageUnreadReactions" => field(self, "unread_reaction_count"),
            "updateChatBlockList" => {
                let mut effects = field(self, "block_list");
                if let Some(user) = self.chat(chat).and_then(|c| self.private_user(c)) {
                    let list = u["block_list"].clone();
                    if let Some(full) = self.users_full.get_mut(&user) {
                        set(full, "block_list", list);
                    }
                    effects.extend([Effect::Contacts, Effect::User(user)]);
                }
                if !u["block_list"].is_null() {
                    effects.extend(self.clear_notes(chat, false));
                }
                effects
            }
            "updateChatNotificationSettings" => {
                let mut effects = field(self, "notification_settings");
                if let Some(c) = self.chats.get_mut(&chat) {
                    c.mute = own_mute(&u["notification_settings"]);
                }
                if self.chat(chat).is_some_and(|c| self.muted_until(c) != 0) {
                    effects.extend(self.clear_notes(chat, true));
                }
                effects.extend(self.topics_changed(chat));
                effects
            }
            "updateScopeNotificationSettings" => {
                let scope = match kind(&u["scope"]) {
                    "notificationSettingsScopePrivateChats" => 0,
                    "notificationSettingsScopeGroupChats" => 1,
                    "notificationSettingsScopeChannelChats" => 2,
                    _ => return Vec::new(),
                };
                let before = self.scopes[scope];
                self.scopes[scope] = mute_end(int(&u["notification_settings"]["mute_for"]));
                if before == self.scopes[scope] {
                    return Vec::new();
                }
                let all = self.chats.iter();
                all.filter(|(_, c)| c.mute.is_none() && c.listed() && self.scope(c) == scope)
                    .flat_map(|(id, _)| std::iter::once(Effect::Thread((*id).into())).chain(self.topics_changed(*id)))
                    .collect()
            }
            "updateChatDraftMessage" => self.change_chat(chat, |c| {
                set(&mut c.raw, "draft_message", u["draft_message"].clone());
                set(&mut c.raw, "positions", u["positions"].clone());
            }),
            "updateChatPosition" => self.change_chat(chat, |c| {
                let mut positions = list(&c.raw["positions"]).to_vec();
                positions.retain(|p| p["list"] != u["position"]["list"]);
                positions.push(u["position"].clone());
                set(&mut c.raw, "positions", Value::Array(positions));
            }),
            "updateChatRemovedFromList" => self.change_chat(chat, |c| {
                let mut positions = list(&c.raw["positions"]).to_vec();
                positions.retain(|p| p["list"] != u["chat_list"]);
                set(&mut c.raw, "positions", Value::Array(positions));
            }),
            "updateChatLastMessage" => self.last_message(u),
            "updateChatReadInbox" => {
                let read = int(&u["last_read_inbox_message_id"]);
                let unread = int(&u["unread_count"]);
                let before = self.chat(chat).map_or(0, |c| int(&c.raw["unread_count"]));
                let mut effects = self.change_chat(chat, |c| {
                    set(&mut c.raw, "last_read_inbox_message_id", json!(read));
                    set(&mut c.raw, "unread_count", json!(unread));
                });
                // In a forum each topic has a read state of its own.
                if !self.holds_topics(chat) {
                    self.held.retain(|m| int(&m["chat_id"]) != chat || int(&m["id"]) > read);
                }
                if unread == 0 && before > 0 {
                    effects.extend(self.clear_notes(chat, false));
                }
                effects
            }
            "updateChatReadOutbox" => {
                let before = self.chat(chat).map_or(0, |c| int(&c.raw["last_read_outbox_message_id"]));
                let mut effects = field(self, "last_read_outbox_message_id");
                effects.extend(self.read_by_others(chat.into(), before));
                effects
            }
            "updateChatAction" => self.typing(self.thread_in(chat, &u["topic_id"]), &u["sender_id"], &u["action"]),
            "updateForumTopicInfo" => self.topic_info(&u["info"]),
            "updateForumTopic" => self.topic_update(u),
            "updateNewMessage" => self.new_message(&u["message"]),
            "updateMessageSendSucceeded" => self.sent(&u["message"], int(&u["old_message_id"])),
            "updateMessageSendFailed" => {
                let mut effects = self.sent(&u["message"], int(&u["old_message_id"]));
                let message = crate::errors::code(&u["error"]);
                effects.push(Effect::Emit("error", json!({"scope": "send", "message": message})));
                effects
            }
            "updateMessageContent" => self.patch(chat, id, |m| set(m, "content", u["new_content"].clone())),
            "updateMessageEdited" => self.patch(chat, id, |m| {
                set(m, "edit_date", u["edit_date"].clone());
                set(m, "reply_markup", u["reply_markup"].clone());
            }),
            "updateChatReplyMarkup" => {
                let m = &u["reply_markup_message"];
                if let Some(c) = self.chats.get_mut(&chat) {
                    set(&mut c.raw, "reply_markup_message_id", json!(int(&m["id"])));
                }
                self.set_keyboard(chat, m)
            }
            "updateMessageInteractionInfo" => {
                self.patch(chat, id, |m| set(m, "interaction_info", u["interaction_info"].clone()))
            }
            "updateMessageContentOpened" => self.patch(chat, id, |m| match kind(&m["content"]) {
                "messageVoiceNote" => set(&mut m["content"], "is_listened", json!(true)),
                "messageVideoNote" => set(&mut m["content"], "is_viewed", json!(true)),
                _ => {}
            }),
            "updateTermsOfService" => {
                let (body, styles, min_age) = crate::session::terms_fields(&u["terms_of_service"]);
                let id = text(&u["terms_of_service_id"]);
                vec![Effect::Emit("terms", json!({"id": id, "body": body, "styles": styles, "min_age": min_age}))]
            }
            "updateServiceNotification" => {
                let content = &u["content"];
                let rich = crate::text::from_td(if content["text"].is_object() { &content["text"] } else { &content["caption"] });
                vec![Effect::Emit("service_notice", json!({"body": rich.body, "styles": rich.styles}))]
            }
            "updateUnconfirmedSession" => crate::account::unconfirmed(u),
            "updatePoll" => self.poll(&u["poll"]),
            // Messages only leave TDLib's cache with `from_cache`.
            "updateDeleteMessages" if !flag(&u["from_cache"]) => {
                self.delete_messages(chat, list(&u["message_ids"]).iter().map(int).collect())
            }
            "updateFile" => self.file_update(&u["file"]),
            "updateUnreadMessageCount" if kind(&u["chat_list"]) == "chatListMain" => {
                let unread = int(&u["unread_unmuted_count"]);
                if std::mem::replace(&mut self.unread, unread) == unread { Vec::new() } else { vec![Effect::UnreadTotal] }
            }
            _ => Vec::new(),
        }
    }

    fn new_chat(&mut self, raw: &Value) -> Vec<Effect> {
        let id = int(&raw["id"]);
        if id == 0 {
            return Vec::new();
        }
        let chat = Chat {
            raw: raw.clone(),
            mute: own_mute(&raw["notification_settings"]),
            view: View::default(),
            topics: BTreeMap::new(),
            paging: Paging::default(),
            seen: int(&raw["last_message"]["id"]),
            scheduled: BTreeMap::new(),
            members: None,
            keyboard: Value::Null,
            keyboard_topic: 0,
        };
        if let Some(user) = self.private_user(&chat).filter(|_| kind(&raw["type"]) == "chatTypePrivate") {
            self.private.insert(user, id);
        }
        self.chats.insert(id, chat);
        self.add_file(&raw["photo"]["small"], Owner::Chat(id));
        self.change_chat(id, |_| {})
    }

    fn group_effect(&self, chat: i64) -> Option<Effect> {
        self.chat(chat).filter(|c| c.members.is_some()).map(|_| Effect::Group(chat))
    }

    fn group_changed(&mut self, chats: Vec<i64>) -> Vec<Effect> {
        let mut effects = Vec::new();
        for chat in chats {
            effects.extend(self.change_chat(chat, |_| {}));
            effects.extend(self.group_effect(chat));
            effects.extend(self.topics_changed(chat));
        }
        effects
    }

    fn last_message(&mut self, u: &Value) -> Vec<Effect> {
        let chat = int(&u["chat_id"]);
        let last = &u["last_message"];
        let mut effects = self.change_chat(chat, |c| {
            set(&mut c.raw, "last_message", last.clone());
            set(&mut c.raw, "positions", u["positions"].clone());
        });
        if self.holds_topics(chat) {
            let Some(c) = self.chats.get_mut(&chat).filter(|_| last["sending_state"].is_null()) else { return effects };
            let id = int(&last["id"]);
            if id > c.seen {
                c.seen = id;
                effects.extend(self.forum_gap(chat));
            }
        } else if self.window(chat.into()).is_some_and(|w| w.misses(last)) {
            effects.push(self.lose_window(chat.into()));
        }
        effects
    }

    /// The window of a thread does not reach the newest message any more.
    fn lose_window(&mut self, t: Thread) -> Effect {
        if self.view(t).is_some_and(|v| v.open) {
            return Effect::Reload(t);
        }
        if let Some(v) = self.view_mut(t) {
            v.window = None;
        }
        self.drop_message_files(t.chat, |_| true);
        Effect::Emit("history_reset", json!({"thread": t.to_string()}))
    }

    /// Own messages after `before` up to the new `last_read_outbox_message_id` were read.
    fn read_by_others(&self, t: Thread, before: i64) -> Vec<Effect> {
        let read = int(&self.state(t)["last_read_outbox_message_id"]);
        let Some(w) = self.window(t).filter(|_| read > before) else { return Vec::new() };
        let newly = w.messages.range(before + 1..=read).map(|(_, m)| m);
        newly.filter(|m| flag(&m["is_outgoing"])).map(|m| self.message_event("message_updated", m)).collect()
    }

    fn typing(&mut self, t: Thread, sender: &Value, action: &Value) -> Vec<Effect> {
        let author = translate::author(sender);
        let Some(c) = self.view_mut(t) else { return Vec::new() };
        let before = c.typing.iter().position(|(a, _)| *a == author);
        let kind = match (action_kind(action), before) {
            (None, None) => return Vec::new(),
            (Some(k), Some(i)) if c.typing[i].1 == k => return Vec::new(),
            (Some(k), Some(i)) => {
                c.typing[i].1 = k;
                Some(k)
            }
            (Some(k), None) => {
                c.typing.push((author.clone(), k));
                Some(k)
            }
            (None, Some(i)) => {
                c.typing.remove(i);
                None
            }
        };
        vec![
            Effect::Emit(
                "typing",
                json!({"thread": t.to_string(), "author": author, "started": kind.is_some(), "kind": kind.unwrap_or("")}),
            ),
            Effect::Thread(t),
        ]
    }

    fn poll(&mut self, poll: &Value) -> Vec<Effect> {
        let id = int(&poll["id"]);
        let is_it = |m: &Value| int(&m["content"]["poll"]["id"]) == id && id != 0;
        let mut found = Vec::new();
        for (chat, c) in &self.chats {
            let last = c.newest().filter(|m| is_it(m));
            let loaded = c.windows().flat_map(|w| w.messages.values()).filter(|m| is_it(m));
            let scheduled = c.scheduled.values().filter(|m| is_it(m));
            found.extend(last.chain(loaded).chain(scheduled).map(|m| (*chat, int(&m["id"]))));
        }
        found.sort_unstable();
        found.dedup();
        found
            .into_iter()
            .flat_map(|(chat, id)| self.patch(chat, id, |m| set(&mut m["content"], "poll", poll.clone())))
            .collect()
    }
}
