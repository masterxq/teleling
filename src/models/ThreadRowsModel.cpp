// SPDX-License-Identifier: GPL-3.0-or-later
#include "ThreadRowsModel.h"

#include "TelelingApi.h"
#include "TelelingModels.h"

#include <KLocalizedString>

#include <algorithm>

ThreadRowsModel::ThreadRowsModel(QObject *parent)
    : QAbstractListModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::typingChanged, this, [this](const QString &thread) {
            const int row = indexOf(thread);
            if (row >= 0)
                Q_EMIT dataChanged(index(row), index(row), {TypingRole});
        });
        connect(api, &TelelingApi::contactsChanged, this, [this] { refreshNames(); });
    }
}

QString ThreadRowsModel::idOf(const QVariantMap &t)
{
    return t.value(QStringLiteral("id")).toString();
}

qint64 ThreadRowsModel::lastTs(const QVariantMap &t)
{
    return t.value(QStringLiteral("last_ts")).toLongLong();
}

void ThreadRowsModel::refreshNames()
{
    if (!m_rows.isEmpty())
        Q_EMIT dataChanged(index(0), index(count() - 1), {TitleRole, AvatarRole, LastAuthorRole, LastSnippetRole, ThreadRole});
}

void ThreadRowsModel::classBegin()
{
    TelelingModels::ensureImageProviders(this);
}

int ThreadRowsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant ThreadRowsModel::data(const QModelIndex &index, int role) const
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
    case ForumRole:
        return t.value(QStringLiteral("forum")).toBool();
    case TopicRole:
        return t.value(QStringLiteral("topic"));
    case ThreadRole:
        return api ? api->resolveThread(t) : t;
    }
    return {};
}

QHash<int, QByteArray> ThreadRowsModel::roleNames() const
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
        {ForumRole, "forum"},         {TopicRole, "topic"},
    };
}

int ThreadRowsModel::indexOf(const QString &threadId) const
{
    return int(m_ids.indexOf(threadId));
}

QVariantMap ThreadRowsModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}

void ThreadRowsModel::reset(QList<QVariantMap> rows)
{
    std::stable_sort(rows.begin(), rows.end(), [this](const auto &a, const auto &b) { return before(a, b); });
    beginResetModel();
    m_rows = std::move(rows);
    m_ids.clear();
    for (const auto &t : std::as_const(m_rows))
        m_ids.append(idOf(t));
    endResetModel();
    Q_EMIT countChanged();
}

void ThreadRowsModel::upsert(const QVariantMap &t)
{
    const QString id = idOf(t);
    const int old = indexOf(id);
    if (!accepts(t)) {
        if (old >= 0)
            removeThread(id);
        return;
    }
    if (old < 0) {
        int target = 0;
        while (target < m_rows.size() && before(m_rows.at(target), t))
            ++target;
        beginInsertRows({}, target, target);
        m_rows.insert(target, t);
        m_ids.insert(target, id);
        endInsertRows();
        Q_EMIT countChanged();
        return;
    }
    // A change of a forum is told for each of its topics, most of which look as before.
    // One that is or was muted for a time is told again when that ends.
    if (m_rows.at(old) == t && t.value(QStringLiteral("muted_until")).toLongLong() <= 0)
        return;
    int dest = old;
    while (dest > 0 && before(t, m_rows.at(dest - 1)))
        --dest;
    if (dest == old) {
        while (dest + 1 < m_rows.size() && before(m_rows.at(dest + 1), t))
            ++dest;
    }
    if (dest != old) {
        beginMoveRows({}, old, old, {}, dest > old ? dest + 1 : dest);
        m_rows.move(old, dest);
        m_ids.move(old, dest);
        endMoveRows();
    }
    m_rows[dest] = t;
    Q_EMIT dataChanged(index(dest), index(dest));
}

void ThreadRowsModel::removeThread(const QString &id)
{
    const int row = indexOf(id);
    if (row < 0)
        return;
    beginRemoveRows({}, row, row);
    m_rows.removeAt(row);
    m_ids.removeAt(row);
    endRemoveRows();
    Q_EMIT countChanged();
}
