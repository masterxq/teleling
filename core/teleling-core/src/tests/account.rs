// SPDX-License-Identifier: GPL-3.0-or-later
//! The own account and signing in without another application.

use super::*;

const SECRETS: [&str; 6] = ["hushhush-old", "hushhush-new", "hushhush-code", "hushhush-link", "hushhush@example.org", "hushhush-hint"];

/// New logins that signed out by themselves are not asked about any longer, one that is still there is.
fn ended_new_logins(rig: &mut Rig) {
    let count = |n: i64| move |e: &Value| e["ev"] == "session_unconfirmed" && e["count"] == n;
    let occasions = [json!({"cmd": "sessions_load"}), json!({"cmd": "app_active", "active": true}), json!({"cmd": "connect"})];
    for occasion in occasions {
        rig.take();
        for n in [1, 2] {
            rig.ok(json!({"cmd": "demo", "action": "new_session"}));
            rig.wait("new login", count(n));
        }
        rig.ok(json!({"cmd": "demo", "action": "new_sessions_gone"}));
        rig.ok(json!({"cmd": "demo", "action": "new_session"}));
        rig.wait("third login", count(3));
        if occasion["cmd"] == "connect" {
            rig.ok(json!({"cmd": "disconnect"}));
        }
        rig.ok(occasion);
        let left = rig.wait("only the one that is there", count(1));
        let all = rig.ok(json!({"cmd": "sessions_load"}));
        assert!(list(&all["sessions"]).iter().any(|s| s["id"] == left["id"]));
        rig.ok(json!({"cmd": "session_end", "id": left["id"]}));
        rig.wait("none", count(0));
    }
}

