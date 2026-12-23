// SPDX-License-Identifier: AGPL-3.0-or-later
//! Text with formatting: TDLib's `formattedText` <-> body, styles and mentions. Positions are UTF-16 units on both
//! sides.

use serde_json::{json, Value};

use crate::json::{int, kind, list, text};

/// Text, styles and mentions of a message.
#[derive(Default)]
pub struct Rich {
    pub body: String,
    pub styles: Vec<Value>,
    pub mentions: Vec<Value>,
}

/// Part of `s` between two UTF-16 positions (empty when they are not on character boundaries).
pub fn utf16_slice(s: &str, start: i64, length: i64) -> String {
    let units: Vec<u16> = s.encode_utf16().skip(start.max(0) as usize).take(length.max(0) as usize).collect();
    String::from_utf16(&units).unwrap_or_default()
}

/// The web address for a link written in a text ("example.org").
fn address(written: &str) -> String {
    if written.contains("://") || written.starts_with("mailto:") || written.starts_with("tel:") {
        written.to_owned()
    } else {
        format!("https://{written}")
    }
}

pub fn from_td(formatted: &Value) -> Rich {
    let body = text(&formatted["text"]).to_owned();
    let mut rich = Rich::default();
    for e in list(&formatted["entities"]) {
        let (start, length) = (int(&e["offset"]), int(&e["length"]));
        let written = || utf16_slice(&body, start, length);
        let mut style = |name: &str, url: String| {
            rich.styles.push(json!({"start": start, "length": length, "style": name, "url": url}));
        };
        match kind(&e["type"]) {
            "textEntityTypeBold" => style("bold", String::new()),
            "textEntityTypeItalic" => style("italic", String::new()),
            "textEntityTypeUnderline" => style("underline", String::new()),
            "textEntityTypeStrikethrough" => style("strikethrough", String::new()),
            "textEntityTypeSpoiler" => style("spoiler", String::new()),
            "textEntityTypeCode" | "textEntityTypePre" | "textEntityTypePreCode" => style("monospace", String::new()),
            "textEntityTypeBlockQuote" | "textEntityTypeExpandableBlockQuote" => style("quote", String::new()),
            "textEntityTypeUrl" => style("link", address(&written())),
            "textEntityTypeTextUrl" => style("link", text(&e["type"]["url"]).to_owned()),
            "textEntityTypeEmailAddress" => style("link", format!("mailto:{}", written())),
            "textEntityTypePhoneNumber" => {
                let number: String = written().chars().filter(|c| c.is_ascii_digit() || *c == '+').collect();
                style("link", format!("tel:{number}"));
            }
            "textEntityTypeMention" => {
                style("mention", format!("https://t.me/{}", written().trim_start_matches('@')));
            }
            "textEntityTypeMentionName" => rich.mentions.push(
                json!({"start": start, "length": length, "user": int(&e["type"]["user_id"]).to_string()}),
            ),
            _ => {}
        }
    }
    rich.body = body;
    rich
}

/// `formattedText` from the fields `body`, `styles` and `mentions` of a command.
pub fn to_td(cmd: &Value) -> Value {
    let mut entities = Vec::new();
    let mut add = |range: &Value, kind: Value| {
        entities.push(json!({"@type": "textEntity", "offset": int(&range["start"]), "length": int(&range["length"]), "type": kind}));
    };
    for s in list(&cmd["styles"]) {
        let name = match text(&s["style"]) {
            "bold" => "textEntityTypeBold",
            "italic" => "textEntityTypeItalic",
            "underline" => "textEntityTypeUnderline",
            "strikethrough" => "textEntityTypeStrikethrough",
            "spoiler" => "textEntityTypeSpoiler",
            "monospace" => "textEntityTypeCode",
            "quote" => "textEntityTypeBlockQuote",
            "link" => {
                add(s, json!({"@type": "textEntityTypeTextUrl", "url": text(&s["url"])}));
                continue;
            }
            // TDLib finds "@name" by itself.
            _ => continue,
        };
        add(s, json!({"@type": name}));
    }
    for m in list(&cmd["mentions"]) {
        add(m, json!({"@type": "textEntityTypeMentionName", "user_id": int(&m["user"])}));
    }
    json!({"@type": "formattedText", "text": text(&cmd["body"]), "entities": entities})
}

/// The first `max` characters.
pub fn shorten(s: &str, max: usize) -> String {
    s.chars().take(max).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn styles_and_mentions() {
        // The emoji takes two UTF-16 units.
        let td = json!({"text": "😀 fett tuxling.org @mia Lena", "entities": [
            {"offset": 3, "length": 4, "type": {"@type": "textEntityTypeBold"}},
            {"offset": 8, "length": 11, "type": {"@type": "textEntityTypeUrl"}},
            {"offset": 20, "length": 4, "type": {"@type": "textEntityTypeMention"}},
            {"offset": 25, "length": 4, "type": {"@type": "textEntityTypeMentionName", "user_id": 7}},
            {"offset": 0, "length": 2, "type": {"@type": "textEntityTypeSomethingNew"}}]});
        let rich = from_td(&td);
        assert_eq!(rich.body, "😀 fett tuxling.org @mia Lena");
        assert_eq!(rich.styles.len(), 3);
        assert_eq!(rich.styles[0], json!({"start": 3, "length": 4, "style": "bold", "url": ""}));
        assert_eq!(rich.styles[1]["url"], "https://tuxling.org");
        assert_eq!(rich.styles[2]["url"], "https://t.me/mia");
        assert_eq!(rich.mentions, vec![json!({"start": 25, "length": 4, "user": "7"})]);

        let back = to_td(&json!({"body": rich.body, "styles": rich.styles, "mentions": rich.mentions}));
        assert_eq!(list(&back["entities"]).len(), 3);
        assert_eq!(back["entities"][2]["type"]["user_id"], 7);
    }

    #[test]
    fn slices_outside_the_text() {
        assert_eq!(utf16_slice("abc", 2, 10), "c");
        assert_eq!(utf16_slice("abc", -1, -1), "");
        assert_eq!(utf16_slice("😀", 1, 1), "");
    }
}
