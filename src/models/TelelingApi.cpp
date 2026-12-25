// SPDX-License-Identifier: GPL-3.0-or-later
#include "TelelingApi.h"

#include "bridge/CoreBackend.h"
#include "PerfDiagnostics.h"
#include "log/LogCategories.h"
#include "platform/ContactDirectory.h"
#include "platform/MessageText.h"
#include "platform/PhoneNumbers.h"

#include <KLocalizedString>

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <utility>

namespace
{
TelelingApi *s_instance = nullptr;
constexpr int TypingTimeoutMs = 15000;
// Prefix of an author that is a chat
const QLatin1String AuthorChat("chat:");

// Numbers from QML (ids, option indexes) come as doubles.
QJsonArray idArray(const QVariantList &list)
{
    QJsonArray a;
    for (const auto &v : list)
        a.append(v.toLongLong());
    return a;
}

QString scope(bool forEveryone)
{
    return forEveryone ? QStringLiteral("everyone") : QStringLiteral("me");
}

// Commands whose failures their pages show as part of their own state, or that nobody waits for.
bool showsOwnErrors(const QString &cmd)
{
    static const QSet<QString> quiet{QStringLiteral("typing"),       QStringLiteral("set_draft"),          QStringLiteral("thread_open"),
                                     QStringLiteral("thread_close"), QStringLiteral("threads_load"),       QStringLiteral("group_load"),
                                     QStringLiteral("topics_load"),
                                     QStringLiteral("user_load"),    QStringLiteral("message_properties"), QStringLiteral("history_load"),
                                     QStringLiteral("mark_read"),    QStringLiteral("content_open"),       QStringLiteral("download_cancel")};
    return quiet.contains(cmd) || cmd.startsWith(QLatin1String("auth_"));
}
}

TelelingApi::TelelingApi(CoreBackend *core, ContactDirectory *contacts, QObject *parent)
    : QObject(parent)
    , m_core(core)
    , m_contacts(contacts)
{
    s_instance = this;
    m_typingTimer = new QTimer(this);
    m_typingTimer->setInterval(1000);
    connect(m_typingTimer, &QTimer::timeout, this, &TelelingApi::expireTyping);
    m_muteTimer = new QTimer(this);
    m_muteTimer->setSingleShot(true);
    connect(m_muteTimer, &QTimer::timeout, this, &TelelingApi::onMuteTimer);
    if (m_core) {
        connect(m_core, &CoreBackend::event, this, &TelelingApi::onEvent);
        connect(m_core, &CoreBackend::busyCommandsChanged, this, &TelelingApi::busyChanged);
    }
    // One signal for the models (contactsChanged); phoneBookChanged notifies the property only.
    connect(m_contacts, &ContactDirectory::changed, this, &TelelingApi::contactsChanged);
    connect(m_contacts, &ContactDirectory::changed, this, &TelelingApi::phoneBookChanged);
    refresh();
}

TelelingApi::~TelelingApi()
{
    if (s_instance == this)
        s_instance = nullptr;
}

TelelingApi *TelelingApi::instance()
{
    return s_instance;
}

void TelelingApi::setCoreState(const QString &state, const QString &error)
{
    // Start errors of the core begin with their class; the user gets a sentence for it, the rest as detail.
    static const QRegularExpression classed(QStringLiteral("^(wrong_key|db_corrupt|storage_full|io|core_running|no_api_credentials|tdlib_missing)(?::\\s*(.*))?$"),
                                            QRegularExpression::DotMatchesEverythingOption);
    QString text = error;
    QString detail;
    if (const auto m = classed.match(error); m.hasMatch()) {
        const QString kind = m.captured(1);
        detail = m.captured(2).trimmed();
        if (kind == QLatin1String("wrong_key"))
            text = i18n("Your messages do not open with their key. The key may be wrong, or the data damaged.");
        else if (kind == QLatin1String("db_corrupt"))
            text = i18n("The data of your messages is damaged.");
        else if (kind == QLatin1String("storage_full"))
            text = i18n("The storage of this device is full. Free some space and try again.");
        else if (kind == QLatin1String("io"))
            text = i18n("The folder with your messages cannot be read or written.");
        else if (kind == QLatin1String("no_api_credentials"))
            text = i18n("This build of Teleling has no key for the Telegram API and cannot connect. Your messages are untouched.");
        else if (kind == QLatin1String("tdlib_missing"))
            text = i18n("The Telegram library (TDLib) is missing or cannot be loaded. Your messages are untouched.");
        else
            text = i18n("Teleling is still shutting down. Try again in a moment.");
    } else if (!error.isEmpty() && state == QLatin1String("startFailed")) {
        // A start error without class: say what happened, keep the text as detail.
        text = i18n("Teleling could not open your messages.");
        detail = error;
    }
    if (state == m_coreState && text == m_coreError && detail == m_coreErrorDetail)
        return;
    qCInfo(lcUi) << "core state" << state;
    m_coreState = state;
    m_coreError = text;
    m_coreErrorDetail = detail;
    Q_EMIT coreStateChanged();
}

void TelelingApi::setSyncStatus(const QString &state, bool syncing, qint64 lastSync, qint64 nextSync, qint64 retryAt)
{
    if (state == m_syncState && syncing == m_syncing && lastSync == m_lastSync && nextSync == m_nextSync && retryAt == m_retryAt)
        return;
    m_syncState = state;
    m_syncing = syncing;
    m_lastSync = lastSync;
    m_nextSync = nextSync;
    m_retryAt = retryAt;
    Q_EMIT syncStatusChanged();
}

void TelelingApi::refresh()
{
    if (!m_core)
        return;
    applyAccount(ask(QStringLiteral("account")).toObject());
    applyAuth(ask(QStringLiteral("auth")).toObject());
    if (!registered())
        return;
    applyProfile(ask(QStringLiteral("profile")).toObject());
    // The core counts unmuted threads, archived ones included; the event unread_total keeps it current.
    const QJsonValue v = ask(QStringLiteral("unread_total"));
    if (v.isDouble() && v.toInt() != m_unreadTotal) {
        m_unreadTotal = v.toInt();
        Q_EMIT unreadTotalChanged();
    }
    // Temporary mutes end without an event from the core.
    for (const QJsonValue &t : ask(QStringLiteral("threads")).toArray())
        watchMute(t.toObject());
}

