// SPDX-License-Identifier: GPL-3.0-or-later
//! The core on the real TDLib: without an account and without network. Skipped when the library is missing, unless
//! TELELING_TEST_TDLIB is set.

use super::*;
use crate::tdjson::Tdlib;

/// TDLib that is never allowed to connect.
struct Offline;

struct OfflineTransport(Box<dyn Transport>);

impl Transport for OfflineTransport {
    fn send(&self, request: &Value) {
        let mut request = request.clone();
        if kind(&request) == "setNetworkType" {
            request["type"] = json!({"@type": "networkTypeNone"});
        }
        self.0.send(&request);
    }
}

impl Connector for Offline {
    fn open(&self) -> anyhow::Result<Opened> {
        let (transport, incoming) = Tdlib.open()?;
        Ok((Box::new(OfflineTransport(transport)), incoming))
    }
}

/// Only one test at a time: they set the environment.
static TURN: Mutex<()> = Mutex::new(());

fn open(dir: &Path, key: &str) -> anyhow::Result<(CoreHandle, Receiver<Value>)> {
    let (tx, rx) = channel();
    // Never sent anywhere: there is no network.
    std::env::set_var("TELELING_API_ID", "1");
    std::env::set_var("TELELING_API_HASH", "none");
    start_with(Config::new(dir, key), Box::new(Offline), false, Box::new(Sink(Mutex::new(tx)))).map(|core| (core, rx))
}

fn available() -> bool {
    match Tdlib.open() {
        Ok((transport, mut incoming)) => {
            transport.send(&json!({"@type": "close"}));
            while incoming.blocking_recv().is_some() {}
            true
        }
        Err(e) if std::env::var_os("TELELING_TEST_TDLIB").is_none() => {
            eprintln!("skipped: {e}");
            false
        }
        Err(e) => panic!("{e}"),
    }
}

/// Threads of this process with this name.
fn threads(name: &str) -> usize {
    let tasks = std::fs::read_dir("/proc/self/task").unwrap();
    let names = tasks.filter_map(|t| std::fs::read_to_string(t.unwrap().path().join("comm")).ok());
    names.filter(|n| n.trim() == name).count()
}

/// The receive thread returns right after the last instance is closed.
fn assert_not_receiving() {
    let end = Instant::now() + Duration::from_secs(1);
    while threads("tdlib-receive") > 0 {
        assert!(Instant::now() < end, "TDLib is still being used");
        std::thread::sleep(Duration::from_millis(1));
    }
}

#[test]
fn opening_closing_and_the_key() {
    let _turn = TURN.lock().unwrap_or_else(|p| p.into_inner());
    if !available() {
        return;
    }
    let dir = tempfile::tempdir().unwrap();
    let (right, other) = ("ab".repeat(32), "cd".repeat(32));
    let (core, events) = open(dir.path(), &right).unwrap();
    assert_eq!(serde_json::from_str::<Value>(&core.query(r#"{"q":"auth"}"#)).unwrap()["step"], "phone");
    assert_eq!(threads("tdlib-receive"), 1);
    // True only once TDLib is closed and nothing receives any more.
    assert!(core.shutdown());
    assert_not_receiving();
    assert!(events.try_iter().any(|e| e["state"] == "unregistered"));

    // A failed start leaves nothing behind either.
    let e = open(dir.path(), &other).err().unwrap().to_string();
    assert!(e.starts_with("wrong_key:"), "{e}");
    assert_not_receiving();

    let (core, _) = open(dir.path(), &right).unwrap();
    assert!(core.shutdown());
    assert_not_receiving();
}

/// The push registration is kept in an option of the core, in the encrypted database.
#[test]
fn options_of_the_core_outlast_the_instance() {
    let _turn = TURN.lock().unwrap_or_else(|p| p.into_inner());
    if !available() {
        return;
    }
    let dir = tempfile::tempdir().unwrap();
    let database = dir.path().join("tdlib");
    let run = |requests: &[Value]| {
        let (transport, mut incoming) = Offline.open().unwrap();
        transport.send(&json!({"@type": "setTdlibParameters", "database_directory": database, "files_directory": dir.path(),
            "database_encryption_key": "a2V5", "use_message_database": true, "api_id": 1, "api_hash": "none",
            "system_language_code": "en", "device_model": "test", "application_version": "1"}));
        let mut answers = Vec::new();
        for r in requests {
            let mut r = r.clone();
            r["@extra"] = json!("ours");
            transport.send(&r);
            while let Some(v) = incoming.blocking_recv() {
                if v["@extra"] == "ours" {
                    answers.push(v);
                    break;
                }
            }
        }
        transport.send(&json!({"@type": "close"}));
        while incoming.blocking_recv().is_some() {}
        answers
    };
    let value = json!({"@type": "optionValueString", "value": "https://hush.example.org"});
    let get = json!({"@type": "getOption", "name": "x_push"});
    assert_eq!(kind(&run(&[json!({"@type": "setOption", "name": "x_push", "value": value})])[0]), "ok");
    let mut files = 0;
    for file in std::fs::read_dir(&database).unwrap().filter_map(|f| std::fs::read(f.unwrap().path()).ok()) {
        files += 1;
        assert!(!file.windows(4).any(|w| w == b"hush"), "stored without encryption");
    }
    assert!(files > 0);
    let empty = json!({"@type": "setOption", "name": "x_push", "value": {"@type": "optionValueEmpty"}});
    let answers = run(&[get.clone(), empty, get]);
    assert_eq!((text(&answers[0]["value"]), kind(&answers[2])), ("https://hush.example.org", "optionValueEmpty"));
}

/// Everything the core sends must at least be readable for TDLib.
#[test]
fn tdlib_understands_the_requests() {
    let _turn = TURN.lock().unwrap_or_else(|p| p.into_inner());
    if !available() {
        return;
    }
    let (transport, mut incoming) = Offline.open().unwrap();
    let mut kinds = std::collections::BTreeSet::new();
    let logs = [super::schema::recorded_session(), super::schema::recorded_sign_in(), super::schema::recorded_ends()];
    for r in logs.iter().flat_map(|log| &log.requests) {
        // These end the instance or open a database; "demo" is not one of TDLib.
        if !matches!(kind(r), "demo" | "close" | "destroy" | "logOut" | "deleteAccount" | "setTdlibParameters") {
            kinds.insert(kind(r).to_owned());
            transport.send(r);
        }
    }
    transport.send(&json!({"@type": "close"}));
    let mut refused = Vec::new();
    while let Some(v) = incoming.blocking_recv() {
        if kind(&v) == "error" && text(&v["message"]).starts_with("Failed to parse") {
            refused.push(text(&v["message"]).to_owned());
        }
    }
    assert!(refused.is_empty(), "{}", refused.join("\n"));
    assert!(kinds.len() > 80, "{kinds:?}");
}
