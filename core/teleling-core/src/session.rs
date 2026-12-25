// SPDX-License-Identifier: GPL-3.0-or-later
//! The TDLib instance and the account: opening the database, signing in, signing out.

use std::cell::{Cell, RefCell};
use std::rc::Rc;
use std::time::Duration;

use anyhow::{anyhow, bail, Result};
use base64::Engine;
use serde_json::{json, Value};
use tokio::sync::watch;
use tracing::{info, warn};

use crate::core::{td_code, Core, TdError};
use crate::json::{flag, int, kind, text};
use crate::{connection, history, push};

/// The interface of TDLib changes with its versions; this is the oldest one that fits.
const MIN_VERSION: [u32; 3] = [1, 8, 66];
/// Chats loaded at the start (main list, archive); more with `threads_load`.
const FIRST_CHATS: (i64, i64) = (30, 20);
/// Chats whose newest messages are loaded at the start.
const FIRST_WINDOWS: usize = 12;
/// How long signing out waits for the server.
const LOGOUT_TIMEOUT: Duration = Duration::from_secs(20);

/// Why an instance ends.
#[derive(Clone, Copy, PartialEq)]
enum Ending {
    Logout,
    /// Signed out on another device.
    Elsewhere,
    /// The account was deleted.
    Deleted,
    /// Signing in starts over.
    Restart,
}

pub struct Session {
    /// The authorization state of TDLib.
    td: watch::Sender<Value>,
    /// The instance is open: when it ends, a new one follows.
    open: Cell<bool>,
    ending: Cell<Option<Ending>>,
    /// The first chats are there.
    loaded: watch::Sender<bool>,
    /// Receives from the instance; ends when nothing more can come from it.
    receiver: RefCell<Option<tokio::task::JoinHandle<()>>>,
}

impl Default for Session {
    fn default() -> Self {
        Self {
            td: watch::channel(Value::Null).0,
            open: Cell::new(false),
            ending: Cell::new(None),
            loaded: watch::channel(false).0,
            receiver: RefCell::new(None),
        }
    }
}

impl Session {
    /// The first chats are there.
    pub fn loaded(&self) -> bool {
        *self.loaded.borrow()
    }

    fn td_state(&self) -> String {
        kind(&self.td.borrow()).to_owned()
    }

    async fn wait_for_state(&self, limit: Duration, wanted: impl Fn(&str) -> bool) -> Result<String> {
        let mut td = self.td.subscribe();
        let state = tokio::time::timeout(limit, td.wait_for(|s| wanted(kind(s)))).await;
        let state = state.map_err(|_| anyhow!("timeout"))??;
        Ok(kind(&state).to_owned())
    }
}

/// Written by build.rs, so that the values are in no command line and no log of the build.
mod built {
    include!(concat!(env!("OUT_DIR"), "/api.rs"));
}

/// `api_id` and `api_hash` of the program: from the environment, else from that of the build.
pub struct Credentials {
    id: i64,
    hash: String,
}

impl Credentials {
    pub fn find() -> Result<Self> {
        let value = |name: &str, built: &str| {
            std::env::var(name).ok().filter(|v| !v.is_empty()).unwrap_or_else(|| built.to_owned())
        };
        let id = value("TELELING_API_ID", built::API_ID).trim().parse().unwrap_or(0);
        let hash = value("TELELING_API_HASH", built::API_HASH).trim().to_owned();
        if id <= 0 || hash.is_empty() {
            bail!("no_api_credentials: this build has no TELELING_API_ID and TELELING_API_HASH");
        }
        Ok(Self { id, hash })
    }
}

fn device_model() -> String {
    ["/sys/firmware/devicetree/base/model", "/sys/class/dmi/id/product_name"]
        .iter()
        .filter_map(|p| std::fs::read_to_string(p).ok())
        .map(|m| m.trim_matches(['\0', '\n', ' ']).to_owned())
        .find(|m| !m.is_empty())
        .unwrap_or_else(|| "Linux".into())
}

fn language() -> String {
    let lang = ["LC_ALL", "LC_MESSAGES", "LANG"].iter().find_map(|v| std::env::var(v).ok().filter(|l| !l.is_empty()));
    let lang = lang.unwrap_or_default().split(['.', '@']).next().unwrap_or_default().replace('_', "-");
    if lang.is_empty() || lang == "C" || lang == "POSIX" { "en".into() } else { lang }
}

/// TELELING_TEST_DC=1 connects to the test servers of Telegram, which have accounts of their own (for development).
fn test_servers() -> bool {
    std::env::var("TELELING_TEST_DC").is_ok_and(|v| v == "1")
}