qint64 TelelingApi::command(const QString &cmd, QJsonObject fields)
{
    if (!m_core)
        return -1;
    fields.insert(QStringLiteral("cmd"), cmd);
    const qint64 id = m_core->command(fields);
    m_own.insert(id, cmd);
    return id;
}

QJsonValue TelelingApi::ask(const QString &q, QJsonObject fields) const
{
    if (!m_core)
        return {};
    fields.insert(QStringLiteral("q"), q);
    return m_core->query(fields);
}

QStringList TelelingApi::busyCommands() const
{
    return m_core ? m_core->busyCommands() : QStringList();
}

bool TelelingApi::isBusy(const QString &cmd) const
{
    return busyCommands().contains(cmd);
}

void TelelingApi::claim(qint64 id)
{
    if (m_own.contains(id))
        m_claimed.insert(id);
}

void TelelingApi::onResult(const QJsonObject &p)
{
    const qint64 id = p.value(QStringLiteral("id")).toInteger();
    if (!m_own.contains(id))
        return; // sent by the platform side (scheduler, notifications); logged by CoreBackend
    const QString cmd = m_own.take(id);
    const bool claimed = m_claimed.remove(id);
    const bool ok = p.value(QStringLiteral("ok")).toBool();
    const QString error = p.value(QStringLiteral("error")).toString();
    // No file_ready follows; whoever still shows them may ask again.
    if (!ok && cmd == QLatin1String("files_load"))
        m_askedFiles.clear();

    if (id == m_authStartId)
        m_authStartId = 0;
    Q_EMIT commandFinished(id, ok, error, p.value(QStringLiteral("data")).toObject().toVariantMap());
    if (!ok && !claimed && !showsOwnErrors(cmd)) {
        qCInfo(lcUi) << "command failed:" << cmd << error;
        Q_EMIT commandFailed(id, cmd, error, errorText(cmd, error));
    }
}

QString TelelingApi::errorText(const QString &cmd, const QString &error) const
{
    const QString code = error.section(QLatin1Char(':'), 0, 0).trimmed();
    QString reason;
    if (code == QLatin1String("core_stopped"))
        reason = i18nc("@info command failed", "Teleling cannot open its messages right now");
    else if (code == QLatin1String("timeout"))
        reason = i18nc("@info command failed", "no answer in time");
    else if (code == QLatin1String("offline") || code == QLatin1String("not_connected"))
        reason = i18nc("@info command failed", "no connection");
    else if (code == QLatin1String("not_registered"))
        reason = i18nc("@info command failed", "you are not logged in");
    else if (code == QLatin1String("rate_limited")) {
        const int seconds = error.section(QLatin1Char(':'), 1, 1).trimmed().toInt();
        reason = seconds > 0 ? i18nc("@info command failed, %1 a duration", "too many attempts, please wait %1", formatSpan(seconds))
                             : i18nc("@info command failed", "too many attempts, please wait a while");
    } else if (code == QLatin1String("forbidden"))
        reason = i18nc("@info command failed", "you are not allowed to do this");
    else if (code == QLatin1String("not_found"))
        reason = i18nc("@info command failed", "not found");
    else if (code == QLatin1String("too_long"))
        reason = i18nc("@info command failed", "the text is too long");
    else if (code == QLatin1String("too_far"))
        reason = i18nc("@info command failed", "too far back");
    else if (code == QLatin1String("invalid_phone"))
        reason = i18nc("@info command failed", "the phone number is not valid");
    else if (code == QLatin1String("phone_banned"))
        reason = i18nc("@info command failed", "Telegram has blocked this phone number");
    else if (code == QLatin1String("wrong_code"))
        reason = i18nc("@info command failed", "the code is wrong");
    else if (code == QLatin1String("code_expired"))
        reason = i18nc("@info command failed", "the code expired, please ask for a new one");
    else if (code == QLatin1String("wrong_password"))
        reason = i18nc("@info command failed", "the password is wrong");
    else if (code == QLatin1String("invalid_email"))
        reason = i18nc("@info command failed", "the e-mail address is not valid");
    else if (code == QLatin1String("invalid_name"))
        reason = i18nc("@info command failed", "this name is not possible");
    else if (code == QLatin1String("invalid_username"))
        reason = i18nc("@info command failed", "this username is not possible");
    else if (code == QLatin1String("username_taken"))
        reason = i18nc("@info command failed", "somebody else has this username");
    else if (code == QLatin1String("phone_occupied"))
        reason = i18nc("@info command failed", "this number already has a Telegram account");
    else if (code == QLatin1String("invalid_link"))
        reason = i18nc("@info command failed", "this is not a valid login code");
    else if (code == QLatin1String("link_expired"))
        reason = i18nc("@info command failed", "the code is too old, the other device shows a new one");
    else if (code == QLatin1String("link_used"))
        reason = i18nc("@info command failed", "the code was already used");
    else if (code == QLatin1String("password_required"))
        reason = i18nc("@info command failed", "your password is needed");
    else if (code == QLatin1String("fresh_session"))
        reason = i18nc("@info command failed", "Telegram allows this only some time after logging in on this device, please try again later");
    else if (code == QLatin1String("not_supported"))
        reason = i18nc("@info command failed", "not supported yet");
    else if (code == QLatin1String("unknown_command"))
        reason = i18nc("@info command failed", "not available in this version");
    else if (code == QLatin1String("telegram"))
        // "telegram:<code> <TEXT>": the server's own words, better than none
        reason = error.section(QLatin1Char(':'), 1).trimmed();
    else
        reason = error;

    QString action;
    if (cmd == QLatin1String("send") || cmd == QLatin1String("resend"))
        action = i18nc("@info failed action", "Sending failed");
    else if (cmd == QLatin1String("forward"))
        action = i18nc("@info failed action", "Forwarding failed");
    else if (cmd == QLatin1String("react"))
        action = i18nc("@info failed action", "Reaction failed");
    else if (cmd == QLatin1String("edit"))
        action = i18nc("@info failed action", "Editing failed");
    else if (cmd == QLatin1String("delete") || cmd == QLatin1String("thread_delete"))
        action = i18nc("@info failed action", "Deleting failed");
    else if (cmd == QLatin1String("download"))
        action = i18nc("@info failed action", "Download failed");
    else if (cmd == QLatin1String("poll_vote"))
        action = i18nc("@info failed action", "Voting failed");
    else if (cmd == QLatin1String("thread_join") || cmd == QLatin1String("link_join"))
        action = i18nc("@info failed action", "Joining failed");
    else if (cmd.startsWith(QLatin1String("thread_")) || cmd == QLatin1String("chat_with"))
        action = i18nc("@info failed action", "Changing the chat failed");
    else if (cmd == QLatin1String("profile_set"))
        action = i18nc("@info failed action", "Saving the profile failed");
    else if (cmd == QLatin1String("contact_lookup") || cmd == QLatin1String("search"))
        action = i18nc("@info failed action", "Search failed");
    else if (cmd == QLatin1String("link_resolve"))
        action = i18nc("@info failed action", "Opening the link failed");
    else if (cmd == QLatin1String("history_load"))
        action = i18nc("@info failed action", "Loading older messages failed");
    else if (cmd == QLatin1String("logout"))
        action = i18nc("@info failed action", "Logging out failed");
    else if (cmd == QLatin1String("block"))
        action = i18nc("@info failed action", "Blocking failed");
    else if (cmd.startsWith(QLatin1String("auth_")))
        action = i18nc("@info failed action", "Login failed");
    else
        action = i18nc("@info failed action", "Action failed");
    // The page of the login shows the reason alone.
    if (cmd.isEmpty())
        return reason;
    return i18nc("@info failed action: reason", "%1: %2", action, reason);
}

