// SPDX-License-Identifier: GPL-3.0-or-later
//! The requests the core sends, answered from the sample account.

use std::sync::atomic::Ordering;

use serde_json::{json, Value};

use super::world::{member, status, ME};
use super::account::{self, email_pattern, terms};
use super::{fail, fixtures, ids, ok, ordered, Answer, Server, CODE, PASSWORD};
use crate::json::{flag, int, kind, list, set, text};

/// Version of TDLib whose behaviour is imitated.
const VERSION: &str = "1.8.66";
/// Most messages in one answer; TDLib as well returns fewer than asked for.
const PAGE: usize = 50;

/// Whether a request is answered by the server. Everything else TDLib answers at once from its database.
pub fn needs_server(s: &Server, r: &Value) -> bool {
    match kind(r) {
        "getChatHistory" if flag(&r["only_local"]) => false,
        "getChatHistory" => {
            let Some(c) = s.w.chats.get(&int(&r["chat_id"])) else { return false };
            let from = match int(&r["from_message_id"]) {
                0 => i64::MAX,
                id => id,
            };
            // Only the server knows that there is nothing before the first message.
            c.messages.range(c.stored_from..from).next().is_none()
        }
        "registerDevice" => s.asks_for_push(&r["device_token"]),
        name if account::REQUESTS.contains(&name) || super::ads::REQUESTS.contains(&name)
            || super::forums::REQUESTS.contains(&name) => true,
        "requestAuthenticationPasswordRecovery" | "recoverAuthenticationPassword" | "resetAuthenticationEmailAddress"
        | "setAuthenticationPhoneNumber" | "requestQrCodeAuthentication" | "setAuthenticationEmailAddress"
        | "checkAuthenticationEmailCode" | "checkAuthenticationCode" | "resendAuthenticationCode"
        | "checkAuthenticationPassword" | "registerUser" | "logOut" | "testNetwork" | "getContacts" | "getUserFullInfo"
        | "getBasicGroupFullInfo" | "getSupergroupFullInfo" | "getSupergroupMembers" | "searchChatMessages"
        | "searchMessages" | "searchChatsOnServer" | "searchPublicChats" | "searchPublicChat" | "searchUserByPhoneNumber"
        | "getMessageLinkInfo" | "checkChatInviteLink" | "joinChatByInviteLink" | "joinChat" | "leaveChat"
        | "editMessageText" | "editMessageCaption" | "setPollAnswer" | "setMessageSenderBlockList" | "setName" | "setBio"
        | "setProfilePhoto" | "deleteProfilePhoto" | "stopPoll" | "editMessageSchedulingState" | "searchStickerSets"
        | "searchStickerSet" | "searchStickers" | "changeStickerSet" | "getCallbackQueryAnswer" => true,
        _ => false,
    }
}

/// Files of a message that are being sent.
pub fn uploads(m: &Value) -> Vec<i64> {
    let parts = crate::translate::parts(&m["content"]);
    let pending = parts.iter().filter(|p| flag(&p.file["remote"]["is_uploading_active"]));
    pending.map(|p| int(&p.file["id"])).collect()
}

fn messages(found: Vec<Value>) -> Value {
    json!({"@type": "messages", "total_count": found.len(), "messages": found})
}

fn chats(found: &[i64]) -> Value {
    json!({"@type": "chats", "total_count": found.len(), "chat_ids": found})
}

fn matches(m: &Value, query: &str) -> bool {
    ["text", "caption"].iter().any(|f| text(&m["content"][f]["text"]).to_lowercase().contains(query))
}

impl Server {
    pub fn perform(&mut self, r: &Value) -> Answer {
        match kind(r) {
            "getOption" if text(&r["name"]) == "version" => Ok(json!({"@type": "optionValueString", "value": VERSION})),
            "getOption" => {
                let options = self.kept.options.lock().unwrap_or_else(|p| p.into_inner());
                Ok(options.get(text(&r["name"])).cloned().unwrap_or_else(|| json!({"@type": "optionValueEmpty"})))
            }
            "setOption" => {
                if text(&r["name"]).starts_with('x') {
                    let mut options = self.kept.options.lock().unwrap_or_else(|p| p.into_inner());
                    options.insert(text(&r["name"]).to_owned(), r["value"].clone());
                }
                Ok(ok())
            }
            "setTdlibParameters" => {
                if self.kept.registered.load(Ordering::Relaxed) { self.sign_in() } else { self.wait_for_phone() }
                Ok(ok())
            }
            "setNetworkType" => {
                self.set_network(kind(&r["type"]) != "networkTypeNone");
                Ok(ok())
            }
            "testNetwork" => Ok(ok()),
            "testGetDifference" => {
                std::mem::take(&mut self.missed).into_iter().for_each(|job| job(self));
                Ok(ok())
            }
            "registerDevice" => self.register_device(&r["device_token"]),
            "close" => {
                self.close(false);
                Ok(ok())
            }
            "destroy" => {
                self.close(true);
                Ok(ok())
            }
            _ if !self.signed_in() => self.perform_sign_in(r),
            _ => self.perform_signed_in(r),
        }
    }

