// SPDX-License-Identifier: GPL-3.0-or-later
#include "Notifier.h"

#include "ContactDirectory.h"
#include "MessageText.h"
#include "bridge/CoreBackend.h"
#include "log/LogCategories.h"

#include <KLocalizedString>
#include <KNotification>
#include <KNotificationReplyAction>
#include <QFileInfo>
#include <QPixmap>

using namespace Qt::StringLiterals;

namespace
{
// In hidden preview mode all chats share one notification.
const QString HiddenKey = u"*"_s;
const QString ComponentName = u"teleling"_s;
// What the lock screen may show.
const QString PublicSummaryHint = u"x-kde-public-summary"_s;

// Notifications that stay usable after their popup: Plasma Mobile (6.7) expires a notification when its popup
// closes, which removes its actions in the drawer and closes the KNotification here, so it could neither be tapped
// nor withdrawn after reading. "resident" makes the shell only hide the popup; Teleling closes the notification itself
// (read, muted, deleted, action used) and the user can still swipe it away.
KNotification *createResident(const QString &eventId, QObject *parent)
{
    auto *n = new KNotification(eventId, KNotification::CloseOnTimeout, parent);
    n->setComponentName(ComponentName);
    n->setHint(u"resident"_s, true);
    return n;
}

// KNotification ignores close() while the server has not answered Notify yet (no D-Bus id) and keeps the
// notification open; repeat until the server confirms with NotificationClosed, which deletes n.
void closeReliably(KNotification *n, int attempt = 0)
{
    n->close();
    constexpr int Attempts = 10;
    if (attempt < Attempts) {
        QTimer::singleShot(500, n, [n, attempt] {
            closeReliably(n, attempt + 1);
        });
    }
}

// New messages within this time form one alert (a burst after waking up gives one popup per chat).
constexpr int CoalesceMs = 250;
}

int Notifier::Note::total() const
{
    int n = 0;
    for (const Chat &c : chats) {
        n += c.count;
    }
    return n;
}

Notifier::Notifier(CoreBackend *core, QObject *parent)
    : QObject(parent)
    , m_core(core)
{
    if (m_core) {
        connect(m_core, &CoreBackend::event, this, &Notifier::handleCoreEvent);
    }
    m_coalesce.setSingleShot(true);
    m_coalesce.setInterval(CoalesceMs);
    connect(&m_coalesce, &QTimer::timeout, this, [this] {
        const QSet<QString> due = std::exchange(m_due, {});
        for (const QString &key : due) {
            auto it = m_notes.find(key);
            if (it != m_notes.end()) {
                present(key, *it, true);
            }
        }
    });
}

Notifier::~Notifier()
{
    // Quitting is no reason to withdraw anything: what is on screen is still unread. KNotification closes itself on
    // the server when it is destroyed, so the objects are left to the end of the process. The shell keeps the
    // default action and starts the application of the desktop entry.
    const auto open = findChildren<KNotification *>(Qt::FindDirectChildrenOnly);
    for (KNotification *n : open) {
        n->setParent(nullptr);
    }
}

void Notifier::setContacts(ContactDirectory *contacts)
{
    m_contacts = contacts;
}

void Notifier::setPreview(Settings::Preview preview)
{
    if (preview == m_preview) {
        return;
    }
    // Keys differ between hidden and the other modes; start over.
    clearAll();
    m_preview = preview;
}

Settings::Preview Notifier::preview() const
{
    return m_preview;
}

void Notifier::setActiveThread(const QString &thread)
{
    m_activeThread = thread;
    if (!thread.isEmpty()) {
        clearThread(thread);
    }
}

void Notifier::setWindowActive(bool active)
{
    m_windowActive = active;
    if (active) {
        clearNotices();
    }
}

void Notifier::setInlineReply(bool enabled)
{
    // Applies to notifications created from now on.
    m_inlineReply = enabled;
}

bool Notifier::inlineReply() const
{
    return m_inlineReply;
}

void Notifier::setEnabled(bool enabled)
{
    m_enabled = enabled;
    if (!enabled) {
        clearAll();
    }
}

bool Notifier::isEnabled() const
{
    return m_enabled;
}

QStringList Notifier::activeThreads() const
{
    QStringList threads;
    for (auto it = m_notes.cbegin(); it != m_notes.cend(); ++it) {
        if (it->notification) {
            threads.append(it.key());
        }
    }
    threads.sort();
    return threads;
}

