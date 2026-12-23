// SPDX-License-Identifier: AGPL-3.0-or-later
//! The narrow layer below the core: JSON requests go out, answers and updates come in, in the order TDLib gives
//! them. Behind it is either TDLib (`tdjson`) or the stand-in of the demo mode (`demo`).

use anyhow::Result;
use serde_json::Value;
use tokio::sync::mpsc::UnboundedReceiver;

/// One TDLib instance. It ends with the update `authorizationStateClosed`.
pub trait Transport {
    fn send(&self, request: &Value);
}

/// An instance and everything that comes from it.
pub type Opened = (Box<dyn Transport>, UnboundedReceiver<Value>);

/// Opens instances: one at the start and a new one after each logout.
pub trait Connector: Send {
    fn open(&self) -> Result<Opened>;
}