    fn perform_sign_in(&mut self, r: &Value) -> Answer {
        let ending = self.phone.chars().last().unwrap_or('0');
        match kind(r) {
            "setAuthenticationPhoneNumber" => {
                self.phone = text(&r["phone_number"]).trim_start_matches('+').to_owned();
                match self.phone.chars().last() {
                    Some('9') => return fail(400, "PHONE_NUMBER_INVALID"),
                    Some('4') => self.set_auth(json!({"@type": "authorizationStateWaitEmailAddress", "allow_apple_id": false,
                        "allow_google_id": false})),
                    _ => self.wait_for_code(json!({"@type": "authenticationCodeTypeTelegramMessage", "length": 5})),
                }
            }
            "requestQrCodeAuthentication" => {
                self.show_qr();
                let generation = self.auth_generation;
                self.after(self.options.link_delay, move |s| {
                    if s.auth_generation == generation {
                        s.sign_in();
                    }
                });
            }
            "setAuthenticationEmailAddress" => {
                let (name, host) = text(&r["email_address"]).split_once('@').unwrap_or_default();
                if name.is_empty() || !host.contains('.') {
                    return fail(400, "EMAIL_INVALID");
                }
                self.wait_for_email_code(&email_pattern(text(&r["email_address"])),
                    json!({"@type": "emailAddressResetStateAvailable", "wait_period": 604_800}));
            }
            "checkAuthenticationEmailCode" if text(&r["code"]["code"]) != CODE => return fail(400, "EMAIL_CODE_INVALID"),
            "checkAuthenticationEmailCode" => {
                self.wait_for_code(json!({"@type": "authenticationCodeTypeTelegramMessage", "length": 5}));
            }
            "resetAuthenticationEmailAddress" => {
                if kind(&self.auth["email_address_reset_state"]) != "emailAddressResetStateAvailable" {
                    return fail(400, "TASK_ALREADY_EXISTS");
                }
                let pattern = text(&self.auth["code_info"]["email_address_pattern"]).to_owned();
                self.wait_for_email_code(&pattern, json!({"@type": "emailAddressResetStatePending", "reset_in": 604_800}));
            }
            "resendAuthenticationCode" if self.auth["code_info"]["next_type"].is_null() => {
                return fail(400, "Can't resend code");
            }
            "resendAuthenticationCode" => self.wait_for_code(json!({"@type": "authenticationCodeTypeSms", "length": 5})),
            "checkAuthenticationCode" if text(&r["code"]) != CODE => return fail(400, "PHONE_CODE_INVALID"),
            "checkAuthenticationCode" if matches!(ending, '2' | '5') => self.wait_for_password(ending == '2', ""),
            "checkAuthenticationCode" if ending == '3' => self.set_auth(json!({"@type": "authorizationStateWaitRegistration",
                "terms_of_service": terms("Be kind to the others.")})),
            "checkAuthenticationCode" => self.sign_in(),
            "checkAuthenticationPassword" if text(&r["password"]) != PASSWORD => return fail(400, "PASSWORD_HASH_INVALID"),
            "checkAuthenticationPassword" => self.sign_in(),
            "requestAuthenticationPasswordRecovery" => {
                if !flag(&self.auth["has_recovery_email_address"]) {
                    return fail(400, "PASSWORD_RECOVERY_NA");
                }
                self.wait_for_password(true, &email_pattern("alex@example.org"));
            }
            "recoverAuthenticationPassword" if text(&r["recovery_code"]) != CODE => return fail(400, "CODE_INVALID"),
            "recoverAuthenticationPassword" => self.sign_in(),
            "deleteAccount" if kind(&self.auth) == "authorizationStateWaitPassword" => self.log_out_soon(),
            "registerUser" => {
                if text(&r["first_name"]).trim().is_empty() {
                    return fail(400, "FIRSTNAME_INVALID");
                }
                if let Some(me) = self.w.users.get_mut(&ME) {
                    me["first_name"] = r["first_name"].clone();
                    me["last_name"] = r["last_name"].clone();
                }
                self.sign_in();
            }
            _ => return fail(401, "Unauthorized"),
        }
        Ok(ok())
    }

    fn wait_for_password(&mut self, has_recovery: bool, sent_to: &str) {
        self.set_auth(json!({"@type": "authorizationStateWaitPassword", "password_hint": "Name of this mode",
            "has_recovery_email_address": has_recovery, "has_passport_data": false, "recovery_email_address_pattern": sent_to}));
    }

