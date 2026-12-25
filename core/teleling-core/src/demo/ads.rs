// SPDX-License-Identifier: GPL-3.0-or-later
//! Sponsored messages of the sample account. Everything advertised is made up.

use base64::engine::general_purpose::STANDARD as BASE64;
use base64::Engine;
use serde_json::{json, Value};

use super::media::Photo;
use super::world::{formatted, marked, text_content, World};
use super::{fail, fixtures, ok, Answer, Server};
use crate::json::{int, kind, text};

pub const REQUESTS: &[&str] = &[
    "getChatSponsoredMessages", "clickChatSponsoredMessage", "reportChatSponsoredMessage", "getSearchSponsoredChats",
    "viewSponsoredChat", "openSponsoredChat", "reportSponsoredChat",
];

/// Ids of advertisements; those of messages are smaller.
pub const FIRST_ID: i64 = 1 << 51;
const SEARCH_ID: i64 = 7001;

fn ad(id: i64, title: &str, button: &str, url: &str, content: Value) -> Value {
    json!({"@type": "sponsoredMessage", "message_id": FIRST_ID + id, "is_recommended": false, "can_be_reported": false,
        "content": content, "sponsor": {"@type": "advertisementSponsor", "url": url, "info": ""}, "title": title,
        "button_text": button, "accent_color_id": 5, "background_custom_emoji_id": "0", "additional_info": ""})
}

/// One advertisement each for a channel with a picture, one with text only and the bot.
pub fn fill(w: &mut World) {
    let bold = json!({"@type": "textEntityTypeBold"});
    let mut content = w.photo(Photo::Lake, 1280, 720, "", false);
    content["caption"] = marked("Three days at a made-up mountain lake: tent, soup and stars. Only in this demo.", "Only in this demo.", bold);
    let mut lake = ad(1, "Camping Sampleview", "View channel", "https://t.me/tuxling_community", content);
    lake["can_be_reported"] = json!(true);
    lake["sponsor"]["info"] = json!("Camping Sampleview, a made-up company");
    lake["sponsor"]["photo"] = w.photo(Photo::Forest, 320, 320, "", false)["photo"].clone();
    lake["additional_info"] = json!("This advert is part of the sample data.");
    w.ads.insert(fixtures::NEWS, lake);

    let content = text_content(formatted("Hand-knitted socks for penguins, in all sizes. A made-up offer."));
    w.ads.insert(fixtures::PHOTOS, ad(2, "Sample Sock Shop", "Visit website", "https://socks.example.org/offer", content));

    let content = text_content(formatted("Another notepad, this time for shopping."));
    let mut list = ad(3, "Shopping list (sample)", "Start bot", "https://t.me/tuxling_demo", content);
    list["is_recommended"] = json!(true);
    list["can_be_reported"] = json!(true);
    w.ads.insert(fixtures::BOT, list);
}

fn choice(title: &str, options: &[(&str, &str)]) -> Value {
    let options: Vec<Value> =
        options.iter().map(|(id, text)| json!({"@type": "reportOption", "id": BASE64.encode(id), "text": text})).collect();
    json!({"@type": "reportSponsoredResultOptionRequired", "title": title, "options": options})
}

impl Server {
    pub fn perform_ads(&mut self, chat: i64, r: &Value) -> Answer {
        let id = int(&r["message_id"]);
        let known = self.w.ads.get(&chat).is_some_and(|ad| int(&ad["message_id"]) == id);
        let search = self.w.search_ad && int(&r["sponsored_chat_unique_id"]) == SEARCH_ID;
        match kind(r) {
            "getChatSponsoredMessages" => {
                let mut messages = Vec::from_iter(self.w.ads.get(&chat).cloned());
                messages.iter_mut().for_each(|m| self.w.refresh(m));
                Ok(json!({"@type": "sponsoredMessages", "messages": messages, "messages_between": 0}))
            }
            "getSearchSponsoredChats" => {
                let query = text(&r["query"]).to_lowercase();
                let mut chats = Vec::new();
                if self.w.search_ad && (query.contains("demo") || query.contains("tux")) {
                    self.announce(fixtures::COMMUNITY);
                    chats.push(json!({"@type": "sponsoredChat", "unique_id": SEARCH_ID, "chat_id": fixtures::COMMUNITY,
                        "sponsor_info": "Sample Penguin Society, made up", "additional_info": "This advert is part of the sample data."}));
                }
                Ok(json!({"@type": "sponsoredChats", "chats": chats}))
            }
            "reportChatSponsoredMessage" => self.report_ad(known, chat, r),
            "reportSponsoredChat" => self.report_ad(search, 0, r),
            "clickChatSponsoredMessage" if !known => fail(400, "Message not found"),
            _ => Ok(ok()),
        }
    }

    fn report_ad(&mut self, known: bool, chat: i64, r: &Value) -> Answer {
        if !known {
            return Ok(json!({"@type": "reportSponsoredResultFailed"}));
        }
        let option = BASE64.decode(text(&r["option_id"])).unwrap_or_default();
        Ok(match option.as_slice() {
            b"" => choice("What is wrong with this advert?", &[("spam", "Spam"), ("other", "Something else"),
                ("less", "Fewer adverts"), ("none", "Show no more adverts")]),
            b"other" => choice("Something else", &[("wrong", "False claims"), ("dislike", "I don't like it")]),
            b"less" => json!({"@type": "reportSponsoredResultPremiumRequired"}),
            b"none" => {
                self.w.ads.clear();
                self.w.search_ad = false;
                json!({"@type": "reportSponsoredResultAdsHidden"})
            }
            b"spam" | b"wrong" | b"dislike" => {
                if self.w.ads.remove(&chat).is_none() {
                    self.w.search_ad = false;
                }
                json!({"@type": "reportSponsoredResultOk"})
            }
            _ => return fail(400, "OPTION_INVALID"),
        })
    }
}
