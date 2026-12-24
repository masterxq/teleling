// SPDX-License-Identifier: AGPL-3.0-or-later
//! The collection of stickers and GIFs of the sample account.

use serde_json::{json, Value};

use super::{fail, ok, Answer, Server};
use crate::json::{flag, int, kind, list, text};

pub const REQUESTS: &[&str] = &[
    "getInstalledStickerSets", "searchStickerSets", "getStickerSet", "searchStickerSet", "changeStickerSet",
    "getRecentStickers", "clearRecentStickers", "removeRecentSticker", "getFavoriteStickers", "addFavoriteSticker",
    "removeFavoriteSticker", "getStickers", "searchStickers", "getSavedAnimations", "addSavedAnimation", "removeSavedAnimation",
];

fn file_of(v: &Value) -> i64 {
    int(&if kind(v) == "animation" { &v["animation"] } else { &v["sticker"] }["id"])
}

/// A set as it is shown in lists.
fn info(set: &Value) -> Value {
    let stickers = list(&set["stickers"]);
    json!({"@type": "stickerSetInfo", "id": set["id"], "title": set["title"], "name": set["name"], "thumbnail": set["thumbnail"],
        "is_owned": false, "is_installed": set["is_installed"], "is_archived": false, "is_official": false,
        "sticker_type": set["sticker_type"], "is_viewed": true, "size": stickers.len(),
        "covers": stickers.iter().take(5).collect::<Vec<_>>()})
}

impl Server {
    fn sets(&self, wanted: impl Fn(&Value) -> bool) -> Value {
        let sets: Vec<Value> = self.w.collection.sets.iter().filter(|s| wanted(s)).map(info).collect();
        json!({"@type": "stickerSets", "total_count": sets.len(), "sets": sets})
    }

    fn stickers_like(&self, installed: bool, query: &str, r: &Value) -> Value {
        let sets = self.w.collection.sets.iter().filter(|s| !installed || flag(&s["is_installed"]));
        let titles = sets.flat_map(|s| list(&s["stickers"]).iter().map(move |sticker| (text(&s["title"]).to_lowercase(), sticker)));
        let query = query.to_lowercase();
        let found = titles.filter(|(title, s)| query.is_empty() || title.starts_with(&query) || query.contains(text(&s["emoji"])));
        let (offset, limit) = (int(&r["offset"]).max(0) as usize, int(&r["limit"]).max(0) as usize);
        json!({"@type": "stickers", "stickers": found.skip(offset).take(limit).map(|(_, s)| s).collect::<Vec<_>>()})
    }

    pub fn perform_stickers(&mut self, r: &Value) -> Answer {
        let mut answer = match kind(r) {
            "getInstalledStickerSets" => self.sets(|s| flag(&s["is_installed"])),
            "searchStickerSets" => {
                let query = text(&r["query"]).to_lowercase();
                self.sets(|s| text(&s["title"]).to_lowercase().contains(&query) || text(&s["name"]).contains(&query))
            }
            "getStickerSet" | "searchStickerSet" => {
                let name = text(&r["name"]);
                let set = self.w.collection.sets.iter().find(|s| {
                    if name.is_empty() { int(&s["id"]) == int(&r["set_id"]) } else { text(&s["name"]).eq_ignore_ascii_case(name) }
                });
                match set {
                    Some(set) => set.clone(),
                    None => return fail(400, "STICKERSET_INVALID"),
                }
            }
            "changeStickerSet" => {
                let Some(set) = self.w.collection.sets.iter_mut().find(|s| int(&s["id"]) == int(&r["set_id"])) else {
                    return fail(400, "Sticker set not found");
                };
                set["is_installed"] = r["is_installed"].clone();
                let ids: Vec<Value> =
                    self.w.collection.sets.iter().filter(|s| flag(&s["is_installed"])).map(|s| s["id"].clone()).collect();
                self.emit(json!({"@type": "updateInstalledStickerSets", "sticker_type": {"@type": "stickerTypeRegular"},
                    "sticker_set_ids": ids}));
                ok()
            }
            "getRecentStickers" => json!({"@type": "stickers", "stickers": self.w.collection.recent}),
            "getFavoriteStickers" => json!({"@type": "stickers", "stickers": self.w.collection.favorite}),
            "getStickers" => self.stickers_like(true, text(&r["query"]), r),
            "searchStickers" => {
                let query = if text(&r["query"]).is_empty() { &r["emojis"] } else { &r["query"] };
                self.stickers_like(false, text(query), r)
            }
            "getSavedAnimations" => json!({"@type": "animations", "animations": self.w.collection.gifs}),
            _ => return self.change_collection(r),
        };
        self.w.refresh(&mut answer);
        Ok(answer)
    }

    fn change_collection(&mut self, r: &Value) -> Answer {
        let file = int(&if r["animation"].is_object() { &r["animation"] } else { &r["sticker"] }["id"]);
        let new = match kind(r) {
            "addFavoriteSticker" => self.w.collection.sticker(file),
            "addSavedAnimation" => self.sent_gif(file),
            _ => None,
        };
        if kind(r).starts_with("add") && new.is_none() {
            return fail(400, "Invalid file identifier");
        }
        let c = &mut self.w.collection;
        let list = match kind(r) {
            "clearRecentStickers" => {
                c.recent.clear();
                &mut c.recent
            }
            "removeRecentSticker" => &mut c.recent,
            "addSavedAnimation" | "removeSavedAnimation" => &mut c.gifs,
            _ => &mut c.favorite,
        };
        list.retain(|v| file_of(v) != file);
        if let Some(new) = new {
            list.insert(0, new);
        }
        let ids: Vec<i64> = list.iter().map(file_of).collect();
        self.emit(match kind(r) {
            "clearRecentStickers" | "removeRecentSticker" => {
                json!({"@type": "updateRecentStickers", "is_attached": false, "sticker_ids": ids})
            }
            "addSavedAnimation" | "removeSavedAnimation" => json!({"@type": "updateSavedAnimations", "animation_ids": ids}),
            _ => json!({"@type": "updateFavoriteStickers", "sticker_ids": ids}),
        });
        Ok(ok())
    }

    /// A GIF from the list or from a message.
    fn sent_gif(&self, file: i64) -> Option<Value> {
        let sent = self.w.chats.values().flat_map(|c| c.messages.values()).map(|m| &m["content"]["animation"]);
        let mut all = self.w.collection.gifs.iter().chain(sent.filter(|a| a.is_object()));
        all.find(|a| file_of(a) == file).cloned()
    }

    /// A sent sticker becomes the most recent one.
    pub fn used_sticker(&mut self, sticker: &Value) {
        if !sticker.is_object() {
            return;
        }
        let recent = &mut self.w.collection.recent;
        recent.retain(|s| file_of(s) != file_of(sticker));
        recent.insert(0, sticker.clone());
        let ids: Vec<i64> = recent.iter().map(file_of).collect();
        self.emit(json!({"@type": "updateRecentStickers", "is_attached": false, "sticker_ids": ids}));
    }
}
