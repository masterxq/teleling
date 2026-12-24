// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QColor>
#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QVariantMap>

#include "bridge/CoreBackend.h"
#include "platform/ContactDirectory.h"

class QTimer;

// QML singleton "Teleling" (module org.teleling.models): the state of the app in one place and the commands of the core
// as invokables.
//
// State: start-up of the core (coreState), account and login (auth), connection and fetching (syncState), counters.
//
// People are user ids; an author is a user id or "chat:<thread>" for a chat or channel that writes in its own name.
// Commands: every invokable that talks to the core returns the command id (> 0). Its outcome arrives as
// commandFinished(id, ok, error, data); every failure also as commandFailed(id, cmd, error, text) with a readable
// text, unless the page took the id over with claim(id) and shows the error itself. No command fails silently: a
// core that does not answer in time yields error "timeout", a stopped core "core_stopped". busyCommands lists the
// commands in flight.
class TelelingApi : public QObject
{
    Q_OBJECT
    // Start-up of the core: "starting", "running", "keyFailed" (the wallet did not hand out the key; retryStart()),
    // "databaseFailed" (the data does not open with its key; requestDataReset()), "startFailed" (other error, e.g.
    // storage full; retryStart()). coreError is the reason as a translated sentence without error codes,
    // coreErrorDetail the technical rest of the core's message (without its class), "" when there is none.
    Q_PROPERTY(QString coreState READ coreState NOTIFY coreStateChanged)
    Q_PROPERTY(QString coreError READ coreError NOTIFY coreStateChanged)
    Q_PROPERTY(QString coreErrorDetail READ coreErrorDetail NOTIFY coreStateChanged)
    // Account
    Q_PROPERTY(QString accountState READ accountState NOTIFY accountChanged)
    Q_PROPERTY(bool registered READ registered NOTIFY accountChanged)
    // Why there is no account any more: "session_ended" (ended on another device), "logout" or "".
    Q_PROPERTY(QString accountReason READ accountReason NOTIFY accountChanged)
    Q_PROPERTY(QString phoneNumber READ phoneNumber NOTIFY accountChanged)
    // Own user id
    Q_PROPERTY(QString user READ user NOTIFY accountChanged)
    // The account could not be loaded (core event error, scope "account"); "" if none.
    Q_PROPERTY(QString accountError READ accountError NOTIFY accountErrorChanged)
    // Login: the last step the core asked for ("" before the first) and all fields of its event, plus resend_at (ms
    // since epoch, from resend_in; 0 = none).
    Q_PROPERTY(QString authStep READ authStep NOTIFY authChanged)
    Q_PROPERTY(QVariantMap auth READ auth NOTIFY authChanged)
    // Connection of the core and the scheduler around it
    Q_PROPERTY(QString connectionState READ connectionState NOTIFY connectionChanged)
    Q_PROPERTY(QString connectionError READ connectionError NOTIFY connectionChanged)
    // "offline", "connected", "idle", "fetching", "backoff", "suspending", "asleep"
    Q_PROPERTY(QString syncState READ syncState NOTIFY syncStatusChanged)
    // The queue of the server is being fetched.
    Q_PROPERTY(bool syncing READ syncing NOTIFY syncStatusChanged)
    // ms since epoch, 0 = none
    Q_PROPERTY(qint64 lastSync READ lastSync NOTIFY syncStatusChanged)
    Q_PROPERTY(qint64 nextSync READ nextSync NOTIFY syncStatusChanged)
    Q_PROPERTY(qint64 retryAt READ retryAt NOTIFY syncStatusChanged)
    // Commands in flight (names, once per running command).
    Q_PROPERTY(QStringList busyCommands READ busyCommands NOTIFY busyChanged)
    // Counters, profile
    Q_PROPERTY(int unreadTotal READ unreadTotal NOTIFY unreadTotalChanged)
    // Own profile {user, first_name, last_name, username, number, bio, avatar} plus "name" (display name)
    Q_PROPERTY(QVariantMap profile READ profile NOTIFY profileChanged)
    // What Telegram wants the user to know or answer, empty when there is nothing: a login on a new device that waits
    // for "was it you?" {id, device, location, ts, count}, changed terms of service {id, body, styles, min_age}, a
    // message {body, styles}.
    Q_PROPERTY(QVariantMap newSession READ newSession NOTIFY noticesChanged)
    Q_PROPERTY(QVariantMap terms READ terms NOTIFY noticesChanged)
    Q_PROPERTY(QVariantMap serviceNotice READ serviceNotice NOTIFY noticesChanged)
    // Settings object (UiSettings); null when not provided.
    Q_PROPERTY(QObject *settings READ settings NOTIFY settingsChanged)
    // Thread currently shown in the window ("" if none). Written by the UI; its messages raise no notifications.
    Q_PROPERTY(QString activeThread READ activeThread WRITE setActiveThread NOTIFY activeThreadChanged)
    // Whether the main window is visible and active. Written by the UI.
    Q_PROPERTY(bool windowActive READ windowActive WRITE setWindowActive NOTIFY windowActiveChanged)
    // File for the UI's own settings (QtCore Settings in Main.qml); empty means Qt's default location.
    Q_PROPERTY(QUrl uiSettingsLocation READ uiSettingsLocation NOTIFY uiSettingsLocationChanged)
    // A phone book is attached and enabled.
    Q_PROPERTY(bool phoneBookActive READ phoneBookActive NOTIFY phoneBookChanged)

public:
    // contacts: the program's contact directory (not owned).
    TelelingApi(CoreBackend *core, ContactDirectory *contacts, QObject *parent = nullptr);
    ~TelelingApi() override;