void TelelingApi::onEvent(const QString &type, const QJsonObject &p)
{
    if (type == QLatin1String("result")) {
        onResult(p);
    } else if (type == QLatin1String("account_state")) {
        const bool wasRegistered = registered();
        applyAccount(p);
        if (registered() && !wasRegistered) {
            m_auth.clear();
            Q_EMIT authChanged();
            if (!m_accountError.isEmpty()) {
                m_accountError.clear();
                Q_EMIT accountErrorChanged();
            }
            refresh();
        } else if (!registered() && wasRegistered) {
            m_unreadTotal = 0;
            Q_EMIT unreadTotalChanged();
            applyProfile({});
            clearNotices();
            m_wantedFiles.clear();
            m_askedFiles.clear();
            m_files.clear();
            m_devicesWanted = false;
            m_typing.clear();
            m_muteEnds.clear();
        }
    } else if (type == QLatin1String("auth")) {
        applyAuth(p);
    } else if (type == QLatin1String("connection")) {
        m_connectionState = p.value(QStringLiteral("state")).toString();
        m_connectionError = p.value(QStringLiteral("error")).toString();
        Q_EMIT connectionChanged();
    } else if (type == QLatin1String("unread_total")) {
        const int count = p.value(QStringLiteral("count")).toInt();
        if (count != m_unreadTotal) {
            m_unreadTotal = count;
            Q_EMIT unreadTotalChanged();
        }
    } else if (type == QLatin1String("profile_updated")) {
        applyProfile(p.value(QStringLiteral("profile")).toObject());
    } else if (type == QLatin1String("session_unconfirmed")) {
        m_newSession = p.value(QStringLiteral("count")).toInt() > 0 ? p.toVariantMap() : QVariantMap();
        Q_EMIT noticesChanged();
    } else if (type == QLatin1String("terms")) {
        m_terms = p.toVariantMap();
        Q_EMIT noticesChanged();
    } else if (type == QLatin1String("service_notice")) {
        m_serviceNotices << p.toVariantMap();
        Q_EMIT noticesChanged();
    } else if (type == QLatin1String("file_ready")) {
        const qint64 id = p.value(QStringLiteral("id")).toInteger();
        const QString path = p.value(QStringLiteral("path")).toString();
        // One that failed may be asked for again.
        m_askedFiles.remove(id);
        if (!path.isEmpty())
            m_files.insert(id, path);
        Q_EMIT fileReady(id, path);
    } else if (type == QLatin1String("typing")) {
        const QString thread = p.value(QStringLiteral("thread")).toString();
        const QString author = p.value(QStringLiteral("author")).toString();
        if (p.value(QStringLiteral("started")).toBool())
            m_typing[thread].insert(author, QDateTime::currentDateTime().addMSecs(TypingTimeoutMs));
        else
            m_typing[thread].remove(author);
        if (m_typing.value(thread).isEmpty())
            m_typing.remove(thread);
        if (!m_typing.isEmpty() && !m_typingTimer->isActive())
            m_typingTimer->start();
        Q_EMIT typingChanged(thread);
    } else if (type == QLatin1String("message_new")) {
        // A new message ends the author's typing indicator.
        const auto msg = p.value(QStringLiteral("message")).toObject();
        const QString thread = msg.value(QStringLiteral("thread")).toString();
        const QString author = msg.value(QStringLiteral("author")).toString();
        if (m_typing.contains(thread) && m_typing[thread].remove(author)) {
            if (m_typing[thread].isEmpty())
                m_typing.remove(thread);
            Q_EMIT typingChanged(thread);
        }
    } else if (type == QLatin1String("thread_updated")) {
        watchMute(p.value(QStringLiteral("thread")).toObject());
    } else if (type == QLatin1String("error")) {
        const QString scope = p.value(QStringLiteral("scope")).toString();
        const QString message = p.value(QStringLiteral("message")).toString();
        qCWarning(lcUi) << "core error" << scope << message;
        if (scope == QLatin1String("account") && message != m_accountError) {
            m_accountError = message;
            Q_EMIT accountErrorChanged();
        }
        Q_EMIT errorOccurred(scope, message);
    }
    Q_EMIT coreEvent(type, p);
}

void TelelingApi::applyAccount(const QJsonObject &o)
{
    if (o.isEmpty())
        return;
    m_accountState = o.value(QStringLiteral("state")).toString(QStringLiteral("unregistered"));
    m_accountReason = o.value(QStringLiteral("reason")).toString();
    m_number = o.value(QStringLiteral("number")).toString();
    m_user = o.value(QStringLiteral("user")).toString();
    if (!registered())
        m_askedAvatars.clear();
    if (m_contacts)
        m_contacts->setOwnNumber(m_number);
    Q_EMIT accountChanged();
}

void TelelingApi::applyAuth(const QJsonObject &o)
{
    if (o.isEmpty())
        return;
    m_auth = o.toVariantMap();
    m_auth.remove(QStringLiteral("ev"));
    const qint64 wait = o.value(QStringLiteral("resend_in")).toInteger();
    m_auth.insert(QStringLiteral("resend_at"), wait > 0 ? QDateTime::currentMSecsSinceEpoch() + wait * 1000 : qint64(0));
    qCInfo(lcUi) << "login step" << authStep();
    Q_EMIT authChanged();
}

