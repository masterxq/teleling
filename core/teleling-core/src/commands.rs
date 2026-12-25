// SPDX-License-Identifier: GPL-3.0-or-later
//! The commands of docs/interface.md.

use std::rc::Rc;
use std::time::Duration;

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::core::{Core, Hook};
use crate::json::{flag, int, kind, list, now_ms, text};
use crate::thread::Thread;
use crate::{account, ads, bots, connection, history, push, send, session, stickers, topics, translate};

const FOREVER: i64 = i32::MAX as i64;
/// Members loaded by one `group_load`.
const MEMBERS: i64 = 200;

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    match name {
        "auth_start" => session::auth_start(core).await,
        "auth_phone" => session::auth_phone(core, cmd).await,
        "auth_qr" => step(core, json!({"@type": "requestQrCodeAuthentication", "other_user_ids": []})).await,
        "auth_code" => session::auth_code(core, cmd).await,
        "auth_email" => {
            step(core, json!({"@type": "setAuthenticationEmailAddress", "email_address": text(&cmd["email"]).trim()})).await
        }
        "auth_resend" => {
            let reason = json!({"@type": "resendCodeReasonUserRequest"});
            step(core, json!({"@type": "resendAuthenticationCode", "reason": reason})).await
        }
        "auth_password" => {
            step(core, json!({"@type": "checkAuthenticationPassword", "password": text(&cmd["password"])})).await
        }
        "auth_register" => {
            step(core, json!({"@type": "registerUser", "first_name": text(&cmd["first_name"]),
                "last_name": text(&cmd["last_name"]), "disable_notification": flag(&cmd["silent"])})).await
        }
        "auth_recover" => session::auth_recover(core).await,
        "auth_recover_code" => session::auth_recover_code(core, cmd).await,
        "auth_email_reset" => session::auth_email_reset(core).await,
        "auth_delete_account" => session::auth_delete_account(core).await,
        "logout" => session::logout(core).await,
        "network" => connection::network(core, cmd).await,
        "app_active" => connection::app_active(core, cmd).await,
        "connect" => connection::connect(core, cmd).await,
        "disconnect" => connection::disconnect(core).await,
        // Only the stand-in of the demo mode knows it.
        "demo" if core.demo => {
            let mut request = cmd.clone();
            request["@type"] = json!("demo");
            simple(core, request).await
        }
        _ if account::COMMANDS.contains(&name) => {
            core.require_registered()?;
            // Only the server knows these; TDLib would wait for the connection.
            if !core.connection.ready() {
                bail!("offline");
            }
            account::dispatch(core, name, cmd).await
        }
        _ if push::COMMANDS.contains(&name) => {
            core.require_registered()?;
            push::dispatch(core, name, cmd).await
        }
        _ if ads::COMMANDS.contains(&name) => {
            core.require_registered()?;
            topics::admit(core, name, cmd).await?;
            ads::dispatch(core, name, cmd).await
        }
        _ if bots::COMMANDS.contains(&name) => {
            core.require_registered()?;
            topics::admit(core, name, cmd).await?;
            bots::dispatch(core, name, cmd).await
        }
        _ if stickers::COMMANDS.contains(&name) => {
            core.require_registered()?;
            stickers::dispatch(core, name, cmd).await
        }
        _ if !KNOWN.contains(&name) => bail!("unknown_command: {name}"),
        _ => {
            core.require_registered()?;
            topics::admit(core, name, cmd).await?;
            with_account(core, name, cmd).await
        }
    }
}

const KNOWN: &[&str] = &[
    "keepalive", "threads_load", "topics_load", "thread_open", "thread_close", "history_load", "send", "resend", "edit", "delete",
    "forward", "react", "mark_read", "thread_mark_unread", "typing", "set_draft", "thread_mute", "thread_archive",
    "thread_pin", "thread_delete", "thread_join", "download", "download_cancel", "content_open", "message_properties",
    "poll_vote", "search", "contact_lookup", "chat_with", "block", "group_load", "user_load", "link_resolve", "link_join",
    "profile_set", "avatar_load", "scheduled_load", "scheduled_send", "scheduled_move", "poll_stop",
];