    fn wait_for_email_code(&mut self, pattern: &str, reset: Value) {
        self.set_auth(json!({"@type": "authorizationStateWaitEmailCode", "allow_apple_id": false, "allow_google_id": false,
            "code_info": {"@type": "emailAddressAuthenticationCodeInfo", "email_address_pattern": pattern, "length": 5},
            "email_address_reset_state": reset}));
    }

    fn perform_signed_in(&mut self, r: &Value) -> Answer {
        let chat = int(&r["chat_id"]);
        let id = int(&r["message_id"]);
        let known = r["chat_id"].is_null() || self.w.chats.contains_key(&chat);
        if !known {
            return fail(400, "Chat not found");
        }
        match kind(r) {
            name if account::REQUESTS.contains(&name) => return self.perform_account(r),
            "logOut" => self.log_out(),
            "demo" => return self.act(r),
            "getMe" => {
                let mut me = self.w.users[&ME].clone();
                self.w.refresh(&mut me);
                return Ok(me);
            }
            "getContacts" => {
                let contacts: Vec<i64> =
                    self.w.users.iter().filter(|(_, u)| flag(&u["is_contact"])).map(|(id, _)| *id).collect();
                return Ok(json!({"@type": "users", "total_count": contacts.len(), "user_ids": contacts}));
            }
            "getUserFullInfo" => {
                let user = int(&r["user_id"]);
                if !self.w.users.contains_key(&user) {
                    return fail(400, "User not found");
                }
                let full = self.w.user_full(user);
                self.emit(json!({"@type": "updateUserFullInfo", "user_id": user, "user_full_info": full}));
                return Ok(full);
            }

            // Lists
            "loadChats" => {
                let archived = kind(&r["chat_list"]) == "chatListArchive";
                let hidden = |id: &i64| !self.w.chats[id].announced;
                let mut left: Vec<i64> = ordered(&self.w, archived).into_iter().filter(hidden).collect();
                if left.is_empty() {
                    return fail(404, "Not Found");
                }
                // Like the server not always all at once.
                left.truncate(int(&r["limit"]).clamp(1, 20) as usize);
                left.into_iter().for_each(|id| self.show_last(id));
                self.show_unread();
            }
            "getChat" => {
                self.announce(chat);
                return Ok(self.w.chat_value(chat));
            }
            "createPrivateChat" => {
                let user = int(&r["user_id"]);
                if !self.w.users.contains_key(&user) {
                    return fail(400, "User not found");
                }
                self.w.private_chat(user);
                self.announce(user);
                return Ok(self.w.chat_value(user));
            }
            "openChat" | "closeChat" | "sendChatAction" => {}
            "addChatToList" => {
                let archived = kind(&r["chat_list"]) == "chatListArchive";
                let c = self.w.chats.get_mut(&chat).expect("checked above");
                let before = c.archived.replace(archived);
                if before != Some(archived) {
                    c.pinned = false;
                }
                if let Some(before) = before.filter(|b| *b != archived) {
                    self.show_position(chat, before);
                }
                self.show_position(chat, archived);
                self.show_unread();
            }
            "toggleChatIsPinned" => {
                let c = self.w.chats.get_mut(&chat).expect("checked above");
                c.pinned = flag(&r["is_pinned"]);
                let archived = c.archived.unwrap_or(false);
                self.show_position(chat, archived);
            }
            "toggleChatIsMarkedAsUnread" => {
                self.set_chat(chat, "is_marked_as_unread", &r["is_marked_as_unread"], "updateChatIsMarkedAsUnread");
            }
            "setChatNotificationSettings" => {
                self.set_chat(chat, "notification_settings", &r["notification_settings"], "updateChatNotificationSettings");
                self.show_unread();
            }
            "setChatDraftMessage" if self.is_forum(chat) => {
                let topic = super::forums::topic_of(r);
                if !self.w.chats[&chat].topics.get(&topic).is_some_and(|t| t.loaded) {
                    return fail(400, "Topic not found");
                }
                self.change_topic(chat, topic, "draft_message", r["draft_message"].clone());
            }
            "setChatDraftMessage" => {
                let positions = self.w.chats[&chat].positions();
                self.w.chats.get_mut(&chat).expect("checked above").raw["draft_message"] = r["draft_message"].clone();
                let mut update = json!({"@type": "updateChatDraftMessage", "chat_id": chat, "positions": positions});
                if r["draft_message"].is_object() {
                    update["draft_message"] = r["draft_message"].clone();
                }
                self.emit(update);
            }
            "setMessageSenderBlockList" if kind(&r["sender_id"]) == "messageSenderChat" => {
                let chat = int(&r["sender_id"]["chat_id"]);
                if !self.w.chats.contains_key(&chat) {
                    return fail(400, "Chat not found");
                }
                self.announce(chat);
                self.set_chat(chat, "block_list", &r["block_list"], "updateChatBlockList");
            }
            "setMessageSenderBlockList" => {
                let user = int(&r["sender_id"]["user_id"]);
                if !self.w.users.contains_key(&user) {
                    return fail(400, "User not found");
                }
                self.w.private_chat(user);
                self.announce(user);
                self.set_chat(user, "block_list", &r["block_list"], "updateChatBlockList");
            }

            // Messages
            "getChatHistory" => return Ok(messages(self.history(r))),
            "getMessage" | "getRepliedMessage" => {
                let mut wanted = (chat, id);
                if kind(r) == "getRepliedMessage" {
                    let reply = self.w.chats[&chat].messages.get(&id).map_or(Value::Null, |m| m["reply_to"].clone());
                    let other = int(&reply["chat_id"]);
                    wanted = (if other == 0 { chat } else { other }, int(&reply["message_id"]));
                }
                return self.w.message_value(wanted.0, wanted.1).ok_or(super::Fail(404, "Not Found".into()));
            }
            "sendMessage" | "sendMessageAlbum" => return self.send(chat, r),
            "resendMessages" => {
                let mut sent = Vec::new();
                for id in ids(&r["message_ids"]) {
                    let Some(m) = self.w.message_value(chat, id).filter(|m| !m["sending_state"].is_null()) else { continue };
                    self.remove_messages(chat, &[id]);
                    let answer = self.post(chat, vec![m["content"].clone()], &json!({"reply_to": m["reply_to"], "topic_id": m["topic_id"]}))?;
                    sent.extend(list(&answer["messages"]).iter().cloned());
                }
                return Ok(messages(sent));
            }
            "forwardMessages" if self.is_closed(chat, super::forums::topic_of(r)) => return fail(400, "TOPIC_CLOSED"),
            "forwardMessages" => {
                let from = int(&r["from_chat_id"]);
                let mut sent = Vec::new();
                for id in ids(&r["message_ids"]) {
                    let Some(m) = self.w.message_value(from, id) else { continue };
                    let origin = match kind(&m["sender_id"]) {
                        "messageSenderChat" => json!({"@type": "messageOriginChannel", "chat_id": from, "message_id": id, "author_signature": ""}),
                        _ => json!({"@type": "messageOriginUser", "sender_user_id": int(&m["sender_id"]["user_id"])}),
                    };
                    let info = json!({"@type": "messageForwardInfo", "origin": origin, "date": m["date"]});
                    let options = json!({"forward_info": info, "scheduling_state": r["options"]["scheduling_state"],
                        "topic_id": self.topic_for(chat, super::forums::topic_of(r))});
                    let answer = self.post(chat, vec![m["content"].clone()], &options)?;
                    sent.extend(list(&answer["messages"]).iter().cloned());
                }
                return Ok(messages(sent));
            }
            "editMessageText" | "editMessageCaption" => {
                if self.w.chats[&chat].find(id).is_none() {
                    return fail(400, "Message not found");
                }
                let new = if kind(r) == "editMessageText" { &r["input_message_content"]["text"] } else { &r["caption"] };
                self.change_content(chat, id, new);
                return Ok(self.w.message_value(chat, id).unwrap_or_default());
            }
            "deleteMessages" => self.remove_messages(chat, &ids(&r["message_ids"])),
            "viewMessages" => {
                // Advertisements have ids of their own and leave the read state alone.
                let seen: Vec<i64> = ids(&r["message_ids"]).into_iter().filter(|id| *id < super::ads::FIRST_ID).collect();
                let of_topic = kind(&r["source"]) == "messageSourceForumTopicHistory";
                if of_topic && !self.view_topic(chat, &seen) {
                    return Ok(ok());
                }
                if !seen.is_empty() {
                    self.view(chat, &seen, !of_topic);
                }
            }
            "openMessageContent" => {
                self.w.change(chat, id, |m| {
                    for field in ["is_listened", "is_viewed"] {
                        if m["content"][field].is_boolean() {
                            m["content"][field] = json!(true);
                        }
                    }
                });
                self.emit(json!({"@type": "updateMessageContentOpened", "chat_id": chat, "message_id": id}));
            }
            "addMessageReaction" | "removeMessageReaction" => {
                let emoji = text(&r["reaction_type"]["emoji"]);
                self.w.react(chat, id, ME, emoji, kind(r) == "addMessageReaction");
                self.show_reactions(chat, id);
            }
            "getMessageProperties" => {
                let Some(m) = self.w.chats[&chat].find(id) else { return fail(400, "Message not found") };
                if m["scheduling_state"].is_object() {
                    let editable = m["content"]["text"].is_object() || m["content"]["caption"].is_object();
                    return Ok(json!({"@type": "messageProperties", "can_be_deleted_only_for_self": true, "can_be_edited": editable,
                        "can_edit_scheduling_state": m["sending_state"].is_null()}));
                }
                let own = flag(&m["is_outgoing"]);
                let sent = m["sending_state"].is_null();
                let editable = ["text", "caption", "poll"].iter().any(|f| m["content"][*f].is_object());
                let save = flag(&m["can_be_saved"]);
                let channel = flag(&m["is_channel_post"]);
                return Ok(json!({"@type": "messageProperties", "can_be_copied": save, "can_be_deleted_only_for_self": !channel,
                    "can_be_deleted_for_all_users": sent && !channel && (own || chat > 0),
                    "can_be_edited": own && sent && editable && !m["forward_info"].is_object(),
                    "can_be_forwarded": sent && save, "can_be_replied": sent && !channel, "can_be_saved": save}));
            }
            "getMessageAvailableReactions" => {
                let one = |e: &str| json!({"@type": "availableReaction", "needs_premium": false,
                    "type": {"@type": "reactionTypeEmoji", "emoji": e}});
                let top: Vec<Value> = ["👍", "❤", "😂", "🔥", "🎉", "😢", "👏", "🤔"].map(one).into();
                return Ok(json!({"@type": "availableReactions", "top_reactions": top, "recent_reactions": [],
                    "popular_reactions": [], "allow_custom_emoji": false, "are_tags": false}));
            }
            "stopPoll" => {
                if !self.w.chats[&chat].find(id).is_some_and(|m| flag(&m["is_outgoing"]) && m["content"]["poll"].is_object()) {
                    return fail(400, "Poll can't be stopped");
                }
                self.w.change(chat, id, |m| m["content"]["poll"]["is_closed"] = json!(true));
                self.show_poll(chat, id);
            }
            "getChatScheduledMessages" => {
                let ids: Vec<i64> = self.w.chats[&chat].scheduled.keys().rev().copied().collect();
                return Ok(messages(ids.into_iter().filter_map(|id| self.w.message_value(chat, id)).collect()));
            }
            "editMessageSchedulingState" => return self.reschedule(chat, id, &r["scheduling_state"]),
            "setPollAnswer" => self.vote(chat, id, &ids(&r["option_ids"])),
            "searchChatMessages" | "searchMessages" => return self.search(chat, r),

            // Files
            "downloadFile" if flag(&r["synchronous"]) => {
                let file = int(&r["file_id"]);
                if !self.w.files.contains_key(&file) {
                    return fail(400, "Invalid file identifier");
                }
                self.w.finish_download(file);
                self.show_file(file);
                return Ok(self.w.files[&file].value.clone());
            }
            "downloadFile" => return self.download(int(&r["file_id"])),
            "cancelDownloadFile" => {
                let file = int(&r["file_id"]);
                if let Some(f) = self.w.files.get_mut(&file) {
                    f.value["local"]["is_downloading_active"] = json!(false);
                }
                self.show_file(file);
            }

            // Chats that may be unknown
            "searchChats" | "searchChatsOnServer" => {
                let found = self.chats_like(text(&r["query"]), |c| c.archived.is_some());
                return Ok(chats(&found));
            }
            "searchPublicChats" => {
                let bots: Vec<i64> = self.w.bots.keys().copied().collect();
                let public = |id: i64| id < 0 || bots.contains(&id);
                let found = self.chats_like(text(&r["query"]), |c| c.archived.is_none() && public(int(&c.raw["id"])));
                return Ok(chats(&found));
            }
            "searchPublicChat" => {
                let Some(chat) = self.w.named(text(&r["username"])) else { return fail(400, "USERNAME_NOT_OCCUPIED") };
                if chat > 0 {
                    self.w.private_chat(chat);
                }
                self.announce(chat);
                return Ok(self.w.chat_value(chat));
            }
            "searchUserByPhoneNumber" => {
                let digits: String = text(&r["phone_number"]).chars().filter(char::is_ascii_digit).collect();
                let found = self.w.users.values().find(|u| !digits.is_empty() && text(&u["phone_number"]) == digits);
                return found.cloned().ok_or(super::Fail(404, "Not Found".into()));
            }
            "getInternalLinkType" => return Ok(link_type(text(&r["link"]))),
            "getMessageLinkInfo" => {
                let mut parts = text(&r["url"]).rsplit('/');
                let number = parts.next().and_then(|n| n.parse::<i64>().ok()).unwrap_or(0);
                let chat = parts.next().and_then(|name| self.w.named(name)).unwrap_or(0);
                if chat != 0 {
                    self.announce(chat);
                }
                let mut info = json!({"@type": "messageLinkInfo", "is_public": true, "chat_id": chat, "media_timestamp": 0,
                    "for_album": false});
                if let Some(m) = self.w.message_value(chat, number << 20) {
                    if m["topic_id"].is_object() {
                        info["topic_id"] = m["topic_id"].clone();
                    }
                    info["message"] = m;
                }
                return Ok(info);
            }
            "checkChatInviteLink" => {
                if text(&r["invite_link"]) != fixtures::INVITE {
                    return fail(400, "INVITE_HASH_EXPIRED");
                }
                let member = self.w.chats[&fixtures::INVITED].archived.is_some();
                return Ok(json!({"@type": "chatInviteLinkInfo", "chat_id": if member { fixtures::INVITED } else { 0 },
                    "accessible_for": 0, "type": {"@type": "inviteLinkChatTypeSupergroup"},
                    "title": self.w.chats[&fixtures::INVITED].raw["title"], "description": "", "member_count": 23,
                    "member_user_ids": [], "creates_join_request": false, "is_public": false}));
            }
            "joinChatByInviteLink" if text(&r["invite_link"]) != fixtures::INVITE => {
                return fail(400, "INVITE_HASH_EXPIRED");
            }
            "joinChatByInviteLink" => return Ok(self.join(fixtures::INVITED)),
            "joinChat" => return Ok(self.join(chat)),
            "leaveChat" => {
                if let Some(g) = self.w.groups.get_mut(&chat) {
                    g.value["status"] = status("left");
                }
                self.show_group(chat);
                self.unlist(chat);
            }
            "deleteChatHistory" => {
                let all: Vec<i64> = self.w.chats[&chat].messages.keys().copied().collect();
                self.remove_messages(chat, &all);
                if flag(&r["remove_from_chat_list"]) {
                    self.unlist(chat);
                }
            }

            // Groups and people
            "getBasicGroupFullInfo" => {
                let id = int(&r["basic_group_id"]);
                let Some(g) = self.w.groups.get(&-id) else { return fail(400, "Group not found") };
                self.emit(json!({"@type": "updateBasicGroupFullInfo", "basic_group_id": id, "basic_group_full_info": g.full}));
                return Ok(g.full.clone());
            }
            "getSupergroupFullInfo" => {
                let id = int(&r["supergroup_id"]);
                let Some(g) = self.w.groups.values().find(|g| int(&g.value["id"]) == id) else { return fail(400, "Supergroup not found") };
                self.emit(json!({"@type": "updateSupergroupFullInfo", "supergroup_id": id, "supergroup_full_info": g.full}));
                return Ok(g.full.clone());
            }
            "getSupergroupMembers" => {
                let id = int(&r["supergroup_id"]);
                let Some(g) = self.w.groups.values().find(|g| int(&g.value["id"]) == id) else { return fail(400, "Supergroup not found") };
                let (offset, limit) = (int(&r["offset"]).max(0) as usize, int(&r["limit"]).clamp(1, 200) as usize);
                let members: Vec<Value> = g.members.iter().skip(offset).take(limit).cloned().collect();
                return Ok(json!({"@type": "chatMembers", "total_count": g.members.len(), "members": members}));
            }
            "setName" if text(&r["first_name"]).trim().is_empty() => return fail(400, "FIRSTNAME_INVALID"),
            "setName" => self.change_me(|me| {
                me["first_name"] = r["first_name"].clone();
                me["last_name"] = r["last_name"].clone();
            }),
            "setBio" => {
                self.w.bios.insert(ME, text(&r["bio"]).to_owned());
            }
            "setProfilePhoto" => {
                let file = self.w.local_file(text(&r["photo"]["photo"]["path"]));
                self.change_me(|me| set(me, "profile_photo", json!({"@type": "profilePhoto", "id": "77", "small": file,
                    "big": file, "has_animation": false, "is_personal": false})));
            }
            "deleteProfilePhoto" => self.change_me(|me| {
                me.as_object_mut().map(|o| o.remove("profile_photo"));
            }),
            name if super::ads::REQUESTS.contains(&name) => return self.perform_ads(chat, r),
            name if super::forums::REQUESTS.contains(&name) => return self.perform_forums(chat, r),
            name if super::bots::REQUESTS.contains(&name) => return self.perform_bots(chat, r),
            name if super::stickers::REQUESTS.contains(&name) => return self.perform_stickers(r),
            other => return fail(400, &format!("Demo: no answer to {other}")),
        }
        Ok(ok())
    }

