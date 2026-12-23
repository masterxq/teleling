// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ThreadListModel.h"

#include "TelelingApi.h"
#include "TelelingModels.h"
#include "bridge/CoreBackend.h"
#include "platform/ContactDirectory.h"

#include <QDateTime>
#include <QJsonArray>

#include <KLocalizedString>

#include <algorithm>

namespace
{
constexpr int PageSize = 50;

qint64 lastTs(const QVariantMap &t)
{
    return t.value(QStringLiteral("last_ts")).toLongLong();
}

QString idOf(const QVariantMap &t)
{
    return t.value(QStringLiteral("id")).toString();
}
}

ThreadListModel::ThreadListModel(QObject *parent)
    : QAbstractListModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::coreEvent, this, &ThreadListModel::onEvent);
        connect(api, &TelelingApi::typingChanged, this, [this](const QString &thread) {
            const int row = indexOf(thread);
            if (row >= 0)
                Q_EMIT dataChanged(index(row), index(row), {TypingRole});
        });
        connect(api, &TelelingApi::accountChanged, this, [this, api] {
            if (api->registered() != m_registered)
                reload();
        });
        connect(api, &TelelingApi::commandFinished, this,
                [this](qint64 id, bool ok, const QString &, const QVariantMap &data) { onCommandFinished(id, ok, data); });
        // Names and pictures from the phone book; contacts carry the numbers they are matched by.
        auto refreshNames = [this] {
            if (m_filter.isEmpty()) {
                if (!m_rows.isEmpty())
                    Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1), {TitleRole, AvatarRole, LastAuthorRole, LastSnippetRole, ThreadRole});
            } else {
                reload();
            }
        };
        connect(api, &TelelingApi::contactsChanged, this, refreshNames);
    }
    reload();
}

void ThreadListModel::classBegin()
{
    TelelingModels::ensureImageProviders(this);
}

int ThreadListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant ThreadListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const auto &t = m_rows.at(index.row());
    auto *api = TelelingApi::instance();
    switch (role) {
    case ThreadIdRole:
        return t.value(QStringLiteral("id"));
    case KindRole:
        return t.value(QStringLiteral("kind"));
    case TitleRole:
        return api ? api->resolveThread(t).value(QStringLiteral("title")) : t.value(QStringLiteral("title"));
    case AvatarRole:
        return api ? api->resolveThread(t).value(QStringLiteral("avatar")) : t.value(QStringLiteral("avatar"));
    case LastTimestampRole:
        return t.value(QStringLiteral("last_ts"));
    case LastSnippetRole: {
        const QString text = t.value(QStringLiteral("last_snippet")).toString();
        const QString kind = t.value(QStringLiteral("last_kind")).toString();
        if (!api)
            return text;
        if (kind == QLatin1String("system")) {
            // The sentence names the person itself (LastAuthorRole stays empty).
            const QString user = t.value(QStringLiteral("last_author_user")).toString();
            const QString name = t.value(QStringLiteral("last_author")).toString();
            return api->systemText(text, t.value(QStringLiteral("last_outgoing")).toBool(), user.isEmpty() ? QString() : api->contactName(user, name));
        }
        return api->formatSnippet(text, kind);
    }
    case LastAuthorRole: {
        // Display name of the author of the last message; "You" for own messages.
        const QString user = t.value(QStringLiteral("last_author_user")).toString();
        const QString name = t.value(QStringLiteral("last_author")).toString();
        if (!api || lastTs(t) <= 0)
            return name;
        if (t.value(QStringLiteral("last_kind")).toString() == QLatin1String("system"))
            return QString();
        if (t.value(QStringLiteral("last_outgoing")).toBool())
            return i18nc("author of the last message in the chat list is the user", "You");
        return user.isEmpty() ? name : api->contactName(user, name);
    }
    case LastKindRole:
        return t.value(QStringLiteral("last_kind")).toString();
    case LastAuthorUserRole:
        return t.value(QStringLiteral("last_author_user")).toString();
    case LastFromSelfRole:
        return t.value(QStringLiteral("last_outgoing")).toBool();
    case LastStatusRole:
        return t.value(QStringLiteral("last_status")).toString();
    case PinnedRole:
        return t.value(QStringLiteral("pinned")).toBool();
    case UnreadMentionsRole:
        return t.value(QStringLiteral("unread_mentions")).toInt();
    case UnreadReactionsRole:
        return t.value(QStringLiteral("unread_reactions")).toInt();
    case MarkedUnreadRole:
        return t.value(QStringLiteral("marked_unread")).toBool();
    case VerifiedRole:
        return t.value(QStringLiteral("verified")).toBool();
    case OnlineRole:
        return t.value(QStringLiteral("online")).toBool();
    case UnreadRole:
        return t.value(QStringLiteral("unread"));
    case MutedUntilRole:
        return t.value(QStringLiteral("muted_until"));
    case MutedRole:
        return TelelingApi::isMuted(t);
    case ArchivedRole:
        return t.value(QStringLiteral("archived"));
    case DraftRole:
        return t.value(QStringLiteral("draft"));
    case TypingRole:
        return api ? api->typingNames(t.value(QStringLiteral("id")).toString()) : QStringList();
    case BlockedRole:
        return t.value(QStringLiteral("blocked"));
    case JoinedRole:
        return t.value(QStringLiteral("joined"), true).toBool();
    case CanSendRole:
        return t.value(QStringLiteral("can_send"), true).toBool();
    case MemberCountRole:
        return t.value(QStringLiteral("member_count"));
    case TimeTextRole:
        return api ? api->formatListTime(lastTs(t)) : QString();
    case ColorRole:
        return api ? api->avatarColor(t.value(QStringLiteral("id")).toString()) : QColor();
    case ThreadRole:
        return api ? api->resolveThread(t) : t;
    }
    return {};
}

