// SPDX-License-Identifier: AGPL-3.0-or-later
//! TDLib through its JSON interface (`td_json_client.h`), loaded at run time.
//!
//! TDLib has one receive function for all instances of a process, which only one thread may call. That thread runs
//! while there are instances and hands every object to the instance it belongs to.

use std::collections::HashMap;
use std::ffi::{c_char, c_double, c_int, CStr, CString};
use std::sync::{Mutex, OnceLock};

use anyhow::{anyhow, Result};
use serde_json::{json, Value};
use tokio::sync::mpsc::{unbounded_channel, UnboundedSender};
use tracing::{error, warn};

use crate::json::{int, kind};
use crate::transport::{Connector, Opened, Transport};

const LIBRARY: &str = "libtdjson.so.1";
/// How long the receive thread sleeps at most; it wakes up as soon as something arrives.
const RECEIVE_SECONDS: c_double = 300.0;

type LogCallback = extern "C" fn(c_int, *const c_char);

struct Api {
    create: unsafe extern "C" fn() -> c_int,
    send: unsafe extern "C" fn(c_int, *const c_char),
    receive: unsafe extern "C" fn(c_double) -> *const c_char,
    execute: unsafe extern "C" fn(*const c_char) -> *const c_char,
}

#[derive(Default)]
struct Instances {
    senders: HashMap<c_int, UnboundedSender<Value>>,
    receiving: bool,
}

struct Hub {
    api: Api,
    instances: Mutex<Instances>,
}

/// TDLib reports an internal error here before it ends the process. The message may contain user data, so only its
/// first part, up to the source location, is logged.
extern "C" fn fatal(_level: c_int, message: *const c_char) {
    if message.is_null() {
        return;
    }
    // SAFETY: TDLib passes a null-terminated string that is valid during the call.
    let message = unsafe { CStr::from_ptr(message) }.to_string_lossy();
    let place = message.split(['[', ']']).find(|p| p.contains(".cpp:") || p.contains(".h:")).unwrap_or("?");
    error!(place, "TDLib failed");
}

fn load() -> Result<Hub> {
    // SAFETY: the library is TDLib; the signatures are those of td_json_client.h. It is never unloaded.
    let api = unsafe {
        let lib = Box::leak(Box::new(libloading::Library::new(LIBRARY)?));
        let set_callback: libloading::Symbol<unsafe extern "C" fn(c_int, Option<LogCallback>)> =
            lib.get(b"td_set_log_message_callback\0")?;
        let api = Api {
            create: *lib.get(b"td_create_client_id\0")?,
            send: *lib.get(b"td_send\0")?,
            receive: *lib.get(b"td_receive\0")?,
            execute: *lib.get(b"td_execute\0")?,
        };
        set_callback(0, Some(fatal));
        api
    };
    // TDLib's log contains message contents and phone numbers.
    for request in [
        json!({"@type": "setLogStream", "log_stream": {"@type": "logStreamEmpty"}}),
        json!({"@type": "setLogVerbosityLevel", "new_verbosity_level": 0}),
    ] {
        let request = CString::new(request.to_string())?;
        // SAFETY: a valid null-terminated string; the answer is not used.
        unsafe { (api.execute)(request.as_ptr()) };
    }
    Ok(Hub { api, instances: Mutex::default() })
}

fn hub() -> Result<&'static Hub> {
    static HUB: OnceLock<std::result::Result<Hub, String>> = OnceLock::new();
    HUB.get_or_init(|| load().map_err(|e| format!("{e:#}"))).as_ref().map_err(|e| anyhow!("tdlib_missing: {e}"))
}

impl Hub {
    fn lock(&self) -> std::sync::MutexGuard<'_, Instances> {
        self.instances.lock().unwrap_or_else(|p| p.into_inner())
    }

    /// The receive thread; ends with the last instance.
    fn receive(&self) {
        loop {
            // SAFETY: only this thread receives; the string is valid until the next call and copied before.
            let object = unsafe {
                let p = (self.api.receive)(RECEIVE_SECONDS);
                if p.is_null() {
                    continue;
                }
                serde_json::from_slice::<Value>(CStr::from_ptr(p).to_bytes())
            };
            let object = match object {
                Ok(o) => o,
                Err(e) => {
                    warn!(line = e.line(), column = e.column(), "TDLib sent no valid JSON");
                    continue;
                }
            };
            let client = int(&object["@client_id"]) as c_int;
            let closed = kind(&object["authorization_state"]) == "authorizationStateClosed";
            let mut instances = self.lock();
            if let Some(sender) = instances.senders.get(&client) {
                let _ = sender.send(object);
            }
            if closed {
                instances.senders.remove(&client);
                if instances.senders.is_empty() {
                    instances.receiving = false;
                    return;
                }
            }
        }
    }
}

struct Instance {
    hub: &'static Hub,
    client: c_int,
}

impl Transport for Instance {
    fn send(&self, request: &Value) {
        match CString::new(request.to_string()) {
            // SAFETY: a valid null-terminated string, copied by TDLib.
            Ok(request) => unsafe { (self.hub.api.send)(self.client, request.as_ptr()) },
            Err(_) => warn!("request with a null byte"),
        }
    }
}

/// Opens TDLib instances.
pub struct Tdlib;

impl Connector for Tdlib {
    fn open(&self) -> Result<Opened> {
        let hub = hub()?;
        let (tx, rx) = unbounded_channel();
        // SAFETY: no arguments.
        let client = unsafe { (hub.api.create)() };
        let mut instances = hub.lock();
        if !instances.receiving {
            std::thread::Builder::new().name("tdlib-receive".into()).spawn(|| hub.receive())?;
            instances.receiving = true;
        }
        instances.senders.insert(client, tx);
        drop(instances);
        Ok((Box::new(Instance { hub, client }), rx))
    }
}
