// SPDX-License-Identifier: GPL-3.0-or-later
#include "MessageSearchModel.h"

#include "TelelingApi.h"
#include "bridge/CoreBackend.h"

#include <QHash>
#include <QJsonObject>

#include <KLocalizedString>

MessageSearchModel::MessageSearchModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_delay.setSingleShot(true);
    m_delay.setInterval(250);
    connect(&m_delay, &QTimer::timeout, this, &MessageSearchModel::reload);
    if (auto *api = TelelingApi::instance()) {
        // Deleted messages and chats leave the results; names follow the contacts.
        connect(api, &TelelingApi::coreEvent, this, [this](const QString &type, const QJsonObject &) {
            if (!m_rows.isEmpty() && (type == QLatin1String("message_removed") || type == QLatin1String("thread_removed")))
                m_delay.start();
        });
        connect(api, &TelelingApi::commandFinished, this, [this](qint64 id, bool ok, const QString &, const QVariantMap &data) {
            if (id > 0 && id == m_adsId) {
                m_adsId = 0;
                setAds(ok ? data.value(QStringLiteral("ads")).toList() : QVariantList());
                return;
            }
            if (id != m_searchId || id <= 0)
                return;
            m_searchId = 0;
            // Nothing found, nothing left: the list says so. Without a connection the chats in memory are still searched.
            onResult(ok ? data : QVariantMap());
            Q_EMIT searchingChanged();
        });
        connect(api, &TelelingApi::contactsChanged, this, [this] {
            if (!m_rows.isEmpty())
                m_delay.start();
        });
    }
}

int MessageSearchModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant MessageSearchModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const auto &r = m_rows.at(index.row());
    switch (role) {
    case MessageIdRole:
        return r.value(QStringLiteral("id"));
    case ThreadIdRole:
        return r.value(QStringLiteral("thread"));
    case KindRole:
        return r.value(QStringLiteral("kind"));
    case TitleRole:
        return r.value(QStringLiteral("title"));
    case AvatarRole:
        return r.value(QStringLiteral("avatar"));
    case AuthorRole:
        return r.value(QStringLiteral("author"));
    case AuthorNameRole:
        return r.value(QStringLiteral("author_name"));
    case TimestampRole:
        return r.value(QStringLiteral("ts"));
    case TimeTextRole:
        return TelelingApi::instance() ? TelelingApi::instance()->formatListTime(r.value(QStringLiteral("ts")).toLongLong()) : QString();
    case SnippetRole:
        return r.value(QStringLiteral("snippet"));
    case UnreadRole:
    case UnreadMentionsRole:
        return 0;
    case JoinedRole:
        return true;
    case MutedRole:
    case BlockedRole:
    case PinnedRole:
    case MarkedUnreadRole:
    case VerifiedRole:
    case OnlineRole:
        return false;
    case DraftRole:
    case LastStatusRole:
        return QString();
    case TypingRole:
        return QStringList();
    case TopicRole:
        return r.value(QStringLiteral("topic"));
    }
    return {};
}

QHash<int, QByteArray> MessageSearchModel::roleNames() const
{
    // Named like the roles of ThreadListModel, so a ThreadDelegate shows a hit.
    return {
        {MessageIdRole, "messageId"}, {ThreadIdRole, "threadId"},   {KindRole, "kind"},
        {TitleRole, "title"},         {AvatarRole, "avatar"},       {AuthorRole, "author"},
        {AuthorNameRole, "lastAuthor"}, {TimestampRole, "ts"},      {TimeTextRole, "timeText"},
        {SnippetRole, "lastSnippet"}, {UnreadRole, "unread"},       {MutedRole, "muted"},
        {DraftRole, "draft"},         {TypingRole, "typing"},       {BlockedRole, "blocked"},
        {JoinedRole, "joined"},       {LastStatusRole, "lastStatus"}, {PinnedRole, "pinned"},
        {UnreadMentionsRole, "unreadMentions"}, {MarkedUnreadRole, "markedUnread"}, {VerifiedRole, "verified"},
        {OnlineRole, "online"},        {TopicRole, "topic"},
    };
}

void MessageSearchModel::setFilterText(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    Q_EMIT filterTextChanged();
    m_delay.start();
}

QString MessageSearchModel::excerpt(const QString &text, const QString &needle)
{
    QString line = text;
    line.replace(QLatin1Char('\n'), QLatin1Char(' '));
    constexpr int Before = 20;
    const qsizetype at = needle.isEmpty() ? -1 : line.indexOf(needle, 0, Qt::CaseInsensitive);
    if (at <= Before + 10)
        return line;
    // Start at the beginning of a word shortly before the hit.
    qsizetype from = at - Before;
    const qsizetype space = line.lastIndexOf(QLatin1Char(' '), from);
    if (space >= 0 && at - space <= Before * 2)
        from = space + 1;
    return QStringLiteral("…") + line.mid(from);
}

void MessageSearchModel::loadAds()
{
    // Once per text: a repeated search, e.g. after a message was deleted, keeps them.
    const QString text = m_filter.trimmed().size() >= MinLength ? m_filter.trimmed() : QString();
    if (text == m_adsText)
        return;
    m_adsText = text;
    m_adsId = 0;
    auto *api = TelelingApi::instance();
    if (text.isEmpty() || !api) {
        setAds({});
        return;
    }
    m_adsId = api->request(QStringLiteral("ads_search"), {{QStringLiteral("text"), text}});
    api->claim(m_adsId);
}

