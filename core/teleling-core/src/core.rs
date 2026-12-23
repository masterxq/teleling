// SPDX-License-Identifier: AGPL-3.0-or-later
//! Interface of the core without content yet: starts, answers every command with `not_supported`.

use std::path::PathBuf;
use std::sync::atomic::{AtomicU64, Ordering};

use anyhow::{bail, Result};
use serde_json::{json, Value};

/// Receives events as JSON objects with an "ev" field. Called from the core thread.
pub trait EventSink: Send + Sync + 'static {
    fn deliver(&self, json: &str);
}

/// Start parameters.
#[derive(Debug, Clone)]
pub struct Config {
    pub data_dir: PathBuf,
    pub db_key: String,
}

impl Config {
    pub fn new(data_dir: impl Into<PathBuf>, db_key: impl Into<String>) -> Self {
        Self { data_dir: data_dir.into(), db_key: db_key.into() }
    }
}

pub struct CoreHandle {
    next_id: AtomicU64,
    sink: Box<dyn EventSink>,
}

impl CoreHandle {
    pub fn command(&self, json: &str) -> u64 {
        let id = self.next_id.fetch_add(1, Ordering::Relaxed);
        let cmd: Value = serde_json::from_str(json).unwrap_or_default();
        self.sink.deliver(
            &json!({"ev": "result", "id": id, "cmd": cmd["cmd"], "ok": false, "error": "not_supported"}).to_string(),
        );
        id
    }

    pub fn query(&self, json: &str) -> String {
        let q: Value = serde_json::from_str(json).unwrap_or_default();
        match q["q"].as_str() {
            Some("account") => json!({"state": "unregistered", "user": "", "number": ""}),
            Some("threads" | "messages" | "contacts") => json!([]),
            Some("unread_total") => json!(0),
            _ => Value::Null,
        }
        .to_string()
    }

    pub fn shutdown(&self) -> bool {
        true
    }
}

pub fn start_demo(_data_dir: impl Into<PathBuf>, _options: &str, sink: Box<dyn EventSink>) -> Result<CoreHandle> {
    Ok(CoreHandle { next_id: AtomicU64::new(1), sink })
}

pub fn start(_config: Config, _sink: Box<dyn EventSink>) -> Result<CoreHandle> {
    bail!("no_api_credentials: not implemented yet")
}