QHash<int, QByteArray> ThreadListModel::roleNames() const
{
    return {
        {ThreadIdRole, "threadId"},   {KindRole, "kind"},
        {TitleRole, "title"},         {AvatarRole, "avatar"},
        {LastTimestampRole, "lastTimestamp"}, {LastSnippetRole, "lastSnippet"},
        {LastAuthorRole, "lastAuthor"}, {UnreadRole, "unread"},
        {MutedUntilRole, "mutedUntil"}, {MutedRole, "muted"},
        {ArchivedRole, "archived"},   {DraftRole, "draft"},
        {TypingRole, "typing"},       {BlockedRole, "blocked"},
        {JoinedRole, "joined"},       {CanSendRole, "canSend"},
        {MemberCountRole, "memberCount"}, {TimeTextRole, "timeText"},
        {ColorRole, "avatarColor"},   {ThreadRole, "thread"},
        {LastKindRole, "lastKind"},   {LastAuthorUserRole, "lastAuthorUser"},
        {LastFromSelfRole, "lastFromSelf"}, {LastStatusRole, "lastStatus"},
        {PinnedRole, "pinned"},       {UnreadMentionsRole, "unreadMentions"},
        {UnreadReactionsRole, "unreadReactions"}, {MarkedUnreadRole, "markedUnread"},
        {VerifiedRole, "verified"},   {OnlineRole, "online"},
    };
}

void ThreadListModel::setArchived(bool archived)
{
    if (archived == m_archived)
        return;
    m_archived = archived;
    m_end = false;
    m_loadId = 0;
    m_otherLoadId = 0;
    m_otherAsked = false;
    Q_EMIT archivedChanged();
    reload();
}

void ThreadListModel::setFilterText(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    Q_EMIT filterTextChanged();
    reload();
}

bool ThreadListModel::accepts(const QVariantMap &t) const
{
    if (!t.value(QStringLiteral("listed"), true).toBool())
        return false;
    if (m_filter.isEmpty())
        return t.value(QStringLiteral("archived")).toBool() == m_archived;
    auto *api = TelelingApi::instance();
    const QString title = api ? api->resolveThread(t).value(QStringLiteral("title")).toString() : t.value(QStringLiteral("title")).toString();
    return title.contains(m_filter, Qt::CaseInsensitive) || t.value(QStringLiteral("username")).toString().contains(m_filter, Qt::CaseInsensitive);
}

bool ThreadListModel::before(const QVariantMap &a, const QVariantMap &b) const
{
    // Hits of a search come from both lists, whose orders do not compare: newest first.
    if (!m_filter.isEmpty())
        return lastTs(a) > lastTs(b);
    const QString oa = a.value(QStringLiteral("order")).toString();
    const QString ob = b.value(QStringLiteral("order")).toString();
    return oa != ob ? oa > ob : idOf(a) > idOf(b);
}

void ThreadListModel::reload()
{
    auto *api = TelelingApi::instance();
    m_registered = api && api->registered();
    if (!m_registered) {
        m_end = false;
        m_loadId = 0;
        m_otherAsked = false;
    }
    beginResetModel();
    m_rows.clear();
    m_otherIds.clear();
    if (m_registered && api->core()) {
        for (const auto &v : api->core()->query({{QStringLiteral("q"), QStringLiteral("threads")}}).toArray()) {
            const auto t = v.toObject().toVariantMap();
            if (t.value(QStringLiteral("listed"), true).toBool() && t.value(QStringLiteral("archived")).toBool() != m_archived)
                m_otherIds.insert(idOf(t));
            if (accepts(t))
                m_rows.append(t);
        }
        std::stable_sort(m_rows.begin(), m_rows.end(), [this](const auto &a, const auto &b) { return before(a, b); });
    }
    endResetModel();
    Q_EMIT countChanged();
    Q_EMIT otherCountChanged();
    // The first page of a list the core has not looked at yet.
    if (!m_registered || !m_filter.isEmpty())
        return;
    if (m_rows.size() < PageSize)
        loadMore();
    if (m_otherIds.isEmpty() && !m_otherAsked) {
        m_otherAsked = true;
        m_otherLoadId = api->command(QStringLiteral("threads_load"), {{QStringLiteral("archived"), !m_archived}, {QStringLiteral("limit"), PageSize}});
    }
}