void TelelingApi::applyProfile(const QJsonObject &o)
{
    m_profile = o.toVariantMap();
    const QString name = QStringList{o.value(QStringLiteral("first_name")).toString(), o.value(QStringLiteral("last_name")).toString()}
                             .join(QLatin1Char(' '))
                             .trimmed();
    m_profile.insert(QStringLiteral("name"), name);
    Q_EMIT profileChanged();
}

void TelelingApi::expireTyping()
{
    const auto now = QDateTime::currentDateTime();
    QStringList changed;
    for (auto it = m_typing.begin(); it != m_typing.end();) {
        auto &authors = it.value();
        bool any = false;
        for (auto a = authors.begin(); a != authors.end();) {
            if (a.value() < now) {
                a = authors.erase(a);
                any = true;
            } else {
                ++a;
            }
        }
        if (any)
            changed << it.key();
        if (authors.isEmpty())
            it = m_typing.erase(it);
        else
            ++it;
    }
    if (m_typing.isEmpty())
        m_typingTimer->stop();
    for (const auto &t : changed)
        Q_EMIT typingChanged(t);
}

bool TelelingApi::isMuted(const QVariantMap &thread)
{
    return MessageText::isMuted(thread.value(QStringLiteral("muted_until")).toLongLong());
}

void TelelingApi::watchMute(const QJsonObject &thread)
{
    const qint64 until = thread.value(QStringLiteral("muted_until")).toInteger();
    const QString id = thread.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || until <= QDateTime::currentMSecsSinceEpoch())
        return;
    m_muteEnds[until].insert(id);
    const qint64 first = m_muteEnds.firstKey();
    m_muteTimer->start(int(std::clamp<qint64>(first - QDateTime::currentMSecsSinceEpoch() + 500, 0, 24 * 3600'000)));
}

void TelelingApi::onMuteTimer()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSet<QString> ended;
    while (!m_muteEnds.isEmpty() && m_muteEnds.firstKey() <= now)
        ended.unite(m_muteEnds.take(m_muteEnds.firstKey()));
    // A thread updated like any other: models and pages refresh their copy and see "muted" false.
    for (const QString &id : std::as_const(ended)) {
        const QJsonObject t = ask(QStringLiteral("thread"), {{QStringLiteral("thread"), id}}).toObject();
        if (!t.isEmpty() && !isMuted(t.toVariantMap()))
            Q_EMIT coreEvent(QStringLiteral("thread_updated"), QJsonObject{{QStringLiteral("ev"), QStringLiteral("thread_updated")}, {QStringLiteral("thread"), t}});
    }
    if (!m_muteEnds.isEmpty())
        m_muteTimer->start(int(std::clamp<qint64>(m_muteEnds.firstKey() - now + 500, 0, 24 * 3600'000)));
}

void TelelingApi::setSettings(QObject *settings)
{
    if (m_settings == settings)
        return;
    m_settings = settings;
    Q_EMIT settingsChanged();
}

void TelelingApi::setActiveThread(const QString &thread)
{
    if (thread == m_activeThread)
        return;
    // The core follows the chat on screen: views, live edits, members online.
    if (!m_activeThread.isEmpty() && registered())
        command(QStringLiteral("thread_close"), {{QStringLiteral("thread"), m_activeThread}});
    m_activeThread = thread;
    if (!thread.isEmpty() && registered())
        command(QStringLiteral("thread_open"), {{QStringLiteral("thread"), thread}});
    Q_EMIT activeThreadChanged();
}

void TelelingApi::setWindowActive(bool active)
{
    if (active == m_windowActive)
        return;
    m_windowActive = active;
    Q_EMIT windowActiveChanged();
}

void TelelingApi::openThread(const QString &thread)
{
    Q_EMIT openThreadRequested(thread);
}

void TelelingApi::focusComposer(const QString &thread)
{
    if (thread != m_activeThread)
        Q_EMIT openThreadRequested(thread);
    Q_EMIT composerFocusRequested(thread);
}

void TelelingApi::setUiSettingsLocation(const QUrl &location)
{
    if (location == m_uiSettingsLocation)
        return;
    m_uiSettingsLocation = location;
    Q_EMIT uiSettingsLocationChanged();
}

void TelelingApi::retryStart()
{
    Q_EMIT retryStartRequested();
}

void TelelingApi::requestDataReset()
{
    Q_EMIT dataResetRequested();
}

void TelelingApi::fetchNow()
{
    Q_EMIT fetchRequested();
}

// ---- commands

qint64 TelelingApi::authStart()
{
    // The core may take seconds and refuses a second one meanwhile.
    if (m_authStartId <= 0)
        m_authStartId = command(QStringLiteral("auth_start"));
    return m_authStartId;
}

qint64 TelelingApi::authPhone(const QString &phone)
{
    return command(QStringLiteral("auth_phone"), {{QStringLiteral("phone"), phone}});
}

qint64 TelelingApi::authQr()
{
    return command(QStringLiteral("auth_qr"));
}

qint64 TelelingApi::authCode(const QString &code)
{
    return command(QStringLiteral("auth_code"), {{QStringLiteral("code"), code}});
}

qint64 TelelingApi::authEmail(const QString &email)
{
    return command(QStringLiteral("auth_email"), {{QStringLiteral("email"), email.trimmed()}});
}

qint64 TelelingApi::authResend()
{
    return command(QStringLiteral("auth_resend"));
}

qint64 TelelingApi::authPassword(const QString &password)
{
    return command(QStringLiteral("auth_password"), {{QStringLiteral("password"), password}});
}

qint64 TelelingApi::authRegister(const QString &firstName, const QString &lastName, bool silent)
{
    return command(QStringLiteral("auth_register"), {{QStringLiteral("first_name"), firstName.trimmed()}, {QStringLiteral("last_name"), lastName.trimmed()}, {QStringLiteral("silent"), silent}});
}

qint64 TelelingApi::authRecover()
{
    return command(QStringLiteral("auth_recover"));
}

qint64 TelelingApi::authRecoverCode(const QString &code, const QString &password, const QString &hint)
{
    return command(QStringLiteral("auth_recover_code"), {{QStringLiteral("code"), code}, {QStringLiteral("new"), password}, {QStringLiteral("hint"), hint}});
}

qint64 TelelingApi::authEmailReset()
{
    return command(QStringLiteral("auth_email_reset"));
}

qint64 TelelingApi::authDeleteAccount()
{
    return command(QStringLiteral("auth_delete_account"));
}

qint64 TelelingApi::account(const QString &cmd, const QVariantMap &fields)
{
    static const QSet<QString> known{
        QStringLiteral("sessions_load"),         QStringLiteral("session_end"),         QStringLiteral("sessions_end_others"),
        QStringLiteral("session_confirm"),       QStringLiteral("sessions_ttl_set"),    QStringLiteral("password_load"),
        QStringLiteral("password_set"),          QStringLiteral("password_email_set"),  QStringLiteral("password_email_code"),
        QStringLiteral("password_email_resend"), QStringLiteral("password_email_cancel"), QStringLiteral("password_recover"),
        QStringLiteral("password_recover_code"), QStringLiteral("password_reset"),      QStringLiteral("password_reset_cancel"),
        QStringLiteral("login_email_set"),       QStringLiteral("login_email_code"),    QStringLiteral("login_email_resend"),
        QStringLiteral("privacy_load"),          QStringLiteral("privacy_set"),         QStringLiteral("blocked_load"),
        QStringLiteral("username_check"),        QStringLiteral("username_set"),        QStringLiteral("phone_change"),
        QStringLiteral("phone_change_code"),     QStringLiteral("phone_change_resend"), QStringLiteral("account_ttl_load"),
        QStringLiteral("account_ttl_set"),       QStringLiteral("account_delete"),      QStringLiteral("terms_accept"),
    };
    if (!known.contains(cmd)) {
        qCWarning(lcUi) << "not an account command:" << cmd;
        return -1;
    }
    return command(cmd, QJsonObject::fromVariantMap(fields));
}

qint64 TelelingApi::request(const QString &cmd, const QVariantMap &fields)
{
    static const QSet<QString> known{
        QStringLiteral("scheduled_load"),      QStringLiteral("scheduled_send"),       QStringLiteral("scheduled_move"),
        QStringLiteral("poll_stop"),           QStringLiteral("sticker_sets_load"),    QStringLiteral("sticker_sets_search"),
        QStringLiteral("sticker_set_load"),    QStringLiteral("sticker_set_install"),  QStringLiteral("stickers_load"),
        QStringLiteral("stickers_search"),     QStringLiteral("sticker_favorite"),     QStringLiteral("sticker_recent_remove"),
        QStringLiteral("gifs_load"),           QStringLiteral("gif_save"),             QStringLiteral("ads_load"),
        QStringLiteral("ad_viewed"),           QStringLiteral("ad_clicked"),           QStringLiteral("ad_report"),
        QStringLiteral("ads_search"),          QStringLiteral("bot_load"),             QStringLiteral("bot_start"),
        QStringLiteral("button_press"),        QStringLiteral("keyboard_press"),       QStringLiteral("keyboard_hide"),
    };
    if (!known.contains(cmd)) {
        qCWarning(lcUi) << "not a command for the pages:" << cmd;
        return -1;
    }
    return command(cmd, QJsonObject::fromVariantMap(fields));
}

bool TelelingApi::isLoginLink(const QString &text) const
{
    const QUrl url(text.trimmed());
    return url.scheme() == QLatin1String("tg") && url.host() == QLatin1String("login")
        && !QUrlQuery(url).queryItemValue(QStringLiteral("token")).isEmpty();
}

qint64 TelelingApi::linkDevice(const QString &url)
{
    if (!isLoginLink(url))
        return -1;
    return command(QStringLiteral("device_link"), {{QStringLiteral("url"), url.trimmed()}});
}

void TelelingApi::dismissServiceNotice()
{
    if (m_serviceNotices.isEmpty())
        return;
    m_serviceNotices.removeFirst();
    Q_EMIT noticesChanged();
}

void TelelingApi::dismissTerms()
{
    m_terms.clear();
    Q_EMIT noticesChanged();
}

void TelelingApi::clearNotices()
{
    m_newSession.clear();
    m_terms.clear();
    m_serviceNotices.clear();
    Q_EMIT noticesChanged();
}

qint64 TelelingApi::logout()
{
    return command(QStringLiteral("logout"));
}

qint64 TelelingApi::sendMessage(const QString &thread, const QString &body, qint64 replyTo, const QStringList &attachments,
                                const QVariantList &mentions)
{
    QVariantList files;
    for (const QString &path : attachments)
        files << QVariantMap{{QStringLiteral("path"), path}};
    return send({{QStringLiteral("thread"), thread}, {QStringLiteral("body"), body}, {QStringLiteral("reply_to"), replyTo},
                 {QStringLiteral("attachments"), files}, {QStringLiteral("mentions"), mentions}});
}

qint64 TelelingApi::send(const QVariantMap &message)
{
    QJsonObject f = QJsonObject::fromVariantMap(message);
    // Without a value a field stays away.
    for (const QString &key : {QStringLiteral("attachments"), QStringLiteral("mentions")}) {
        if (f.value(key).toArray().isEmpty())
            f.remove(key);
    }
    for (const QString &key : {QStringLiteral("reply_to"), QStringLiteral("send_at")}) {
        if (const qint64 value = message.value(key).toLongLong(); value > 0)
            f.insert(key, value);
        else
            f.remove(key);
    }
    for (const QString &key : {QStringLiteral("silent"), QStringLiteral("when_online")}) {
        if (!f.value(key).toBool())
            f.remove(key);
    }
    if (!f.contains(QStringLiteral("body")))
        f.insert(QStringLiteral("body"), QString());
    return command(QStringLiteral("send"), f);
}

qint64 TelelingApi::sendVoiceNote(const QString &thread, const QString &path, qint64 durationMs, qint64 replyTo)
{
    const QJsonObject voice{{QStringLiteral("path"), path}, {QStringLiteral("voice_note"), true}, {QStringLiteral("duration_ms"), durationMs}};
    QJsonObject f{{QStringLiteral("thread"), thread}, {QStringLiteral("body"), QString()}, {QStringLiteral("attachments"), QJsonArray{voice}}};
    if (replyTo > 0)
        f.insert(QStringLiteral("reply_to"), replyTo);
    return command(QStringLiteral("send"), f);
}

qint64 TelelingApi::resendMessage(const QString &thread, qint64 id)
{
    return command(QStringLiteral("resend"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}});
}

qint64 TelelingApi::forwardMessages(const QString &thread, const QVariantList &ids, const QString &to)
{
    return command(QStringLiteral("forward"), {{QStringLiteral("thread"), thread}, {QStringLiteral("ids"), idArray(ids)}, {QStringLiteral("to"), to}});
}

qint64 TelelingApi::requestProperties(const QString &thread, qint64 id)
{
    return command(QStringLiteral("message_properties"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}});
}

qint64 TelelingApi::votePoll(const QString &thread, qint64 id, const QVariantList &options)
{
    return command(QStringLiteral("poll_vote"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}, {QStringLiteral("options"), idArray(options)}});
}

qint64 TelelingApi::react(const QString &thread, qint64 id, const QString &emoji, bool remove)
{
    return command(QStringLiteral("react"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}, {QStringLiteral("emoji"), emoji}, {QStringLiteral("remove"), remove}});
}

