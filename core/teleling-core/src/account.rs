// SPDX-License-Identifier: GPL-3.0-or-later
//! The own account: devices, password, privacy, name and number (docs/interface.md, "Own account").
//! Nothing of it is kept; passwords, codes and links must not get into the log or into errors.

use std::rc::Rc;

use anyhow::{anyhow, bail, Result};
use serde_json::{json, Value};
use tracing::debug;

use crate::commands::simple;
use crate::core::{td_message, Core};
use crate::json::{flag, int, kind, list, ms, text};
use crate::mirror::{Effect, Mirror};
use crate::session;

pub const COMMANDS: &[&str] = &[
    "sessions_load", "session_end", "sessions_end_others", "session_confirm", "sessions_ttl_set", "device_link",
    "password_load", "password_set", "password_email_set", "password_email_code", "password_email_resend",
    "password_email_cancel", "password_recover", "password_recover_code", "password_reset", "password_reset_cancel",
    "login_email_set", "login_email_code", "login_email_resend", "privacy_load", "privacy_set", "blocked_load",
    "username_check", "username_set", "phone_change", "phone_change_code", "phone_change_resend", "account_ttl_load",
    "account_ttl_set", "account_delete", "terms_accept",
];

const LOGIN_LINK: &str = "tg://login?token=";

/// Names of the interface and of TDLib.
const PRIVACY: [(&str, &str); 8] = [
    ("phone", "userPrivacySettingShowPhoneNumber"),
    ("phone_lookup", "userPrivacySettingAllowFindingByPhoneNumber"),
    ("last_seen", "userPrivacySettingShowStatus"),
    ("avatar", "userPrivacySettingShowProfilePhoto"),
    ("bio", "userPrivacySettingShowBio"),
    ("forwards", "userPrivacySettingShowLinkInForwardedMessages"),
    ("invites", "userPrivacySettingAllowChatInvites"),
    ("calls", "userPrivacySettingAllowCalls"),
];