    pub fn change_me(&mut self, change: impl FnOnce(&mut Value)) {
        if let Some(me) = self.w.users.get_mut(&ME) {
            change(me);
        }
        self.show_user(ME);
    }

    /// Changes a field of a chat and reports it.
    fn set_chat(&mut self, chat: i64, field: &str, value: &Value, update: &str) {
        let c = self.w.chats.get_mut(&chat).expect("checked by the caller");
        c.raw[field] = value.clone();
        let mut u = json!({"@type": update, "chat_id": chat});
        if !value.is_null() {
            u[field] = value.clone();
        }
        self.emit(u);
    }

    fn unlist(&mut self, chat: i64) {
        let Some(archived) = self.w.chats.get_mut(&chat).and_then(|c| c.archived.take()) else { return };
        self.show_position(chat, archived);
        self.show_unread();
    }

    fn join(&mut self, chat: i64) -> Value {
        self.announce(chat);
        if let Some(g) = self.w.groups.get_mut(&chat) {
            g.value["status"] = status("member");
            if !g.members.iter().any(|m| int(&m["member_id"]["user_id"]) == ME) {
                g.members.push(member(ME, "member"));
            }
        }
        self.show_group(chat);
        if let Some(c) = self.w.chats.get_mut(&chat) {
            c.archived = Some(false);
        }
        self.show_last(chat);
        json!({"@type": "chatJoinResultSuccess", "chat_id": chat})
    }

