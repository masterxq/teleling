// SPDX-License-Identifier: GPL-3.0-or-later
//! Compares requests of the core and objects of the demo with the interface description of TDLib (`td_api.tl`).
//! TDLib ignores fields it does not know, so a misspelt one would never be noticed. Runs when TELELING_TD_API
//! names that file.

use std::collections::HashMap;

use super::*;

#[derive(Default)]
struct Schema {
    /// Fields by type or function name.
    fields: HashMap<String, HashMap<String, String>>,
    /// Class by type name.
    class: HashMap<String, String>,
}

impl Schema {
    fn parse(source: &str) -> Self {
        let mut schema = Self::default();
        for line in source.lines().filter(|l| l.ends_with(';') && !l.starts_with("//")) {
            let Some((left, class)) = line.trim_end_matches(';').split_once(" = ") else { continue };
            let mut words = left.split(' ');
            let name = words.next().unwrap().to_owned();
            let fields = words.filter_map(|w| w.split_once(':')).map(|(n, t)| (n.to_owned(), t.to_owned())).collect();
            schema.fields.insert(name.clone(), fields);
            schema.class.insert(name, class.to_owned());
        }
        schema
    }

    fn check(&self, v: &Value, wanted: &str, at: &str, wrong: &mut Vec<String>) {
        let fits = match wanted {
            // Left out or null: the default.
            _ if v.is_null() => true,
            "int32" | "int53" | "double" => v.is_number(),
            "int64" => v.is_number() || v.as_str().is_some_and(|s| s.parse::<i64>().is_ok()),
            "string" | "bytes" => v.is_string(),
            "Bool" => v.is_boolean(),
            _ => match wanted.strip_prefix("vector<").and_then(|t| t.strip_suffix('>')) {
                Some(inner) => {
                    list(v).iter().for_each(|e| self.check(e, inner, at, wrong));
                    v.is_array()
                }
                None => {
                    let name = kind(v);
                    let class = self.class.get(name).map(String::as_str).unwrap_or_default();
                    self.check_object(v, at, wrong);
                    // Objects of a fixed type may leave out their name.
                    v.is_object() && (name == wanted || class == wanted || (name.is_empty() && self.fields.contains_key(wanted)))
                }
            },
        };
        if !fits {
            wrong.push(format!("{at}: {wanted} is not {}", v.to_string().chars().take(80).collect::<String>()));
        }
    }

    fn check_object(&self, v: &Value, at: &str, wrong: &mut Vec<String>) {
        let name = kind(v);
        let Some(fields) = self.fields.get(name) else {
            wrong.push(format!("{at}: no type {name:?}"));
            return;
        };
        for (key, value) in v.as_object().into_iter().flatten().filter(|(k, _)| !k.starts_with('@')) {
            let at = format!("{at}.{name}.{key}");
            match fields.get(key) {
                Some(wanted) => self.check(value, wanted, &at, wrong),
                None => wrong.push(format!("{at}: no such field")),
            }
        }
    }
}

#[test]
fn requests_and_demo_objects_fit_the_schema() {
    let Ok(path) = std::env::var("TELELING_TD_API") else {
        eprintln!("skipped: TELELING_TD_API is not set");
        return;
    };
    let schema = Schema::parse(&std::fs::read_to_string(path).unwrap());
    assert!(schema.fields.len() > 1000);
    let mut wrong = Vec::new();
    for log in [recorded_sign_in(), recorded_session(), recorded_ends()] {
        for v in log.requests.iter().chain(&log.incoming).filter(|v| kind(v) != "demo") {
            schema.check_object(v, "", &mut wrong);
        }
    }
    wrong.sort();
    wrong.dedup();
    assert!(wrong.is_empty(), "{}", wrong.join("\n"));
}

/// What passed the transport.
pub struct Recorded {
    pub requests: Vec<Value>,
    pub incoming: Vec<Value>,
}

fn logs(rig: &Rig) -> Recorded {
    Recorded { requests: rig.requests.lock().unwrap().clone(), incoming: rig.incoming.lock().unwrap().clone() }
}