QString Notifier::keyFor(const QString &thread) const
{
    return m_preview == Settings::Preview::Hidden ? HiddenKey : thread;
}

QString Notifier::senderFor(const QString &author, const QString &coreName) const
{
    return m_contacts ? m_contacts->displayName(author, coreName) : coreName;
}

Notifier::Content Notifier::compose(const QString &threadTitle, bool group, const QList<Entry> &entries, int total, Settings::Preview preview)
{
    Content c;
    total = std::max<int>(total, entries.size());
    // Neither names nor text, whatever the preview shows on the unlocked phone.
    c.publicSummary = i18np("New message", "%1 new messages", total);
    switch (preview) {
    case Settings::Preview::Hidden:
        c.title = u"Teleling"_s;
        c.text = c.publicSummary;
        return c;
    case Settings::Preview::NameOnly:
        c.title = threadTitle;
        c.text = c.publicSummary;
        c.showAvatar = true;
        c.allowReply = true;
        return c;
    case Settings::Preview::Full:
        break;
    }
    c.title = total > 1 ? i18nc("chat name and number of new messages", "%1 (%2)", threadTitle, total) : threadTitle;
    QStringList lines;
    const int first = std::max<int>(0, entries.size() - MaxLines);
    for (int i = first; i < entries.size(); ++i) {
        const Entry &e = entries[i];
        lines.append(group && !e.sender.isEmpty() ? i18nc("sender: message in a group notification", "%1: %2", e.sender, e.body) : e.body);
    }
    c.text = lines.join(u'\n');
    c.showAvatar = true;
    c.allowReply = true;
    return c;
}

void Notifier::handleCoreEvent(const QString &type, const QJsonObject &payload)
{
    if (type == "notify"_L1) {
        show(payload);
    } else if (type == "notify_clear"_L1) {
        clearThread(payload.value("thread"_L1).toString());
    } else if (type == "account_state"_L1 && payload.value("state"_L1).toString() == "unregistered"_L1) {
        signedOut();
    } else if (type == "session_unconfirmed"_L1) {
        showNewSession(payload);
    } else if (type == "terms"_L1) {
        showTerms();
    } else if (type == "service_notice"_L1) {
        showServiceNotice(payload.value("body"_L1).toString());
    } else if (type == "result"_L1 && m_sessionAnswers.remove(payload.value(u"id").toInteger())) {
        if (!payload.value(u"ok").toBool()) {
            qCWarning(lcNotify) << "answer to a new login failed:" << payload.value(u"error").toString();
            KNotification *n = createAccountNote(i18nc("@title notification", "Your answer to the new login did not arrive"),
                                                 i18n("Tap to check your devices."),
                                                 i18nc("on the lock screen: Teleling has a problem", "Needs attention"));
            connect(n->addDefaultAction(i18nc("@action open the app", "Open")), &KNotificationAction::activated, this, [this, n] {
                Q_EMIT devicesRequested(n->xdgActivationToken());
                n->close();
            });
            n->sendEvent();
        }
    } else if (type == "result"_L1 && !m_replies.isEmpty()) {
        const QString thread = m_replies.take(payload.value(u"id").toInteger());
        if (!thread.isEmpty() && !payload.value(u"ok").toBool()) {
            qCWarning(lcNotify) << "inline reply not sent:" << payload.value(u"error").toString();
            showFailure(i18nc("@title notification", "Reply not sent"), i18n("Open the chat to try again."), thread);
        }
    }
}

