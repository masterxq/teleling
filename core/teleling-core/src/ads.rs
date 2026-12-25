// SPDX-License-Identifier: GPL-3.0-or-later
//! Sponsored messages in channels, chats with bots and the search. They are kept here, apart from the mirror of the
//! messages, and only handed out once everything they show is on the device, as TDLib demands.

use std::cell::RefCell;
use std::collections::HashMap;
use std::rc::Rc;
use std::time::{Duration, Instant};

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::commands::{fetch_file, simple};
use crate::core::Core;
use crate::json::{flag, int, kind, list, set, text};
use crate::thread::Thread;
use crate::translate;

pub const COMMANDS: &[&str] = &["ads_load", "ads_search", "ad_viewed", "ad_clicked", "ad_report"];

/// How long Telegram wants an answer to be kept.
const KEEP: Duration = Duration::from_secs(300);
/// An ad whose files take longer is not shown; they stay on the device for the next time.
const LOAD_TIMEOUT: Duration = Duration::from_secs(30);

/// What a chat had to show when it was asked last.
struct Loaded {
    at: Instant,
    /// Object `ad`, null for none.
    ad: Value,
    viewed: bool,
}

/// A chat is asked once at a time.
type Slot = Rc<tokio::sync::Mutex<Option<Loaded>>>;

#[derive(Default)]
pub struct Ads {
    chats: RefCell<HashMap<i64, Slot>>,
    /// Ads of the search, and whether they were viewed since they were loaded.
    searched: RefCell<HashMap<i64, bool>>,
}

impl Ads {
    fn slot(&self, chat: i64) -> Slot {
        self.chats.borrow_mut().entry(chat).or_default().clone()
    }

    /// Forgets all of them: another account, or the user has them hidden.
    pub fn clear(&self) {
        self.chats.borrow_mut().clear();
        self.searched.borrow_mut().clear();
    }
}

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    let (chat, id) = (Thread::of(&cmd["thread"]).whole(), int(&cmd["id"]));
    match name {
        "ads_load" => Ok(json!({"ad": load(core, chat).await?})),
        "ads_search" => search(core, text(&cmd["text"]).trim()).await,
        "ad_viewed" if chat == 0 => {
            match core.ads.searched.borrow_mut().get_mut(&id) {
                None => bail!("not_found"),
                Some(viewed) if *viewed => return Ok(json!({})),
                Some(viewed) => *viewed = true,
            }
            let sent = simple(core, json!({"@type": "viewSponsoredChat", "sponsored_chat_unique_id": id})).await;
            if sent.is_err() {
                core.ads.searched.borrow_mut().entry(id).and_modify(|viewed| *viewed = false);
            }
            sent
        }
        "ad_viewed" => {
            let slot = core.ads.slot(chat);
            let mut slot = slot.lock().await;
            let Some(loaded) = slot.as_mut().filter(|l| id != 0 && int(&l.ad["id"]) == id) else { bail!("not_found") };
            if !loaded.viewed {
                simple(core, json!({"@type": "viewMessages", "chat_id": chat, "message_ids": [id],
                    "source": {"@type": "messageSourceChatHistory"}, "force_read": false})).await?;
                loaded.viewed = true;
            }
            Ok(json!({}))
        }
        "ad_clicked" if chat == 0 => {
            simple(core, json!({"@type": "openSponsoredChat", "sponsored_chat_unique_id": id})).await
        }
        "ad_clicked" => {
            simple(core, json!({"@type": "clickChatSponsoredMessage", "chat_id": chat, "message_id": id,
                "is_media_click": flag(&cmd["media"]), "from_fullscreen": false})).await
        }
        _ => report(core, chat, id, text(&cmd["option"])).await,
    }
}

async fn load(core: &Rc<Core>, chat: i64) -> Result<Value> {
    {
        let mirror = core.mirror();
        let Some(c) = mirror.chat(chat) else { bail!("not_found") };
        if !matches!(mirror.chat_kind(c), "channel" | "bot") {
            return Ok(Value::Null);
        }
    }
    let slot = core.ads.slot(chat);
    let mut loaded = slot.lock().await;
    if let Some(known) = loaded.as_ref().filter(|l| l.at.elapsed() < KEEP) {
        return Ok(known.ad.clone());
    }
    if !core.connection.ready() {
        bail!("offline");
    }
    let at = Instant::now();
    let found = core.request(json!({"@type": "getChatSponsoredMessages", "chat_id": chat})).await?;
    let ad = match list(&found["messages"]).first() {
        None => Value::Null,
        Some(first) => {
            let mut first = first.clone();
            let complete = tokio::time::timeout(LOAD_TIMEOUT, complete(core, &mut first)).await.unwrap_or(false);
            if !complete {
                // Not kept: the next time it may work.
                *loaded = None;
                return Ok(Value::Null);
            }
            translate::ad(&core.mirror(), chat, &first)
        }
    };
    *loaded = Some(Loaded { at, ad: ad.clone(), viewed: false });
    Ok(ad)
}

/// Loads the files an ad shows and puts their final state into it. Whatever the connection costs: an ad must not be
/// shown without them.
async fn complete(core: &Rc<Core>, ad: &mut Value) -> bool {
    let needed: Vec<i64> = translate::ad_files(ad).into_iter().filter(|id| *id != 0).collect();
    let loading: Vec<_> = needed
        .into_iter()
        .map(|id| {
            let core = core.clone();
            tokio::task::spawn_local(async move { fetch_file(&core, id, 24, LOAD_TIMEOUT).await })
        })
        .collect();
    for file in loading {
        match file.await {
            Ok(Some(file)) => replace_file(ad, &file),
            _ => return false,
        }
    }
    true
}