void ThreadListModel::loadMore()
{
    auto *api = TelelingApi::instance();
    if (!api || !api->registered() || m_loadId > 0 || m_end)
        return;
    m_loadId = api->command(QStringLiteral("threads_load"), {{QStringLiteral("archived"), m_archived}, {QStringLiteral("limit"), PageSize}});
    Q_EMIT loadingChanged();
}

void ThreadListModel::onCommandFinished(qint64 id, bool ok, const QVariantMap &data)
{
    if (id > 0 && id == m_otherLoadId) {
        m_otherLoadId = 0;
        m_otherAsked = ok;
        if (auto *api = TelelingApi::instance(); ok && api && api->core()) {
            for (const auto &v : api->core()->query({{QStringLiteral("q"), QStringLiteral("threads")}, {QStringLiteral("archived"), !m_archived}}).toArray()) {
                const auto t = v.toObject().toVariantMap();
                if (t.value(QStringLiteral("listed"), true).toBool())
                    noteOther(idOf(t), true);
            }
        }
        return;
    }
    if (id != m_loadId || id <= 0)
        return;
    m_loadId = 0;
    if (ok) {
        m_end = data.value(QStringLiteral("end")).toBool();
        // The chats come as thread_updated; this catches those the core had before this model listened.
        if (auto *api = TelelingApi::instance(); api && api->core()) {
            for (const auto &v : api->core()->query({{QStringLiteral("q"), QStringLiteral("threads")}, {QStringLiteral("archived"), m_archived}}).toArray()) {
                const auto t = v.toObject().toVariantMap();
                if (indexOf(idOf(t)) < 0)
                    upsert(t);
            }
        }
    }
    Q_EMIT loadingChanged();
}

void ThreadListModel::noteOther(const QString &id, bool inOther)
{
    const qsizetype before = m_otherIds.size();
    if (inOther)
        m_otherIds.insert(id);
    else
        m_otherIds.remove(id);
    if (m_otherIds.size() != before)
        Q_EMIT otherCountChanged();
}

QStringList ThreadListModel::users() const
{
    QStringList list;
    for (const auto &t : m_rows) {
        const QString user = t.value(QStringLiteral("user")).toString();
        if (!user.isEmpty())
            list << user;
    }
    return list;
}

int ThreadListModel::indexOf(const QString &threadId) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        if (m_rows.at(i).value(QStringLiteral("id")).toString() == threadId)
            return i;
    }
    return -1;
}

QVariantMap ThreadListModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}

void ThreadListModel::upsert(const QVariantMap &t)
{
    const QString id = idOf(t);
    const int old = indexOf(id);
    if (!accepts(t)) {
        if (old >= 0)
            removeThread(id);
        return;
    }
    // Target position in the order of the list.
    int target = 0;
    while (target < m_rows.size() && (target == old || before(m_rows.at(target), t)))
        ++target;
    if (old < 0) {
        beginInsertRows({}, target, target);
        m_rows.insert(target, t);
        endInsertRows();
        Q_EMIT countChanged();
        return;
    }
    // target counts positions in the list without the old row.
    const int dest = target > old ? target - 1 : target;
    if (dest != old) {
        beginMoveRows({}, old, old, {}, dest > old ? dest + 1 : dest);
        m_rows.move(old, dest);
        endMoveRows();
    }
    m_rows[dest] = t;
    Q_EMIT dataChanged(index(dest), index(dest));
}

void ThreadListModel::removeThread(const QString &id)
{
    const int row = indexOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    Q_EMIT countChanged();
}

void ThreadListModel::onEvent(const QString &type, const QJsonObject &p)
{
    if (type == QLatin1String("thread_updated")) {
        const auto t = p.value(QStringLiteral("thread")).toObject().toVariantMap();
        if (t.isEmpty())
            return;
        upsert(t);
        noteOther(idOf(t), t.value(QStringLiteral("listed"), true).toBool() && t.value(QStringLiteral("archived")).toBool() != m_archived);
    } else if (type == QLatin1String("thread_removed")) {
        const QString id = p.value(QStringLiteral("thread")).toString();
        removeThread(id);
        noteOther(id, false);
    } else if (type == QLatin1String("connection")) {
        // A load that failed for want of a connection.
        if (p.value(QStringLiteral("state")).toString() == QLatin1String("online") && m_filter.isEmpty() && m_rows.size() < PageSize)
            loadMore();
    }
}