async fn step(core: &Rc<Core>, request: Value) -> Result<Value> {
    session::answer_step(core, request).await
}

/// Sends a request that only succeeds or fails.
pub async fn simple(core: &Rc<Core>, request: Value) -> Result<Value> {
    core.request(request).await?;
    Ok(json!({}))
}

async fn with_account(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    let (t, id) = (Thread::of(&cmd["thread"]), int(&cmd["id"]));
    let chat = t.chat;
    match name {
        "keepalive" => connection::keepalive(core, cmd).await,
        "threads_load" => {
            let limit = int(&cmd["limit"]).clamp(1, 200);
            Ok(json!({"end": session::load_chats(core, flag(&cmd["archived"]), limit).await?}))
        }
        "topics_load" => topics::load(core, cmd).await,
        "thread_open" => thread_open(core, t).await,
        "thread_close" => {
            let open = core.mirror().view(t).is_some_and(|v| v.open);
            core.update(|m| m.show(t, false));
            if t.topic != 0 && !open {
                // TDLib counts how often a chat was opened, and every topic opens it once.
                return Ok(json!({}));
            }
            simple(core, json!({"@type": "closeChat", "chat_id": chat})).await
        }
        "history_load" => history::load(core, cmd).await,
        "send" => send::send(core, cmd).await,
        "resend" => send::resend(core, cmd).await,
        "edit" => send::edit(core, cmd).await,
        "delete" => send::delete(core, cmd).await,
        "forward" => send::forward(core, cmd).await,
        "scheduled_load" => send::scheduled_load(core, t).await,
        "scheduled_send" => send::scheduled_send(core, t, cmd).await,
        "scheduled_move" => send::scheduled_move(core, t, id, cmd).await,
        "poll_stop" => simple(core, json!({"@type": "stopPoll", "chat_id": chat, "message_id": id})).await,
        "react" => send::react(core, cmd).await,
        "mark_read" if core.mirror().holds_topics(chat) && t.topic == 0 => topics::mark_all_read(core, chat).await,
        "mark_read" => mark_read(core, t, int(&cmd["up_to_id"])).await,
        // Of a topic only the mark for something unread that cannot be counted.
        "thread_mark_unread" if t.topic != 0 => mark_read(core, t, 0).await,
        "thread_mark_unread" => mark_unread(core, chat, flag(&cmd["marked"])).await,
        "typing" => {
            let action = if flag(&cmd["started"]) { "chatActionTyping" } else { "chatActionCancel" };
            simple(core, json!({"@type": "sendChatAction", "chat_id": chat, "topic_id": t.message_topic(),
                "business_connection_id": "", "action": {"@type": action}})).await
        }
        "set_draft" => set_draft(core, t, text(&cmd["text"])).await,
        "thread_mute" => thread_mute(core, t, int(&cmd["until"])).await,
        "thread_archive" => {
            let list = if flag(&cmd["archived"]) { "chatListArchive" } else { "chatListMain" };
            simple(core, json!({"@type": "addChatToList", "chat_id": chat, "chat_list": {"@type": list}})).await
        }
        "thread_pin" if t.topic != 0 => topics::pin(core, t, flag(&cmd["pinned"])).await,
        "thread_pin" => {
            let archived = core.mirror().chat(chat).is_some_and(|c| c.position().0);
            let list = if archived { "chatListArchive" } else { "chatListMain" };
            simple(core, json!({"@type": "toggleChatIsPinned", "chat_list": {"@type": list}, "chat_id": chat,
                "is_pinned": flag(&cmd["pinned"])})).await
        }
        "thread_delete" => thread_delete(core, chat, text(&cmd["scope"]) == "everyone").await,
        "thread_join" => joined(&core.request(json!({"@type": "joinChat", "chat_id": chat})).await?),
        "download" => {
            let file = message_file(core, cmd)?;
            core.update(|m| m.download_ended(file, true));
            // Goes before everything that is loaded without being asked for.
            download_file(core, file, 32).await?;
            Ok(json!({}))
        }
        "download_cancel" => {
            let file = message_file(core, cmd)?;
            simple(core, json!({"@type": "cancelDownloadFile", "file_id": file, "only_if_pending": false})).await
        }
        "content_open" => simple(core, json!({"@type": "openMessageContent", "chat_id": chat, "message_id": id})).await,
        "message_properties" => message_properties(core, chat, id).await,
        "poll_vote" => {
            let options: Vec<i64> = list(&cmd["options"]).iter().map(int).collect();
            simple(core, json!({"@type": "setPollAnswer", "chat_id": chat, "message_id": id, "option_ids": options})).await
        }
        "search" => search(core, cmd).await,
        "contact_lookup" => contact_lookup(core, cmd).await,
        "chat_with" => {
            let chat = core.request(json!({"@type": "createPrivateChat", "user_id": int(&cmd["user"]), "force": false})).await?;
            Ok(json!({"thread": int(&chat["id"]).to_string()}))
        }
        "block" => {
            let user = match int(&cmd["user"]) {
                0 => {
                    let mirror = core.mirror();
                    mirror.chat(chat).and_then(|c| mirror.private_user(c)).unwrap_or(0)
                }
                user => user,
            };
            let sender = match (user, chat) {
                (0, 0) => bail!("invalid_command: nobody named"),
                (0, chat) => json!({"@type": "messageSenderChat", "chat_id": chat}),
                (user, _) => json!({"@type": "messageSenderUser", "user_id": user}),
            };
            let mut request = json!({"@type": "setMessageSenderBlockList", "sender_id": sender});
            if flag(&cmd["blocked"]) {
                request["block_list"] = json!({"@type": "blockListMain"});
            }
            simple(core, request).await
        }
        "group_load" => group_load(core, chat, int(&cmd["offset"])).await,
        "user_load" => {
            let user = int(&cmd["user"]);
            let hook: Hook = Box::new(move |m, _| m.want_photo_of(user));
            core.request_with(json!({"@type": "getUserFullInfo", "user_id": user}), hook).await?;
            Ok(json!({}))
        }
        "avatar_load" => {
            core.update(|m| {
                let ids = list(&cmd["ids"]).iter().map(text);
                ids.flat_map(|id| match id.strip_prefix("chat:") {
                    Some(chat) => m.want_photo_of_chat(chat.parse().unwrap_or(0)),
                    None => m.want_photo_of(id.parse().unwrap_or(0)),
                })
                .collect()
            });
            Ok(json!({}))
        }
        "link_resolve" => link_resolve(core, text(&cmd["url"])).await,
        "link_join" => {
            joined(&core.request(json!({"@type": "joinChatByInviteLink", "invite_link": text(&cmd["url"])})).await?)
        }
        _ => profile_set(core, cmd).await,
    }
}