    /// Messages before `from_message_id`, newest first.
    fn history(&mut self, r: &Value) -> Vec<Value> {
        let chat = int(&r["chat_id"]);
        let from = match int(&r["from_message_id"]) {
            0 => i64::MAX,
            id => id,
        };
        let limit = int(&r["limit"]).clamp(1, PAGE as i64) as usize;
        let server = needs_server(self, r);
        let c = self.w.chats.get_mut(&chat).expect("checked above");
        let start = if server { 0 } else { c.stored_from };
        let found: Vec<i64> = c.messages.range(start..from).rev().take(limit).map(|(id, _)| *id).collect();
        // What the server sent is stored from now on.
        if let Some(oldest) = found.last().filter(|_| server) {
            c.stored_from = c.stored_from.min(*oldest);
        }
        found.into_iter().filter_map(|id| self.w.message_value(chat, id)).collect()
    }

    fn send(&mut self, chat: i64, r: &Value) -> Answer {
        let inputs = match kind(r) {
            "sendMessage" => vec![r["input_message_content"].clone()],
            _ => list(&r["input_message_contents"]).to_vec(),
        };
        let contents: Vec<Value> = inputs.iter().map(|i| self.w.sent_content(i)).collect();
        let topic = super::forums::topic_of(r);
        if self.is_closed(chat, topic) {
            return fail(400, "TOPIC_CLOSED");
        }
        let mut options = json!({"topic_id": self.topic_for(chat, topic)});
        let reply = int(&r["reply_to"]["message_id"]);
        if reply != 0 {
            options["reply_to"] = json!({"@type": "messageReplyToMessage", "chat_id": chat, "message_id": reply,
                "checklist_task_id": 0, "poll_option_id": "", "origin_send_date": 0});
        }
        options["scheduling_state"] = r["options"]["scheduling_state"].clone();
        let sent = self.post(chat, contents, &options)?;
        self.used_sticker(&sent["messages"][0]["content"]["sticker"]);
        if flag(&inputs[0]["clear_draft"]) && self.w.chats[&chat].raw["draft_message"].is_object() {
            let _ = self.perform(&json!({"@type": "setChatDraftMessage", "chat_id": chat}));
        }
        Ok(if kind(r) == "sendMessage" { sent["messages"][0].clone() } else { sent })
    }