    static TelelingApi *instance();
    CoreBackend *core() const { return m_core; }
    ContactDirectory *contacts() const { return m_contacts; }

    // Sends a command of the core (fields without "cmd") and tracks it like the invokables below: the id, then
    // commandFinished, and commandFailed unless claimed. For the models.
    qint64 command(const QString &cmd, QJsonObject fields = {});

    QString coreState() const { return m_coreState; }
    QString coreError() const { return m_coreError; }
    QString coreErrorDetail() const { return m_coreErrorDetail; }
    // Set by the app from the start-up of the core. error is the start error as reported: a core error with its
    // class ("wrong_key: ...", see docs/interface.md) or a readable sentence (key errors).
    void setCoreState(const QString &state, const QString &error = {});

    QString accountState() const { return m_accountState; }
    bool registered() const { return m_accountState == QLatin1String("registered"); }
    QString accountReason() const { return m_accountReason; }
    QString phoneNumber() const { return m_number; }
    QString user() const { return m_user; }
    QString accountError() const { return m_accountError; }
    QString authStep() const { return m_auth.value(QStringLiteral("step")).toString(); }
    QVariantMap auth() const { return m_auth; }
    QString connectionState() const { return m_connectionState; }
    QString connectionError() const { return m_connectionError; }
    QString syncState() const { return m_syncState; }
    bool syncing() const { return m_syncing; }
    qint64 lastSync() const { return m_lastSync; }
    qint64 nextSync() const { return m_nextSync; }
    qint64 retryAt() const { return m_retryAt; }
    // Set by the app from the scheduler.
    void setSyncStatus(const QString &state, bool syncing, qint64 lastSync, qint64 nextSync, qint64 retryAt);
    QStringList busyCommands() const;
    int unreadTotal() const { return m_unreadTotal; }
    QVariantMap profile() const { return m_profile; }
    QVariantMap newSession() const { return m_newSession; }
    QVariantMap terms() const { return m_terms; }
    QVariantMap serviceNotice() const { return m_serviceNotices.isEmpty() ? QVariantMap() : m_serviceNotices.first(); }
    // Read or put off; shows the next one.
    Q_INVOKABLE void dismissServiceNotice();
    Q_INVOKABLE void dismissTerms();
    QObject *settings() const { return m_settings; }
    void setSettings(QObject *settings);
    QString activeThread() const { return m_activeThread; }
    void setActiveThread(const QString &thread);
    bool windowActive() const { return m_windowActive; }
    void setWindowActive(bool active);
    QUrl uiSettingsLocation() const { return m_uiSettingsLocation; }
    void setUiSettingsLocation(const QUrl &location);
    bool phoneBookActive() const;

    // Command results
    // The page shows the outcome of this command itself: no commandFailed for it.
    Q_INVOKABLE void claim(qint64 id);
    Q_INVOKABLE bool isBusy(const QString &cmd) const;
    // Readable text for a failed command ("Sending failed: no connection"); with cmd "" the reason alone.
    Q_INVOKABLE QString errorText(const QString &cmd, const QString &error) const;