pub async fn download_file(core: &Core, file: i64, priority: i64) -> Result<()> {
    core.request(json!({"@type": "downloadFile", "file_id": file, "priority": priority, "offset": 0, "limit": 0,
        "synchronous": false}))
        .await
        .map(|_| ())
}

/// Downloads a file and waits for it: the complete `file`, or nothing when that fails or takes too long.
pub async fn fetch_file(core: &Core, file: i64, priority: i64, timeout: Duration) -> Option<Value> {
    // With `synchronous` answered when the download has ended, whatever its outcome.
    let request = json!({"@type": "downloadFile", "file_id": file, "priority": priority, "offset": 0, "limit": 0, "synchronous": true});
    let loaded = core.request_for(request, timeout).await.ok()?;
    (!translate::local_path(&loaded).is_empty()).then_some(loaded)
}

/// The file a command means by `thread`, `id`, `index` and `thumbnail`.
fn message_file(core: &Core, cmd: &Value) -> Result<i64> {
    let mirror = core.mirror();
    let message = mirror.message(Thread::of(&cmd["thread"]).chat, int(&cmd["id"]));
    let parts = message.map(|m| translate::parts(&m["content"])).unwrap_or_default();
    let part = usize::try_from(int(&cmd["index"])).ok().and_then(|i| parts.get(i));
    let file = part.map_or(0, |p| int(&if flag(&cmd["thumbnail"]) { p.thumb } else { p.file }["id"]));
    if file == 0 {
        bail!("not_found");
    }
    Ok(file)
}

