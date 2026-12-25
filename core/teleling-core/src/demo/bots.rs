// SPDX-License-Identifier: GPL-3.0-or-later
//! The bots of the sample account: messages with buttons, keyboards and answers to commands.

use base64::engine::general_purpose::STANDARD as BASE64;
use base64::Engine;
use serde_json::{json, Value};

use super::fixtures::{BOT, MIA, WEATHER};
use super::world::{formatted, text_content, World};
use super::{fail, ok, Answer, Server};
use crate::json::{flag, int, kind, set, text};

pub const REQUESTS: &[&str] = &["sendBotStartMessage", "getCallbackQueryAnswer", "deleteChatReplyMarkup", "setChatClientData"];

/// Address that a button only tells when it is pressed.
const ANSWERED_LINK: &str = "https://notes.example.org/list";

pub fn fill(w: &mut World) {
    let info = |about: &str, description: &str, commands: &[(&str, &str)]| {
        let commands: Vec<Value> = commands.iter().map(|(command, description)| json!({"@type": "botCommand", "command": command,
            "description": description, "is_ephemeral": false})).collect();
        json!({"@type": "botInfo", "short_description": about, "description": description, "commands": commands})
    };
    w.bots.insert(BOT, info("Remembers what you write.", "Write something and Notepad keeps it for you.", &[
        ("start", "Show the keyboard"), ("note", "Write a new note"), ("confirm", "Ask once"), ("close", "Remove the keyboard"),
    ]));
    w.bots.insert(WEATHER, info("Made-up weather.", "Tells you the weather of a place that does not exist.", &[("start", "Begin")]));
    // Not started yet: known, but without messages and in no list.
    w.private_chat(WEATHER);
}

fn inline(label: &str, style: &str, button: Value) -> Value {
    json!({"@type": "inlineKeyboardButton", "text": label, "icon_custom_emoji_id": "0",
        "style": {"@type": format!("buttonStyle{style}")}, "type": button})
}

fn callback(label: &str, style: &str, data: &str) -> Value {
    inline(label, style, json!({"@type": "inlineKeyboardButtonTypeCallback", "data": BASE64.encode(data)}))
}

fn inline_rows(rows: Value) -> Value {
    json!({"@type": "replyMarkupInlineKeyboard", "rows": rows})
}

/// One button of every kind.
pub fn buttons() -> Value {
    let url = |label: &str, url: &str| inline(label, "Default", json!({"@type": "inlineKeyboardButtonTypeUrl", "url": url}));
    let copy = json!({"@type": "inlineKeyboardButtonTypeCopyText", "text": "TUX-2026"});
    let app = json!({"@type": "inlineKeyboardButtonTypeWebApp", "url": "https://notes.example.org/app"});
    let person = json!({"@type": "inlineKeyboardButtonTypeUser", "user_id": MIA});
    inline_rows(json!([
        [callback("Short notice", "Primary", "notice"), callback("Dialog", "Default", "alert")],
        [callback("Change this message", "Success", "change"), callback("No answer", "Default", "silence")],
        [url("Visit website", "https://notes.example.org/help"), url("Weather bot", "https://t.me/sample_weather_bot?start=from_notepad")],
        [callback("Answer with a link", "Default", "link"), inline("Ask Mia", "Default", person)],
        [inline("Copy the code", "Default", copy), inline("Open web app", "Default", app)],
        [callback("Remind me tomorrow morning", "Default", "later"), callback("Remind me next week", "Default", "later"),
            callback("Do not remind me again", "Danger", "later")],
    ]))
}

fn key(label: &str, button: &str) -> Value {
    json!({"@type": "keyboardButton", "text": label, "icon_custom_emoji_id": "0", "style": {"@type": "buttonStyleDefault"},
        "type": {"@type": format!("keyboardButtonType{button}")}})
}

fn keyboard(rows: Value, one_time: bool, placeholder: &str) -> Value {
    json!({"@type": "replyMarkupShowKeyboard", "rows": rows, "is_persistent": false, "resize_keyboard": true,
        "one_time": one_time, "is_personal": true, "input_field_placeholder": placeholder})
}

impl Server {
    pub fn perform_bots(&mut self, chat: i64, r: &Value) -> Answer {
        let id = int(&r["message_id"]);
        match kind(r) {
            "setChatClientData" => {
                self.w.chats.get_mut(&chat).expect("checked by the caller").raw["client_data"] = r["client_data"].clone();
                Ok(ok())
            }
            "sendBotStartMessage" => {
                if !self.w.is_bot(int(&r["bot_user_id"])) {
                    return fail(400, "Bot not found");
                }
                self.start_parameter = text(&r["parameter"]).to_owned();
                let sent = self.post(chat, vec![text_content(formatted("/start"))], &json!({}))?;
                Ok(sent["messages"][0].clone())
            }
            "deleteChatReplyMarkup" => self.delete_keyboard(chat, id),
            _ => {
                let data = BASE64.decode(text(&r["payload"]["data"])).unwrap_or_default();
                self.answer_button(chat, id, &data)
            }
        }
    }

