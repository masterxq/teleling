// SPDX-License-Identifier: GPL-3.0-or-later
//! The own account of the demo mode: devices, password, privacy, name and number.

use std::collections::BTreeMap;

use serde_json::{json, Value};

use super::world::{formatted, now, text_content, user_sender, usernames, ME};
use super::{fail, ok, Answer, Server, CODE, PASSWORD};
use crate::json::{flag, int, kind, set, text};

/// Requests answered here, all by the server.
pub const REQUESTS: &[&str] = &[
    "getActiveSessions", "terminateSession", "terminateAllOtherSessions", "confirmSession", "setInactiveSessionTtl",
    "confirmQrCodeAuthentication", "getPasswordState", "setPassword", "setRecoveryEmailAddress",
    "checkRecoveryEmailAddressCode", "resendRecoveryEmailAddressCode", "cancelRecoveryEmailAddressVerification",
    "requestPasswordRecovery", "recoverPassword", "resetPassword", "cancelPasswordReset", "setLoginEmailAddress",
    "resendLoginEmailAddressCode", "checkLoginEmailAddressCode", "getUserPrivacySettingRules",
    "setUserPrivacySettingRules", "getBlockedMessageSenders", "checkChatUsername", "setUsername", "sendPhoneNumberCode",
    "resendPhoneNumberCode", "checkPhoneNumberCode", "getAccountTtl", "setAccountTtl", "deleteAccount",
    "acceptTermsOfService",
];

const TAKEN: &str = "taken";

pub struct Account {
    sessions: Vec<Value>,
    /// The ones TDLib asks about; like there, one stays when its session signs out by itself.
    new_logins: Vec<Value>,
    session_ttl: i64,
    password: String,
    hint: String,
    email: String,
    /// Waits for its code, and with it perhaps a new password and hint.
    new_email: String,
    new_password: Option<(String, String)>,
    login_email: String,
    new_login_email: String,
    reset_at: i64,
    privacy: BTreeMap<String, Value>,
    ttl: i64,
    new_phone: String,
}

fn session(id: i64, app: &str, device_type: &str, device: &str, system: &str, active: i64) -> Value {
    json!({"@type": "session", "id": id.to_string(), "is_current": id == 1, "is_password_pending": false,
        "is_unconfirmed": false, "can_accept_secret_chats": false, "can_accept_calls": false,
        "device_type": {"@type": format!("sessionDeviceType{device_type}")}, "api_id": 1, "application_name": app,
        "application_version": "1.0", "is_official_application": false, "device_model": device, "platform": system,
        "system_version": "", "log_in_date": now() - 900_000, "last_active_date": now() - active,
        "ip_address": "192.0.2.17", "location": "Hamburg, Germany"})
}

pub fn email_pattern(email: &str) -> String {
    match email.split_once('@') {
        Some((name, host)) => format!("{}***@{host}", name.chars().next().unwrap_or('*')),
        None => String::new(),
    }
}

fn is_email(email: &str) -> bool {
    email.split_once('@').is_some_and(|(name, host)| !name.is_empty() && host.contains('.'))
}

fn code_info(email: &str) -> Value {
    json!({"@type": "emailAddressAuthenticationCodeInfo", "email_address_pattern": email_pattern(email), "length": 5})
}

fn rule(name: &str) -> Value {
    json!({"@type": format!("userPrivacySettingRule{name}")})
}

impl Account {
    pub fn new(with_password: bool) -> Self {
        let set = |v: &str| if with_password { v.to_owned() } else { String::new() };
        let mut phone = vec![json!({"@type": "userPrivacySettingRuleAllowUsers", "user_ids": [1001, 1004]})];
        phone.extend([rule("AllowPremiumUsers"), rule("RestrictAll")]);
        let rules = |rules: Vec<Value>| json!({"@type": "userPrivacySettingRules", "rules": rules});
        Self {
            sessions: vec![
                session(2, "Website", "Firefox", "Firefox 140", "Linux", 7200),
                session(1, "Teleling", "Linux", "This device", "Linux", 0),
                session(3, "Other client", "Android", "Old phone", "Android", 1_200_000),
            ],
            new_logins: Vec::new(),
            session_ttl: 180,
            password: set(PASSWORD),
            hint: set("Name of this mode"),
            email: set("alex@example.org"),
            new_email: String::new(),
            new_password: None,
            login_email: String::new(),
            new_login_email: String::new(),
            reset_at: 0,
            privacy: BTreeMap::from([("userPrivacySettingShowPhoneNumber".to_owned(), rules(phone))]),
            ttl: 540,
            new_phone: String::new(),
        }
    }