    // Start-up
    // After keyFailed or startFailed: read the key and start the core again.
    Q_INVOKABLE void retryStart();
    // After databaseFailed: keep the old data aside and start with empty data.
    Q_INVOKABLE void requestDataReset();

    // Login. Every step answers with its result (errors: wrong_code, wrong_password, rate_limited, ...) and, when it
    // worked, with the next step (auth).
    // Begins, or goes back to the phone number from any step.
    Q_INVOKABLE qint64 authStart();
    Q_INVOKABLE qint64 authPhone(const QString &phone);
    Q_INVOKABLE qint64 authQr();
    // The code from Telegram, an SMS, a call or an e-mail.
    Q_INVOKABLE qint64 authCode(const QString &code);
    Q_INVOKABLE qint64 authEmail(const QString &email);
    Q_INVOKABLE qint64 authResend();
    Q_INVOKABLE qint64 authPassword(const QString &password);
    // silent: people who have the number in their contacts are not told.
    Q_INVOKABLE qint64 authRegister(const QString &firstName, const QString &lastName, bool silent = false);
    // Forgotten password: a code to the recovery address, then the code with a new password ("" for none).
    Q_INVOKABLE qint64 authRecover();
    Q_INVOKABLE qint64 authRecoverCode(const QString &code, const QString &password, const QString &hint);
    // No access to the e-mail address that receives the codes.
    Q_INVOKABLE qint64 authEmailReset();
    // Deletes the account that asks for the password; the page has the user confirm it twice.
    Q_INVOKABLE qint64 authDeleteAccount();
    Q_INVOKABLE qint64 logout();
    // Own account: devices, password, privacy, name, number (docs/interface.md, "Own account"), with the commands and
    // results named there; other commands are refused (-1). Values are secrets: they are not logged.
    Q_INVOKABLE qint64 account(const QString &cmd, const QVariantMap &fields = {});
    // Scheduled messages, ending a poll, stickers and GIFs (docs/interface.md), with the commands and results named
    // there; other commands are refused (-1).
    Q_INVOKABLE qint64 request(const QString &cmd, const QVariantMap &fields = {});
    // Whether text is the login code of another device (tg://login?token=...).
    Q_INVOKABLE bool isLoginLink(const QString &text) const;
    // Logs in the device that shows this code. Only for codes read by the camera in the app and confirmed by the user:
    // whoever gets somebody to accept such a link takes over the account.
    Q_INVOKABLE qint64 linkDevice(const QString &url);
    // Fetch messages now (scheduler).
    Q_INVOKABLE void fetchNow();

    // Messages; a message is its id within its thread.
    // mentions: [{start, length, user}] of the "@Name" texts in body (UTF-16 offsets, as QString/JS indexes).
    Q_INVOKABLE qint64 sendMessage(const QString &thread, const QString &body, qint64 replyTo = 0,
                                   const QStringList &attachments = {}, const QVariantList &mentions = {});
    // A recorded voice message (VoiceRecorder): the file as the message's only attachment, marked as voice message.
    // The command "send" with its fields: thread, body, attachments [{path, as_file}], sticker, gif, location or poll,
    // mentions, reply_to, and when and how (silent, send_at, when_online).
    Q_INVOKABLE qint64 send(const QVariantMap &message);
    Q_INVOKABLE qint64 sendVoiceNote(const QString &thread, const QString &path, qint64 durationMs, qint64 replyTo = 0);
    Q_INVOKABLE qint64 resendMessage(const QString &thread, qint64 id);
    Q_INVOKABLE qint64 forwardMessages(const QString &thread, const QVariantList &ids, const QString &to);
    // What may be done with a message; result data {can_edit, can_delete_me, can_delete_all, can_forward, can_reply,
    // can_save, reactions: [emoji]}.
    Q_INVOKABLE qint64 requestProperties(const QString &thread, qint64 id);
    // Our choice in a poll (option indexes; empty withdraws the vote).
    Q_INVOKABLE qint64 votePoll(const QString &thread, qint64 id, const QVariantList &options);
    Q_INVOKABLE qint64 react(const QString &thread, qint64 id, const QString &emoji, bool remove = false);
    Q_INVOKABLE qint64 editMessage(const QString &thread, qint64 id, const QString &body, const QVariantList &mentions = {});
    Q_INVOKABLE qint64 deleteMessages(const QString &thread, const QVariantList &ids, bool forEveryone);
    Q_INVOKABLE qint64 markRead(const QString &thread, qint64 upToId);
    Q_INVOKABLE qint64 sendTyping(const QString &thread, bool started);
    Q_INVOKABLE qint64 setDraft(const QString &thread, const QString &text);
    Q_INVOKABLE qint64 downloadAttachment(const QString &thread, qint64 id, int index, bool thumbnail = false);
    Q_INVOKABLE qint64 cancelDownload(const QString &thread, qint64 id, int index);
    // A voice message or round video was played.
    Q_INVOKABLE qint64 markOpened(const QString &thread, qint64 id);
    // Messages with a text, on the server and here, newest first; thread "" searches everywhere and finds public
    // chats as well. Result data {messages: [message], threads: [thread], next}; next ("" at the end) as from continues.
    Q_INVOKABLE qint64 search(const QString &text, const QString &thread = {}, const QString &from = {}, int limit = 50);

