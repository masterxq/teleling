// SPDX-License-Identifier: GPL-3.0-or-later
//! The account of the demo mode as TDLib objects: people, groups, chats, messages and files.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};

use base64::engine::general_purpose::STANDARD as BASE64;
use base64::Engine;
use serde_json::{json, Value};

use super::media;
use crate::json::{flag, int, kind, now_ms, set, text};

pub const ME: i64 = 1000;
/// Server ids of messages are multiples of it; those of unsent messages lie in between.
const ID_STEP: i64 = 1 << 20;

/// What a file consists of; it is made when it is downloaded.
#[derive(Clone)]
pub enum Make {
    Avatar(media::Avatar, [u8; 3], [u8; 3]),
    Photo(media::Photo, u32, u32),
    Sticker([u8; 3]),
    AnimatedSticker([u8; 3]),
    /// A file that is part of the program.
    Included(&'static [u8]),
    Voice(u32),
    Text(&'static str),
    /// Zeros, for what only has to have a size.
    Empty(u64),
}

pub struct File {
    pub value: Value,
    make: Option<Make>,
    path: PathBuf,
}

pub struct Chat {
    /// `chat` without the last message and the positions.
    pub raw: Value,
    pub messages: BTreeMap<i64, Value>,
    /// Topics of a forum by their id.
    pub topics: BTreeMap<i64, super::forums::Topic>,
    /// They have ids of their own.
    pub scheduled: BTreeMap<i64, Value>,
    /// `None`: in no list, else whether it is archived.
    pub archived: Option<bool>,
    pub pinned: bool,
    /// The core knows it (`updateNewChat`).
    pub announced: bool,
    /// Messages from this id on are "on the device".
    pub stored_from: i64,
}

impl Chat {
    pub fn next_id(&self) -> i64 {
        (self.messages.keys().next_back().unwrap_or(&0) / ID_STEP + 1) * ID_STEP
    }

    pub fn next_pending_id(&self) -> i64 {
        self.messages.keys().next_back().unwrap_or(&0) + 1
    }

    pub fn find(&self, id: i64) -> Option<&Value> {
        self.messages.get(&id).or_else(|| self.scheduled.get(&id))
    }

    pub fn last(&self) -> Option<&Value> {
        self.messages.values().next_back()
    }

    pub fn positions(&self) -> Value {
        let Some(archived) = self.archived else { return json!([]) };
        json!([self.position(archived)])
    }

    pub fn position(&self, archived: bool) -> Value {
        let list = if archived { "chatListArchive" } else { "chatListMain" };
        let order = match (self.archived == Some(archived), self.last()) {
            (false, _) => 0,
            (true, Some(m)) => (int(&m["date"]) << 32) + (int(&m["id"]) / ID_STEP),
            (true, None) => 1,
        };
        let pinned = order != 0 && self.pinned;
        // Pinned chats have an order later than every date.
        let order = if pinned { (2_147_000_000 << 32) + (order >> 32) } else { order };
        json!({"@type": "chatPosition", "list": {"@type": list}, "is_pinned": pinned, "order": order.to_string()})
    }

    pub fn count_unread(&mut self) {
        if !self.topics.is_empty() {
            return self.count_topics();
        }
        let read = int(&self.raw["last_read_inbox_message_id"]);
        let new = |f: &dyn Fn(&Value) -> bool| self.messages.range(read + 1..).filter(|(_, m)| f(m)).count();
        let unread = new(&|m| !flag(&m["is_outgoing"]));
        let mentions = self.messages.values().filter(|m| flag(&m["contains_unread_mention"])).count();
        self.raw["unread_count"] = json!(unread);
        self.raw["unread_mention_count"] = json!(mentions);
    }
}

pub struct Group {
    /// `basicGroup` or `supergroup`.
    pub value: Value,
    pub full: Value,
    pub members: Vec<Value>,
}

pub struct World {
    pub users: BTreeMap<i64, Value>,
    pub bios: BTreeMap<i64, String>,
    /// `botInfo` by user.
    pub bots: BTreeMap<i64, Value>,
    pub groups: BTreeMap<i64, Group>,
    pub chats: BTreeMap<i64, Chat>,
    pub files: BTreeMap<i64, File>,
    dir: PathBuf,
    pub collection: Collection,
    /// `sponsoredMessage` by chat.
    pub ads: BTreeMap<i64, Value>,
    /// The search has one as well.
    pub search_ad: bool,
    scheduled: i64,
    polls: i64,
}

/// Stickers and GIFs, as TDLib objects.
#[derive(Default)]
pub struct Collection {
    pub sets: Vec<Value>,
    pub recent: Vec<Value>,
    pub favorite: Vec<Value>,
    pub gifs: Vec<Value>,
}

impl Collection {
    pub fn sticker(&self, file: i64) -> Option<Value> {
        let all = self.sets.iter().flat_map(|s| crate::json::list(&s["stickers"]));
        all.chain(&self.recent).chain(&self.favorite).find(|s| int(&s["sticker"]["id"]) == file).cloned()
    }
}

/// Fields of a sample person.
pub struct Person {
    pub id: i64,
    pub first: &'static str,
    pub last: &'static str,
    pub username: &'static str,
    pub phone: &'static str,
    pub contact: bool,
    pub bio: &'static str,
    pub picture: Option<(media::Avatar, [u8; 3], [u8; 3])>,
}

pub fn usernames(name: &str) -> Value {
    if name.is_empty() {
        return Value::Null;
    }
    json!({"@type": "usernames", "active_usernames": [name], "disabled_usernames": [], "editable_username": name,
        "collectible_usernames": []})
}

pub fn formatted(text: &str) -> Value {
    json!({"@type": "formattedText", "text": text, "entities": []})
}

/// Text with one entity on `part`.
pub fn marked(text: &str, part: &str, entity: Value) -> Value {
    let units = |s: &str| s.encode_utf16().count();
    let offset = text.find(part).map_or(0, |i| units(&text[..i]));
    json!({"@type": "formattedText", "text": text, "entities": [
        {"@type": "textEntity", "offset": offset, "length": units(part), "type": entity}]})
}

pub fn text_content(text: Value) -> Value {
    json!({"@type": "messageText", "text": text})
}

pub fn permissions(send: bool) -> Value {
    json!({"@type": "chatPermissions", "can_send_basic_messages": send, "can_send_audios": send,
        "can_send_documents": send, "can_send_photos": send, "can_send_videos": send, "can_send_video_notes": send,
        "can_send_voice_notes": send, "can_send_polls": send, "can_send_other_messages": send,
        "can_add_link_previews": send, "can_react_to_messages": true, "can_edit_tag": false, "can_change_info": send,
        "can_invite_users": send, "can_pin_messages": send, "can_create_topics": false})
}

pub fn status(role: &str) -> Value {
    match role {
        "owner" => json!({"@type": "chatMemberStatusCreator", "is_anonymous": false, "is_member": true}),
        "admin" => json!({"@type": "chatMemberStatusAdministrator", "can_be_edited": false,
            "rights": {"@type": "chatAdministratorRights", "can_post_messages": true}}),
        "left" => json!({"@type": "chatMemberStatusLeft"}),
        _ => json!({"@type": "chatMemberStatusMember", "member_until_date": 0}),
    }
}

pub fn member(user: i64, role: &str) -> Value {
    json!({"@type": "chatMember", "member_id": user_sender(user), "tag": "", "inviter_user_id": 0,
        "joined_chat_date": 1_700_000_000, "status": status(role)})
}

pub fn user_sender(user: i64) -> Value {
    json!({"@type": "messageSenderUser", "user_id": user})
}

pub fn now() -> i64 {
    now_ms() / 1000
}

impl World {
    pub fn new(files_dir: &Path) -> Self {
        Self {
            users: BTreeMap::new(),
            bios: BTreeMap::new(),
            bots: BTreeMap::new(),
            groups: BTreeMap::new(),
            chats: BTreeMap::new(),
            files: BTreeMap::new(),
            dir: files_dir.join("demo"),
            collection: Collection::default(),
            ads: BTreeMap::new(),
            search_ad: true,
            scheduled: 0,
            polls: 0,
        }
    }

    // --------------------------------------------------------------------------------------------------- files

    /// Adds a file; `here`: it is on the device already.
    pub fn file(&mut self, make: Make, name: &str, size: u64, here: bool) -> Value {
        let id = self.files.len() as i64 + 1;
        let value = json!({"@type": "file", "id": id, "size": size, "expected_size": size,
            "local": {"@type": "localFile", "path": "", "can_be_downloaded": true, "can_be_deleted": false,
                "is_downloading_active": false, "is_downloading_completed": false, "download_offset": 0,
                "downloaded_prefix_size": 0, "downloaded_size": 0},
            "remote": {"@type": "remoteFile", "id": format!("demo{id}"), "unique_id": format!("demo{id}"),
                "is_uploading_active": false, "is_uploading_completed": true, "uploaded_size": size}});
        let path = self.dir.join(format!("{id}-{name}"));
        self.files.insert(id, File { value, make: Some(make), path });
        if here {
            self.finish_download(id);
        }
        self.files[&id].value.clone()
    }

    /// A file of the user about to be sent.
    pub fn local_file(&mut self, path: &str) -> Value {
        let size = std::fs::metadata(path).map(|m| m.len()).unwrap_or(0);
        let id = self.files.len() as i64 + 1;
        let value = json!({"@type": "file", "id": id, "size": size, "expected_size": size,
            "local": {"@type": "localFile", "path": path, "can_be_downloaded": false, "can_be_deleted": false,
                "is_downloading_active": false, "is_downloading_completed": true, "download_offset": 0,
                "downloaded_prefix_size": size, "downloaded_size": size},
            "remote": {"@type": "remoteFile", "id": "", "unique_id": "", "is_uploading_active": true,
                "is_uploading_completed": false, "uploaded_size": 0}});
        self.files.insert(id, File { value: value.clone(), make: None, path: path.into() });
        value
    }

    /// Writes the file and marks it as complete.
    pub fn finish_download(&mut self, id: i64) {
        let Some(f) = self.files.get_mut(&id) else { return };
        if let Some(make) = &f.make {
            if !f.path.exists() {
                let _ = std::fs::create_dir_all(&self.dir);
                let seed = id as u64;
                let written = match make {
                    Make::Avatar(kind, a, b) => std::fs::write(&f.path, media::avatar(*kind, *a, *b, seed)),
                    Make::Photo(kind, w, h) => std::fs::write(&f.path, media::photo(*kind, *w, *h, seed)),
                    Make::Sticker(color) => std::fs::write(&f.path, media::sticker(*color)),
                    Make::AnimatedSticker(color) => std::fs::write(&f.path, media::animated_sticker(*color)),
                    Make::Included(bytes) => std::fs::write(&f.path, bytes),
                    Make::Voice(ms) => std::fs::write(&f.path, media::voice(*ms, seed)),
                    Make::Text(text) => std::fs::write(&f.path, text),
                    Make::Empty(size) => std::fs::File::create(&f.path).and_then(|file| file.set_len(*size)),
                };
                if written.is_err() {
                    f.value["local"]["is_downloading_active"] = json!(false);
                    return;
                }
            }
        }
        let size = std::fs::metadata(&f.path).map(|m| m.len()).unwrap_or(0);
        f.value["size"] = json!(size);
        f.value["expected_size"] = json!(size);
        let local = &mut f.value["local"];
        local["path"] = json!(f.path);
        local["is_downloading_active"] = json!(false);
        local["is_downloading_completed"] = json!(true);
        local["downloaded_prefix_size"] = json!(size);
        local["downloaded_size"] = json!(size);
    }

    /// Current states of the files inside of an object.
    pub fn refresh(&self, v: &mut Value) {
        match v {
            Value::Object(o) if o.get("@type").is_some_and(|t| t == "file") => {
                if let Some(f) = o.get("id").and_then(|id| self.files.get(&int(id))) {
                    *v = f.value.clone();
                }
            }
            Value::Object(o) => o.values_mut().for_each(|v| self.refresh(v)),
            Value::Array(a) => a.iter_mut().for_each(|v| self.refresh(v)),
            _ => {}
        }
    }

    pub fn picture(&mut self, (kind, a, b): (media::Avatar, [u8; 3], [u8; 3])) -> Value {
        let file = self.file(Make::Avatar(kind, a, b), "avatar.png", 20_000, true);
        json!({"@type": "chatPhotoInfo", "small": file, "big": file, "has_animation": false, "is_personal": false})
    }

    // -------------------------------------------------------------------------------------------------- people

    pub fn person(&mut self, p: Person) {
        let mut user = json!({"@type": "user", "id": p.id, "first_name": p.first, "last_name": p.last,
            "phone_number": p.phone, "status": {"@type": "userStatusOffline", "was_online": now() - p.id % 97 * 600},
            "is_contact": p.contact, "is_mutual_contact": p.contact, "have_access": true,
            "type": {"@type": "userTypeRegular"}, "language_code": ""});
        if !p.username.is_empty() {
            set(&mut user, "usernames", usernames(p.username));
        }
        if let Some(picture) = p.picture {
            let mut photo = self.picture(picture);
            photo["@type"] = json!("profilePhoto");
            photo["id"] = json!(p.id.to_string());
            set(&mut user, "profile_photo", photo);
        }
        self.bios.insert(p.id, p.bio.to_owned());
        self.users.insert(p.id, user);
    }

    pub fn user_full(&self, id: i64) -> Value {
        let common = self.groups.values().filter(|g| g.members.iter().any(|m| int(&m["member_id"]["user_id"]) == id));
        let mut full = json!({"@type": "userFullInfo", "bio": formatted(self.bios.get(&id).map_or("", |b| b)),
            "group_in_common_count": if id == ME { 0 } else { common.count() }});
        if let Some(list) = self.chats.get(&id).map(|c| &c.raw["block_list"]).filter(|l| l.is_object()) {
            full["block_list"] = list.clone();
        }
        if let Some(info) = self.bots.get(&id) {
            full["bot_info"] = info.clone();
        }
        full
    }

    pub fn is_bot(&self, user: i64) -> bool {
        self.users.get(&user).is_some_and(|u| kind(&u["type"]) == "userTypeBot")
    }

    // --------------------------------------------------------------------------------------------------- chats

    fn add_chat(&mut self, id: i64, chat_type: Value, title: &str, photo: Value) -> &mut Chat {
        let mut raw = json!({"@type": "chat", "id": id, "type": chat_type, "title": title,
            "permissions": permissions(true), "chat_lists": [], "has_protected_content": false,
            "is_marked_as_unread": false, "can_be_deleted_only_for_self": true, "can_be_deleted_for_all_users": id > 0,
            "unread_count": 0, "last_read_inbox_message_id": 0, "last_read_outbox_message_id": 0,
            "unread_mention_count": 0, "unread_reaction_count": 0,
            "notification_settings": {"@type": "chatNotificationSettings", "use_default_mute_for": true, "mute_for": 0},
            "available_reactions": {"@type": "chatAvailableReactionsAll", "max_reaction_count": 11},
            "message_auto_delete_time": 0, "has_scheduled_messages": false, "reply_markup_message_id": 0, "client_data": ""});
        if photo.is_object() {
            raw["photo"] = photo;
        }
        let chat = Chat {
            raw,
            messages: BTreeMap::new(),
            topics: BTreeMap::new(),
            scheduled: BTreeMap::new(),
            archived: Some(false),
            pinned: false,
            announced: false,
            stored_from: 0,
        };
        self.chats.insert(id, chat);
        self.chats.get_mut(&id).expect("just added")
    }

    pub fn private_chat(&mut self, user: i64) -> &mut Chat {
        if !self.chats.contains_key(&user) {
            let u = self.users.get(&user).cloned().unwrap_or(Value::Null);
            let title = format!("{} {}", text(&u["first_name"]), text(&u["last_name"]));
            let mut photo = u["profile_photo"].clone();
            set(&mut photo, "@type", json!("chatPhotoInfo"));
            if let Some(o) = photo.as_object_mut() {
                o.remove("id");
            }
            let chat_type = json!({"@type": "chatTypePrivate", "user_id": user});
            self.add_chat(user, chat_type, title.trim(), photo).archived = None;
        }
        self.chats.get_mut(&user).expect("just added")
    }

    pub fn basic_group(&mut self, id: i64, title: &str, about: &str, members: Vec<Value>, photo: Value) -> &mut Chat {
        let value = json!({"@type": "basicGroup", "id": id, "member_count": members.len(), "status": status("member"),
            "is_active": true, "upgraded_to_supergroup_id": 0});
        let full = json!({"@type": "basicGroupFullInfo", "description": about, "creator_user_id": 0, "members": members});
        self.groups.insert(-id, Group { value, full, members });
        self.add_chat(-id, json!({"@type": "chatTypeBasicGroup", "basic_group_id": id}), title, photo)
    }

    /// `count`: members in all, of which the given ones can be listed.
    #[allow(clippy::too_many_arguments)]
    pub fn supergroup(
        &mut self,
        id: i64,
        channel: bool,
        title: &str,
        username: &str,
        about: &str,
        count: usize,
        role: &str,
        members: Vec<Value>,
        photo: Value,
    ) -> &mut Chat {
        let mut value = json!({"@type": "supergroup", "id": id, "date": 1_700_000_000, "status": status(role),
            "member_count": count, "is_channel": channel, "is_forum": false});
        if !username.is_empty() {
            value["usernames"] = usernames(username);
        }
        let full = json!({"@type": "supergroupFullInfo", "description": about, "member_count": count,
            "can_get_members": !channel});
        let chat = -1_000_000_000_000 - id;
        self.groups.insert(chat, Group { value, full, members });
        self.add_chat(chat, json!({"@type": "chatTypeSupergroup", "supergroup_id": id, "is_channel": channel}), title, photo)
    }

    /// The chat with a public name.
    pub fn named(&self, name: &str) -> Option<i64> {
        let has = |v: &Value| crate::translate::first_username(v).eq_ignore_ascii_case(name);
        let person = self.users.iter().find(|(_, u)| has(u)).map(|(id, _)| *id);
        person.or_else(|| self.groups.iter().find(|(_, g)| has(&g.value)).map(|(id, _)| *id))
    }

    /// `updateNewChat` content: a chat as TDLib first shows it.
    pub fn chat_value(&self, id: i64) -> Value {
        let mut v = self.chats[&id].raw.clone();
        v["positions"] = json!([]);
        self.refresh(&mut v);
        v
    }

    pub fn message_value(&self, chat: i64, id: i64) -> Option<Value> {
        let mut m = self.chats.get(&chat)?.find(id)?.clone();
        self.refresh(&mut m);
        Some(m)
    }

    // ------------------------------------------------------------------------------------------------ messages

    /// A message that is not in its chat yet.
    pub fn message(&self, chat: i64, id: i64, sender: i64, date: i64, content: Value) -> Value {
        let raw = &self.chats[&chat].raw;
        let channel = flag(&raw["type"]["is_channel"]);
        let sender_id =
            if channel { json!({"@type": "messageSenderChat", "chat_id": chat}) } else { user_sender(sender) };
        let mut m = json!({"@type": "message", "id": id, "chat_id": chat, "sender_id": sender_id, "date": date,
            "edit_date": 0, "is_outgoing": sender == ME && !channel, "is_pinned": false,
            "can_be_saved": !flag(&raw["has_protected_content"]), "is_channel_post": channel,
            "contains_unread_mention": false, "unread_reactions": [], "self_destruct_in": 0.0, "auto_delete_in": 0.0,
            "via_bot_user_id": 0, "author_signature": "", "media_album_id": "0", "content": content});
        if channel {
            m["interaction_info"] = json!({"@type": "messageInteractionInfo", "view_count": 1200 + id / ID_STEP * 37,
                "forward_count": 3});
        }
        m
    }

    /// Adds a message from `ago` minutes ago, already read.
    pub fn say(&mut self, chat: i64, sender: i64, ago: i64, content: Value) -> i64 {
        let id = self.chats[&chat].next_id();
        let m = self.message(chat, id, sender, now() - ago * 60, content);
        let c = self.chats.get_mut(&chat).expect("a chat of the demo");
        c.messages.insert(id, m);
        c.raw["last_read_inbox_message_id"] = json!(id);
        c.raw["last_read_outbox_message_id"] = json!(id);
        id
    }

    pub fn change(&mut self, chat: i64, id: i64, change: impl FnOnce(&mut Value)) {
        let Some(c) = self.chats.get_mut(&chat) else { return };
        if let Some(m) = c.messages.get_mut(&id).or_else(|| c.scheduled.get_mut(&id)) {
            change(m);
        }
    }

    /// Makes everything from `id` on unread.
    pub fn unread_from(&mut self, chat: i64, id: i64) {
        if let Some(c) = self.chats.get_mut(&chat) {
            c.raw["last_read_inbox_message_id"] = json!(id - 1);
            c.count_unread();
        }
    }

    /// Adds or removes a reaction; one per sender.
    pub fn react(&mut self, chat: i64, id: i64, sender: i64, emoji: &str, add: bool) {
        self.change(chat, id, |m| {
            let who = user_sender(sender);
            let mut reactions = m["interaction_info"]["reactions"]["reactions"].as_array().cloned().unwrap_or_default();
            for r in &mut reactions {
                let same = text(&r["type"]["emoji"]) == emoji;
                let senders = r["recent_sender_ids"].as_array_mut().expect("written below");
                let count = senders.len();
                if add || same {
                    senders.retain(|s| *s != who);
                }
                if add && same {
                    senders.push(who.clone());
                }
                let change = senders.len() as i64 - count as i64;
                r["total_count"] = json!(int(&r["total_count"]) + change);
                r["is_chosen"] = json!(r["recent_sender_ids"].as_array().is_some_and(|s| s.contains(&user_sender(ME))));
            }
            if add && !reactions.iter().any(|r| text(&r["type"]["emoji"]) == emoji) {
                reactions.push(json!({"@type": "messageReaction", "type": {"@type": "reactionTypeEmoji", "emoji": emoji},
                    "total_count": 1, "is_chosen": sender == ME, "recent_sender_ids": [who]}));
            }
            reactions.retain(|r| int(&r["total_count"]) > 0);
            if !m["interaction_info"].is_object() {
                m["interaction_info"] = json!({"@type": "messageInteractionInfo", "view_count": 0, "forward_count": 0});
            }
            m["interaction_info"]["reactions"] = json!({"@type": "messageReactions", "reactions": reactions,
                "are_tags": false, "paid_reactors": [], "can_get_added_reactions": true});
        });
    }

    pub fn next_scheduled_id(&mut self) -> i64 {
        self.scheduled += 1;
        (1 << 50) + self.scheduled * 8 + 4
    }

    // ------------------------------------------------------------------------------------------------- content

    /// A sticker that is only at the server; `format` is `Webp`, `Tgs` or `Webm`.
    pub fn sticker(&mut self, set: i64, emoji: &str, format: &str, color: [u8; 3]) -> Value {
        let (make, name, size) = match format {
            "Tgs" => (Make::AnimatedSticker(color), "sticker.tgs", 600),
            "Webm" => (Make::Included(media::VIDEO_STICKER), "sticker.webm", media::VIDEO_STICKER.len() as u64),
            _ => (Make::Sticker(color), "sticker.webp", 40_000),
        };
        let file = self.file(make, name, size, false);
        let thumb = self.file(Make::Sticker(color), "thumb.webp", 40_000, false);
        json!({"@type": "sticker", "id": int(&file["id"]).to_string(), "set_id": set.to_string(), "width": 512, "height": 512,
            "emoji": emoji, "format": {"@type": format!("stickerFormat{format}")},
            "full_type": {"@type": "stickerFullTypeRegular"},
            "thumbnail": {"@type": "thumbnail", "format": {"@type": "thumbnailFormatWebp"}, "width": 128, "height": 128, "file": thumb},
            "sticker": file})
    }

    pub fn gif(&mut self, motif: media::Photo) -> Value {
        let file = self.file(Make::Included(media::GIF), "gif.mp4", media::GIF.len() as u64, false);
        let thumb = self.file(Make::Photo(motif, 320, 240), "gif.jpg", 9_000, false);
        json!({"@type": "animation", "duration": 2, "width": 320, "height": 240, "file_name": "gif.mp4", "mime_type": "video/mp4",
            "has_stickers": false, "thumbnail": {"@type": "thumbnail", "format": {"@type": "thumbnailFormatJpeg"}, "width": 320,
                "height": 240, "file": thumb}, "animation": file})
    }

    /// The file of an `InputFile`.
    fn input_file(&mut self, input: &Value) -> Value {
        match kind(input) {
            "inputFileId" => self.files.get(&int(&input["id"])).map(|f| f.value.clone()).unwrap_or_default(),
            _ => self.local_file(text(&input["path"])),
        }
    }

    /// The `thumbnail` of an `inputThumbnail`, null without one.
    fn sent_thumbnail(&mut self, input: &Value) -> Value {
        if !input.is_object() {
            return Value::Null;
        }
        let file = self.input_file(&input["thumbnail"]);
        json!({"@type": "thumbnail", "format": {"@type": "thumbnailFormatJpeg"}, "width": input["width"],
            "height": input["height"], "file": file})
    }

    pub fn photo(&mut self, motif: media::Photo, w: u32, h: u32, caption: &str, here: bool) -> Value {
        let (small_w, small_h) = (320, 320 * h / w);
        let small = self.file(Make::Photo(motif, small_w, small_h), "small.jpg", 15_000, true);
        let big = self.file(Make::Photo(motif, w, h), "photo.jpg", 180_000, here);
        let mini = BASE64.encode(media::photo(motif, 40, 40 * h / w, 1));
        json!({"@type": "messagePhoto", "caption": formatted(caption), "has_spoiler": false, "is_secret": false,
            "photo": {"@type": "photo", "has_stickers": false,
                "minithumbnail": {"@type": "minithumbnail", "width": 40, "height": 40 * h / w, "data": mini},
                "sizes": [
                    {"@type": "photoSize", "type": "m", "photo": small, "width": small_w, "height": small_h},
                    {"@type": "photoSize", "type": "x", "photo": big, "width": w, "height": h}]}})
    }

    pub fn voice(&mut self, seconds: u32, listened: bool) -> Value {
        let file = self.file(Make::Voice(seconds * 1000), "voice.wav", 32_000 * u64::from(seconds), true);
        // Bars of five bits each.
        let waveform: Vec<u8> = (0..63u32).map(|i| (i * 37 % 91 * 2 + seconds) as u8).collect();
        json!({"@type": "messageVoiceNote", "caption": formatted(""), "is_listened": listened,
            "voice_note": {"@type": "voiceNote", "duration": seconds, "waveform": BASE64.encode(waveform),
                "mime_type": "audio/wav", "voice": file}})
    }

    pub fn document(&mut self, name: &str, mime: &str, make: Make, size: u64, here: bool) -> Value {
        let file = self.file(make, name, size, here);
        json!({"@type": "messageDocument", "caption": formatted(""),
            "document": {"@type": "document", "file_name": name, "mime_type": mime, "document": file}})
    }

    /// The content of a message made from what the user sends.
    pub fn sent_content(&mut self, input: &Value) -> Value {
        let caption = if input["caption"].is_object() { input["caption"].clone() } else { formatted("") };
        let path = |v: &Value| text(&v["path"]).to_owned();
        let name = |path: &str| Path::new(path).file_name().unwrap_or_default().to_string_lossy().into_owned();
        match kind(input) {
            "inputMessagePhoto" => {
                let p = &input["photo"];
                let file = self.local_file(&path(&p["photo"]));
                json!({"@type": "messagePhoto", "caption": caption, "photo": {"@type": "photo", "has_stickers": false,
                    "sizes": [{"@type": "photoSize", "type": "x", "photo": file, "width": p["width"], "height": p["height"]}]}})
            }
            "inputMessageVoiceNote" => {
                let v = &input["voice_note"];
                let file = self.local_file(&path(&v["voice_note"]));
                json!({"@type": "messageVoiceNote", "caption": caption, "is_listened": false, "voice_note": {
                    "@type": "voiceNote", "duration": v["duration"], "waveform": "", "mime_type": "audio/ogg", "voice": file}})
            }
            "inputMessageVideo" => {
                let v = &input["video"];
                let path = path(&v["video"]);
                let file = self.local_file(&path);
                let thumb = self.sent_thumbnail(&v["thumbnail"]);
                json!({"@type": "messageVideo", "caption": caption, "video": {"@type": "video", "duration": v["duration"],
                    "width": v["width"], "height": v["height"], "file_name": name(&path), "mime_type": "video/mp4", "thumbnail": thumb, "video": file}})
            }
            "inputMessageAnimation" if kind(&input["animation"]["animation"]) == "inputFileId" => {
                let id = int(&input["animation"]["animation"]["id"]);
                let saved = self.collection.gifs.iter().find(|a| int(&a["animation"]["id"]) == id).cloned();
                let gif = saved.unwrap_or_else(|| json!({"@type": "animation", "mime_type": "video/mp4",
                    "animation": self.input_file(&input["animation"]["animation"])}));
                json!({"@type": "messageAnimation", "caption": caption, "animation": gif})
            }
            "inputMessageSticker" => {
                let file = &input["sticker"]["sticker"];
                let sticker = self.collection.sticker(int(&file["id"])).unwrap_or_else(|| {
                    json!({"@type": "sticker", "width": 512, "height": 512, "emoji": input["emoji"],
                        "format": {"@type": "stickerFormatWebp"}, "sticker": self.input_file(file)})
                });
                json!({"@type": "messageSticker", "sticker": sticker, "is_premium": false})
            }
            "inputMessageContact" => json!({"@type": "messageContact", "contact": input["contact"]}),
            "inputMessageLocation" => json!({"@type": "messageLocation", "location": input["location"]}),
            "inputMessagePoll" => {
                let options: Vec<Value> = crate::json::list(&input["options"]).iter().map(|o| json!({"@type": "pollOption",
                    "id": o["text"]["text"], "text": o["text"], "voter_count": 0, "vote_percentage": 0, "recent_voter_ids": [],
                    "is_chosen": false, "is_being_chosen": false})).collect();
                let order: Vec<usize> = (0..options.len()).collect();
                let poll_type = match kind(&input["type"]) {
                    // Its author sees the answer.
                    "inputPollTypeQuiz" => json!({"@type": "pollTypeQuiz", "explanation": input["type"]["explanation"],
                        "correct_option_ids": input["type"]["correct_option_ids"]}),
                    _ => json!({"@type": "pollTypeRegular"}),
                };
                self.polls += 1;
                json!({"@type": "messagePoll", "description": formatted(""), "can_add_option": false, "poll": {"@type": "poll",
                    "id": (10_000 + self.polls).to_string(), "question": input["question"], "options": options,
                    "total_voter_count": 0, "recent_voter_ids": [], "can_get_voters": false, "can_see_results": true,
                    "is_anonymous": input["is_anonymous"], "allows_multiple_answers": input["allows_multiple_answers"],
                    "allows_revoting": input["allows_revoting"], "option_order": order, "type": poll_type, "open_period": 0,
                    "close_date": 0, "is_closed": false}})
            }
            "inputMessageAnimation" => {
                let v = &input["animation"];
                let path = path(&v["animation"]);
                let file = self.local_file(&path);
                json!({"@type": "messageAnimation", "caption": caption, "animation": {"@type": "animation",
                    "duration": v["duration"], "width": v["width"], "height": v["height"], "file_name": name(&path),
                    "mime_type": "image/gif", "animation": file}})
            }
            "inputMessageAudio" => {
                let v = &input["audio"];
                let path = path(&v["audio"]);
                let file = self.local_file(&path);
                json!({"@type": "messageAudio", "caption": caption, "audio": {"@type": "audio", "duration": v["duration"],
                    "title": v["title"], "performer": v["performer"], "file_name": name(&path), "mime_type": "audio/mpeg",
                    "audio": file}})
            }
            "inputMessageDocument" => {
                let path = path(&input["document"]["document"]);
                let file = self.local_file(&path);
                let thumb = self.sent_thumbnail(&input["document"]["thumbnail"]);
                json!({"@type": "messageDocument", "caption": caption, "document": {"@type": "document",
                    "file_name": name(&path), "mime_type": "application/octet-stream", "thumbnail": thumb,
                    "document": file}})
            }
            _ => text_content(input["text"].clone()),
        }
    }
}
