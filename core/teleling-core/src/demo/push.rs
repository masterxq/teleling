// SPDX-License-Identifier: GPL-3.0-or-later
//! The registration for a push service.

use serde_json::Value;

use super::{fail, ok, Answer, Server};
use crate::json::text;

#[derive(Default)]
pub struct Push {
    /// The registered endpoint.
    endpoint: String,
    /// What the server answers to the next registration.
    error: Option<String>,
}

impl Push {
    /// Decides how the next registration ends: with a code of docs/interface.md, or well.
    pub fn next(&mut self, error: &str) {
        self.error = Some(error.to_owned()).filter(|e| !e.is_empty());
    }
}

impl Server {
    /// TDLib answers by itself when nothing would change: also when the server has dropped the registration.
    pub fn asks_for_push(&self, token: &Value) -> bool {
        token["endpoint"] != self.push.endpoint
    }

    pub fn register_device(&mut self, token: &Value) -> Answer {
        let endpoint = text(&token["endpoint"]);
        if endpoint == self.push.endpoint {
            return Ok(ok());
        }
        self.push.endpoint.clear();
        if endpoint.is_empty() {
            return Ok(ok());
        }
        if let Some(error) = self.push.error.take() {
            return match error.split_once(':') {
                Some(("rate_limited", seconds)) => fail(429, &format!("Too Many Requests: retry after {seconds}")),
                _ => match error.as_str() {
                    "invalid_endpoint" => fail(400, "WEBPUSH_TOKEN_INVALID"),
                    "not_supported" => fail(400, "TOKEN_TYPE_INVALID"),
                    other => fail(400, other),
                },
            };
        }
        self.push.endpoint = endpoint.to_owned();
        Ok(ok())
    }
}