pub async fn dispatch(core: &Rc<Core>, name: &str, cmd: &Value) -> Result<Value> {
    let field = |name: &str| text(&cmd[name]);
    let trimmed = |name: &str| text(&cmd[name]).trim();
    match name {
        "sessions_load" => {
            let answer = core.request(json!({"@type": "getActiveSessions"})).await?;
            if !holds(&answer, &core.new_login.borrow()) {
                spawn_check_new_login(core);
            }
            let mut sessions: Vec<Value> = list(&answer["sessions"]).iter().map(session_json).collect();
            sessions.sort_by_key(|s| (!flag(&s["current"]), -int(&s["active_ts"])));
            Ok(json!({"sessions": sessions, "ttl_days": int(&answer["inactive_session_ttl_days"])}))
        }
        "session_end" => {
            sessions_changed(core, json!({"@type": "terminateSession", "session_id": field("id")})).await
        }
        "sessions_end_others" => sessions_changed(core, json!({"@type": "terminateAllOtherSessions"})).await,
        "session_confirm" => sessions_changed(core, json!({"@type": "confirmSession", "session_id": field("id")})).await,
        "sessions_ttl_set" => {
            let days = days(cmd, 1, 366)?;
            simple(core, json!({"@type": "setInactiveSessionTtl", "inactive_session_ttl_days": days})).await
        }
        "device_link" => {
            let link = trimmed("url");
            if link.strip_prefix(LOGIN_LINK).is_none_or(str::is_empty) {
                bail!("invalid_link");
            }
            let session = core.request(json!({"@type": "confirmQrCodeAuthentication", "link": link})).await?;
            core.emit("sessions_changed", json!({}));
            Ok(json!({"session": session_json(&session)}))
        }

        "password_load" => password(core, json!({"@type": "getPasswordState"})).await,
        "password_set" => {
            password(core, json!({"@type": "setPassword", "old_password": field("old"), "new_password": field("new"),
                "new_hint": field("hint"), "set_recovery_email_address": cmd["email"].is_string(),
                "new_recovery_email_address": trimmed("email")})).await
        }
        "password_email_set" => {
            password(core, json!({"@type": "setRecoveryEmailAddress", "password": field("password"),
                "new_recovery_email_address": trimmed("email")})).await
        }
        "password_email_code" => {
            password(core, json!({"@type": "checkRecoveryEmailAddressCode", "code": trimmed("code")})).await
        }
        "password_email_resend" => password(core, json!({"@type": "resendRecoveryEmailAddressCode"})).await,
        "password_email_cancel" => password(core, json!({"@type": "cancelRecoveryEmailAddressVerification"})).await,
        "password_recover" => email_code(core, json!({"@type": "requestPasswordRecovery"})).await,
        "password_recover_code" => {
            password(core, json!({"@type": "recoverPassword", "recovery_code": trimmed("code"), "new_password": field("new"),
                "new_hint": field("hint")})).await
        }
        "password_reset" => {
            let r = core.request(json!({"@type": "resetPassword"})).await?;
            Ok(match kind(&r) {
                "resetPasswordResultOk" => json!({"state": "done", "at": 0}),
                "resetPasswordResultPending" => json!({"state": "pending", "at": ms(&r["pending_reset_date"])}),
                _ => json!({"state": "declined", "at": ms(&r["retry_date"])}),
            })
        }
        "password_reset_cancel" => simple(core, json!({"@type": "cancelPasswordReset"})).await,
        "login_email_set" => {
            email_code(core, json!({"@type": "setLoginEmailAddress", "new_login_email_address": trimmed("email")})).await
        }
        "login_email_resend" => email_code(core, json!({"@type": "resendLoginEmailAddressCode"})).await,
        "login_email_code" => {
            let code = json!({"@type": "emailAddressAuthenticationCode", "code": trimmed("code")});
            simple(core, json!({"@type": "checkLoginEmailAddressCode", "code": code})).await
        }

        "privacy_load" => {
            let mut loading = Vec::new();
            for (key, _) in PRIVACY {
                let core = core.clone();
                loading.push(tokio::task::spawn_local(async move { privacy_rules(&core, key).await }));
            }
            let mut rules = Vec::new();
            for ((key, _), answer) in PRIVACY.into_iter().zip(loading) {
                rules.push(privacy_json(key, &answer.await??));
            }
            Ok(json!({"rules": rules}))
        }
        "privacy_set" => privacy_set(core, cmd).await,
        "blocked_load" => {
            let limit = if int(&cmd["limit"]) <= 0 { 100 } else { int(&cmd["limit"]).min(100) };
            let answer = core.request(json!({"@type": "getBlockedMessageSenders", "block_list": {"@type": "blockListMain"},
                "offset": int(&cmd["offset"]).max(0), "limit": limit})).await?;
            let mirror = core.mirror();
            let entries: Vec<Value> = list(&answer["senders"]).iter().map(|s| blocked_json(&mirror, s)).collect();
            Ok(json!({"entries": entries, "total": int(&answer["total_count"])}))
        }

        "username_check" => username_check(core, username(cmd)).await,
        "username_set" => match simple(core, json!({"@type": "setUsername", "username": username(cmd)})).await {
            Err(e) if td_message(&e) == "USERNAME_INVALID" => bail!("invalid_username"),
            Err(e) if td_message(&e) == "USERNAME_NOT_MODIFIED" => Ok(json!({})),
            other => other,
        },
        "phone_change" => {
            code(core, json!({"@type": "sendPhoneNumberCode", "phone_number": session::phone_number(cmd)?,
                "settings": session::phone_settings(), "type": {"@type": "phoneNumberCodeTypeChange"}})).await
        }
        "phone_change_resend" => {
            let reason = json!({"@type": "resendCodeReasonUserRequest"});
            code(core, json!({"@type": "resendPhoneNumberCode", "reason": reason})).await
        }
        "phone_change_code" => {
            core.request(json!({"@type": "checkPhoneNumberCode", "code": trimmed("code")})).await?;
            session::show_account(core).await;
            Ok(json!({}))
        }
        "account_ttl_load" => {
            Ok(json!({"days": int(&core.request(json!({"@type": "getAccountTtl"})).await?["days"])}))
        }
        "account_ttl_set" => {
            let ttl = json!({"@type": "accountTtl", "days": days(cmd, 30, 730)?});
            simple(core, json!({"@type": "setAccountTtl", "ttl": ttl})).await?;
            Ok(json!({"days": int(&cmd["days"])}))
        }
        "account_delete" => {
            if field("password").is_empty()
                && flag(&core.request(json!({"@type": "getPasswordState"})).await?["has_password"])
            {
                bail!("password_required");
            }
            session::delete_account(core, "", field("password")).await
        }
        "terms_accept" => simple(core, json!({"@type": "acceptTermsOfService", "terms_of_service_id": field("id")})).await,
        _ => bail!("unknown_command: {name}"),
    }
}

fn days(cmd: &Value, least: i64, most: i64) -> Result<i64> {
    match int(&cmd["days"]) {
        days if (least..=most).contains(&days) => Ok(days),
        _ => bail!("invalid_command: days out of range"),
    }
}