void MessageSearchModel::setAds(const QVariantList &ads)
{
    if (ads.isEmpty() && m_ads.isEmpty())
        return;
    m_ads.clear();
    for (const auto &a : ads) {
        QVariantMap ad = a.toMap();
        ad.insert(QStringLiteral("thread"), TelelingApi::instance()->resolveThread(ad.value(QStringLiteral("thread")).toMap()));
        m_ads.append(ad);
    }
    Q_EMIT adsChanged();
}

void MessageSearchModel::reload()
{
    m_delay.stop();
    loadAds();
    const bool wasSearching = m_searchId > 0;
    m_searchId = 0; // an answer still on its way belongs to an older text
    m_next.clear();
    if (m_filter.trimmed().size() >= MinLength) {
        // The hits of the text before stay until the new ones are there.
        m_append = false;
        send({});
        return;
    }
    if (!m_rows.isEmpty() || !m_threads.isEmpty()) {
        beginResetModel();
        m_rows.clear();
        m_threads.clear();
        endResetModel();
        Q_EMIT countChanged();
    }
    if (wasSearching)
        Q_EMIT searchingChanged();
}

void MessageSearchModel::send(const QString &from)
{
    auto *api = TelelingApi::instance();
    if (!api)
        return;
    m_searchId = api->search(m_filter.trimmed(), {}, from, PageSize);
    // Typing goes on: a failed search is no message to the user, the list stays empty.
    api->claim(m_searchId);
    Q_EMIT searchingChanged();
}

bool MessageSearchModel::canFetchMore(const QModelIndex &parent) const
{
    return !parent.isValid() && !m_next.isEmpty() && m_searchId <= 0;
}

void MessageSearchModel::fetchMore(const QModelIndex &parent)
{
    if (!canFetchMore(parent))
        return;
    m_append = true;
    send(m_next);
}

void MessageSearchModel::onResult(const QVariantMap &data)
{
    auto *api = TelelingApi::instance();
    const QString needle = m_filter.trimmed();
    QList<QVariantMap> rows;
    QHash<QString, QVariantMap> threads;
    for (const auto &v : data.value(QStringLiteral("messages")).toList()) {
        const QVariantMap m = v.toMap();
        const QString threadId = m.value(QStringLiteral("thread")).toString();
        auto t = threads.find(threadId);
        if (t == threads.end()) {
            t = threads.insert(threadId, api->thread(threadId));
            // The name of a topic says little on its own.
            if (const QString parent = t->value(QStringLiteral("parent")).toString(); !parent.isEmpty())
                t->insert(QStringLiteral("title"), i18nc("forum, topic", "%1 › %2", api->thread(parent).value(QStringLiteral("title")).toString(),
                                                         t->value(QStringLiteral("title")).toString()));
        }
        // A hit may also be in a file name.
        QString text = m.value(QStringLiteral("body")).toString();
        QString kind = m.value(QStringLiteral("kind")).toString();
        const QVariantList attachments = m.value(QStringLiteral("attachments")).toList();
        for (const auto &a : attachments) {
            const QString name = a.toMap().value(QStringLiteral("name")).toString();
            if (!text.contains(needle, Qt::CaseInsensitive) && name.contains(needle, Qt::CaseInsensitive))
                text = name;
        }
        if (text.isEmpty() && !attachments.isEmpty())
            kind = attachments.first().toMap().value(QStringLiteral("kind")).toString();
        const QString author = m.value(QStringLiteral("author")).toString();
        const QString authorName = m.value(QStringLiteral("outgoing")).toBool()
            ? i18nc("author of the last message in the chat list is the user", "You")
            : api->contactName(author, m.value(QStringLiteral("author_name")).toString());
        rows.append(QVariantMap{
            {QStringLiteral("id"), m.value(QStringLiteral("id"))},
            {QStringLiteral("thread"), threadId},
            {QStringLiteral("kind"), t->value(QStringLiteral("kind"))},
            {QStringLiteral("title"), t->value(QStringLiteral("title"))},
            {QStringLiteral("avatar"), t->value(QStringLiteral("avatar"))},
            {QStringLiteral("topic"), t->value(QStringLiteral("topic"))},
            {QStringLiteral("author"), author},
            {QStringLiteral("author_name"), authorName},
            {QStringLiteral("ts"), m.value(QStringLiteral("ts"))},
            {QStringLiteral("snippet"), text.isEmpty() ? api->formatSnippet({}, kind) : excerpt(text, needle)},
        });
    }
    m_next = data.value(QStringLiteral("next")).toString();
    if (m_append) {
        if (!rows.isEmpty()) {
            beginInsertRows({}, int(m_rows.size()), int(m_rows.size() + rows.size()) - 1);
            m_rows += rows;
            endInsertRows();
        }
    } else {
        beginResetModel();
        m_rows = rows;
        m_threads.clear();
        for (const auto &t : data.value(QStringLiteral("threads")).toList())
            m_threads.append(api->resolveThread(t.toMap()));
        endResetModel();
    }
    Q_EMIT countChanged();
}

QVariantMap MessageSearchModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}