    fn view(&mut self, chat: i64, seen: &[i64], whole: bool) {
        let c = self.w.chats.get_mut(&chat).expect("checked above");
        let last = seen.iter().max().copied().unwrap_or(0);
        if whole && last > int(&c.raw["last_read_inbox_message_id"]) {
            c.raw["last_read_inbox_message_id"] = json!(last);
        }
        let mut mentions = Vec::new();
        for id in seen {
            if let Some(m) = c.messages.get_mut(id).filter(|m| flag(&m["contains_unread_mention"])) {
                m["contains_unread_mention"] = json!(false);
                mentions.push(*id);
            }
        }
        self.show_read(chat);
        for id in mentions {
            let left = &self.w.chats[&chat].raw["unread_mention_count"];
            self.emit(json!({"@type": "updateMessageMentionRead", "chat_id": chat, "message_id": id, "unread_mention_count": left}));
        }
    }

    fn vote(&mut self, chat: i64, id: i64, chosen: &[i64]) {
        self.w.change(chat, id, |m| {
            let poll = &mut m["content"]["poll"];
            let Some(options) = poll["options"].as_array_mut() else { return };
            let had = options.iter().any(|o| flag(&o["is_chosen"]));
            for (i, o) in options.iter_mut().enumerate() {
                let now = chosen.contains(&(i as i64));
                let votes = int(&o["voter_count"]) + i64::from(now) - i64::from(flag(&o["is_chosen"]));
                o["voter_count"] = json!(votes);
                o["is_chosen"] = json!(now);
            }
            let total = int(&poll["total_voter_count"]) + i64::from(!chosen.is_empty()) - i64::from(had);
            poll["total_voter_count"] = json!(total);
            for o in poll["options"].as_array_mut().into_iter().flatten() {
                o["vote_percentage"] = json!(int(&o["voter_count"]) * 100 / total.max(1));
            }
        });
        self.show_poll(chat, id);
    }