pub fn recorded_sign_in() -> Recorded {
    let mut rig = start(r#"{"state":"unregistered"}"#);
    for cmd in [
        json!({"cmd": "auth_phone", "phone": "+491514"}),
        json!({"cmd": "auth_email", "email": "a@example.org"}),
        json!({"cmd": "auth_code", "code": "12345"}),
        json!({"cmd": "auth_resend"}),
        json!({"cmd": "auth_phone", "phone": "+491513"}),
        json!({"cmd": "auth_code", "code": "12345"}),
        json!({"cmd": "auth_register", "first_name": "Kim"}),
    ] {
        rig.ok(cmd);
    }
    rig.wait("account", |e| e["state"] == "registered");
    rig.ok(json!({"cmd": "logout"}));
    rig.wait("account", |e| e["reason"] == "logout");
    rig.ok(json!({"cmd": "auth_qr"}));
    rig.ok(json!({"cmd": "auth_start"}));
    rig.ok(json!({"cmd": "auth_phone", "phone": "+491512"}));
    rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
    rig.ok(json!({"cmd": "auth_password", "password": "demo"}));
    logs(&rig)
}

pub fn recorded_ends() -> Recorded {
    let mut rigs = super::account::lost_access();
    let mut rig = connected();
    rig.ok(json!({"cmd": "account_delete"}));
    rig.wait("deleted", |e| e["reason"] == "deleted");
    rigs.push(rig);
    let (mut requests, mut incoming) = (Vec::new(), Vec::new());
    for log in rigs.iter().map(logs) {
        requests.extend(log.requests);
        incoming.extend(log.incoming);
    }
    Recorded { requests, incoming }
}

pub fn recorded_session() -> Recorded {
    let mut rig = connected();
    everything(&mut rig);
    super::account::own_account(&mut rig);
    super::sending::everything(&mut rig);
    super::ads::everything(&mut rig);
    super::bots::everything(&mut rig);
    super::forums::everything(&mut rig);
    super::push::everything(&mut rig);
    for name in ["a.png", "b.png", "c.gif", "d.mp4", "e.mp3", "f.txt", "g.ogg"] {
        let path = rig.dir.path().join("outbox").join(name);
        if name.ends_with("png") { image::RgbImage::new(20, 20).save(&path).unwrap() } else { std::fs::write(&path, "x").unwrap() }
    }
    let file = |rig: &Rig, n: &str| rig.dir.path().join("outbox").join(n);
    let mut attachments: Vec<Value> =
        ["a.png", "b.png", "c.gif", "d.mp4", "e.mp3", "f.txt"].iter().map(|n| json!({"path": file(&rig, n)})).collect();
    attachments.push(json!({"path": file(&rig, "g.ogg"), "voice_note": true, "duration_ms": 1000}));
    let reply = rig.find(MIA, |_| true);
    let caption = json!({"cmd": "send", "thread": MIA, "body": "Everything", "reply_to": reply, "silent": true,
        "styles": [{"start": 0, "length": 5, "style": "bold"}, {"start": 0, "length": 2, "style": "link", "url": "https://example.org"}],
        "mentions": [{"start": 0, "length": 1, "user": "1002"}], "attachments": attachments});
    let photo = rig.send(caption);
    rig.ok(json!({"cmd": "edit", "thread": MIA, "id": photo, "body": "Caption"}));
    let failed = int(&rig.ok(json!({"cmd": "send", "thread": MIA, "body": "fail"}))["ids"][0]);
    rig.event("error");
    rig.ok(json!({"cmd": "resend", "thread": MIA, "id": failed}));
    rig.ok(json!({"cmd": "history_load", "thread": HIKERS, "until_id": 1 << 20}));
    rig.ok(json!({"cmd": "mark_read", "thread": HIKERS}));
    let video = rig.find(FAMILY, |m| m["attachments"][0]["kind"] == "video");
    rig.ok(json!({"cmd": "download", "thread": FAMILY, "id": video, "index": 0}));
    rig.ok(json!({"cmd": "download_cancel", "thread": FAMILY, "id": video, "index": 0}));
    rig.ok(json!({"cmd": "disconnect"}));
    logs(&rig)
}
