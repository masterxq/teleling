// SPDX-License-Identifier: AGPL-3.0-or-later
//! Errors of commands: "code" or "code: text" as listed in docs/schnittstelle.md.

use serde_json::Value;

use crate::json::{int, text};

/// Code of a TDLib `error` object.
pub fn code(e: &Value) -> String {
    let (number, message) = (int(&e["code"]), text(&e["message"]));
    if let Some(seconds) = message.strip_prefix("Too Many Requests: retry after ") {
        return format!("rate_limited:{}", seconds.trim());
    }
    let known = match message {
        "PHONE_NUMBER_INVALID" | "PHONE_NUMBER_UNOCCUPIED" => "invalid_phone",
        "PHONE_NUMBER_BANNED" => "phone_banned",
        "PHONE_CODE_INVALID" | "PHONE_CODE_EMPTY" | "CODE_INVALID" | "EMAIL_CODE_INVALID" => "wrong_code",
        "PHONE_CODE_EXPIRED" | "EMAIL_VERIFY_EXPIRED" => "code_expired",
        "PASSWORD_HASH_INVALID" => "wrong_password",
        "EMAIL_INVALID" | "EMAIL_NOT_ALLOWED" => "invalid_email",
        "MESSAGE_TOO_LONG" | "MEDIA_CAPTION_TOO_LONG" | "Message is too long" | "Message caption is too long" => "too_long",
        "USERNAME_NOT_OCCUPIED" | "USERNAME_INVALID" | "Not Found" | "Chat not found" | "User not found" | "Message not found" => {
            "not_found"
        }
        _ if number == 404 => "not_found",
        _ if number == 403 => "forbidden",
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
        assert_eq!(code(&json!(null)), "telegram:0 ");
    }
}