    fn show_poll(&self, chat: i64, id: i64) {
        if let Some(m) = self.w.message_value(chat, id) {
            self.emit(json!({"@type": "updatePoll", "poll": m["content"]["poll"]}));
        }
    }

    fn search(&mut self, chat: i64, r: &Value) -> Answer {
        let query = text(&r["query"]).to_lowercase();
        let limit = int(&r["limit"]).clamp(1, 100) as usize;
        if kind(r) == "searchChatMessages" {
            let from = match int(&r["from_message_id"]) {
                0 => i64::MAX,
                id => id,
            };
            let all = self.w.chats[&chat].messages.range(..from).rev().filter(|(_, m)| matches(m, &query));
            let topic = super::forums::topic_of(r);
            let all = all.filter(|(_, m)| topic == 0 || super::forums::topic_of(m) == topic);
            let found: Vec<i64> = all.take(limit).map(|(id, _)| *id).collect();
            let next = if found.len() == limit { found[limit - 1] } else { 0 };
            let found: Vec<Value> = found.into_iter().filter_map(|id| self.w.message_value(chat, id)).collect();
            return Ok(json!({"@type": "foundChatMessages", "total_count": found.len(), "messages": found,
                "next_from_message_id": next}));
        }
        let offset: usize = text(&r["offset"]).parse().unwrap_or(0);
        let mut all: Vec<(i64, i64, i64)> = Vec::new();
        for (chat, c) in self.w.chats.iter().filter(|(_, c)| c.archived.is_some()) {
            let found = c.messages.values().filter(|m| matches(m, &query));
            all.extend(found.map(|m| (int(&m["date"]), *chat, int(&m["id"]))));
        }
        all.sort_unstable_by(|a, b| b.cmp(a));
        let next = if all.len() > offset + limit { (offset + limit).to_string() } else { String::new() };
        let mut found = Vec::new();
        for (_, chat, id) in all.iter().skip(offset).take(limit) {
            self.announce(*chat);
            found.extend(self.w.message_value(*chat, *id));
        }
        Ok(json!({"@type": "foundMessages", "total_count": all.len(), "messages": found, "next_offset": next}))
    }