/// Every command of the own account except the end of it.
pub fn own_account(rig: &mut Rig) {
    // Devices
    let sessions = |rig: &mut Rig| list(&rig.ok(json!({"cmd": "sessions_load"}))["sessions"]).to_vec();
    let all = sessions(rig);
    assert_eq!(all.len(), 3);
    assert_eq!((&all[0]["current"], &all[0]["app"]), (&json!(true), &json!("Teleling")));
    assert_eq!((&all[1]["type"], &all[2]["type"]), (&json!("web"), &json!("phone")));
    assert!(int(&all[1]["login_ts"]) > 1_700_000_000_000);
    let r = rig.ok(json!({"cmd": "device_link", "url": "tg://login?token=demo"}));
    assert_eq!(r["session"]["device"], "Linked device");
    rig.event("sessions_changed");
    assert_eq!(sessions(rig).len(), 4);
    assert_eq!(rig.error(json!({"cmd": "device_link", "url": "tg://login?token=expired"})), "link_expired");
    for url in ["tg://login?token=other", "tg://login?token=", "https://t.me/tuxling_demo", ""] {
        assert_eq!(rig.error(json!({"cmd": "device_link", "url": url})), "invalid_link");
    }
    let end = &r["session"]["id"];
    rig.ok(json!({"cmd": "session_end", "id": end}));
    assert_eq!(sessions(rig).len(), 3);
    rig.take();
    rig.ok(json!({"cmd": "demo", "action": "new_session"}));
    let new = rig.wait("session_unconfirmed", |e| e["ev"] == "session_unconfirmed" && e["count"] == 1);
    assert_eq!((&new["device"], &new["location"]), (&json!("Strange device"), &json!("Hamburg, Germany")));
    assert_eq!(sessions(rig).iter().filter(|s| flag(&s["unconfirmed"])).count(), 1);
    rig.ok(json!({"cmd": "session_confirm", "id": new["id"]}));
    let done = rig.wait("session_unconfirmed", |e| e["ev"] == "session_unconfirmed");
    assert_eq!((&done["id"], &done["count"]), (&json!(""), &json!(0)));
    ended_new_logins(rig);
    rig.ok(json!({"cmd": "sessions_end_others"}));
    assert_eq!(sessions(rig).len(), 1);
    rig.ok(json!({"cmd": "sessions_ttl_set", "days": 90}));
    assert_eq!(rig.ok(json!({"cmd": "sessions_load"}))["ttl_days"], 90);
    assert_eq!(rig.error(json!({"cmd": "sessions_ttl_set", "days": 0})), "invalid_command");

    // Password
    let password = |rig: &mut Rig, cmd: Value| rig.ok(cmd)["password"].clone();
    let load = json!({"cmd": "password_load"});
    assert_eq!(password(rig, load.clone())["set"], false);
    let p = password(rig, json!({"cmd": "password_set", "new": "one", "hint": "number", "email": "a@example.org"}));
    // Only valid with the address.
    assert_eq!((&p["set"], &p["email_pending"], &p["code_length"]), (&json!(false), &json!("a***@example.org"), &json!(5)));
    password(rig, json!({"cmd": "password_email_resend"}));
    assert_eq!(rig.error(json!({"cmd": "password_email_code", "code": "1"})), "wrong_code");
    let p = password(rig, json!({"cmd": "password_email_code", "code": "12345"}));
    assert_eq!((&p["set"], &p["hint"], &p["has_email"], &p["email_pending"]), (&json!(true), &json!("number"), &json!(true), &json!("")));
    assert_eq!(rig.error(json!({"cmd": "password_set", "old": "x", "new": "two"})), "wrong_password");
    assert_eq!(password(rig, json!({"cmd": "password_set", "old": "one", "new": "two"}))["has_email"], true);
    assert_eq!(rig.error(json!({"cmd": "password_email_set", "password": "two", "email": "b"})), "invalid_email");
    let p = password(rig, json!({"cmd": "password_email_set", "password": "two", "email": "b@example.org"}));
    assert_eq!(p["email_pending"], "b***@example.org");
    assert_eq!(password(rig, json!({"cmd": "password_email_cancel"}))["email_pending"], "");
    assert_eq!(rig.ok(json!({"cmd": "password_recover"})), json!({"email": "a***@example.org", "code_length": 5}));
    assert_eq!(rig.error(json!({"cmd": "password_recover_code", "code": "1", "new": "three"})), "wrong_code");
    password(rig, json!({"cmd": "password_recover_code", "code": "12345", "new": "three"}));
    let r = rig.ok(json!({"cmd": "password_reset"}));
    assert_eq!(r["state"], "pending");
    assert_eq!(password(rig, load.clone())["reset_at"], r["at"]);
    rig.ok(json!({"cmd": "password_reset_cancel"}));
    assert_eq!(password(rig, load.clone())["reset_at"], 0);
    assert_eq!(password(rig, json!({"cmd": "password_set", "old": "three", "new": ""}))["set"], false);
    assert_eq!(rig.ok(json!({"cmd": "login_email_set", "email": "c@example.org"}))["email"], "c***@example.org");
    rig.ok(json!({"cmd": "login_email_resend"}));
    assert_eq!(rig.error(json!({"cmd": "login_email_code", "code": "1"})), "wrong_code");
    rig.ok(json!({"cmd": "login_email_code", "code": "12345"}));
    assert_eq!(password(rig, load)["login_email"], "c***@example.org");

    // Privacy
    let rules = rig.ok(json!({"cmd": "privacy_load"}))["rules"].clone();
    let keys: Vec<&str> = list(&rules).iter().map(|r| text(&r["key"])).collect();
    assert_eq!(keys, ["phone", "phone_lookup", "last_seen", "avatar", "bio", "forwards", "invites", "calls"]);
    assert_eq!(rules[0], json!({"key": "phone", "value": "nobody", "allow": ["1001", "1004"], "deny": []}));
    let r = rig.ok(json!({"cmd": "privacy_set", "key": "phone", "value": "contacts"}));
    assert_eq!(r["rule"], json!({"key": "phone", "value": "contacts", "allow": ["1001", "1004"], "deny": []}));
    let r = rig.ok(json!({"cmd": "privacy_set", "key": "phone", "deny": ["1003", format!("chat:{HIKERS}")]}));
    assert_eq!((&r["rule"]["value"], &r["rule"]["allow"]), (&json!("contacts"), &json!(["1001", "1004"])));
    assert_eq!(r["rule"]["deny"], json!(["1003", format!("chat:{HIKERS}")]));
    // The rule for Premium users has no counterpart in the interface and must survive.
    let sent = rig.requests.lock().unwrap().iter().rev().find(|r| kind(r) == "setUserPrivacySettingRules").unwrap().clone();
    assert!(list(&sent["rules"]["rules"]).iter().any(|r| kind(r) == "userPrivacySettingRuleAllowPremiumUsers"));
    assert_eq!(rig.error(json!({"cmd": "privacy_set", "key": "shoe_size", "value": "all"})), "invalid_command");
    rig.ok(json!({"cmd": "block", "user": "1003", "blocked": true}));
    let r = rig.ok(json!({"cmd": "blocked_load", "offset": 0, "limit": 10}));
    assert_eq!((&r["total"], &r["entries"][0]["user"], &r["entries"][0]["name"]), (&json!(1), &json!("1003"), &json!("Robert Klein")));
    rig.ok(json!({"cmd": "block", "user": "1003", "blocked": false}));
    assert_eq!(rig.ok(json!({"cmd": "blocked_load"}))["entries"], json!([]));
    // Channels and groups are named by their chat; the chat of a person means the person.
    for (thread, user) in [(NEWS, ""), ("1003", "1003")] {
        rig.ok(json!({"cmd": "block", "thread": thread, "blocked": true}));
        assert_eq!(rig.thread(thread)["blocked"], true);
        let entry = rig.ok(json!({"cmd": "blocked_load"}))["entries"][0].clone();
        assert_eq!((&entry["thread"], text(&entry["user"])), (&json!(thread), user));
        rig.ok(json!({"cmd": "block", "thread": entry["thread"], "blocked": false}));
        assert_eq!(rig.ok(json!({"cmd": "blocked_load"}))["total"], 0);
        assert_eq!(rig.thread(thread)["blocked"], false);
    }
    assert_eq!(rig.error(json!({"cmd": "block", "blocked": true})), "invalid_command");

    // Name, number, terms
    for (name, state) in [("free_name", "free"), ("taken", "taken"), ("miasommer", "taken"), ("x", "invalid"), ("@alexberg", "free")] {
        assert_eq!(rig.ok(json!({"cmd": "username_check", "username": name}))["state"], state, "{name}");
    }
    assert_eq!(rig.error(json!({"cmd": "username_set", "username": "taken"})), "username_taken");
    assert_eq!(rig.error(json!({"cmd": "username_set", "username": "1"})), "invalid_username");
    rig.ok(json!({"cmd": "username_set", "username": "free_name"}));
    assert_eq!(rig.query(json!({"q": "profile"}))["username"], "free_name");
    rig.ok(json!({"cmd": "username_set", "username": ""}));
    assert_eq!(rig.query(json!({"q": "profile"}))["username"], "");
    assert_eq!(rig.error(json!({"cmd": "profile_set", "first_name": " "})), "invalid_name");
    assert_eq!(rig.error(json!({"cmd": "phone_change", "phone": "+4915208"})), "phone_occupied");
    assert_eq!(rig.error(json!({"cmd": "phone_change", "phone": "1"})), "invalid_phone");
    let r = rig.ok(json!({"cmd": "phone_change", "phone": "+49 152 0001"}));
    assert_eq!((&r["code"]["phone"], &r["code"]["code_type"], &r["code"]["next_type"]), (&json!("+491520001"), &json!("sms"), &json!("call")));
    rig.ok(json!({"cmd": "phone_change_resend"}));
    assert_eq!(rig.error(json!({"cmd": "phone_change_code", "code": "1"})), "wrong_code");
    rig.ok(json!({"cmd": "phone_change_code", "code": "12345"}));
    rig.wait("number", |e| e["ev"] == "account_state" && e["number"] == "+491520001");
    assert_eq!(rig.query(json!({"q": "profile"}))["number"], "+491520001");
    let days = int(&rig.ok(json!({"cmd": "account_ttl_load"}))["days"]);
    assert_eq!(days, 540);
    rig.ok(json!({"cmd": "account_ttl_set", "days": 365}));
    assert_eq!(rig.ok(json!({"cmd": "account_ttl_load"}))["days"], 365);
    assert_eq!(rig.error(json!({"cmd": "account_ttl_set", "days": 5})), "invalid_command");
    rig.ok(json!({"cmd": "demo", "action": "terms"}));
    let terms = rig.event("terms");
    assert_eq!((&terms["min_age"], &terms["styles"][0]["style"]), (&json!(16), &json!("bold")));
    rig.ok(json!({"cmd": "terms_accept", "id": terms["id"]}));
    rig.ok(json!({"cmd": "demo", "action": "service_notice", "text": "Maintenance"}));
    assert_eq!(rig.event("service_notice")["body"], "Maintenance");
    // Such a link is never followed.
    let r = rig.ok(json!({"cmd": "link_resolve", "url": "tg://login?token=demo"}));
    assert_eq!((&r["type"], &r["url"]), (&json!("login"), &json!("")));
}