async fn thread_open(core: &Rc<Core>, t: Thread) -> Result<Value> {
    if core.mirror().chat(t.chat).is_none() {
        core.request(json!({"@type": "getChat", "chat_id": t.chat})).await?;
    }
    if t.topic != 0 {
        return topics::open(core, t).await;
    }
    core.update(|m| m.show(t, true));
    simple(core, json!({"@type": "openChat", "chat_id": t.chat})).await
}

async fn mark_read(core: &Rc<Core>, t: Thread, up_to: i64) -> Result<Value> {
    topics::ensure(core, t).await?;
    let (ids, marked) = {
        let mirror = core.mirror();
        let state = mirror.state(t);
        if state.is_null() {
            bail!("not_found");
        }
        let last = match up_to {
            0 => int(&state["last_message"]["id"]),
            id => id,
        };
        let read = int(&state["last_read_inbox_message_id"]);
        // Each of them: channels count views, mentions are read one by one. TDLib takes up to 100.
        let mut ids: Vec<i64> = match mirror.window(t) {
            Some(w) if last > read => w.messages.range(read + 1..=last).rev().take(99).map(|(id, _)| *id).collect(),
            _ => Vec::new(),
        };
        if last != 0 && !ids.contains(&last) {
            ids.push(last);
        }
        ids.sort_unstable();
        (ids, flag(&state["is_marked_as_unread"]))
    };
    if marked {
        mark_unread(core, t.chat, false).await?;
    }
    if ids.is_empty() {
        return Ok(json!({}));
    }
    let source = if t.topic == 0 { "messageSourceChatHistory" } else { "messageSourceForumTopicHistory" };
    simple(core, json!({"@type": "viewMessages", "chat_id": t.chat, "message_ids": ids, "source": {"@type": source},
        "force_read": true})).await?;
    topics::read_group(core, t.chat).await
}

pub async fn mark_unread(core: &Rc<Core>, chat: i64, marked: bool) -> Result<Value> {
    simple(core, json!({"@type": "toggleChatIsMarkedAsUnread", "chat_id": chat, "is_marked_as_unread": marked})).await
}

async fn set_draft(core: &Rc<Core>, t: Thread, draft: &str) -> Result<Value> {
    topics::ensure(core, t).await?;
    let mut request = json!({"@type": "setChatDraftMessage", "chat_id": t.chat, "topic_id": t.message_topic()});
    if !draft.trim().is_empty() {
        let text = json!({"@type": "formattedText", "text": draft, "entities": []});
        request["draft_message"] = json!({"@type": "draftMessage", "date": now_ms() / 1000, "effect_id": 0,
            "content": {"@type": "draftMessageContentText", "text": text}});
    }
    simple(core, request).await
}

async fn thread_mute(core: &Rc<Core>, t: Thread, until: i64) -> Result<Value> {
    topics::ensure(core, t).await?;
    let mut settings = match core.mirror().state(t) {
        Value::Null => bail!("not_found"),
        state => state["notification_settings"].clone(),
    };
    if !settings.is_object() {
        settings = json!({"@type": "chatNotificationSettings"});
    }
    settings["use_default_mute_for"] = json!(false);
    settings["mute_for"] = json!(match until {
        -1 => FOREVER,
        until => (until.saturating_sub(now_ms() - 999) / 1000).clamp(0, FOREVER),
    });
    let mut request = json!({"chat_id": t.chat, "notification_settings": settings});
    if t.topic == 0 {
        request["@type"] = json!("setChatNotificationSettings");
    } else {
        request["@type"] = json!("setForumTopicNotificationSettings");
        request["forum_topic_id"] = json!(t.topic);
    }
    simple(core, request).await
}