fn parameters(core: &Core) -> Result<Value> {
    // The demo has no use for them.
    let credentials = if core.demo { Credentials { id: 1, hash: "demo".into() } } else { Credentials::find()? };
    let key = base64::engine::general_purpose::STANDARD.encode(&core.config.db_key);
    Ok(json!({
        "@type": "setTdlibParameters",
        "use_test_dc": test_servers(),
        "database_directory": core.config.database_dir(),
        "files_directory": core.config.files_dir(),
        "database_encryption_key": key,
        "use_file_database": true,
        "use_chat_info_database": true,
        "use_message_database": true,
        "use_secret_chats": false,
        "api_id": credentials.id,
        "api_hash": credentials.hash,
        "system_language_code": language(),
        "device_model": device_model(),
        "system_version": "",
        "application_version": env!("CARGO_PKG_VERSION"),
    }))
}

fn version_fits(version: &str) -> bool {
    let mut parts = version.split('.').map(|p| p.parse::<u32>().unwrap_or(0));
    let found = [(); 3].map(|()| parts.next().unwrap_or(0));
    found >= MIN_VERSION
}

/// Gives an error of `setTdlibParameters` its class.
fn open_error(e: anyhow::Error) -> anyhow::Error {
    let message = match e.downcast_ref::<TdError>() {
        Some(e) => text(&e.0["message"]).to_owned(),
        None => return e,
    };
    let lower = message.to_lowercase();
    let class = if td_code(&e) == 401 || lower.contains("encryption key") {
        "wrong_key"
    } else if lower.contains("no space left") || lower.contains("disk is full") {
        "storage_full"
    } else if lower.contains("malformed") || lower.contains("corrupt") || lower.contains("not a database") {
        "db_corrupt"
    } else {
        "io"
    };
    anyhow!("{class}: {message}")
}

/// Opens an instance and its database; returns when it is known whether there is an account.
pub async fn open(core: &Rc<Core>) -> Result<()> {
    let (transport, incoming) = core.connector.open()?;
    core.session.td.send_replace(Value::Null);
    *core.transport.borrow_mut() = Some(transport);
    *core.session.receiver.borrow_mut() = Some(tokio::task::spawn_local(core.clone().receive(incoming)));
    // No network before the application asks for it. TDLib answers this only once the database is open.
    core.send(json!({"@type": "setNetworkType", "type": {"@type": "networkTypeNone"}}));
    let version = core.request(json!({"@type": "getOption", "name": "version"})).await?;
    let version = text(&version["value"]);
    if !version_fits(version) {
        bail!("tdlib_missing: version {version} is too old");
    }
    core.request(parameters(core)?).await.map_err(open_error)?;
    // Removes files that have not been used for long.
    set_option(core, "use_storage_optimizer", true).await?;
    set_option(core, "online", false).await?;
    let known = |s: &str| !matches!(s, "" | "authorizationStateWaitTdlibParameters");
    let state = core.session.wait_for_state(Duration::from_secs(10), known).await.unwrap_or_default();
    core.session.open.set(true);
    if core.demo && state == "authorizationStateReady" {
        // The sample account is complete before the start returns, so the first queries see it.
        let _ = core.session.loaded.subscribe().wait_for(|l| *l).await;
    }
    Ok(())
}

pub async fn set_option(core: &Core, name: &str, value: bool) -> Result<()> {
    let value = json!({"@type": "optionValueBoolean", "value": value});
    core.request(json!({"@type": "setOption", "name": name, "value": value})).await.map(|_| ())
}

/// Closes the instance and waits until it is gone: a process must not end with an open one.
pub async fn close(core: &Rc<Core>) {
    core.session.open.set(false);
    core.send(json!({"@type": "close"}));
    let Some(receiver) = core.session.receiver.borrow_mut().take() else { return };
    if tokio::time::timeout(Duration::from_secs(60), receiver).await.is_err() {
        warn!("TDLib did not close");
    }
}

fn set_account(core: &Core, account: Value) {
    if core.mirror().account == account {
        return;
    }
    info!(state = text(&account["state"]), "account");
    core.set_account(account);
    core.emit_account();
}

fn without_account(state: &str) -> Value {
    json!({"state": state, "user": "", "number": ""})
}

fn code_type(t: &Value) -> &'static str {
    match kind(t) {
        "" => "",
        "authenticationCodeTypeTelegramMessage" => "app",
        "authenticationCodeTypeSms" => "sms",
        "authenticationCodeTypeSmsWord" => "word",
        "authenticationCodeTypeSmsPhrase" => "phrase",
        "authenticationCodeTypeCall" => "call",
        "authenticationCodeTypeFlashCall" => "flash_call",
        "authenticationCodeTypeMissedCall" => "missed_call",
        "authenticationCodeTypeFragment" => "fragment",
        _ => "other",
    }
}