void Notifier::show(const QJsonObject &notify)
{
    const QString thread = notify.value("thread"_L1).toString();
    if (!m_enabled || thread.isEmpty() || thread == m_activeThread) {
        return;
    }
    const QString key = keyFor(thread);
    // A closed notification (by the user or the server) has left m_notes: a fresh summary starts.
    Note &note = m_notes[key];
    QJsonObject info = m_core ? m_core->query(QJsonObject{{u"q"_s, u"thread"_s}, {u"thread"_s, thread}}).toObject() : QJsonObject();
    info.insert(u"title"_s, notify.value("title"_L1));
    note.title = m_contacts ? m_contacts->threadTitle(info.toVariantMap()) : info.value("title"_L1).toString();
    if (const QString topic = notify.value("topic"_L1).toString(); !topic.isEmpty()) {
        note.title = i18nc("forum, topic", "%1 › %2", note.title, topic);
    }
    note.avatar = notify.value("avatar"_L1).toString();
    note.group = info.value("kind"_L1).toString() == "group"_L1;
    Chat &chat = note.chats[thread];
    chat.lastMessageId = std::max(chat.lastMessageId, notify.value("message_id"_L1).toInteger());
    ++chat.count;
    note.lastThread = thread;
    // The shared notification of the hidden preview shows no lines, and its count follows the chats alone (a chat
    // read elsewhere leaves it).
    if (key != HiddenKey) {
        const QString sender = senderFor(notify.value("author"_L1).toString(), notify.value("sender_name"_L1).toString());
        const QString kind = notify.value("kind"_L1).toString();
        const QString body = notify.value("body"_L1).toString();
        if (kind == "system"_L1) {
            // A sentence that names who did it.
            note.entries.append({QString(), MessageText::systemText(body, false, sender)});
        } else {
            note.entries.append({sender, MessageText::snippet(body, kind)});
        }
        while (note.entries.size() > MaxLines) {
            note.entries.removeFirst();
        }
    }
    qCDebug(lcNotify) << "notification for" << thread << "messages:" << note.total();
    m_due.insert(key);
    if (!m_coalesce.isActive()) {
        m_coalesce.start();
    }
}

void Notifier::present(const QString &key, Note &note, bool alert)
{
    const Content c = compose(note.title, note.group, note.entries, note.total(), m_preview);
    if (alert && note.notification) {
        // A new message gets a new notification: Plasma shows no popup for a replaced notification whose popup has
        // closed, and restarts its expiry timer on every replacement (see below).
        closeReliably(std::exchange(note.notification, nullptr));
    }
    const bool fresh = !note.notification;
    KNotification *n = note.notification;
    if (fresh) {
        n = createResident(u"message"_s, this);
        n->setHint(u"category"_s, u"im.received"_s);
        if (key != HiddenKey) {
            // For displays that lead from the notification into the chat (a car).
            n->setHint(u"x-kde-conversation-id"_s, key);
        }
        note.notification = n;

        KNotificationAction *open = n->addDefaultAction(i18nc("@action open the chat", "Open"));
        connect(open, &KNotificationAction::activated, this, [this, key, n] {
            const QString thread = m_notes.value(key).lastThread;
            const QString token = n->xdgActivationToken();
            qCDebug(lcNotify) << "notification clicked";
            Q_EMIT openThread(key == HiddenKey ? QString() : thread, token);
            n->close();
        });
        KNotificationAction *read = n->addAction(i18nc("@action mark the chat as read", "Mark as Read"));
        connect(read, &KNotificationAction::activated, this, [this, key] {
            markRead(key);
        });
        if (c.allowReply && m_inlineReply) {
            auto replyAction = std::make_unique<KNotificationReplyAction>(i18nc("@action reply to a message", "Reply"));
            replyAction->setPlaceholderText(i18nc("@info:placeholder", "Write a reply…"));
            replyAction->setFallbackBehavior(KNotificationReplyAction::FallbackBehavior::UseRegularAction);
            connect(replyAction.get(), &KNotificationReplyAction::replied, this, [this, key](const QString &text) {
                reply(key, text);
            });
            connect(replyAction.get(), &KNotificationReplyAction::activated, this, [this, key, n] {
                // Server without inline reply: open the chat instead.
                Q_EMIT replyRequested(m_notes.value(key).lastThread, n->xdgActivationToken());
                n->close();
            });
            n->setReplyAction(std::move(replyAction));
        } else if (c.allowReply) {
            KNotificationAction *replyAction = n->addAction(i18nc("@action reply to a message", "Reply"));
            connect(replyAction, &KNotificationAction::activated, this, [this, key, n] {
                Q_EMIT replyRequested(m_notes.value(key).lastThread, n->xdgActivationToken());
                n->close();
            });
        }
        connect(n, &KNotification::closed, this, [this, key, n] {
            auto it = m_notes.find(key);
            if (it != m_notes.end() && it->notification == n) {
                m_notes.erase(it);
            }
        });
    }
    n->setTitle(c.title);
    n->setText(c.text);
    n->setHint(PublicSummaryHint, c.publicSummary);
    if (c.showAvatar && !note.avatar.isEmpty() && QFileInfo::exists(note.avatar)) {
        n->setPixmap(QPixmap(note.avatar));
    } else {
        n->setPixmap(QPixmap());
        n->setIconName(u"org.teleling.Teleling"_s);
    }
    if (fresh) {
        n->sendEvent();
    } else {
        // A silent change (a counted chat was read elsewhere). Plasma expires a replaced notification about three
        // minutes later unless it has no timeout; its popup has closed by then, so no popup stays on screen.
        n->setFlags(KNotification::Persistent);
        n->setHint(u"x-kde-silent-update"_s, true);
    }
    // An existing notification updates itself after the setters.
}

