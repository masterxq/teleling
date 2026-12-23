// SPDX-License-Identifier: AGPL-3.0-or-later
#include "LogCategories.h"

// Defaults are "info and up"; Log::setLevel() replaces them through filter rules.
Q_LOGGING_CATEGORY(lcMain, "teleling.main", QtInfoMsg)
Q_LOGGING_CATEGORY(lcApp, "teleling.app", QtInfoMsg)
Q_LOGGING_CATEGORY(lcBoot, "teleling.boot", QtInfoMsg)
Q_LOGGING_CATEGORY(lcKey, "teleling.key", QtInfoMsg)
Q_LOGGING_CATEGORY(lcCore, "teleling.core", QtInfoMsg)
Q_LOGGING_CATEGORY(lcTrace, "teleling.trace", QtWarningMsg)
Q_LOGGING_CATEGORY(lcSync, "teleling.sync", QtInfoMsg)
Q_LOGGING_CATEGORY(lcWakeup, "teleling.wakeup", QtInfoMsg)
Q_LOGGING_CATEGORY(lcSleep, "teleling.sleep", QtInfoMsg)
Q_LOGGING_CATEGORY(lcClockJump, "teleling.clockjump", QtInfoMsg)
Q_LOGGING_CATEGORY(lcNetwork, "teleling.network", QtInfoMsg)
Q_LOGGING_CATEGORY(lcPower, "teleling.power", QtInfoMsg)
Q_LOGGING_CATEGORY(lcSettings, "teleling.settings", QtInfoMsg)
Q_LOGGING_CATEGORY(lcNotify, "teleling.notify", QtInfoMsg)
Q_LOGGING_CATEGORY(lcTray, "teleling.tray", QtInfoMsg)
Q_LOGGING_CATEGORY(lcContacts, "teleling.contacts", QtInfoMsg)
Q_LOGGING_CATEGORY(lcUi, "teleling.ui", QtInfoMsg)
Q_LOGGING_CATEGORY(lcVoice, "teleling.voice", QtInfoMsg)
Q_LOGGING_CATEGORY(lcCall, "teleling.call", QtInfoMsg)
Q_LOGGING_CATEGORY(lcPerf, "teleling.perf", QtInfoMsg)