    // Threads
    // Deletes the history (forEveryone: also for the other side), or leaves the group or channel.
    Q_INVOKABLE qint64 deleteThread(const QString &thread, bool forEveryone = false);
    Q_INVOKABLE qint64 joinThread(const QString &thread);
    Q_INVOKABLE qint64 pinThread(const QString &thread, bool pinned);
    Q_INVOKABLE qint64 markThreadUnread(const QString &thread, bool marked);
    Q_INVOKABLE qint64 archiveThread(const QString &thread, bool archived);
    // until: 0 = unmute, -1 = always, otherwise ms since epoch
    Q_INVOKABLE qint64 muteThread(const QString &thread, qint64 until);
    // user: also the id of a group or channel that writes in its own name
    Q_INVOKABLE qint64 setBlocked(const QString &user, bool blocked);
    // Loads members and description of a group or channel for group().
    // Members come in steps of 200 from offset; result data {count, end}.
    Q_INVOKABLE qint64 loadGroup(const QString &thread, int offset = 0);
    // All a person shows of themself (bio, common groups), for contact().
    Q_INVOKABLE qint64 loadUser(const QString &user);
    // The chat with a person; result data {thread}.
    Q_INVOKABLE qint64 chatWith(const QString &user);

    // Links
    // Whether text is a link of Telegram (t.me, tg://).
    Q_INVOKABLE bool isTelegramLink(const QString &text) const;
    // A link tapped in a message: those of Telegram open here (linkRequested), everything else in its application.
    Q_INVOKABLE void openLink(const QString &url);
    // Outside of Teleling.
    Q_INVOKABLE void openExternally(const QString &url) const;
    // Where a link of Telegram leads; result data {type, thread, id, title, member_count, url}: type "thread" (id 0 =
    // the chat itself), "join" (an invitation: ask, then joinLink or joinThread) or "unsupported" (openExternally).
    Q_INVOKABLE qint64 resolveLink(const QString &url);
    // Accepts an invitation; result data {thread}.
    Q_INVOKABLE qint64 joinLink(const QString &url);
    // The link waiting for the window (set by handleLink), emptied by taking it.
    Q_INVOKABLE QString takeLink();
    // Whether openDevices() was called since; once.
    Q_INVOKABLE bool takeDevicesRequest();

    // Profile and contacts
    // changes: any of first_name, last_name, bio, avatar ("" removes the avatar)
    Q_INVOKABLE qint64 setProfile(const QVariantMap &changes);
    // phone number (any format, completed with the default calling code) or username; result data {user, thread, name}
    Q_INVOKABLE qint64 lookupContact(const QString &phoneOrUsername);