async fn thread_delete(core: &Rc<Core>, chat: i64, everyone: bool) -> Result<Value> {
    let (private, joined, channel) = {
        let mirror = core.mirror();
        let Some(c) = mirror.chat(chat) else { bail!("not_found") };
        (mirror.private_user(c).is_some(), mirror.joined(c), kind(&c.raw["type"]) == "chatTypeSupergroup")
    };
    if !private && joined {
        core.request(json!({"@type": "leaveChat", "chat_id": chat})).await?;
    }
    if channel {
        // Leaving removed it from the lists; its history belongs to the others.
        return Ok(json!({}));
    }
    simple(core, json!({"@type": "deleteChatHistory", "chat_id": chat, "remove_from_chat_list": true,
        "revoke": private && everyone})).await
}

/// Answer of a request to join.
fn joined(result: &Value) -> Result<Value> {
    match kind(result) {
        "chatJoinResultSuccess" => Ok(json!({"thread": int(&result["chat_id"]).to_string()})),
        "chatJoinResultRequestSent" => Ok(json!({"thread": "", "requested": true})),
        "chatJoinResultGuardBotApprovalRequired" => bail!("not_supported"),
        _ => bail!("forbidden"),
    }
}

async fn message_properties(core: &Rc<Core>, chat: i64, id: i64) -> Result<Value> {
    let properties = core.request(json!({"@type": "getMessageProperties", "chat_id": chat, "message_id": id})).await?;
    let request = json!({"@type": "getMessageAvailableReactions", "chat_id": chat, "message_id": id, "row_size": 8});
    // Usually known; the menu does not wait for the server.
    let reactions = core.request_for(request, Duration::from_millis(1500)).await.unwrap_or(Value::Null);
    let mirror = core.mirror();
    Ok(translate::properties(mirror.message(chat, id).unwrap_or(&Value::Null), &properties, &reactions))
}

async fn search(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let (query, from) = (text(&cmd["text"]).trim(), text(&cmd["from"]));
    let Thread { chat, topic } = Thread::of(&cmd["thread"]);
    let limit = match int(&cmd["limit"]) {
        l if l <= 0 => 50,
        l => l.min(100),
    };
    if query.is_empty() {
        return Ok(json!({"messages": [], "threads": [], "next": ""}));
    }
    let mut chats: Vec<i64> = Vec::new();
    if chat == 0 && from.is_empty() {
        let mut requests = vec![json!({"@type": "searchChats", "query": query, "limit": 50})];
        if core.connection.ready() {
            requests.push(json!({"@type": "searchChatsOnServer", "query": query, "limit": 50}));
            if query.chars().count() >= 4 {
                requests.push(json!({"@type": "searchPublicChats", "query": query}));
            }
        }
        for request in requests {
            if let Ok(found) = core.request(request).await {
                for id in list(&found["chat_ids"]).iter().map(int) {
                    if !chats.contains(&id) {
                        chats.push(id);
                    }
                }
            }
        }
    }
    let request = if chat != 0 {
        json!({"@type": "searchChatMessages", "chat_id": chat, "topic_id": Thread { chat, topic }.message_topic(), "query": query,
            "from_message_id": from.parse::<i64>().unwrap_or(0), "offset": 0, "limit": limit})
    } else {
        json!({"@type": "searchMessages", "query": query, "offset": from, "limit": limit, "min_date": 0, "max_date": 0})
    };
    let hook: Hook = Box::new(|m, found| {
        m.remember(list(&found["messages"]));
        Vec::new()
    });
    let found = core.request_with(request, hook).await?;
    topics::name_hits(core, list(&found["messages"])).await;
    let next = match int(&found["next_from_message_id"]) {
        _ if chat == 0 => text(&found["next_offset"]).to_owned(),
        0 => String::new(),
        id => id.to_string(),
    };
    let mirror = core.mirror();
    let messages: Vec<Value> = list(&found["messages"]).iter().map(|m| translate::message(&mirror, m)).collect();
    let threads: Vec<Value> =
        chats.iter().filter_map(|id| mirror.chat(*id).map(|c| translate::thread(&mirror, (*id).into(), c))).collect();
    Ok(json!({"messages": messages, "threads": threads, "next": next}))
}