fn username(cmd: &Value) -> &str {
    text(&cmd["username"]).trim().trim_start_matches('@')
}

// -------------------------------------------------------------------------------------------------------- devices

async fn sessions_changed(core: &Rc<Core>, request: Value) -> Result<Value> {
    core.request(request).await?;
    core.emit("sessions_changed", json!({}));
    Ok(json!({}))
}

fn session_json(s: &Value) -> Value {
    let device = match kind(&s["device_type"]).trim_start_matches("sessionDeviceType") {
        "Android" | "Iphone" => "phone",
        "Ipad" => "tablet",
        "Apple" | "Linux" | "Mac" | "Ubuntu" | "Windows" => "desktop",
        "Brave" | "Chrome" | "Edge" | "Firefox" | "Opera" | "Safari" | "Vivaldi" => "web",
        _ => "other",
    };
    json!({"id": int(&s["id"]).to_string(), "current": flag(&s["is_current"]), "unconfirmed": flag(&s["is_unconfirmed"]),
        "password_pending": flag(&s["is_password_pending"]), "app": text(&s["application_name"]),
        "app_version": text(&s["application_version"]), "official": flag(&s["is_official_application"]),
        "device": text(&s["device_model"]), "platform": text(&s["platform"]), "system": text(&s["system_version"]),
        "type": device, "login_ts": ms(&s["log_in_date"]), "active_ts": ms(&s["last_active_date"]),
        "ip": text(&s["ip_address"]), "location": text(&s["location"])})
}

/// Whether the session is in the answer to `getActiveSessions`.
fn holds(answer: &Value, id: &str) -> bool {
    list(&answer["sessions"]).iter().any(|s| int(&s["id"]).to_string() == id)
}

/// Tells the application about the new login to be confirmed; without `id` there is none.
pub fn show_new_login(core: &Core, login: Value) {
    *core.new_login.borrow_mut() = text(&login["id"]).to_owned();
    core.emit("session_unconfirmed", login);
}

/// TDLib keeps asking about a new login that has signed out by itself, or was signed out on another device.
pub fn spawn_check_new_login(core: &Rc<Core>) {
    if core.new_login.borrow().is_empty() {
        return;
    }
    let core = core.clone();
    tokio::task::spawn_local(async move {
        if let Err(e) = check_new_login(&core).await {
            debug!("new login not checked: {e}");
        }
    });
}

async fn check_new_login(core: &Core) -> Result<()> {
    loop {
        // The list is asked for after the login was known: one that is missing there has ended.
        let id = core.new_login.borrow().clone();
        if id.is_empty() || holds(&core.request(json!({"@type": "getActiveSessions"})).await?, &id) {
            return Ok(());
        }
        // TDLib forgets it before it asks the server, which may not know it any more.
        let _ = core.request(json!({"@type": "terminateSession", "session_id": id})).await;
        // The next one may have ended as well.
        if *core.new_login.borrow() == id {
            return Ok(());
        }
    }
}

/// `updateUnconfirmedSession`: somebody signed in, or that was dealt with.
pub fn unconfirmed(u: &Value) -> Vec<Effect> {
    let s = &u["session"];
    if kind(&s["type"]) == "sessionTypeConnectedBot" {
        return Vec::new();
    }
    let id = match int(&s["type"]["session_id"]) {
        0 => String::new(),
        id => id.to_string(),
    };
    let count = if id.is_empty() { 0 } else { int(&u["unconfirmed_session_count"]).max(1) };
    vec![
        Effect::NewLogin(json!({"id": id, "device": text(&s["device_model"]), "location": text(&s["location"]),
            "ts": ms(&s["date"]), "count": count})),
        Effect::Emit("sessions_changed", json!({})),
    ]
}

// ------------------------------------------------------------------------------------------------- password, codes

/// Requests that answer with the state of the password.
async fn password(core: &Rc<Core>, request: Value) -> Result<Value> {
    let p = core.request(request).await?;
    let pending = &p["recovery_email_address_code_info"];
    Ok(json!({"password": {"set": flag(&p["has_password"]), "hint": text(&p["password_hint"]),
        "has_email": flag(&p["has_recovery_email_address"]), "email_pending": text(&pending["email_address_pattern"]),
        "code_length": int(&pending["length"]), "login_email": text(&p["login_email_address_pattern"]),
        "reset_at": ms(&p["pending_reset_date"])}}))
}

/// Requests that send a code to an e-mail address.
async fn email_code(core: &Rc<Core>, request: Value) -> Result<Value> {
    let info = core.request(request).await?;
    Ok(json!({"email": text(&info["email_address_pattern"]), "code_length": int(&info["length"])}))
}