    /// Like TDLib: other keyboards than these stay.
    fn delete_keyboard(&mut self, chat: i64, id: i64) -> Answer {
        let current = int(&self.w.chats[&chat].raw["reply_markup_message_id"]);
        if id == 0 || current != id {
            return Ok(ok());
        }
        let markup = self.w.chats[&chat].messages.get(&id).map_or(Value::Null, |m| m["reply_markup"].clone());
        if kind(&markup) == "replyMarkupForceReply" {
            self.show_keyboard(chat, 0);
        } else if flag(&markup["one_time"]) {
            self.w.change(chat, id, |m| m["reply_markup"]["is_personal"] = json!(false));
            self.show_keyboard(chat, id);
        } else {
            return fail(400, "Do not need to delete non one-time keyboard");
        }
        Ok(ok())
    }

    /// The keyboard of a chat is that of this message, 0 for none.
    pub fn show_keyboard(&mut self, chat: i64, id: i64) {
        self.w.chats.get_mut(&chat).expect("a chat of the demo").raw["reply_markup_message_id"] = json!(id);
        let mut update = json!({"@type": "updateChatReplyMarkup", "chat_id": chat});
        if let Some(m) = self.w.message_value(chat, id) {
            update["reply_markup_message"] = m;
        }
        self.emit(update);
    }

    fn answer_button(&mut self, chat: i64, id: i64, data: &[u8]) -> Answer {
        if self.w.chats[&chat].messages.get(&id).is_none_or(|m| kind(&m["reply_markup"]) != "replyMarkupInlineKeyboard") {
            return fail(400, "Message not found");
        }
        let answer = |text: &str, alert: bool, url: &str| {
            Ok(json!({"@type": "callbackQueryAnswer", "text": text, "show_alert": alert, "url": url}))
        };
        match data {
            b"notice" => answer("Noted.", false, ""),
            b"alert" => answer("You have three notes. The oldest one is from last week.", true, ""),
            b"link" => answer("", false, ANSWERED_LINK),
            b"silence" => fail(502, "BOT_RESPONSE_TIMEOUT"),
            b"change" => {
                self.change_message(chat, id, "This message was changed.", inline_rows(json!([[callback("Change it back", "Default", "back")]])));
                answer("", false, "")
            }
            b"back" => {
                self.change_message(chat, id, BUTTONS_TEXT, buttons());
                answer("", false, "")
            }
            _ => answer("", false, ""),
        }
    }

    fn change_message(&mut self, chat: i64, id: i64, new: &str, markup: Value) {
        self.w.change(chat, id, |m| set(m, "reply_markup", markup));
        self.change_content(chat, id, &formatted(new));
    }

    /// What a bot says to a message of the user.
    pub fn bot_answers(&mut self, chat: i64, content: &Value) {
        let parameter = std::mem::take(&mut self.start_parameter);
        let say = |s: &mut Self, answer: &str, markup: Value| s.incoming_with(chat, chat, text_content(formatted(answer)), markup);
        match (chat, text(&content["text"]["text"])) {
            (BOT, "/start") => say(self, "What shall I do?", keyboard(json!([
                [key("New note", "Text"), key("All notes", "Text")],
                [key("Share my phone number", "RequestPhoneNumber"), key("Share my location", "RequestLocation")],
                [key("Create a poll", "RequestPoll")],
            ]), false, "Write a note")),
            (BOT, "/note") => say(self, "What should I remember?", json!({"@type": "replyMarkupForceReply", "is_personal": true,
                "input_field_placeholder": "Your note"})),
            (BOT, "/confirm") => say(self, "Delete all notes?", keyboard(json!([[key("Yes", "Text"), key("No", "Text")],
                [key("Decide by location", "RequestLocation")]]), true, "")),
            (BOT, "/close") => {
                say(self, "The keyboard is gone.", Value::Null);
                self.show_keyboard(chat, 0);
            }
            (WEATHER, "/start") if !parameter.is_empty() => {
                say(self, &format!("Hello! You were sent here by \"{parameter}\"."), Value::Null);
            }
            (WEATHER, _) => say(self, "Sunny with a chance of penguins.", Value::Null),
            _ => say(self, "I made a note of that.", Value::Null),
        }
    }
}

pub const BUTTONS_TEXT: &str = "These buttons show what I can do.";

/// Adds the message with the buttons.
pub fn say_buttons(w: &mut World) {
    let id = w.say(BOT, BOT, 6010, text_content(formatted(BUTTONS_TEXT)));
    w.change(BOT, id, |m| set(m, "reply_markup", buttons()));
}