    fn password_state(&self) -> Value {
        let mut state = json!({"@type": "passwordState", "has_password": !self.password.is_empty(),
            "password_hint": self.hint, "has_recovery_email_address": !self.email.is_empty(), "has_passport_data": false,
            "login_email_address_pattern": email_pattern(&self.login_email), "pending_reset_date": self.reset_at});
        if !self.new_email.is_empty() {
            set(&mut state, "recovery_email_address_code_info", code_info(&self.new_email));
        }
        state
    }

    fn set_password(&mut self, new: &str, hint: &str) {
        self.password = new.to_owned();
        self.hint = if new.is_empty() { String::new() } else { hint.to_owned() };
        self.reset_at = 0;
        if new.is_empty() {
            self.email.clear();
            self.new_email.clear();
        }
    }

    /// TDLib forgets it before it asks the server.
    fn forget_new_login(&mut self, id: i64) {
        self.new_logins.retain(|s| int(&s["id"]) != id);
    }
}

impl Server {
    /// The requests in `REQUESTS`.
    pub fn perform_account(&mut self, r: &Value) -> Answer {
        let id = int(&r["session_id"]);
        let a = &mut self.account;
        match kind(r) {
            "getActiveSessions" => {
                return Ok(json!({"@type": "sessions", "sessions": a.sessions, "inactive_session_ttl_days": a.session_ttl}));
            }
            "terminateSession" => {
                let before = a.sessions.len();
                a.sessions.retain(|s| int(&s["id"]) != id || flag(&s["is_current"]));
                a.forget_new_login(id);
                let ended = a.sessions.len() < before;
                self.show_unconfirmed();
                if !ended {
                    return fail(400, "HASH_INVALID");
                }
            }
            "terminateAllOtherSessions" => {
                a.sessions.retain(|s| flag(&s["is_current"]));
                a.new_logins.clear();
                self.show_unconfirmed();
            }
            "confirmSession" => {
                for s in a.sessions.iter_mut().filter(|s| int(&s["id"]) == id) {
                    s["is_unconfirmed"] = json!(false);
                }
                a.forget_new_login(id);
                self.show_unconfirmed();
            }
            "setInactiveSessionTtl" => a.session_ttl = int(&r["inactive_session_ttl_days"]),
            "confirmQrCodeAuthentication" => {
                return match text(&r["link"]).rsplit('=').next().unwrap_or_default() {
                    "demo" => {
                        let new = session(4, "New client", "Windows", "Linked device", "Windows", 0);
                        a.sessions.retain(|s| int(&s["id"]) != 4);
                        a.sessions.push(new.clone());
                        Ok(new)
                    }
                    "expired" => fail(400, "AUTH_TOKEN_EXPIRED"),
                    _ => fail(400, "AUTH_TOKEN_INVALID"),
                };
            }

            "getPasswordState" => return Ok(a.password_state()),
            "setPassword" => {
                if text(&r["old_password"]) != a.password {
                    return fail(400, "PASSWORD_HASH_INVALID");
                }
                let email = text(&r["new_recovery_email_address"]);
                let change_email = flag(&r["set_recovery_email_address"]);
                if change_email && !email.is_empty() && !is_email(email) {
                    return fail(400, "EMAIL_INVALID");
                }
                let (new, hint) = (text(&r["new_password"]), text(&r["new_hint"]));
                if new.is_empty() || !change_email || email.is_empty() {
                    a.set_password(new, hint);
                    if change_email {
                        a.email.clear();
                    }
                } else {
                    // Nothing changes before the address is confirmed.
                    a.new_email = email.to_owned();
                    a.new_password = Some((new.to_owned(), hint.to_owned()));
                }
                return Ok(a.password_state());
            }
            "setRecoveryEmailAddress" => {
                if a.password.is_empty() || text(&r["password"]) != a.password {
                    return fail(400, "PASSWORD_HASH_INVALID");
                }
                if !is_email(text(&r["new_recovery_email_address"])) {
                    return fail(400, "EMAIL_INVALID");
                }
                a.new_email = text(&r["new_recovery_email_address"]).to_owned();
                return Ok(a.password_state());
            }
            "checkRecoveryEmailAddressCode" => {
                if a.new_email.is_empty() {
                    return fail(400, "EMAIL_HASH_EXPIRED");
                }
                if text(&r["code"]) != CODE {
                    return fail(400, "CODE_INVALID");
                }
                if let Some((new, hint)) = a.new_password.take() {
                    a.set_password(&new, &hint);
                }
                a.email = std::mem::take(&mut a.new_email);
                return Ok(a.password_state());
            }
            "resendRecoveryEmailAddressCode" if a.new_email.is_empty() => return fail(400, "EMAIL_HASH_EXPIRED"),
            "resendRecoveryEmailAddressCode" => return Ok(a.password_state()),
            "cancelRecoveryEmailAddressVerification" => {
                a.new_email.clear();
                a.new_password = None;
                return Ok(a.password_state());
            }
            "requestPasswordRecovery" if a.email.is_empty() => return fail(400, "PASSWORD_RECOVERY_NA"),
            "requestPasswordRecovery" => return Ok(code_info(&a.email)),
            "recoverPassword" if text(&r["recovery_code"]) != CODE => return fail(400, "CODE_INVALID"),
            "recoverPassword" => {
                a.set_password(text(&r["new_password"]), text(&r["new_hint"]));
                return Ok(a.password_state());
            }
            "resetPassword" => {
                if a.reset_at == 0 {
                    a.reset_at = now() + 7 * 86_400;
                }
                return Ok(json!({"@type": "resetPasswordResultPending", "pending_reset_date": a.reset_at}));
            }
            "cancelPasswordReset" => a.reset_at = 0,
            "setLoginEmailAddress" => {
                if !is_email(text(&r["new_login_email_address"])) {
                    return fail(400, "EMAIL_INVALID");
                }
                a.new_login_email = text(&r["new_login_email_address"]).to_owned();
                return Ok(code_info(&a.new_login_email));
            }
            "resendLoginEmailAddressCode" => return Ok(code_info(&a.new_login_email)),
            "checkLoginEmailAddressCode" => {
                if text(&r["code"]["code"]) != CODE || a.new_login_email.is_empty() {
                    return fail(400, "EMAIL_CODE_INVALID");
                }
                a.login_email = std::mem::take(&mut a.new_login_email);
            }

            "getUserPrivacySettingRules" => {
                let everybody = || json!({"@type": "userPrivacySettingRules", "rules": [rule("AllowAll")]});
                return Ok(a.privacy.get(kind(&r["setting"])).cloned().unwrap_or_else(everybody));
            }
            "setUserPrivacySettingRules" => {
                a.privacy.insert(kind(&r["setting"]).to_owned(), r["rules"].clone());
            }
            "getBlockedMessageSenders" => {
                let blocked = self.w.chats.values().filter(|c| c.raw["block_list"].is_object());
                let all: Vec<Value> = blocked.map(|c| match int(&c.raw["id"]) {
                    id if id > 0 => user_sender(id),
                    id => json!({"@type": "messageSenderChat", "chat_id": id}),
                }).collect();
                let page: Vec<&Value> = all.iter().skip(int(&r["offset"]) as usize).take(int(&r["limit"]) as usize).collect();
                return Ok(json!({"@type": "messageSenders", "total_count": all.len(), "senders": page}));
            }

            "checkChatUsername" => {
                let name = text(&r["username"]);
                let result = match self.w.named(name) {
                    _ if !valid(name) => "UsernameInvalid",
                    _ if name == TAKEN => "UsernameOccupied",
                    Some(id) if id != ME => "UsernameOccupied",
                    _ => "Ok",
                };
                return Ok(json!({"@type": format!("checkChatUsernameResult{result}")}));
            }
            "setUsername" => {
                let name = text(&r["username"]);
                if !name.is_empty() && !valid(name) {
                    return fail(400, "USERNAME_INVALID");
                }
                if name == TAKEN || !name.is_empty() && self.w.named(name).is_some_and(|id| id != ME) {
                    return fail(400, "USERNAME_OCCUPIED");
                }
                self.change_me(|me| set(me, "usernames", usernames(name)));
            }
            "sendPhoneNumberCode" => {
                let phone = text(&r["phone_number"]).trim_start_matches('+').to_owned();
                match phone.chars().last() {
                    Some('8') => return fail(400, "PHONE_NUMBER_OCCUPIED"),
                    Some('9') => return fail(400, "PHONE_NUMBER_INVALID"),
                    _ => a.new_phone = phone,
                }
                return Ok(self.phone_code_info());
            }
            "resendPhoneNumberCode" if a.new_phone.is_empty() => return fail(400, "PHONE_CODE_EXPIRED"),
            "resendPhoneNumberCode" => return Ok(self.phone_code_info()),
            "checkPhoneNumberCode" => {
                if text(&r["code"]) != CODE || a.new_phone.is_empty() {
                    return fail(400, "PHONE_CODE_INVALID");
                }
                let phone = std::mem::take(&mut a.new_phone);
                self.change_me(|me| me["phone_number"] = json!(phone));
            }
            "getAccountTtl" => return Ok(json!({"@type": "accountTtl", "days": a.ttl})),
            "setAccountTtl" => a.ttl = int(&r["ttl"]["days"]),
            "deleteAccount" => {
                if text(&r["password"]) != a.password {
                    return fail(400, "PASSWORD_HASH_INVALID");
                }
                self.log_out_soon();
            }
            // "acceptTermsOfService"
            _ => {}
        }
        Ok(ok())
    }

