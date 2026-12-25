# Teleling

Native, unofficial Telegram client for Linux phones (Plasma Mobile), built with Qt 6 / Kirigami and a Rust core on
[TDLib](https://github.com/tdlib/td).

Teleling uses the Telegram API and is part of the Telegram ecosystem. It is not affiliated with Telegram.

<p>
  <img src="docs/screenshots/chats.png" width="24%" alt="Chat list, dark">
  <img src="docs/screenshots/chat.png" width="24%" alt="Chat with an album, a link preview and a voice message, dark">
  <img src="docs/screenshots/group.png" width="24%" alt="Group with a poll, a picture with reactions and a location, light">
  <img src="docs/screenshots/attachments.png" width="24%" alt="Pictures and a file ready to be sent, light">
</p>

The pictures show the built-in demo mode (`teleling --demo`); people and messages are made up.

**Status: early stage of development.** Only just used with a real account for the first time. Expect
bugs and missing features, and do not rely on it as your only Telegram client.
Not supported yet, among others: advertisements in videos, creating forum topics and the web apps of bots.

Teleling was built with the help of AI. User interface and platform code are based on
[Sigmo](https://github.com/masterxq/sigmo).

- Architecture: [docs/architecture.md](docs/architecture.md)
- Core interface: [docs/interface.md](docs/interface.md)

While the phone sleeps, messages can arrive through [UnifiedPush](https://unifiedpush.org) if a push service such as
KUnifiedPush is installed. The push service learns only that and when something arrives, not what. Without one, Teleling
wakes up regularly and looks for messages itself.

Building needs an own `api_id` and `api_hash` from <https://my.telegram.org>, given in the environment as
`TELELING_API_ID` and `TELELING_API_HASH`; without them only the demo mode works.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE).