    fn chats_like(&mut self, query: &str, wanted: impl Fn(&super::world::Chat) -> bool) -> Vec<i64> {
        let query = query.to_lowercase();
        let like = |c: &super::world::Chat| text(&c.raw["title"]).to_lowercase().contains(&query);
        let found: Vec<i64> = self.w.chats.iter().filter(|(_, c)| wanted(c) && like(c)).map(|(id, _)| *id).collect();
        found.iter().for_each(|id| self.announce(*id));
        found
    }
}

fn link_type(link: &str) -> Value {
    if link.starts_with("tg://login") {
        return json!({"@type": "internalLinkTypeQrCodeAuthentication"});
    }
    let path = link.trim_start_matches("https://").trim_start_matches("http://");
    let Some(path) = path.strip_prefix("t.me/") else {
        return json!({"@type": "internalLinkTypeUnknownDeepLink", "link": link});
    };
    if let Some((name, parameter)) = path.split_once("?start=") {
        return json!({"@type": "internalLinkTypeBotStart", "bot_username": name, "start_parameter": parameter, "autostart": false});
    }
    match path.trim_end_matches('/').split_once('/') {
        Some(("addstickers", name)) => {
            json!({"@type": "internalLinkTypeStickerSet", "sticker_set_name": name, "expect_custom_emoji": false})
        }
        None if path.starts_with('+') => json!({"@type": "internalLinkTypeChatInvite", "invite_link": link}),
        Some(("joinchat", _)) => json!({"@type": "internalLinkTypeChatInvite", "invite_link": link}),
        None => json!({"@type": "internalLinkTypePublicChat", "chat_username": path, "draft_text": "", "open_profile": false}),
        Some((_, id)) if id.parse::<i64>().is_ok() => json!({"@type": "internalLinkTypeMessage", "url": link}),
        _ => json!({"@type": "internalLinkTypeUnknownDeepLink", "link": link}),
    }
}