/// Requests that send a code to a phone number.
async fn code(core: &Rc<Core>, request: Value) -> Result<Value> {
    Ok(json!({"code": session::code_fields(&core.request(request).await?)}))
}

async fn username_check(core: &Rc<Core>, name: &str) -> Result<Value> {
    let me = core.mirror().me();
    let own = core.request(json!({"@type": "createPrivateChat", "user_id": me, "force": false})).await?;
    let request = json!({"@type": "checkChatUsername", "chat_id": int(&own["id"]), "username": name});
    let result = match core.request(request).await {
        Err(e) if td_message(&e) == "USERNAME_INVALID" => return Ok(json!({"state": "invalid"})),
        other => other?,
    };
    Ok(json!({"state": match kind(&result) {
        "checkChatUsernameResultOk" => "free",
        "checkChatUsernameResultUsernameInvalid" => "invalid",
        "checkChatUsernameResultUsernamePurchasable" => "purchasable",
        _ => "taken",
    }}))
}

// -------------------------------------------------------------------------------------------------------- privacy

async fn privacy_rules(core: &Rc<Core>, key: &str) -> Result<Vec<Value>> {
    let answer = core.request(json!({"@type": "getUserPrivacySettingRules", "setting": privacy_setting(key)?})).await?;
    Ok(list(&answer["rules"]).to_vec())
}

fn privacy_setting(key: &str) -> Result<Value> {
    let found = PRIVACY.iter().find(|(k, _)| *k == key);
    found.map(|(_, name)| json!({"@type": name})).ok_or_else(|| anyhow!("invalid_command: unknown key"))
}

/// Rules for everybody or all contacts; the others are exceptions.
fn is_general(rule: &Value) -> bool {
    matches!(
        kind(rule),
        "userPrivacySettingRuleAllowAll" | "userPrivacySettingRuleAllowContacts" | "userPrivacySettingRuleRestrictAll"
            | "userPrivacySettingRuleRestrictContacts"
    )
}

/// The first rule that fits a person counts, so the first of the general ones decides.
fn privacy_json(key: &str, rules: &[Value]) -> Value {
    let general: Vec<&str> =
        rules.iter().filter(|r| is_general(r)).map(|r| kind(r).trim_start_matches("userPrivacySettingRule")).collect();
    let value = match general.as_slice() {
        ["AllowAll", ..] | ["AllowContacts", "AllowAll", ..] => "all",
        ["AllowContacts", ..] => "contacts",
        ["RestrictContacts", "AllowAll", ..] => "custom",
        _ => "nobody",
    };
    let exceptions = |users: &str, chats: &str| -> Vec<String> {
        let ids = rules.iter().flat_map(|r| match kind(r) {
            k if k == users => list(&r["user_ids"]).iter().map(|id| int(id).to_string()).collect::<Vec<_>>(),
            k if k == chats => list(&r["chat_ids"]).iter().map(|id| format!("chat:{}", int(id))).collect(),
            _ => Vec::new(),
        });
        ids.collect()
    };
    json!({"key": key, "value": value,
        "allow": exceptions("userPrivacySettingRuleAllowUsers", "userPrivacySettingRuleAllowChatMembers"),
        "deny": exceptions("userPrivacySettingRuleRestrictUsers", "userPrivacySettingRuleRestrictChatMembers")})
}

/// The rules after a change: exceptions and general rule only when given, everything unknown stays.
fn changed_rules(old: &[Value], cmd: &Value) -> Result<Vec<Value>> {
    let mut rules = Vec::new();
    let (mut exceptions, mut general): (Vec<Value>, Vec<Value>) = old.iter().cloned().partition(|r| !is_general(r));
    for (field, verb) in [("allow", "Allow"), ("deny", "Restrict")] {
        let Some(ids) = cmd[field].as_array() else { continue };
        let (users, chats) = (format!("userPrivacySettingRule{verb}Users"), format!("userPrivacySettingRule{verb}ChatMembers"));
        exceptions.retain(|r| kind(r) != users && kind(r) != chats);
        let (groups, people): (Vec<&str>, Vec<&str>) = ids.iter().map(text).partition(|id| id.starts_with("chat:"));
        let number = |id: &str| -> Result<i64> {
            id.trim_start_matches("chat:").parse().map_err(|_| anyhow!("invalid_command: not an id"))
        };
        if !people.is_empty() {
            let ids = people.into_iter().map(number).collect::<Result<Vec<_>>>()?;
            rules.push(json!({"@type": users, "user_ids": ids}));
        }
        if !groups.is_empty() {
            let ids = groups.into_iter().map(number).collect::<Result<Vec<_>>>()?;
            rules.push(json!({"@type": chats, "chat_ids": ids}));
        }
    }
    let named = |names: &[&str]| names.iter().map(|n| json!({"@type": format!("userPrivacySettingRule{n}")})).collect();
    match text(&cmd["value"]) {
        "" => {}
        "all" => general = named(&["AllowAll"]),
        "contacts" => general = named(&["AllowContacts", "RestrictAll"]),
        "nobody" if text(&cmd["key"]) != "phone_lookup" => general = named(&["RestrictAll"]),
        _ => bail!("invalid_command: value"),
    }
    rules.append(&mut exceptions);
    rules.append(&mut general);
    Ok(rules)
}