    /// Demo and Telegram end the instance a little after the account is deleted.
    pub fn log_out_soon(&mut self) {
        self.after(self.options.delay, Self::log_out);
    }

    fn phone_code_info(&self) -> Value {
        json!({"@type": "authenticationCodeInfo", "phone_number": self.account.new_phone, "timeout": 30,
            "type": {"@type": "authenticationCodeTypeSms", "length": 5},
            "next_type": {"@type": "authenticationCodeTypeCall", "length": 5}})
    }

    fn show_unconfirmed(&self) {
        let count = self.account.new_logins.len();
        let mut update = json!({"@type": "updateUnconfirmedSession", "unconfirmed_session_count": count});
        if let Some(s) = self.account.new_logins.first() {
            update["session"] = json!({"@type": "unconfirmedSession", "date": s["log_in_date"], "location": s["location"],
                "type": {"@type": "sessionTypeDevice", "session_id": s["id"]}, "device_model": s["device_model"]});
        }
        self.emit(update);
    }

    /// Demo action `new_session`.
    pub fn new_session(&mut self) {
        // Never one that was there before.
        let known = self.account.sessions.iter().chain(&self.account.new_logins);
        let id = 1 + known.map(|s| int(&s["id"])).fold(10, i64::max);
        let mut new = session(id, "Unknown client", "Windows", "Strange device", "Windows", 0);
        new["is_unconfirmed"] = json!(true);
        new["log_in_date"] = json!(now());
        self.account.new_logins.push(new.clone());
        self.account.sessions.push(new);
        self.show_unconfirmed();
    }

    /// Demo action `new_sessions_gone`: they sign out by themselves, which nobody is told.
    pub fn new_sessions_gone(&mut self) {
        self.account.sessions.retain(|s| !flag(&s["is_unconfirmed"]));
    }

    /// Demo action `terms`.
    pub fn new_terms(&self) {
        self.emit(json!({"@type": "updateTermsOfService", "terms_of_service_id": "demo-terms",
            "terms_of_service": terms("New terms: keep being kind.")}));
    }

    /// Demo action `service_notice`.
    pub fn service_notice(&self, message: &str) {
        self.emit(json!({"@type": "updateServiceNotification", "type": "DEMO", "content": text_content(formatted(message))}));
    }
}

pub fn terms(body: &str) -> Value {
    json!({"@type": "termsOfService", "text": super::world::marked(body, "kind", json!({"@type": "textEntityTypeBold"})),
        "min_user_age": 16, "show_popup": true})
}

fn valid(username: &str) -> bool {
    let fits = username.chars().all(|c| c.is_ascii_alphanumeric() || c == '_');
    fits && username.len() >= 5 && username.starts_with(|c: char| c.is_ascii_alphabetic())
}