/// Fields of a code that was sent to a phone number.
pub fn code_fields(info: &Value) -> Value {
    let t = &info["type"];
    let hint = ["first_letter", "first_word", "phone_number_prefix", "pattern"].iter().map(|f| text(&t[f]));
    json!({"phone": crate::translate::number(text(&info["phone_number"])), "code_type": code_type(t),
        "code_length": int(&t["length"]), "resend_in": int(&info["timeout"]), "next_type": code_type(&info["next_type"]),
        "hint": hint.into_iter().find(|h| !h.is_empty()).unwrap_or_default(), "url": text(&t["url"])})
}

/// Body, styles and minimum age of terms of service.
pub fn terms_fields(terms: &Value) -> (String, Vec<Value>, i64) {
    let rich = crate::text::from_td(&terms["text"]);
    (rich.body, rich.styles, int(&terms["min_user_age"]))
}

/// The event `auth` for an authorization state (`None`: nothing for the user).
fn auth_step(state: &Value) -> Option<Value> {
    Some(match kind(state) {
        "authorizationStateWaitPhoneNumber" => json!({"step": "phone"}),
        "authorizationStateWaitOtherDeviceConfirmation" => json!({"step": "qr", "url": text(&state["link"])}),
        "authorizationStateWaitCode" => {
            let mut step = code_fields(&state["code_info"]);
            step["step"] = json!("code");
            step
        }
        "authorizationStateWaitEmailAddress" => json!({"step": "email"}),
        "authorizationStateWaitEmailCode" => {
            let reset = &state["email_address_reset_state"];
            let (email_reset, wait) = match kind(reset) {
                "emailAddressResetStateAvailable" => ("available", int(&reset["wait_period"])),
                "emailAddressResetStatePending" => ("pending", int(&reset["reset_in"])),
                _ => ("", 0),
            };
            json!({"step": "email_code", "hint": text(&state["code_info"]["email_address_pattern"]),
                "code_length": int(&state["code_info"]["length"]), "email_reset": email_reset, "email_reset_in": wait})
        }
        "authorizationStateWaitPassword" => {
            // The pattern is known once a code was sent there.
            let email = text(&state["recovery_email_address_pattern"]);
            json!({"step": "password", "hint": text(&state["password_hint"]),
                "has_recovery": flag(&state["has_recovery_email_address"]), "email": email, "recovery_sent": !email.is_empty()})
        }
        "authorizationStateWaitRegistration" => {
            let (terms, styles, min_age) = terms_fields(&state["terms_of_service"]);
            json!({"step": "register", "terms": terms, "terms_styles": styles, "min_age": min_age})
        }
        "authorizationStateWaitPremiumPurchase" => json!({"step": "unsupported", "reason": "premium_required",
            "support_email": text(&state["support_email_address"])}),
        "authorizationStateReady" => json!({"step": "ready"}),
        _ => return None,
    })
}

/// TDLib changed its authorization state.
pub fn on_authorization(core: &Rc<Core>, state: Value) {
    let name = kind(&state).to_owned();
    if let Some(auth) = auth_step(&state) {
        core.set_auth(auth);
        core.emit_auth();
    }
    core.session.td.send_replace(state);
    match name.as_str() {
        "authorizationStateWaitTdlibParameters" | "authorizationStateClosing" => {}
        "authorizationStateWaitPhoneNumber" => {
            let mut account = without_account("unregistered");
            match core.session.ending.take() {
                Some(Ending::Logout) => account["reason"] = json!("logout"),
                Some(Ending::Deleted) => account["reason"] = json!("deleted"),
                Some(Ending::Elsewhere) => account["reason"] = json!("session_ended"),
                Some(Ending::Restart) | None => {}
            }
            set_account(core, account);
            connection::go_online_for_login(core);
        }
        "authorizationStateReady" => {
            let core = core.clone();
            tokio::task::spawn_local(async move { ready(&core).await });
        }
        "authorizationStateLoggingOut" => {
            // Not asked for: the session was ended on another device.
            let ending = core.session.ending.get().unwrap_or(Ending::Elsewhere);
            core.session.ending.set(Some(ending));
            if ending != Ending::Restart {
                set_account(core, without_account("logging_out"));
            }
        }
        "authorizationStateClosed" => {
            if core.session.open.replace(false) {
                let core = core.clone();
                tokio::task::spawn_local(async move { reopen(&core).await });
            }
        }
        _ => {
            set_account(core, without_account("registering"));
            connection::go_online_for_login(core);
        }
    }
}

