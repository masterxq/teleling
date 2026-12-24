// SPDX-License-Identifier: AGPL-3.0-or-later
//! The collection of stickers and GIFs. TDLib keeps the lists; the application reads them page by page and asks for
//! the files it shows.

use std::rc::Rc;
use std::time::Duration;

use anyhow::{bail, Result};
use serde_json::{json, Value};

use crate::commands::simple;
use crate::core::Core;
use crate::json::{flag, int, list, text};
use crate::translate;

pub const COMMANDS: &[&str] = &[
    "sticker_sets_load", "sticker_sets_search", "sticker_set_load", "sticker_set_install", "stickers_load",
    "stickers_search", "sticker_favorite", "sticker_recent_remove", "gifs_load", "gif_save", "files_load",
];

/// Most entries of one answer, also Telegram's limit for a search.
const PAGE: usize = 100;
/// Files asked for with one command.
const FILES: usize = 200;
/// Animations may be a few megabytes; without a connection TDLib waits for one.
const FILE_TIMEOUT: Duration = Duration::from_secs(600);

fn regular() -> Value {
    json!({"@type": "stickerTypeRegular"})
}

/// `offset` and `limit` of a command.
fn page(cmd: &Value) -> (usize, usize) {
    let limit = match int(&cmd["limit"]) {
        l if l <= 0 => PAGE,
        l => PAGE.min(l as usize),
    };
    (int(&cmd["offset"]).clamp(0, 1_000_000) as usize, limit)
}

fn cut(all: &[Value], cmd: &Value, translate: fn(&Value) -> Value) -> Vec<Value> {
    let (offset, limit) = page(cmd);
    all.iter().skip(offset).take(limit).map(translate).collect()
}

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    let file = json!({"@type": "inputFileId", "id": int(&cmd["file_id"])});
    match name {
        "sticker_sets_load" => {
            let found = core.request(json!({"@type": "getInstalledStickerSets", "sticker_type": regular()})).await?;
            let all = list(&found["sets"]);
            Ok(json!({"sets": cut(all, cmd, translate::sticker_set), "total": all.len()}))
        }
        "sticker_sets_search" => {
            let request = json!({"@type": "searchStickerSets", "sticker_type": regular(), "query": text(&cmd["text"]).trim()});
            let found = core.request(request).await?;
            let sets: Vec<Value> = list(&found["sets"]).iter().map(translate::sticker_set).collect();
            Ok(json!({"sets": sets}))
        }
        "sticker_set_load" => {
            let set = core.request(match text(&cmd["name"]) {
                "" => json!({"@type": "getStickerSet", "set_id": int(&cmd["set"]).to_string()}),
                name => json!({"@type": "searchStickerSet", "name": name, "ignore_cache": false}),
            });
            let set = set.await?;
            let all = list(&set["stickers"]);
            Ok(json!({"set": translate::sticker_set(&set), "stickers": cut(all, cmd, translate::sticker), "total": all.len()}))
        }
        "sticker_set_install" => {
            simple(core, json!({"@type": "changeStickerSet", "set_id": int(&cmd["set"]).to_string(),
                "is_installed": flag(&cmd["installed"]), "is_archived": false})).await
        }
        "stickers_load" => {
            let found = core.request(match text(&cmd["list"]) {
                "recent" => json!({"@type": "getRecentStickers", "is_attached": false}),
                "favorite" => json!({"@type": "getFavoriteStickers"}),
                _ => bail!("invalid_command"),
            });
            let found = found.await?;
            let all = list(&found["stickers"]);
            Ok(json!({"stickers": cut(all, cmd, translate::sticker), "total": all.len()}))
        }
        "stickers_search" => search(core, cmd).await,
        "sticker_favorite" => {
            let request = if flag(&cmd["favorite"]) { "addFavoriteSticker" } else { "removeFavoriteSticker" };
            simple(core, json!({"@type": request, "sticker": file})).await
        }
        "sticker_recent_remove" if cmd["file_id"].is_null() => {
            simple(core, json!({"@type": "clearRecentStickers", "is_attached": false})).await
        }
        "sticker_recent_remove" => {
            simple(core, json!({"@type": "removeRecentSticker", "is_attached": false, "sticker": file})).await
        }
        "gifs_load" => {
            let found = core.request(json!({"@type": "getSavedAnimations"})).await?;
            let all = list(&found["animations"]);
            Ok(json!({"gifs": cut(all, cmd, translate::gif), "total": all.len()}))
        }
        "gif_save" => {
            let request = if flag(&cmd["saved"]) { "addSavedAnimation" } else { "removeSavedAnimation" };
            simple(core, json!({"@type": request, "animation": file})).await
        }
        _ => {
            for file in list(&cmd["files"]).iter().map(int).filter(|id| *id != 0).take(FILES) {
                load(core, file);
            }
            Ok(json!({}))
        }
    }
}

async fn search(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let query = text(&cmd["text"]).trim();
    let (offset, limit) = page(cmd);
    if !flag(&cmd["online"]) {
        // TDLib wants a chat, and has no offset here.
        let chat = match int(&cmd["thread"]) {
            0 => core.mirror().me(),
            chat => chat,
        };
        let found = core.request(json!({"@type": "getStickers", "sticker_type": regular(), "query": query,
            "limit": offset + limit, "chat_id": chat})).await?;
        return Ok(json!({"stickers": cut(list(&found["stickers"]), cmd, translate::sticker)}));
    }
    if query.is_empty() {
        return Ok(json!({"stickers": []}));
    }
    let word = query.chars().any(char::is_alphanumeric);
    let found = core.request(json!({"@type": "searchStickers", "sticker_type": regular(),
        "emojis": if word { "" } else { query }, "query": if word { query } else { "" }, "input_language_codes": [],
        "offset": offset, "limit": limit})).await?;
    let stickers: Vec<Value> = list(&found["stickers"]).iter().map(translate::sticker).collect();
    Ok(json!({"stickers": stickers}))
}

/// Loads a file and reports it with `file_ready`; one that is on its way already is reported once.
fn load(core: &Rc<Core>, file: i64) {
    if !core.collecting.borrow_mut().insert(file) {
        return;
    }
    let core = core.clone();
    tokio::task::spawn_local(async move {
        // Answered when the download has ended, whatever its outcome.
        let request = json!({"@type": "downloadFile", "file_id": file, "priority": 16, "offset": 0, "limit": 0, "synchronous": true});
        let loaded = core.request_for(request, FILE_TIMEOUT).await.unwrap_or(Value::Null);
        core.collecting.borrow_mut().remove(&file);
        core.emit("file_ready", json!({"id": file, "path": translate::local_path(&loaded)}));
    });
}