async fn contact_lookup(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let phone = text(&cmd["phone"]);
    let chat = if phone.is_empty() {
        let name = text(&cmd["username"]).trim().trim_start_matches('@').to_owned();
        core.request(json!({"@type": "searchPublicChat", "username": name})).await?
    } else {
        let user = core.request(json!({"@type": "searchUserByPhoneNumber", "phone_number": phone, "only_local": false})).await?;
        core.request(json!({"@type": "createPrivateChat", "user_id": int(&user["id"]), "force": false})).await?
    };
    let user = match int(&chat["type"]["user_id"]) {
        0 => String::new(),
        id => id.to_string(),
    };
    Ok(json!({"user": user, "thread": int(&chat["id"]).to_string(), "name": text(&chat["title"])}))
}

async fn group_load(core: &Rc<Core>, chat: i64, offset: i64) -> Result<Value> {
    let (group_type, basic, supergroup) = match core.mirror().chat(chat) {
        Some(c) => {
            let t = &c.raw["type"];
            (kind(t).to_owned(), int(&t["basic_group_id"]), int(&t["supergroup_id"]))
        }
        None => bail!("not_found"),
    };
    let members = match group_type.as_str() {
        "chatTypeBasicGroup" => {
            let full = core.request(json!({"@type": "getBasicGroupFullInfo", "basic_group_id": basic})).await?;
            list(&full["members"]).to_vec()
        }
        "chatTypeSupergroup" => {
            let full = core.request(json!({"@type": "getSupergroupFullInfo", "supergroup_id": supergroup})).await?;
            if flag(&full["can_get_members"]) {
                let request = json!({"@type": "getSupergroupMembers", "supergroup_id": supergroup, "offset": offset, "limit": MEMBERS});
                list(&core.request(request).await?["members"]).to_vec()
            } else {
                Vec::new()
            }
        }
        _ => bail!("not_supported"),
    };
    // Telegram may return fewer than asked for; only an empty answer is the end.
    let end = group_type == "chatTypeBasicGroup" || members.is_empty();
    let count = members.len();
    core.update(|m| {
        if let Some(c) = m.chat_mut(chat) {
            let loaded = c.members.get_or_insert_default();
            if offset == 0 || group_type == "chatTypeBasicGroup" {
                loaded.list.clear();
            }
            let new = members.into_iter().filter(|v| !loaded.list.iter().any(|o| o["member_id"] == v["member_id"]));
            let new: Vec<Value> = new.collect();
            loaded.list.extend(new);
            loaded.complete = end;
        }
        vec![crate::mirror::Effect::Group(chat)]
    });
    Ok(json!({"count": count, "end": end}))
}

