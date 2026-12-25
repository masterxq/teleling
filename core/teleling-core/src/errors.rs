// SPDX-License-Identifier: GPL-3.0-or-later
//! Errors of commands: "code" or "code: text" as listed in docs/interface.md.

use serde_json::Value;

use crate::json::{int, text};

/// Code of a TDLib `error` object.
pub fn code(e: &Value) -> String {
    let (number, message) = (int(&e["code"]), text(&e["message"]));
    if let Some(seconds) = message.strip_prefix("Too Many Requests: retry after ") {
        return format!("rate_limited:{}", seconds.trim());
    }
    if let Some(seconds) = message.strip_prefix("2FA_CONFIRM_WAIT_") {
        return format!("rate_limited:{seconds}");
    }
    let known = match message {
        "PHONE_NUMBER_INVALID" | "PHONE_NUMBER_UNOCCUPIED" => "invalid_phone",
        "PHONE_NUMBER_BANNED" => "phone_banned",
        "PHONE_CODE_INVALID" | "PHONE_CODE_EMPTY" | "CODE_INVALID" | "EMAIL_CODE_INVALID" | "CODE_EMPTY" => "wrong_code",
        "PHONE_CODE_EXPIRED" | "EMAIL_VERIFY_EXPIRED" | "EMAIL_HASH_EXPIRED" | "PASSWORD_RECOVERY_EXPIRED" => "code_expired",
        "PASSWORD_HASH_INVALID" => "wrong_password",
        "EMAIL_INVALID" | "EMAIL_NOT_ALLOWED" => "invalid_email",
        "FIRSTNAME_INVALID" | "LASTNAME_INVALID" => "invalid_name",
        "PHONE_NUMBER_OCCUPIED" => "phone_occupied",
        "PHONE_NUMBER_FLOOD" | "PHONE_PASSWORD_FLOOD" | "TASK_ALREADY_EXISTS" => "rate_limited",
        "USERNAME_OCCUPIED" | "USERNAME_PURCHASE_AVAILABLE" => "username_taken",
        "AUTH_TOKEN_EXPIRED" => "link_expired",
        "AUTH_TOKEN_ALREADY_ACCEPTED" => "link_used",
        _ if message.starts_with("AUTH_TOKEN_") => "invalid_link",
        _ if message.starts_with("FRESH_") && message.ends_with("_FORBIDDEN") => "fresh_session",
        "MESSAGE_TOO_LONG" | "MEDIA_CAPTION_TOO_LONG" | "Message is too long" | "Message caption is too long" => "too_long",
        "USERNAME_NOT_OCCUPIED" | "USERNAME_INVALID" | "Not Found" | "Chat not found" | "User not found" | "Message not found" => {
            "not_found"
        }
        "TOPIC_ID_INVALID" | "TOPIC_DELETED" => "not_found",
        "TOPIC_CLOSED" => "forbidden",
        _ if number == 404 => "not_found",
        _ if number == 403 => "forbidden",
        // `registerDevice`: answers of the server, then those of TDLib itself.
        "TOKEN_TYPE_INVALID" => "not_supported",
        "TOKEN_INVALID" | "TOKEN_EMPTY" | "Illegal endpoint value" | "Endpoint must be encoded in UTF-8"
        | "Public key must be base64url-encoded" | "Authentication secret must be base64url-encoded" => "invalid_endpoint",
        _ if message.starts_with("WEBPUSH_") => "invalid_endpoint",
        _ if number == 401 => "not_registered",
        // The text can only be a fixed one of TDLib or an error name of the server.
        _ => return format!("telegram:{number} {message}"),
    };
    known.to_owned()
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn codes() {
        let c = |code: i64, message: &str| super::code(&json!({"code": code, "message": message}));
        assert_eq!(c(400, "PHONE_CODE_INVALID"), "wrong_code");
        assert_eq!(c(429, "Too Many Requests: retry after 17"), "rate_limited:17");
        assert_eq!(c(400, "SOMETHING_NEW"), "telegram:400 SOMETHING_NEW");
        assert_eq!(c(404, "whatever"), "not_found");
        assert_eq!((c(400, "TOPIC_CLOSED"), c(400, "TOPIC_DELETED")), ("forbidden".into(), "not_found".into()));
        assert_eq!(c(406, "FRESH_RESET_AUTHORISATION_FORBIDDEN"), "fresh_session");
        assert_eq!(c(400, "AUTH_TOKEN_INVALIDX"), "invalid_link");
        assert_eq!(c(420, "2FA_CONFIRM_WAIT_604800"), "rate_limited:604800");
        assert_eq!((c(400, "TOKEN_TYPE_INVALID"), c(400, "TOKEN_INVALID")), ("not_supported".into(), "invalid_endpoint".into()));
        assert_eq!(c(400, "WEBPUSH_KEY_INVALID"), "invalid_endpoint");
        assert_eq!(code(&json!(null)), "telegram:0 ");
    }
}