/// Replaces every copy of a file inside of an object.
fn replace_file(v: &mut Value, file: &Value) {
    if kind(v) == "file" && int(&v["id"]) == int(&file["id"]) {
        *v = file.clone();
        return;
    }
    match v {
        Value::Object(o) => o.values_mut().for_each(|v| replace_file(v, file)),
        Value::Array(a) => a.iter_mut().for_each(|v| replace_file(v, file)),
        _ => {}
    }
}

async fn search(core: &Rc<Core>, query: &str) -> Result<Value> {
    if query.is_empty() {
        return Ok(json!({"ads": []}));
    }
    if !core.connection.ready() {
        bail!("offline");
    }
    let found = core.request(json!({"@type": "getSearchSponsoredChats", "query": query})).await?;
    let mirror = core.mirror();
    let mut ads = Vec::new();
    for ad in list(&found["chats"]) {
        let (id, chat) = (int(&ad["unique_id"]), int(&ad["chat_id"]));
        if let Some(c) = mirror.chat(chat) {
            core.ads.searched.borrow_mut().insert(id, false);
            ads.push(json!({"id": id.to_string(), "thread": translate::thread(&mirror, chat.into(), c),
                "sponsor_info": text(&ad["sponsor_info"]), "additional_info": text(&ad["additional_info"])}));
        }
    }
    Ok(json!({"ads": ads}))
}

async fn report(core: &Rc<Core>, chat: i64, id: i64, option: &str) -> Result<Value> {
    let mut request = if chat == 0 {
        json!({"@type": "reportSponsoredChat", "sponsored_chat_unique_id": id})
    } else {
        json!({"@type": "reportChatSponsoredMessage", "chat_id": chat, "message_id": id})
    };
    // Base64 in TDLib's JSON as well.
    set(&mut request, "option_id", json!(option));
    let result = core.request(request).await?;
    let state = match kind(&result) {
        "reportSponsoredResultOk" => {
            if let Some(loaded) = core.ads.slot(chat).lock().await.as_mut().filter(|l| int(&l.ad["id"]) == id) {
                loaded.ad = Value::Null;
            }
            "reported"
        }
        "reportSponsoredResultOptionRequired" => "choose",
        "reportSponsoredResultAdsHidden" => {
            core.ads.clear();
            "hidden"
        }
        "reportSponsoredResultPremiumRequired" => "premium_required",
        "reportSponsoredResultFailed" => "expired",
        _ => bail!("not_supported"),
    };
    let options: Vec<Value> =
        list(&result["options"]).iter().map(|o| json!({"id": text(&o["id"]), "text": text(&o["text"])})).collect();
    Ok(json!({"state": state, "title": text(&result["title"]), "options": options}))
}

/// Whether a link belongs to Telegram and may open without asking
/// (https://core.telegram.org/api/sponsored-messages).
pub fn trusted(url: &str) -> bool {
    // Read differently by different programs: ask.
    if url.chars().any(|c| c == '\\' || c.is_whitespace() || c.is_control()) {
        return false;
    }
    let Some((scheme, rest)) = url.split_once("://") else { return false };
    match scheme.to_ascii_lowercase().as_str() {
        // Handled inside of the application.
        "tg" => return true,
        "http" | "https" => {}
        _ => return false,
    }
    let authority = rest.split(['/', '?', '#']).next().unwrap_or_default();
    let host = authority.rsplit('@').next().unwrap_or_default();
    let host = match host.split_once(':') {
        Some((host, port)) if port.chars().all(|c| c.is_ascii_digit()) => host,
        Some(_) => return false,
        None => host,
    };
    let host = host.to_ascii_lowercase();
    const DOMAINS: [&str; 9] = [
        "telegram.org", "telegram.me", "telegram.dog", "t.me", "telegra.ph", "te.legra.ph", "graph.org", "fragment.com",
        "telesco.pe",
    ];
    DOMAINS.iter().any(|d| host.strip_suffix(d).is_some_and(|before| before.is_empty() || before.ends_with('.')))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn trusted_links() {
        for url in [
            "https://t.me/tuxling", "HTTPS://T.ME/a", "http://sub.t.me", "https://telegram.org:443/x?y", "https://core.telegram.org",
            "https://telegram.me", "https://telegram.dog", "https://te.legra.ph/x", "https://telegra.ph/x", "https://graph.org#a",
            "https://fragment.com?x", "https://telesco.pe/a", "https://evil.example@t.me/", "tg://resolve?domain=tuxling",
        ] {
            assert!(trusted(url), "{url}");
        }
        for url in [
            "", "t.me/a", "https://", "https://evil.example/t.me", "https://t.me@evil.example/", "https://t.me:x@evil.example",
            "https://t.me.evil.example", "https://nott.me", "https://xtelegram.org", "https://evil.example#@t.me",
            "https://evil.example?@t.me", "https://evil.example\\@t.me", "https://t.me\\.evil.example", "https://t.me:80:x",
            "javascript://t.me/%0aalert(1)", "ftp://t.me", "file://t.me/x", "https://t.me ", "https://t.me./", "mailto:a@t.me",
            "https://telegramXorg", "https://teXlegra.ph",
        ] {
            assert!(!trusted(url), "{url}");
        }
    }
}