    // Queries
    // Thread object with title and avatar resolved (see ContactDirectory) and "muted" (bool, now).
    Q_INVOKABLE QVariantMap thread(const QString &thread) const;
    Q_INVOKABLE QVariantMap group(const QString &thread) const;
    // The contact object of the core; empty when unknown.
    Q_INVOKABLE QVariantMap contact(const QString &user) const;
    // {db_bytes, files_bytes}, empty when unknown
    Q_INVOKABLE QVariantMap storageUsage() const;
    // Folder for recordings and pasted pictures, "" when unknown
    Q_INVOKABLE QString outbox() const;
    // The chat an author writes as ("chat:<thread>"), "" for a person.
    Q_INVOKABLE QString threadOfAuthor(const QString &author) const;
    // "You" for the own user, else contactName().
    Q_INVOKABLE QString displayName(const QString &author) const;
    // Phone book name, then the core's name, number, user name, "Unknown"; the title for a chat.
    Q_INVOKABLE QString contactName(const QString &author, const QString &coreName = {}) const;
    // Telegram picture first, phone book photo as fallback; a local path or an image:// URL; empty for none.
    Q_INVOKABLE QString contactAvatar(const QString &author, const QString &coreAvatar = {}) const;
    Q_INVOKABLE QString phoneBookName(const QString &e164) const;
    // "image://teleling-phonebook/<e164>/<generation>" if the phone book has a photo for the number, else "".
    Q_INVOKABLE QString phoneBookPhoto(const QString &e164) const;
    // Thread object with title, avatar and "muted" resolved.
    QVariantMap resolveThread(QVariantMap thread) const;
    static bool isMuted(const QVariantMap &thread);
    // One line for a message in the chat list, notifications and replies: its text, or what it is (kind: last_kind of
    // a thread, see MessageText).
    Q_INVOKABLE QString formatSnippet(const QString &text, const QString &kind = {}) const;
    // A system message (code or code:argument) as a sentence; self: our own doing, else actor's.
    Q_INVOKABLE QString systemText(const QString &body, bool self, const QString &actor) const;
    Q_INVOKABLE QStringList typingNames(const QString &thread) const;

    // Helpers
    // Stable color for a thread, user or author id.
    Q_INVOKABLE QColor avatarColor(const QString &key) const;
    // The core loads pictures only on request: asks for that of a person, author or chat on screen. Asks once per key
    // and collects the keys of a page; the picture arrives with contactsChanged or the thread.
    Q_INVOKABLE void wantAvatar(const QString &key);
    // Files of the sticker and GIF collection: asked for together after a moment (fileReady() tells the path, "" = not
    // possible); drop what went off screen before that. fileOf: the path if it came already.
    Q_INVOKABLE void wantFile(qint64 fileId);
    Q_INVOKABLE void dropFile(qint64 fileId);
    Q_INVOKABLE QString fileOf(qint64 fileId) const { return m_files.value(fileId); }
    // How long texts may be, how many answers a poll has, how far ahead messages are scheduled.
    Q_INVOKABLE QVariantMap limits() const;
    Q_INVOKABLE QString formatListTime(qint64 ms) const;
    Q_INVOKABLE QString formatTime(qint64 ms) const;
    Q_INVOKABLE QString formatDay(qint64 ms) const;
    Q_INVOKABLE QString formatDateTime(qint64 ms) const;
    Q_INVOKABLE QString formatSize(qint64 bytes) const;
    Q_INVOKABLE QString formatMuteUntil(qint64 until) const;
    // Line below the name of a person: "online", "last seen today at 12:30"; "" when unknown.
    // person: a thread or contact object (online, last_seen, last_seen_kind)
    Q_INVOKABLE QString formatLastSeen(const QVariantMap &person) const;
    // "5 minutes", "2 hours" (rounded up)
    Q_INVOKABLE QString formatSpan(qint64 seconds) const;
    // "12K" for large counts (views, members)
    Q_INVOKABLE QString formatCount(qint64 count) const;
    Q_INVOKABLE QString formatPhone(const QString &e164) const;
    // [{name, code ("+49"), iso ("DE")}], sorted by name; the entry for the system locale comes first.
    Q_INVOKABLE QVariantList countryCodes() const;
    // Calling code for numbers typed without one: setting, else the own number's, else the locale's.
    Q_INVOKABLE QString defaultCountryCode() const;
    // E.164 from a number typed in any format; "" when it is not a plausible number.
    Q_INVOKABLE QString toE164(const QString &countryCode, const QString &number) const;
    Q_INVOKABLE QString localPath(const QUrl &url) const;
    Q_INVOKABLE QUrl fileUrl(const QString &path) const;
    Q_INVOKABLE void copyToClipboard(const QString &text) const;
    Q_INVOKABLE qint64 now() const { return QDateTime::currentMSecsSinceEpoch(); }
    // Diagnostics: true if the part `name` is turned off with TELELING_PERF_OFF (see PerfDiagnostics.h).
    Q_INVOKABLE bool perfOff(const QString &name) const;

public Q_SLOTS:
    // Asks the UI to show this thread (e.g. from a notification).
    void openThread(const QString &thread);
    // Opens the thread (if needed) and puts the cursor into its message field, e.g. for "Reply" in a notification.
    void focusComposer(const QString &thread);
    // A link of Telegram from outside (browser, other apps) or from a message: kept for the window (linkRequested).
    void handleLink(const QString &url);
    // Shows the devices of the account, once there is a window and an account (a tap on the notification of a new login).
    void openDevices();
    // Reloads account state, login step, profile and counters from the core.
    void refresh();

Q_SIGNALS:
    void fileReady(qint64 fileId, const QString &path);
    void coreStateChanged();
    void accountChanged();
    void accountErrorChanged();
    void authChanged();
    void connectionChanged();
    void syncStatusChanged();
    void busyChanged();
    void unreadTotalChanged();
    void profileChanged();
    void noticesChanged();
    void settingsChanged();
    void activeThreadChanged();
    void windowActiveChanged();
    void uiSettingsLocationChanged();
    void contactsChanged();
    // Phone book attached, enabled/disabled or its contents changed: names and pictures may differ.
    void phoneBookChanged();
    // Requests to the app.
    void retryStartRequested();
    void dataResetRequested();
    void fetchRequested();
    void commandFinished(qint64 id, bool ok, const QString &error, const QVariantMap &data);
    void commandFailed(qint64 id, const QString &cmd, const QString &error, const QString &text);
    void openThreadRequested(const QString &thread);
    // A link of Telegram waits (takeLink).
    void linkRequested();
    void devicesRequested();
    void composerFocusRequested(const QString &thread);
    // Core event "error" (scope "account", "send", ...).
    void errorOccurred(const QString &scope, const QString &message);
    void typingChanged(const QString &thread);

