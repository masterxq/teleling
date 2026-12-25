// SPDX-License-Identifier: GPL-3.0-or-later
//! Teleling messaging core: translates between TDLib and the interface of docs/interface.md and mirrors in memory
//! what the application shows. Knows nothing about Qt; the C++ side talks to it through JSON commands, queries and
//! events.

// The larger objects of the interface are written with one `json!` each.
#![recursion_limit = "256"]

mod account;
mod ads;
mod bots;
mod commands;
mod connection;
mod core;
mod demo;
mod errors;
mod history;
mod json;
mod logging;
mod mirror;
mod send;
mod preview;
mod push;
mod session;
mod stickers;
mod tdjson;
mod text;
mod thread;
mod translate;
mod topics;
mod transport;

#[cfg(test)]
mod tests;

pub use crate::core::{start, start_demo, Config, CoreHandle, EventSink};
pub use crate::logging::{init_logging, init_logging_with, set_filter as set_log_filter, LogWriter};
