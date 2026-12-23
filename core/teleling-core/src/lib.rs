// SPDX-License-Identifier: AGPL-3.0-or-later
//! Teleling messaging core: translates between TDLib and the interface of docs/schnittstelle.md and mirrors in memory
//! what the application shows. Knows nothing about Qt; the C++ side talks to it through JSON commands, queries and
//! events.

mod core;
mod logging;

pub use crate::core::{start, start_demo, Config, CoreHandle, EventSink};
pub use crate::logging::{init_logging, init_logging_with, set_filter as set_log_filter, LogWriter};