async fn privacy_set(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let key = text(&cmd["key"]);
    let setting = privacy_setting(key)?;
    let rules = changed_rules(&privacy_rules(core, key).await?, cmd)?;
    let rules = json!({"@type": "userPrivacySettingRules", "rules": rules});
    core.request(json!({"@type": "setUserPrivacySettingRules", "setting": setting, "rules": rules})).await?;
    Ok(json!({"rule": privacy_json(key, &privacy_rules(core, key).await?)}))
}

fn blocked_json(m: &Mirror, sender: &Value) -> Value {
    let (user, chat) = (int(&sender["user_id"]), int(&sender["chat_id"]));
    let id = |id: i64| if id == 0 { String::new() } else { id.to_string() };
    let (thread, photo) = match user {
        0 => (chat, m.chat(chat).map(|c| m.path(&c.raw["photo"]["small"]))),
        _ => {
            let own = m.private_chat(user).map_or(0, |c| int(&c.raw["id"]));
            (own, Some(m.path(&m.user(user)["profile_photo"]["small"])))
        }
    };
    json!({"user": id(user), "thread": id(thread), "name": m.author_name(sender), "avatar": photo.unwrap_or_default()})
}

#[cfg(test)]
mod tests {
    use super::*;

    fn rule(name: &str) -> Value {
        json!({"@type": format!("userPrivacySettingRule{name}")})
    }

    #[test]
    fn privacy_values() {
        let value = |names: &[&str]| {
            let rules: Vec<Value> = names.iter().map(|n| rule(n)).collect();
            text(&privacy_json("bio", &rules)["value"]).to_owned()
        };
        assert_eq!(value(&["AllowAll"]), "all");
        assert_eq!(value(&["AllowContacts"]), "contacts");
        assert_eq!(value(&["AllowBots", "AllowContacts", "RestrictAll"]), "contacts");
        assert_eq!(value(&["RestrictAll"]), "nobody");
        assert_eq!(value(&["RestrictContacts", "RestrictAll"]), "nobody");
        assert_eq!(value(&["RestrictContacts", "AllowAll"]), "custom");
        assert_eq!(value(&[]), "nobody");
    }

    #[test]
    fn changing_privacy_keeps_what_it_does_not_name() {
        let old = [
            json!({"@type": "userPrivacySettingRuleAllowUsers", "user_ids": [1, 2]}),
            json!({"@type": "userPrivacySettingRuleRestrictChatMembers", "chat_ids": [-5]}),
            rule("AllowPremiumUsers"),
            json!({"@type": "userPrivacySettingRuleFromTheFuture", "x": 7}),
            rule("RestrictContacts"),
            rule("AllowAll"),
        ];
        let new = changed_rules(&old, &json!({"key": "bio", "value": "contacts"})).unwrap();
        assert_eq!(new[..4], old[..4]);
        assert_eq!(new[4..], [rule("AllowContacts"), rule("RestrictAll")]);
        assert_eq!(changed_rules(&old, &json!({"key": "bio"})).unwrap(), old);
        let new = changed_rules(&old, &json!({"key": "bio", "allow": ["3", "chat:-6"]})).unwrap();
        let shown = privacy_json("bio", &new);
        assert_eq!((&shown["allow"], &shown["deny"]), (&json!(["3", "chat:-6"]), &json!(["chat:-5"])));
        assert!(new.contains(&old[2]) && new.contains(&old[3]) && !new.contains(&old[0]));
        let new = changed_rules(&old, &json!({"key": "bio", "deny": []})).unwrap();
        assert_eq!(new.len(), old.len() - 1);
        assert!(changed_rules(&old, &json!({"key": "bio", "value": "some"})).is_err());
        assert!(changed_rules(&old, &json!({"key": "phone_lookup", "value": "nobody"})).is_err());
        assert!(changed_rules(&old, &json!({"key": "bio", "allow": ["x"]})).is_err());
    }
}