/// The data of the ended session are gone; starts over with an empty database.
async fn reopen(core: &Rc<Core>) {
    core.drop_requests();
    core.reset_mirror();
    push::reset(core);
    connection::reset(core);
    core.session.loaded.send_replace(false);
    if let Err(e) = open(core).await {
        warn!("cannot open TDLib again");
        core.emit("error", json!({"scope": "account", "message": e.to_string()}));
    }
}

/// Reports the account and its number.
pub async fn show_account(core: &Rc<Core>) {
    let me = core.request(json!({"@type": "getMe"})).await.unwrap_or(Value::Null);
    let number = crate::translate::number(text(&me["phone_number"]));
    set_account(core, json!({"state": "registered", "user": int(&me["id"]).to_string(), "number": number}));
}

/// There is an account: loads what the application shows first.
async fn ready(core: &Rc<Core>) {
    push::load(core).await;
    show_account(core).await;
    for (archived, count) in [(false, FIRST_CHATS.0), (true, FIRST_CHATS.1)] {
        if load_chats(core, archived, count).await.is_err() {
            warn!(archived, "cannot load chats");
        }
    }
    let chats = core.mirror().listed(false);
    info!(chats = chats.len(), "chats loaded");
    let with_messages = chats.into_iter().filter(|chat| !core.mirror().holds_topics(*chat));
    for chat in with_messages.take(FIRST_WINDOWS) {
        // Only what is stored here; a gap closes when the chat is opened.
        let _ = history::load_stored(core, chat.into()).await;
    }
    core.session.loaded.send_replace(true);
    core.flush();
}

/// Loads up to `limit` more chats; true when there are none left.
pub async fn load_chats(core: &Core, archived: bool, limit: i64) -> Result<bool> {
    let list = if archived { "chatListArchive" } else { "chatListMain" };
    let count = || core.mirror().listed(archived).len() as i64;
    let wanted = count() + limit;
    // TDLib chooses how many it loads at once.
    loop {
        let had = count();
        if had >= wanted {
            return Ok(false);
        }
        let request = json!({"@type": "loadChats", "chat_list": {"@type": list}, "limit": wanted - had});
        match core.request(request).await {
            Ok(_) if count() == had => return Ok(false),
            Ok(_) => {}
            Err(e) if td_code(&e) == 404 => return Ok(true),
            Err(e) => return Err(e),
        }
    }
}

// ------------------------------------------------------------------------------------------------------- commands

fn require_no_account(core: &Core) -> Result<()> {
    match core.session.td_state().as_str() {
        "" | "authorizationStateWaitTdlibParameters" | "authorizationStateReady" | "authorizationStateLoggingOut"
        | "authorizationStateClosing" | "authorizationStateClosed" => bail!("not_supported: no sign-in is running"),
        _ => Ok(()),
    }
}

/// Leads back to the phone number from every step.
pub async fn auth_start(core: &Rc<Core>) -> Result<Value> {
    require_no_account(core)?;
    if core.session.td_state() == "authorizationStateWaitOtherDeviceConfirmation" {
        // The only step TDLib does not leave for a phone number.
        core.session.ending.set(Some(Ending::Restart));
        core.send(json!({"@type": "destroy"}));
        let phone = |s: &str| s == "authorizationStateWaitPhoneNumber";
        core.session.wait_for_state(Duration::from_secs(10), phone).await?;
    } else {
        core.set_auth(json!({"step": "phone"}));
        core.emit_auth();
    }
    Ok(json!({}))
}

/// The number of a command as TDLib wants it.
pub fn phone_number(cmd: &Value) -> Result<String> {
    let phone: String = text(&cmd["phone"]).chars().filter(|c| c.is_ascii_digit() || *c == '+').collect();
    if phone.len() < 5 {
        bail!("invalid_phone");
    }
    Ok(phone)
}

/// How the code may be sent: not by calls that only a phone app could answer by itself.
pub fn phone_settings() -> Value {
    json!({"@type": "phoneNumberAuthenticationSettings", "allow_flash_call": false, "allow_missed_call": false,
        "is_current_phone_number": false, "has_unknown_phone_number": false, "allow_sms_retriever_api": false,
        "authentication_tokens": []})
}