qint64 TelelingApi::markOpened(const QString &thread, qint64 id)
{
    return command(QStringLiteral("content_open"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}});
}

qint64 TelelingApi::editMessage(const QString &thread, qint64 id, const QString &body, const QVariantList &mentions)
{
    QJsonObject f{{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}, {QStringLiteral("body"), body}};
    if (!mentions.isEmpty())
        f.insert(QStringLiteral("mentions"), QJsonArray::fromVariantList(mentions));
    return command(QStringLiteral("edit"), f);
}

qint64 TelelingApi::deleteMessages(const QString &thread, const QVariantList &ids, bool forEveryone)
{
    return command(QStringLiteral("delete"), {{QStringLiteral("thread"), thread}, {QStringLiteral("ids"), idArray(ids)}, {QStringLiteral("scope"), scope(forEveryone)}});
}

qint64 TelelingApi::markRead(const QString &thread, qint64 upToId)
{
    return command(QStringLiteral("mark_read"), {{QStringLiteral("thread"), thread}, {QStringLiteral("up_to_id"), upToId}});
}

qint64 TelelingApi::sendTyping(const QString &thread, bool started)
{
    return command(QStringLiteral("typing"), {{QStringLiteral("thread"), thread}, {QStringLiteral("started"), started}});
}

qint64 TelelingApi::setDraft(const QString &thread, const QString &text)
{
    return command(QStringLiteral("set_draft"), {{QStringLiteral("thread"), thread}, {QStringLiteral("text"), text}});
}

