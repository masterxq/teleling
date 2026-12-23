// SPDX-License-Identifier: AGPL-3.0-or-later
//! Tolerant access to TDLib objects: anything missing or of another type reads as empty. TDLib writes 64-bit
//! integers as strings and leaves out fields that are null.

use serde_json::Value;

pub fn int(v: &Value) -> i64 {
    match v {
        Value::Number(n) => n.as_i64().or_else(|| n.as_f64().map(|f| f as i64)).unwrap_or(0),
        Value::String(s) => s.parse().unwrap_or(0),
        _ => 0,
    }
}

/// A time or duration in seconds as milliseconds.
pub fn ms(v: &Value) -> i64 {
    int(v).saturating_mul(1000)
}

pub fn text(v: &Value) -> &str {
    v.as_str().unwrap_or_default()
}

pub fn flag(v: &Value) -> bool {
    v.as_bool().unwrap_or(false)
}

pub fn list(v: &Value) -> &[Value] {
    v.as_array().map(Vec::as_slice).unwrap_or_default()
}

/// Name of the TDLib type of an object.
pub fn kind(v: &Value) -> &str {
    text(&v["@type"])
}

/// Sets a field when `v` is an object.
pub fn set(v: &mut Value, key: &str, value: Value) {
    if let Some(o) = v.as_object_mut() {
        o.insert(key.to_owned(), value);
    }
}

/// Now, in milliseconds since the epoch.
pub fn now_ms() -> i64 {
    std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map(|d| d.as_millis() as i64).unwrap_or(0)
}