void Notifier::showProblem(const QString &title, const QString &text)
{
    KNotification *n = m_problem;
    const bool fresh = !n;
    if (fresh) {
        n = new KNotification(u"error"_s, KNotification::Persistent, this);
        n->setComponentName(ComponentName);
        n->setUrgency(KNotification::HighUrgency);
        n->setIconName(u"org.teleling.Teleling"_s);
        n->setHint(PublicSummaryHint, i18nc("on the lock screen: Teleling has a problem", "Needs attention"));
        KNotificationAction *open = n->addDefaultAction(i18nc("@action open the app", "Open"));
        connect(open, &KNotificationAction::activated, this, [this, n] {
            // It closes now: a problem reported from here on needs a new one.
            if (m_problem == n) {
                m_problem = nullptr;
            }
            Q_EMIT problemActivated(n->xdgActivationToken());
            n->close();
        });
        m_problem = n;
    }
    qCInfo(lcNotify) << "problem notification shown";
    n->setTitle(title);
    n->setText(text);
    if (fresh) {
        n->sendEvent();
    }
}

void Notifier::clearProblem()
{
    if (m_problem) {
        closeReliably(std::exchange(m_problem, nullptr));
    }
}

void Notifier::reply(const QString &key, const QString &text)
{
    const QString thread = m_notes.value(key).lastThread;
    if (thread.isEmpty() || text.trimmed().isEmpty()) {
        return;
    }
    if (m_core) {
        const qint64 id = m_core->command(QJsonObject{
            {u"cmd"_s, u"send"_s},
            {u"thread"_s, thread},
            {u"body"_s, text},
        });
        m_replies.insert(id, thread);
    }
    qCDebug(lcNotify) << "inline reply to" << thread;
    // Answering implies having read the chat.
    markRead(key);
}

void Notifier::showFailure(const QString &title, const QString &text, const QString &thread)
{
    auto *n = createResident(u"error"_s, this);
    n->setIconName(u"org.teleling.Teleling"_s);
    n->setHint(PublicSummaryHint, i18nc("on the lock screen: Teleling has a problem", "Needs attention"));
    n->setTitle(title);
    n->setText(text);
    KNotificationAction *open = n->addDefaultAction(i18nc("@action open the chat", "Open"));
    connect(open, &KNotificationAction::activated, this, [this, thread, n] {
        if (thread.isEmpty()) {
            Q_EMIT problemActivated(n->xdgActivationToken());
        } else {
            Q_EMIT openThread(thread, n->xdgActivationToken());
        }
        n->close();
    });
    n->sendEvent();
}

KNotification *Notifier::createAccountNote(const QString &title, const QString &text, const QString &publicSummary)
{
    auto *n = createResident(u"account"_s, this);
    n->setIconName(u"org.teleling.Teleling"_s);
    n->setHint(PublicSummaryHint, publicSummary);
    n->setTitle(title);
    n->setText(text);
    return n;
}

void Notifier::showNewSession(const QJsonObject &session)
{
    const QString id = session.value("count"_L1).toInt() > 0 ? session.value("id"_L1).toString() : QString();
    if (m_newSession && id == m_newSessionId) {
        return;
    }
    if (m_newSession) {
        closeReliably(std::exchange(m_newSession, nullptr));
    }
    m_newSessionId = id;
    if (id.isEmpty()) {
        return;
    }
    QStringList where{session.value("device"_L1).toString(), session.value("location"_L1).toString()};
    where.removeAll(QString());
    KNotification *n = createAccountNote(where.isEmpty() ? i18nc("@title notification", "New login to your account")
                                                         : i18nc("@title notification, device and place", "New login: %1", where.join(u", "_s)),
                                         i18n("Was this you?"),
                                         i18nc("on the lock screen", "New login to your account"));
    m_newSession = n;
    connect(n->addDefaultAction(i18nc("@action open the app", "Open")), &KNotificationAction::activated, this, [this, n] {
        Q_EMIT devicesRequested(n->xdgActivationToken());
        n->close();
    });
    // The lock screen of Plasma Mobile runs an action only after unlocking.
    connect(n->addAction(i18nc("@action the new login was me", "Yes, it was me")), &KNotificationAction::activated, this, [this] {
        answerNewSession(u"session_confirm"_s);
    });
    connect(n->addAction(i18nc("@action end the new login", "Log out")), &KNotificationAction::activated, this, [this] {
        answerNewSession(u"session_end"_s);
    });
    n->sendEvent();
    qCInfo(lcNotify) << "new login reported";
}

