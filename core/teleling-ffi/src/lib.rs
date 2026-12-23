// SPDX-License-Identifier: AGPL-3.0-or-later
//! cxx bridge between the Rust core and the C++ application. No logic here: see docs/schnittstelle.md.

use teleling_core::{Config, EventSink as CoreEventSink};

#[cxx::bridge(namespace = "teleling::ffi")]
mod ffi {
    extern "Rust" {
        type CoreHandle;

        /// Starts the core thread; fails when TDLib or its database cannot be opened (error classes: docs/schnittstelle.md).
        fn teleling_core_start(data_dir: &str, db_key: &str, sink: UniquePtr<EventSink>) -> Result<Box<CoreHandle>>;

        /// Starts a core in demo mode: sample account and data, never the network. `data_dir` has to be empty or
        /// the directory of an earlier demo core; `options` is a JSON object (see docs/schnittstelle.md).
        fn teleling_core_start_demo(data_dir: &str, options: &str, sink: UniquePtr<EventSink>) -> Result<Box<CoreHandle>>;

        /// Queues a command (JSON object with "cmd"); returns its id. The outcome arrives as event "result".
        fn command(self: &CoreHandle, json: &str) -> u64;

        /// Read-only query (JSON object with "q"); answers synchronously from memory.
        fn query(self: &CoreHandle, json: &str) -> String;

        /// Stops the core thread, blocking for at most two seconds; no events follow. Returns whether the thread
        /// has ended (false: it still runs and a new start for the same data directory fails until it ends).
        fn shutdown(self: &CoreHandle) -> bool;

        /// Sends the log of the core to `sink` from now on, filtered by `filter` (EnvFilter directives; empty or
        /// invalid = default). Call once, before `teleling_core_start`; without it the core logs to stderr.
        fn teleling_log_init(sink: UniquePtr<LogSink>, filter: &str);

        /// Changes the log filter at run time. False when invalid or when the environment (TELELING_LOG) set it.
        fn teleling_log_set_filter(filter: &str) -> bool;
    }

    unsafe extern "C++" {
        include!("teleling/event_sink.h");

        /// Implemented in C++; `deliver` is called from the core thread.
        type EventSink;

        fn deliver(self: &EventSink, json: &str);

        /// Implemented in C++; `write` is called from any thread (level 1 = error .. 5 = trace).
        type LogSink;

        fn write(self: &LogSink, level: u8, target: &str, message: &str);
    }
}

// The C++ implementation only copies the string and posts it to the Qt main thread.
unsafe impl Send for ffi::EventSink {}
unsafe impl Sync for ffi::EventSink {}
// The C++ implementation is thread safe.
unsafe impl Send for ffi::LogSink {}
unsafe impl Sync for ffi::LogSink {}

struct Sink(cxx::UniquePtr<ffi::EventSink>);

impl CoreEventSink for Sink {
    fn deliver(&self, json: &str) {
        if let Some(sink) = self.0.as_ref() {
            sink.deliver(json);
        }
    }
}

pub struct CoreHandle(teleling_core::CoreHandle);

fn teleling_core_start(
    data_dir: &str,
    db_key: &str,
    sink: cxx::UniquePtr<ffi::EventSink>,
) -> Result<Box<CoreHandle>, String> {
    teleling_core::init_logging();
    teleling_core::start(Config::new(data_dir, db_key), Box::new(Sink(sink)))
        .map(|h| Box::new(CoreHandle(h)))
        .map_err(|e| format!("{e:#}"))
}

fn teleling_core_start_demo(
    data_dir: &str,
    options: &str,
    sink: cxx::UniquePtr<ffi::EventSink>,
) -> Result<Box<CoreHandle>, String> {
    teleling_core::init_logging();
    teleling_core::start_demo(data_dir, options, Box::new(Sink(sink)))
        .map(|h| Box::new(CoreHandle(h)))
        .map_err(|e| format!("{e:#}"))
}

impl CoreHandle {
    fn command(&self, json: &str) -> u64 {
        self.0.command(json)
    }

    fn query(&self, json: &str) -> String {
        self.0.query(json)
    }

    fn shutdown(&self) -> bool {
        self.0.shutdown()
    }
}

struct Log(cxx::UniquePtr<ffi::LogSink>);

impl teleling_core::LogWriter for Log {
    fn write(&self, level: u8, target: &str, message: &str) {
        if let Some(sink) = self.0.as_ref() {
            sink.write(level, target, message);
        }
    }
}

fn teleling_log_init(sink: cxx::UniquePtr<ffi::LogSink>, filter: &str) {
    teleling_core::init_logging_with(Box::new(Log(sink)), filter);
}

fn teleling_log_set_filter(filter: &str) -> bool {
    teleling_core::set_log_filter(filter)
}
