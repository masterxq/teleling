# Teleling: architecture

Native, unofficial Telegram client for Linux phones with Plasma Mobile.

```
QML / Kirigami (qml/)       pages, delegates
C++ / Qt 6 / KF6 (src/)     app, models, platform, sync, bridge, log, demo
------------------------- cxx, JSON -------------------------
Rust (core/)                teleling-core   translator TDLib <-> interface, mirror in memory
                            teleling-ffi    cxx bridge, no logic
                            teleling-cli    command line for testing
TDLib (libtdjson.so.1)      network, encryption, database, order of updates
```

- TDLib is the only permanent storage. The core keeps no message database of its own, but a mirror in memory (chats,
  people, loaded messages of open chats) from which synchronous queries are answered at once.
- TDLib is loaded at run time through its C JSON interface (Debian: `libtdjson1`, 1.8.66 or later).
- Between the core and TDLib there is a thin layer (send/receive JSON). The demo mode replaces exactly this layer with
  a double; everything above it is the same code.
- The user interface knows neither TDLib nor its types, only `docs/interface.md`.
- `api_id`/`api_hash` come from the environment of the build (`TELELING_API_ID`, `TELELING_API_HASH`) and can be
  replaced at run time by the same variables. Without them only the demo mode works.
- `TELELING_TEST_DC=1` connects to Telegram's test servers at run time (separate accounts, for development). Accounts
  there can only be created with an official mobile app now; the fixed codes of the numbers 99966… are no longer valid.

## Requirements of Telegram
- Read status, online status and typing indicator behave as in official clients; no switches that falsify them.
- Self-destructing content disappears as intended; protected content (`can_be_saved:false`) cannot be saved.
- Sponsored messages in channels have to be shown before a version with channels is released.
- Name without "Telegram", no Telegram logo, the note "unofficial, uses the Telegram API" on the start page.