#[test]
fn the_own_account() {
    own_account(&mut connected());
}

#[test]
fn settings_need_an_account_and_a_connection() {
    let mut rig = start(r#"{"state":"unregistered"}"#);
    assert_eq!(rig.error(json!({"cmd": "sessions_load"})), "not_registered");
    assert_eq!(rig.error(json!({"cmd": "account_delete"})), "not_registered");
    assert_eq!(rig.error(json!({"cmd": "auth_delete_account"})), "not_supported");
    assert_eq!(rig.error(json!({"cmd": "auth_recover"})), "not_supported");
    assert_eq!(rig.error(json!({"cmd": "auth_email_reset"})), "not_supported");
    let mut rig = start("");
    assert_eq!(rig.error(json!({"cmd": "auth_delete_account"})), "not_supported");
    let begun = Instant::now();
    assert_eq!(rig.error(json!({"cmd": "sessions_load"})), "offline");
    assert_eq!(rig.error(json!({"cmd": "account_delete"})), "offline");
    assert!(begun.elapsed() < Duration::from_secs(1));
}

#[test]
fn deleting_the_account() {
    let mut rig = start(r#"{"password": true}"#);
    rig.ok(json!({"cmd": "connect"}));
    rig.event("queue_empty");
    assert_eq!(rig.error(json!({"cmd": "account_delete"})), "password_required");
    assert_eq!(rig.error(json!({"cmd": "account_delete", "password": "x"})), "wrong_password");
    rig.ok(json!({"cmd": "account_delete", "password": "demo"}));
    let account = rig.wait("account", |e| e["ev"] == "account_state" && e["state"] == "unregistered");
    assert_eq!(account["reason"], "deleted");
    // A failed attempt does not change how a later end is reported.
    let mut rig = start(r#"{"password": true}"#);
    rig.ok(json!({"cmd": "connect"}));
    rig.event("queue_empty");
    assert_eq!(rig.error(json!({"cmd": "account_delete", "password": "x"})), "wrong_password");
    rig.ok(json!({"cmd": "demo", "action": "session_ended"}));
    let account = rig.wait("account", |e| e["ev"] == "account_state" && e["state"] == "unregistered");
    assert_eq!(account["reason"], "session_ended");
}

/// Signs in up to the step after the code.
fn after_code(phone: &str, step: &str) -> (Rig, Value) {
    let mut rig = start(r#"{"state":"unregistered"}"#);
    rig.ok(json!({"cmd": "auth_phone", "phone": phone}));
    rig.ok(json!({"cmd": "auth_code", "code": "12345"}));
    let auth = rig.wait(step, |e| e["ev"] == "auth" && e["step"] == step);
    (rig, auth)
}

pub fn lost_access() -> Vec<Rig> {
    // By e-mail
    let (mut rig, auth) = after_code("+491512", "password");
    assert_eq!((&auth["has_recovery"], &auth["recovery_sent"], &auth["email"]), (&json!(true), &json!(false), &json!("")));
    rig.ok(json!({"cmd": "auth_recover"}));
    let auth = rig.wait("password", |e| e["step"] == "password");
    assert_eq!((&auth["recovery_sent"], &auth["email"]), (&json!(true), &json!("a***@example.org")));
    assert_eq!(rig.error(json!({"cmd": "auth_recover_code", "code": "1", "new": "new"})), "wrong_code");
    rig.ok(json!({"cmd": "auth_recover_code", "code": "12345", "new": "new", "hint": ""}));
    rig.wait("registered", |e| e["state"] == "registered");
    // Without one
    let (mut other, auth) = after_code("+491515", "password");
    assert_eq!(auth["has_recovery"], false);
    assert_eq!(other.error(json!({"cmd": "auth_recover"})), "not_supported");
    other.ok(json!({"cmd": "auth_delete_account"}));
    let account = other.wait("deleted", |e| e["ev"] == "account_state" && e["reason"] != Value::Null);
    assert_eq!((&account["state"], &account["reason"]), (&json!("unregistered"), &json!("deleted")));
    other.wait("phone", |e| e["step"] == "phone");
    // The address of the sign-in
    let mut third = start(r#"{"state":"unregistered"}"#);
    third.ok(json!({"cmd": "auth_phone", "phone": "+491514"}));
    third.ok(json!({"cmd": "auth_email", "email": "a@example.org"}));
    let auth = third.wait("email_code", |e| e["step"] == "email_code");
    assert_eq!((&auth["email_reset"], &auth["email_reset_in"]), (&json!("available"), &json!(604_800)));
    third.ok(json!({"cmd": "auth_email_reset"}));
    assert_eq!(third.wait("email_code", |e| e["step"] == "email_code")["email_reset"], "pending");
    assert_eq!(third.error(json!({"cmd": "auth_email_reset"})), "rate_limited");
    vec![rig, other, third]
}

#[test]
fn signing_in_without_password_or_address() {
    lost_access();
}

#[test]
fn signing_up() {
    let (mut rig, auth) = after_code("+491513", "register");
    assert_eq!((&auth["min_age"], &auth["terms_styles"][0]["style"]), (&json!(16), &json!("bold")));
    assert_eq!(rig.error(json!({"cmd": "auth_register", "first_name": " "})), "invalid_name");
    rig.ok(json!({"cmd": "auth_register", "first_name": "Kim", "silent": true}));
    let requests = rig.requests.lock().unwrap().clone();
    assert_eq!(requests.iter().rev().find(|r| kind(r) == "registerUser").unwrap()["disable_notification"], true);
    rig.wait("registered", |e| e["state"] == "registered");
}

struct Lines(Arc<Mutex<Vec<String>>>);

impl crate::LogWriter for Lines {
    fn write(&self, _level: u8, target: &str, message: &str) {
        self.0.lock().unwrap().push(format!("{target}: {message}"));
    }
}

/// Endpoint and keys of a push service.
const PUSH: [&str; 3] = [
    "https://hushpush.example.org/wpush",
    "BAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8gISIjJCUmJygpKissLS4vMDEyMzQ1Njc4OTo7PD0-P0A",
    "AAECAwQFBgcICQoLDA0ODw",
];

/// Neither the log at its most talkative nor an error may contain what was typed or scanned.
#[test]
fn nothing_secret_in_log_and_errors() {
    let lines = Arc::new(Mutex::new(Vec::new()));
    crate::init_logging_with(Box::new(Lines(lines.clone())), "trace");
    let [old, new, code, link, email, hint] = SECRETS;
    let link = format!("tg://login?token={link}");
    let mut errors = Vec::new();
    let mut run = |rig: &mut Rig, cmd: Value| {
        let mut r = rig.result(cmd);
        errors.push(r["error"].take().to_string());
        errors.extend(rig.settle(5).iter().filter(|e| e["ev"] == "error").map(Value::to_string));
    };
    let mut rig = start(r#"{"state":"unregistered"}"#);
    run(&mut rig, json!({"cmd": "auth_phone", "phone": "+491514"}));
    run(&mut rig, json!({"cmd": "auth_email", "email": "hushhush@"}));
    run(&mut rig, json!({"cmd": "auth_email", "email": email}));
    run(&mut rig, json!({"cmd": "auth_code", "code": code}));
    run(&mut rig, json!({"cmd": "auth_phone", "phone": "+491512"}));
    run(&mut rig, json!({"cmd": "auth_code", "code": code}));
    run(&mut rig, json!({"cmd": "auth_code", "code": "12345"}));
    run(&mut rig, json!({"cmd": "auth_password", "password": old}));
    run(&mut rig, json!({"cmd": "auth_recover_code", "code": code, "new": new, "hint": hint}));
    let mut rig = connected();
    for cmd in [
        json!({"cmd": "device_link", "url": link}),
        json!({"cmd": "device_link", "url": SECRETS[3]}),
        json!({"cmd": "link_resolve", "url": link}),
        json!({"cmd": "link_join", "url": link}),
        json!({"cmd": "password_set", "old": old, "new": new, "hint": hint, "email": email}),
        json!({"cmd": "password_set", "old": "", "new": new, "hint": hint, "email": email}),
        json!({"cmd": "password_email_code", "code": code}),
        json!({"cmd": "password_email_set", "password": old, "email": email}),
        json!({"cmd": "password_recover_code", "code": code, "new": new, "hint": hint}),
        json!({"cmd": "login_email_set", "email": email}),
        json!({"cmd": "login_email_code", "code": code}),
        json!({"cmd": "phone_change", "phone": "+491520001"}),
        json!({"cmd": "phone_change_code", "code": code}),
        json!({"cmd": "button_press", "thread": "1050", "id": 1 << 20, "row": 0, "column": 1}),
        json!({"cmd": "button_press", "thread": "1050", "id": 1 << 20, "row": 1, "column": 1}),
        json!({"cmd": "push_set", "endpoint": PUSH[0], "p256dh": PUSH[1], "auth": PUSH[2]}),
        json!({"cmd": "keepalive"}),
        json!({"cmd": "push_set", "endpoint": format!("{},", PUSH[0]), "p256dh": PUSH[1], "auth": PUSH[2]}),
        json!({"cmd": "account_delete", "password": old}),
    ] {
        run(&mut rig, cmd);
    }
    // What buttons send ("alert", "silence" as TDLib writes them) and what the bot answers.
    let of_bots = ["YWxlcnQ=", "c2lsZW5jZQ==", "You have three notes"];
    let lines = lines.lock().unwrap();
    assert!(lines.iter().any(|l| l.contains("cmd=password_set")), "the log was not captured");
    for secret in SECRETS.into_iter().chain(of_bots).chain(PUSH) {
        assert!(!errors.iter().any(|e| e.contains(secret)), "{secret} in an error");
        assert!(!lines.iter().any(|l| l.contains(secret)), "{secret} in the log");
    }
}