async fn link_resolve(core: &Rc<Core>, url: &str) -> Result<Value> {
    let thread = |chat: &Value, id: i64| {
        json!({"type": "thread", "thread": int(&chat["id"]).to_string(), "id": id, "title": text(&chat["title"]),
            "member_count": 0, "url": url})
    };
    let unsupported = json!({"type": "unsupported", "thread": "", "id": 0, "title": "", "member_count": 0, "url": url});
    let link = core.request(json!({"@type": "getInternalLinkType", "link": url})).await?;
    match kind(&link) {
        // Whoever sent such a link would get the account; it is not even handed back.
        "internalLinkTypeQrCodeAuthentication" | "internalLinkTypeAuthenticationCode" => {
            Ok(json!({"type": "login", "thread": "", "id": 0, "title": "", "member_count": 0, "url": ""}))
        }
        "internalLinkTypePublicChat" => {
            let name = text(&link["chat_username"]);
            Ok(thread(&core.request(json!({"@type": "searchPublicChat", "username": name})).await?, 0))
        }
        "internalLinkTypeBotStart" => {
            let name = text(&link["bot_username"]);
            let chat = core.request(json!({"@type": "searchPublicChat", "username": name})).await?;
            let mut found = thread(&chat, 0);
            let mirror = core.mirror();
            if mirror.chat(int(&chat["id"])).is_some_and(|c| mirror.chat_kind(c) == "bot") {
                found["start"] = json!(text(&link["start_parameter"]));
            }
            Ok(found)
        }
        "internalLinkTypeMessage" => {
            let info = core.request(json!({"@type": "getMessageLinkInfo", "url": text(&link["url"])})).await?;
            match int(&info["chat_id"]) {
                0 => Ok(unsupported),
                id => {
                    let chat = core.request(json!({"@type": "getChat", "chat_id": id})).await?;
                    let mut found = thread(&chat, int(&info["message"]["id"]));
                    let mirror = core.mirror();
                    // The link may name the topic without a message, or neither of them.
                    let topic = [&info["topic_id"], &info["message"]["topic_id"]].into_iter().find(|t| t.is_object());
                    if topic.is_some() || info["message"].is_object() {
                        found["thread"] = json!(mirror.thread_in(id, topic.unwrap_or(&Value::Null)).to_string());
                    }
                    Ok(found)
                }
            }
        }
        "internalLinkTypeChatInvite" => {
            let invite = text(&link["invite_link"]).to_owned();
            let info = core.request(json!({"@type": "checkChatInviteLink", "invite_link": invite})).await?;
            let id = int(&info["chat_id"]);
            let member = {
                let mirror = core.mirror();
                mirror.chat(id).is_some_and(|c| mirror.joined(c))
            };
            Ok(json!({"type": if member { "thread" } else { "join" },
                "thread": if id == 0 { String::new() } else { id.to_string() }, "id": 0, "title": text(&info["title"]),
                "member_count": int(&info["member_count"]), "url": invite}))
        }
        "internalLinkTypeStickerSet" if !flag(&link["expect_custom_emoji"]) => {
            Ok(json!({"type": "sticker_set", "thread": "", "id": 0, "title": text(&link["sticker_set_name"]),
                "member_count": 0, "url": url}))
        }
        _ => Ok(unsupported),
    }
}

async fn profile_set(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let me = {
        let mirror = core.mirror();
        mirror.user(mirror.me()).clone()
    };
    if cmd["first_name"].is_string() || cmd["last_name"].is_string() {
        let name = |field: &str| cmd[field].as_str().unwrap_or(text(&me[field])).to_owned();
        core.request(json!({"@type": "setName", "first_name": name("first_name"), "last_name": name("last_name")})).await?;
    }
    if let Some(bio) = cmd["bio"].as_str() {
        core.request(json!({"@type": "setBio", "bio": bio})).await?;
    }
    match cmd["avatar"].as_str() {
        None => {}
        Some("") => {
            // Another photo may follow the deleted one; that is how Telegram keeps them.
            if me["profile_photo"].is_object() {
                let id = &me["profile_photo"]["id"];
                core.request(json!({"@type": "deleteProfilePhoto", "profile_photo_id": id})).await?;
            }
        }
        Some(path) => {
            let photo = json!({"@type": "inputChatPhotoStatic", "photo": {"@type": "inputFileLocal", "path": path}});
            core.request(json!({"@type": "setProfilePhoto", "photo": photo, "is_public": false})).await?;
        }
    }
    let me = core.mirror().me();
    core.request(json!({"@type": "getUserFullInfo", "user_id": me})).await?;
    Ok(json!({}))
}