qint64 TelelingApi::downloadAttachment(const QString &thread, qint64 id, int index, bool thumbnail)
{
    return command(QStringLiteral("download"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}, {QStringLiteral("index"), index}, {QStringLiteral("thumbnail"), thumbnail}});
}

qint64 TelelingApi::cancelDownload(const QString &thread, qint64 id, int index)
{
    return command(QStringLiteral("download_cancel"), {{QStringLiteral("thread"), thread}, {QStringLiteral("id"), id}, {QStringLiteral("index"), index}});
}

qint64 TelelingApi::search(const QString &text, const QString &thread, const QString &from, int limit)
{
    QJsonObject f{{QStringLiteral("text"), text.trimmed()}, {QStringLiteral("limit"), limit}};
    if (!thread.isEmpty())
        f.insert(QStringLiteral("thread"), thread);
    if (!from.isEmpty())
        f.insert(QStringLiteral("from"), from);
    return command(QStringLiteral("search"), f);
}

qint64 TelelingApi::deleteThread(const QString &thread, bool forEveryone)
{
    return command(QStringLiteral("thread_delete"), {{QStringLiteral("thread"), thread}, {QStringLiteral("scope"), scope(forEveryone)}});
}

qint64 TelelingApi::joinThread(const QString &thread)
{
    return command(QStringLiteral("thread_join"), {{QStringLiteral("thread"), thread}});
}

qint64 TelelingApi::pinThread(const QString &thread, bool pinned)
{
    return command(QStringLiteral("thread_pin"), {{QStringLiteral("thread"), thread}, {QStringLiteral("pinned"), pinned}});
}

qint64 TelelingApi::markThreadUnread(const QString &thread, bool marked)
{
    return command(QStringLiteral("thread_mark_unread"), {{QStringLiteral("thread"), thread}, {QStringLiteral("marked"), marked}});
}

qint64 TelelingApi::archiveThread(const QString &thread, bool archived)
{
    return command(QStringLiteral("thread_archive"), {{QStringLiteral("thread"), thread}, {QStringLiteral("archived"), archived}});
}

qint64 TelelingApi::muteThread(const QString &thread, qint64 until)
{
    return command(QStringLiteral("thread_mute"), {{QStringLiteral("thread"), thread}, {QStringLiteral("until"), until}});
}

qint64 TelelingApi::setBlocked(const QString &user, bool blocked)
{
    // Groups and channels have negative ids.
    return command(QStringLiteral("block"), {{user.startsWith(u'-') ? QStringLiteral("thread") : QStringLiteral("user"), user}, {QStringLiteral("blocked"), blocked}});
}

qint64 TelelingApi::loadGroup(const QString &thread, int offset)
{
    return command(QStringLiteral("group_load"), {{QStringLiteral("thread"), thread}, {QStringLiteral("offset"), offset}});
}

qint64 TelelingApi::loadUser(const QString &user)
{
    return command(QStringLiteral("user_load"), {{QStringLiteral("user"), user}});
}

qint64 TelelingApi::chatWith(const QString &user)
{
    return command(QStringLiteral("chat_with"), {{QStringLiteral("user"), user}});
}

bool TelelingApi::isTelegramLink(const QString &text) const
{
    const QUrl url(text.trimmed());
    if (url.scheme() == QLatin1String("tg"))
        return true;
    if (url.scheme() != QLatin1String("https") && url.scheme() != QLatin1String("http"))
        return false;
    const QString host = url.host().toLower();
    return host == QLatin1String("t.me") || host.endsWith(QLatin1String(".t.me")) || host == QLatin1String("telegram.me")
        || host == QLatin1String("telegram.dog");
}

void TelelingApi::openLink(const QString &url)
{
    if (isTelegramLink(url))
        handleLink(url);
    else
        openExternally(url);
}

void TelelingApi::openExternally(const QString &url) const
{
    QDesktopServices::openUrl(QUrl(url));
}

qint64 TelelingApi::resolveLink(const QString &url)
{
    return command(QStringLiteral("link_resolve"), {{QStringLiteral("url"), url.trimmed()}});
}

qint64 TelelingApi::joinLink(const QString &url)
{
    return command(QStringLiteral("link_join"), {{QStringLiteral("url"), url}});
}

void TelelingApi::handleLink(const QString &url)
{
    m_link = url.trimmed();
    Q_EMIT linkRequested();
}