pub async fn auth_phone(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    require_no_account(core)?;
    if core.session.td_state() == "authorizationStateWaitOtherDeviceConfirmation" {
        auth_start(core).await?;
    }
    let phone = phone_number(cmd)?;
    let request = json!({"@type": "setAuthenticationPhoneNumber", "phone_number": phone, "settings": phone_settings()});
    answer_step(core, request).await
}

pub async fn auth_code(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    let code = text(&cmd["code"]).trim();
    let request = if core.session.td_state() == "authorizationStateWaitEmailCode" {
        json!({"@type": "checkAuthenticationEmailCode", "code": {"@type": "emailAddressAuthenticationCode", "code": code}})
    } else {
        json!({"@type": "checkAuthenticationCode", "code": code})
    };
    answer_step(core, request).await
}

/// Sends a request of the sign-in.
pub async fn answer_step(core: &Rc<Core>, request: Value) -> Result<Value> {
    require_no_account(core)?;
    core.request(request).await?;
    Ok(json!({}))
}

/// Sends a code to the recovery address of the password.
pub async fn auth_recover(core: &Rc<Core>) -> Result<Value> {
    let state = core.session.td.borrow().clone();
    if kind(&state) != "authorizationStateWaitPassword" || !flag(&state["has_recovery_email_address"]) {
        bail!("not_supported: no password with a recovery address");
    }
    answer_step(core, json!({"@type": "requestAuthenticationPasswordRecovery"})).await
}

/// The address for the sign-in codes is out of reach.
pub async fn auth_email_reset(core: &Rc<Core>) -> Result<Value> {
    if core.session.td_state() != "authorizationStateWaitEmailCode" {
        bail!("not_supported: no code was sent by e-mail");
    }
    answer_step(core, json!({"@type": "resetAuthenticationEmailAddress"})).await
}

/// Sets a new password with the code sent to the recovery address, and signs in.
pub async fn auth_recover_code(core: &Rc<Core>, cmd: &Value) -> Result<Value> {
    answer_step(core, json!({"@type": "recoverAuthenticationPassword", "recovery_code": text(&cmd["code"]).trim(),
        "new_password": text(&cmd["new"]), "new_hint": text(&cmd["hint"])})).await
}

/// The last resort without the password.
pub async fn auth_delete_account(core: &Rc<Core>) -> Result<Value> {
    if core.session.td_state() != "authorizationStateWaitPassword" {
        bail!("not_supported: only instead of the password");
    }
    delete_account(core, "Forgot password", "").await
}

/// The instance ends like after signing out, and a new one follows.
pub async fn delete_account(core: &Rc<Core>, reason: &str, password: &str) -> Result<Value> {
    core.session.ending.set(Some(Ending::Deleted));
    let before = core.session.td_state();
    let request = json!({"@type": "deleteAccount", "reason": reason, "password": password});
    match core.request(request).await {
        // The end of the instance may overtake the answer.
        Err(e) if core.session.td_state() == before => {
            core.session.ending.set(None);
            Err(e)
        }
        _ => Ok(json!({})),
    }
}

pub async fn logout(core: &Rc<Core>) -> Result<Value> {
    core.require_registered()?;
    core.session.ending.set(Some(Ending::Logout));
    connection::go_online_for_login(core);
    push::sign_out(core);
    core.send(json!({"@type": "logOut"}));
    let over = |s: &str| matches!(s, "authorizationStateClosed" | "" | "authorizationStateWaitPhoneNumber");
    if core.session.wait_for_state(LOGOUT_TIMEOUT, over).await.is_err() {
        // The server does not answer: at least the data here go.
        warn!("signing out without the server");
        core.send(json!({"@type": "destroy"}));
        core.session.wait_for_state(LOGOUT_TIMEOUT, over).await?;
    }
    Ok(json!({}))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn versions() {
        assert!(version_fits("1.8.66"));
        assert!(version_fits("1.9.0"));
        assert!(!version_fits("1.8.65"));
        assert!(!version_fits(""));
    }

    #[test]
    fn steps() {
        let code = json!({"@type": "authorizationStateWaitCode", "code_info": {"phone_number": "49151", "timeout": 60,
            "type": {"@type": "authenticationCodeTypeSmsWord", "first_letter": "k"},
            "next_type": {"@type": "authenticationCodeTypeCall", "length": 5}}});
        assert_eq!(
            auth_step(&code).unwrap(),
            json!({"step": "code", "phone": "+49151", "code_type": "word", "code_length": 0, "resend_in": 60,
                "next_type": "call", "hint": "k", "url": ""})
        );
        assert!(auth_step(&json!({"@type": "authorizationStateClosing"})).is_none());
        assert!(auth_step(&json!(17)).is_none());
    }
}