void Notifier::answerNewSession(const QString &cmd)
{
    const QString id = std::exchange(m_newSessionId, {});
    if (m_newSession) {
        closeReliably(std::exchange(m_newSession, nullptr));
    }
    if (m_core && !id.isEmpty()) {
        m_sessionAnswers.insert(m_core->command(QJsonObject{{u"cmd"_s, cmd}, {u"id"_s, id}}));
    }
}

void Notifier::showTerms()
{
    if (m_windowActive || m_terms) {
        return;
    }
    const QString title = i18nc("@title notification", "New terms of service of Telegram");
    KNotification *n = createAccountNote(title, i18n("Tap to read them. They have to be accepted to go on using the account."), title);
    m_terms = n;
    connect(n->addDefaultAction(i18nc("@action open the app", "Open")), &KNotificationAction::activated, this, [this, n] {
        Q_EMIT problemActivated(n->xdgActivationToken());
        n->close();
    });
    n->sendEvent();
}

void Notifier::showServiceNotice(const QString &body)
{
    if (m_windowActive || !m_enabled) {
        return;
    }
    const Content c = compose(u"Telegram"_s, false, {{QString(), body}}, 1, m_preview);
    KNotification *n = createAccountNote(c.title, c.text, c.publicSummary);
    m_notices.removeAll(nullptr);
    m_notices.append(n);
    connect(n->addDefaultAction(i18nc("@action open the app", "Open")), &KNotificationAction::activated, this, [this, n] {
        Q_EMIT problemActivated(n->xdgActivationToken());
        n->close();
    });
    n->sendEvent();
}

void Notifier::clearNotices()
{
    if (m_terms) {
        closeReliably(std::exchange(m_terms, nullptr));
    }
    for (const auto &n : std::exchange(m_notices, {})) {
        if (n) {
            closeReliably(n);
        }
    }
}

void Notifier::markRead(const QString &key)
{
    auto it = m_notes.find(key);
    if (it == m_notes.end()) {
        return;
    }
    const QHash<QString, Chat> chats = it->chats;
    for (auto c = chats.cbegin(); c != chats.cend(); ++c) {
        if (!m_core) {
            break;
        }
        m_core->command(QJsonObject{{u"cmd"_s, u"mark_read"_s}, {u"thread"_s, c.key()}, {u"up_to_id"_s, c->lastMessageId}});
    }
    qCDebug(lcNotify) << "marked read from notification:" << chats.size() << "chat(s)";
    QPointer<KNotification> n = it->notification;
    m_notes.erase(it);
    if (n) {
        closeReliably(n);
    }
}

void Notifier::clearThread(const QString &thread)
{
    const QString key = keyFor(thread);
    auto it = m_notes.find(key);
    if (it == m_notes.end() || !it->chats.contains(thread)) {
        return;
    }
    qCDebug(lcNotify) << "notification withdrawn for" << thread;
    if (it->chats.size() > 1) {
        // Hidden preview: the other chats keep their part of the shared notification.
        it->chats.remove(thread);
        if (it->lastThread == thread) {
            it->lastThread = it->chats.cbegin().key();
        }
        if (it->notification) {
            present(key, *it, false);
        }
        return;
    }
    QPointer<KNotification> n = it->notification;
    m_notes.erase(it);
    if (n) {
        closeReliably(n);
    }
}

void Notifier::signedOut()
{
    m_replies.clear();
    m_sessionAnswers.clear();
    m_newSessionId.clear();
    clearAll();
    // Failures of messages that are gone with their chats, and what was about the account.
    const auto open = findChildren<KNotification *>(Qt::FindDirectChildrenOnly);
    for (KNotification *n : open) {
        if (n->eventId() != u"message"_s && n != m_problem) {
            closeReliably(n);
        }
    }
}

void Notifier::clearAll()
{
    const auto notes = std::exchange(m_notes, {});
    for (const Note &note : notes) {
        if (note.notification) {
            closeReliably(note.notification);
        }
    }
}