void TelelingApi::openDevices()
{
    m_devicesWanted = true;
    Q_EMIT devicesRequested();
}

bool TelelingApi::takeDevicesRequest()
{
    return std::exchange(m_devicesWanted, false);
}

QString TelelingApi::takeLink()
{
    return std::exchange(m_link, QString());
}

qint64 TelelingApi::setProfile(const QVariantMap &changes)
{
    return command(QStringLiteral("profile_set"), QJsonObject::fromVariantMap(changes));
}

qint64 TelelingApi::lookupContact(const QString &phoneOrUsername)
{
    const QString s = phoneOrUsername.trimmed();
    if (PhoneNumbers::looksLikeNumber(s)) {
        const QString e164 = PhoneNumbers::toE164(s, defaultCountryCode());
        return command(QStringLiteral("contact_lookup"), {{QStringLiteral("phone"), e164.isEmpty() ? s : e164}});
    }
    QString user = s;
    if (user.startsWith(QLatin1Char('@')))
        user.remove(0, 1);
    return command(QStringLiteral("contact_lookup"), {{QStringLiteral("username"), user}});
}

// ---- queries

QVariantMap TelelingApi::thread(const QString &thread) const
{
    return resolveThread(ask(QStringLiteral("thread"), {{QStringLiteral("thread"), thread}}).toObject().toVariantMap());
}

QVariantMap TelelingApi::group(const QString &thread) const
{
    return ask(QStringLiteral("group"), {{QStringLiteral("thread"), thread}}).toObject().toVariantMap();
}

QVariantMap TelelingApi::contact(const QString &user) const
{
    return ask(QStringLiteral("user"), {{QStringLiteral("user"), user}}).toObject().toVariantMap();
}

QVariantMap TelelingApi::storageUsage() const
{
    return ask(QStringLiteral("storage")).toObject().toVariantMap();
}

QString TelelingApi::outbox() const
{
    return ask(QStringLiteral("paths")).toObject().value(QStringLiteral("outbox")).toString();
}

QString TelelingApi::threadOfAuthor(const QString &author) const
{
    return author.startsWith(AuthorChat) ? author.mid(AuthorChat.size()) : QString();
}

QString TelelingApi::displayName(const QString &author) const
{
    if (author == m_user)
        return i18nc("the user themself", "You");
    return contactName(author);
}

QString TelelingApi::contactName(const QString &author, const QString &coreName) const
{
    return m_contacts ? m_contacts->displayName(author, coreName) : coreName;
}

QString TelelingApi::contactAvatar(const QString &author, const QString &coreAvatar) const
{
    return m_contacts ? m_contacts->avatar(author, coreAvatar) : coreAvatar;
}

QVariantMap TelelingApi::resolveThread(QVariantMap t) const
{
    if (t.isEmpty())
        return t;
    t.insert(QStringLiteral("muted"), isMuted(t));
    if (m_contacts)
        t.insert(QStringLiteral("title"), m_contacts->threadTitle(t));
    const QString user = t.value(QStringLiteral("user")).toString();
    if (!user.isEmpty())
        t.insert(QStringLiteral("avatar"), contactAvatar(user, t.value(QStringLiteral("avatar")).toString()));
    return t;
}

QString TelelingApi::formatSnippet(const QString &text, const QString &kind) const
{
    return MessageText::snippet(text, kind);
}

QString TelelingApi::systemText(const QString &body, bool self, const QString &actor) const
{
    return MessageText::systemText(body, self, actor);
}

// ---- phone book

bool TelelingApi::phoneBookActive() const
{
    return m_contacts && m_contacts->phoneBookActive();
}

QString TelelingApi::phoneBookName(const QString &e164) const
{
    return m_contacts ? m_contacts->phoneBookName(e164) : QString();
}

QString TelelingApi::phoneBookPhoto(const QString &e164) const
{
    return m_contacts ? m_contacts->phoneBookPhotoUrl(e164) : QString();
}

QStringList TelelingApi::typingNames(const QString &thread) const
{
    QStringList names;
    const auto authors = m_typing.value(thread);
    for (auto it = authors.cbegin(); it != authors.cend(); ++it)
        names << displayName(it.key());
    names.sort();
    return names;
}

// ---- helpers

void TelelingApi::wantAvatar(const QString &key)
{
    // "p:<number>" is a phone book entry Telegram knows nothing of.
    if (key.isEmpty() || key.startsWith(QLatin1String("p:")) || m_askedAvatars.contains(key))
        return;
    m_askedAvatars.insert(key);
    if (m_wantedAvatars.isEmpty())
        QTimer::singleShot(100, this, &TelelingApi::askAvatars);
    // Groups and channels have negative ids.
    m_wantedAvatars << (key.startsWith(u'-') ? AuthorChat + key : key);
}

void TelelingApi::askAvatars()
{
    const QStringList ids = std::exchange(m_wantedAvatars, {});
    if (ids.isEmpty())
        return;
    if (!registered()) {
        m_askedAvatars.clear();
        return;
    }
    command(QStringLiteral("avatar_load"), {{QStringLiteral("ids"), QJsonArray::fromStringList(ids)}});
}

void TelelingApi::wantFile(qint64 fileId)
{
    if (fileId <= 0 || m_files.contains(fileId) || m_askedFiles.contains(fileId) || m_wantedFiles.contains(fileId))
        return;
    if (m_wantedFiles.isEmpty())
        QTimer::singleShot(120, this, &TelelingApi::askFiles);
    m_wantedFiles << fileId;
}

void TelelingApi::dropFile(qint64 fileId)
{
    m_wantedFiles.removeOne(fileId);
}

void TelelingApi::askFiles()
{
    const QList<qint64> ids = std::exchange(m_wantedFiles, {});
    if (ids.isEmpty() || !registered())
        return;
    // The cells show what stands in for a missing file; no message about it. The core takes 200 at a time.
    for (qsizetype from = 0; from < ids.size(); from += 200) {
        QJsonArray files;
        for (const qint64 id : ids.mid(from, 200)) {
            files.append(id);
            m_askedFiles.insert(id);
        }
        claim(command(QStringLiteral("files_load"), {{QStringLiteral("files"), files}}));
    }
}

QVariantMap TelelingApi::limits() const
{
    return ask(QStringLiteral("limits")).toObject().toVariantMap();
}

