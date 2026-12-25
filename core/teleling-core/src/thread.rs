// SPDX-License-Identifier: GPL-3.0-or-later
//! Identifiers of threads: a chat (`"-1001234"`) or a topic of a forum (`"-1001234:17"`).

use std::fmt;

use serde_json::{json, Value};

use crate::json::int;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub struct Thread {
    pub chat: i64,
    /// `forum_topic_id` of TDLib, 0 for the chat itself.
    pub topic: i64,
}

impl Thread {
    /// The thread a field of a command names; what makes no sense names none (chat 0).
    pub fn of(v: &Value) -> Self {
        let Some((chat, topic)) = v.as_str().and_then(|s| s.split_once(':')) else { return int(v).into() };
        match (chat.parse(), topic.parse::<i32>()) {
            (Ok(chat), Ok(topic)) if chat != 0 && topic > 0 => Self { chat, topic: topic.into() },
            _ => Self::default(),
        }
    }

    /// Something was named that is no thread.
    pub fn is_wrong(v: &Value) -> bool {
        v.as_str().is_some_and(|s| s.contains(':')) && Self::of(v).chat == 0
    }

    /// The topic as `MessageTopic`, null for a chat.
    pub fn message_topic(self) -> Value {
        match self.topic {
            0 => Value::Null,
            topic => json!({"@type": "messageTopicForum", "forum_topic_id": topic}),
        }
    }

    /// The chat when all of it is meant, 0 for a topic.
    pub fn whole(self) -> i64 {
        if self.topic == 0 { self.chat } else { 0 }
    }
}

impl From<i64> for Thread {
    fn from(chat: i64) -> Self {
        Self { chat, topic: 0 }
    }
}

impl fmt::Display for Thread {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self.topic {
            0 => write!(f, "{}", self.chat),
            topic => write!(f, "{}:{topic}", self.chat),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn identifiers() {
        let topic = Thread { chat: -1001234, topic: 17 };
        assert_eq!(Thread::of(&json!("-1001234:17")), topic);
        assert_eq!((topic.to_string(), topic.whole()), ("-1001234:17".into(), 0));
        assert_eq!(Thread::of(&json!("-1001234")), Thread::from(-1001234));
        assert_eq!(Thread::of(&json!(42)).to_string(), "42");
        assert_eq!(Thread::from(42).whole(), 42);
        for wrong in [json!("x"), json!(""), json!("5:"), json!("5:0"), json!("5:-1"), json!(":5"), json!("5:1:2"), json!(null),
            json!("5:99999999999")]
        {
            assert_eq!(Thread::of(&wrong), Thread::default(), "{wrong}");
            assert_eq!(Thread::is_wrong(&wrong), wrong.as_str().is_some_and(|s| s.contains(':')));
        }
    }
}
