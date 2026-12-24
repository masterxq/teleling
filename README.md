# Teleling

Native, unofficial Telegram client for Linux phones (Plasma Mobile), built with Qt 6 / Kirigami and a Rust core on
[TDLib](https://github.com/tdlib/td).

Teleling uses the Telegram API and is part of the Telegram ecosystem. It is not affiliated with Telegram.

**Status: early stage of development.** So far tested only against its built-in demo mode, not yet with a real account
or in daily use. Expect bugs and missing features, and do not rely on it as your only Telegram client.
Not supported yet, among others: sponsored messages in channels, forum topics and bot buttons.

Teleling was built with the help of AI. User interface and platform code are based on
[Sigmo](https://github.com/masterxq/sigmo).

- Architecture (German): [docs/architektur.md](docs/architektur.md)
- Core interface (German): [docs/schnittstelle.md](docs/schnittstelle.md)

Building needs an own `api_id` and `api_hash` from <https://my.telegram.org>, given in the environment as
`TELELING_API_ID` and `TELELING_API_HASH`; without them only the demo mode works.

## License

GPL-3.0-or-later, see [LICENSE](LICENSE).