QColor TelelingApi::avatarColor(const QString &key) const
{
    // Muted, readable colors that work with white initials in light and dark themes.
    static const QColor palette[] = {
        QColor(0x3b, 0x6e, 0xd8), QColor(0x2e, 0x8b, 0x7a), QColor(0xc2, 0x5b, 0x2f), QColor(0x8a, 0x4f, 0xc7),
        QColor(0xc0, 0x3d, 0x6b), QColor(0x4f, 0x8a, 0x2e), QColor(0x2f, 0x86, 0xb4), QColor(0xb0, 0x7a, 0x12),
        QColor(0x6b, 0x5b, 0xd6), QColor(0xa8, 0x45, 0x45), QColor(0x1f, 0x7a, 0x5c), QColor(0x7a, 0x6a, 0x58),
    };
    // FNV-1a: stable across runs and platforms. A chat has the same color as an author.
    quint32 h = 2166136261u;
    for (const QChar c : key.startsWith(AuthorChat) ? QStringView(key).mid(AuthorChat.size()) : QStringView(key)) {
        h ^= c.unicode();
        h *= 16777619u;
    }
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

QString TelelingApi::formatListTime(qint64 ms) const
{
    if (ms <= 0)
        return {};
    const auto dt = QDateTime::fromMSecsSinceEpoch(ms);
    const auto today = QDate::currentDate();
    const QLocale locale;
    if (dt.date() == today)
        return locale.toString(dt.time(), QLocale::ShortFormat);
    if (dt.date() == today.addDays(-1))
        return i18n("Yesterday");
    if (dt.date().daysTo(today) < 7)
        return locale.dayName(dt.date().dayOfWeek(), QLocale::ShortFormat);
    if (dt.date().year() == today.year())
        return locale.toString(dt.date(), locale.dateFormat(QLocale::ShortFormat).remove(QRegularExpression(QStringLiteral("[^dM]*y+[^dM]*"))));
    return locale.toString(dt.date(), QLocale::ShortFormat);
}

QString TelelingApi::formatTime(qint64 ms) const
{
    return QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms).time(), QLocale::ShortFormat);
}

QString TelelingApi::formatDay(qint64 ms) const
{
    const auto date = QDateTime::fromMSecsSinceEpoch(ms).date();
    const auto today = QDate::currentDate();
    const QLocale locale;
    if (date == today)
        return i18n("Today");
    if (date == today.addDays(-1))
        return i18n("Yesterday");
    if (date.daysTo(today) < 7)
        return locale.dayName(date.dayOfWeek(), QLocale::LongFormat);
    if (date.year() == today.year())
        return locale.toString(date, QStringLiteral("dddd, d. MMMM"));
    return locale.toString(date, QLocale::LongFormat);
}

QString TelelingApi::formatDateTime(qint64 ms) const
{
    return QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms), QLocale::ShortFormat);
}

QString TelelingApi::formatSize(qint64 bytes) const
{
    return QLocale().formattedDataSize(bytes, 1);
}

QString TelelingApi::formatMuteUntil(qint64 until) const
{
    if (until == 0)
        return {};
    if (until < 0)
        return i18n("Muted");
    if (until < QDateTime::currentMSecsSinceEpoch())
        return {};
    return i18nc("@info muted until <time>", "Muted until %1", formatDateTime(until));
}

QString TelelingApi::formatSpan(qint64 seconds) const
{
    if (seconds < 60)
        return i18np("%1 second", "%1 seconds", int(seconds));
    if (seconds < 3600)
        return i18np("%1 minute", "%1 minutes", int((seconds + 59) / 60));
    if (seconds < 86400)
        return i18np("%1 hour", "%1 hours", int((seconds + 3599) / 3600));
    return i18np("%1 day", "%1 days", int((seconds + 86399) / 86400));
}

QString TelelingApi::formatLastSeen(const QVariantMap &person) const
{
    if (person.value(QStringLiteral("online")).toBool())
        return i18nc("person", "online");
    const QString kind = person.value(QStringLiteral("last_seen_kind")).toString();
    if (kind == QLatin1String("recently"))
        return i18nc("person", "last seen recently");
    if (kind == QLatin1String("week"))
        return i18nc("person", "last seen within a week");
    if (kind == QLatin1String("month"))
        return i18nc("person", "last seen within a month");
    const qint64 ms = person.value(QStringLiteral("last_seen")).toLongLong();
    if (ms <= 0)
        return {};
    const auto at = QDateTime::fromMSecsSinceEpoch(ms);
    if (at.secsTo(QDateTime::currentDateTime()) < 60)
        return i18nc("person", "last seen just now");
    if (at.date() == QDate::currentDate())
        return i18nc("person, %1 time", "last seen at %1", formatTime(ms));
    if (at.date() == QDate::currentDate().addDays(-1))
        return i18nc("person, %1 time", "last seen yesterday at %1", formatTime(ms));
    return i18nc("person, %1 date", "last seen on %1", QLocale().toString(at.date(), QLocale::ShortFormat));
}

QString TelelingApi::formatCount(qint64 count) const
{
    const QLocale locale;
    if (count < 10'000)
        return locale.toString(count);
    if (count < 1'000'000)
        return i18nc("thousands, as in 12K", "%1K", locale.toString(count / 1000));
    return i18nc("millions, as in 1.2M", "%1M", locale.toString(double(count) / 1'000'000, 'f', 1));
}

QString TelelingApi::toE164(const QString &countryCode, const QString &number) const
{
    return PhoneNumbers::toE164(number, countryCode);
}

QString TelelingApi::localPath(const QUrl &url) const
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

QUrl TelelingApi::fileUrl(const QString &path) const
{
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

void TelelingApi::copyToClipboard(const QString &text) const
{
    if (auto *cb = QGuiApplication::clipboard())
        cb->setText(text);
}

QString TelelingApi::formatPhone(const QString &e164) const
{
    return PhoneNumbers::format(e164);
}

QVariantList TelelingApi::countryCodes() const
{
    QVariantList out;
    for (const PhoneNumbers::Country &c : PhoneNumbers::countries())
        out.append(QVariantMap{{QStringLiteral("name"), c.name}, {QStringLiteral("code"), c.code}, {QStringLiteral("iso"), c.iso}});
    return out;
}

QString TelelingApi::defaultCountryCode() const
{
    return m_contacts ? m_contacts->defaultCallingCode() : PhoneNumbers::localeCallingCode();
}

bool TelelingApi::perfOff(const QString &name) const
{
    return PerfDiagnostics::off(name);
}