    // Raw core events for the models.
    void coreEvent(const QString &type, const QJsonObject &payload);

private:
    QJsonValue ask(const QString &q, QJsonObject fields = {}) const;
    void onEvent(const QString &type, const QJsonObject &payload);
    void onResult(const QJsonObject &result);
    void applyAccount(const QJsonObject &o);
    void applyProfile(const QJsonObject &o);
    void applyAuth(const QJsonObject &o);
    void expireTyping();
    void watchMute(const QJsonObject &thread);
    void onMuteTimer();

    void askAvatars();
    void clearNotices();

    QPointer<CoreBackend> m_core;
    QSet<QString> m_askedAvatars;
    QStringList m_wantedAvatars;
    void askFiles();
    QList<qint64> m_wantedFiles;
    QSet<qint64> m_askedFiles;
    QHash<qint64, QString> m_files;
    QVariantMap m_newSession;
    QVariantMap m_terms;
    QList<QVariantMap> m_serviceNotices;
    QPointer<ContactDirectory> m_contacts;
    QPointer<QObject> m_settings;
    // The app reports "starting" while it brings the core up; a backend given ready (demo session, tests) runs.
    QString m_coreState = QStringLiteral("running");
    QString m_coreError;
    QString m_coreErrorDetail;
    QString m_accountState = QStringLiteral("unregistered");
    QString m_number;
    QString m_user;
    QString m_accountReason;
    QString m_accountError;
    QVariantMap m_auth;
    // "auth_start" in flight
    qint64 m_authStartId = 0;
    QString m_connectionState = QStringLiteral("offline");
    QString m_connectionError;
    QString m_syncState = QStringLiteral("idle");
    bool m_syncing = false;
    qint64 m_lastSync = 0;
    qint64 m_nextSync = 0;
    qint64 m_retryAt = 0;
    int m_unreadTotal = 0;
    QVariantMap m_profile;
    QString m_link;
    bool m_devicesWanted = false;
    QUrl m_uiSettingsLocation;
    QString m_activeThread;
    bool m_windowActive = false;
    // Commands sent from here, and those whose failure the page shows itself.
    QHash<qint64, QString> m_own;
    QSet<qint64> m_claimed;
    // thread -> author -> expiry
    QHash<QString, QHash<QString, QDateTime>> m_typing;
    QTimer *m_typingTimer = nullptr;
    // End of temporary mutes: ms -> threads
    QMap<qint64, QSet<QString>> m_muteEnds;
    QTimer *m_muteTimer = nullptr;
};
