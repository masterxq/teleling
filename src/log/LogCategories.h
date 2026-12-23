// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QLoggingCategory>

// All logging categories of the C++ side, in one place. Their output is filtered by Log::setLevel(); the names all
// start with "teleling." so that one rule switches them. Rust log lines arrive in category "rust" (see Log.h).
Q_DECLARE_LOGGING_CATEGORY(lcMain) // teleling.main: process start, links, signals
Q_DECLARE_LOGGING_CATEGORY(lcApp) // teleling.app: window and QML engine life cycle
Q_DECLARE_LOGGING_CATEGORY(lcBoot) // teleling.boot: database key and core start
Q_DECLARE_LOGGING_CATEGORY(lcKey) // teleling.key: Secret Service
Q_DECLARE_LOGGING_CATEGORY(lcCore) // teleling.core: commands with duration and result
Q_DECLARE_LOGGING_CATEGORY(lcTrace) // teleling.trace: every core event and query (level "trace" only)
Q_DECLARE_LOGGING_CATEGORY(lcSync) // teleling.sync: scheduler decisions
Q_DECLARE_LOGGING_CATEGORY(lcWakeup) // teleling.wakeup: scheduled wakeups (PowerDevil)
Q_DECLARE_LOGGING_CATEGORY(lcSleep) // teleling.sleep: logind
Q_DECLARE_LOGGING_CATEGORY(lcClockJump) // teleling.clockjump
Q_DECLARE_LOGGING_CATEGORY(lcNetwork) // teleling.network
Q_DECLARE_LOGGING_CATEGORY(lcPower) // teleling.power: UPower
Q_DECLARE_LOGGING_CATEGORY(lcSettings) // teleling.settings
Q_DECLARE_LOGGING_CATEGORY(lcNotify) // teleling.notify: notifications
Q_DECLARE_LOGGING_CATEGORY(lcTray) // teleling.tray
Q_DECLARE_LOGGING_CATEGORY(lcContacts) // teleling.contacts: contact directory and phone book
Q_DECLARE_LOGGING_CATEGORY(lcUi) // teleling.ui: TelelingApi and models
Q_DECLARE_LOGGING_CATEGORY(lcVoice) // teleling.voice: recording voice messages
Q_DECLARE_LOGGING_CATEGORY(lcCall) // teleling.call: calls (state, ringing, inhibitors, camera)
Q_DECLARE_LOGGING_CATEGORY(lcPerf) // teleling.perf: time until navigation steps are on screen (debug)
