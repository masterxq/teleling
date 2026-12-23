// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QSet>
#include <QJsonObject>
#include <QQmlParserStatus>
#include <QVariantMap>

// Conversations in the order of the core (pinned ones on top, then the newest activity). Starts with the chats the core
// has in memory (query "threads"), has it load more with loadMore() and follows thread_updated, thread_removed and
// typing events. With a filter text it searches all chats in memory by title, archived ones included, newest first.
class ThreadListModel : public QAbstractListModel, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(bool archived READ archived WRITE setArchived NOTIFY archivedChanged)
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterTextChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Number of threads in the other list (archived ones when archived == false).
    Q_PROPERTY(int otherCount READ otherCount NOTIFY otherCountChanged)
    // People of the one-to-one chats in the list (search: they need no extra contact row).
    Q_PROPERTY(QStringList users READ users NOTIFY countChanged)
    // The core loads more chats; whether there are any left (or it is not known yet).
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY loadingChanged)

public:
    enum Roles {
        ThreadIdRole = Qt::UserRole + 1,
        KindRole,
        TitleRole,
        AvatarRole,
        LastTimestampRole,
        LastSnippetRole,
        LastAuthorRole,
        UnreadRole,
        MutedUntilRole,
        MutedRole,
        ArchivedRole,
        DraftRole,
        TypingRole,
        BlockedRole,
        // Member of the group or channel (true for people).
        JoinedRole,
        CanSendRole,
        MemberCountRole,
        TimeTextRole,
        ColorRole,
        ThreadRole,
        LastKindRole,
        // The user who wrote the last message ("" for a chat), and whether that was us.
        LastAuthorUserRole,
        LastFromSelfRole,
        // Delivery state of the last message when it is our own (pending, sent, read, failed), else empty.
        LastStatusRole,
        PinnedRole,
        UnreadMentionsRole,
        UnreadReactionsRole,
        MarkedUnreadRole,
        VerifiedRole,
        OnlineRole,
    };
    Q_ENUM(Roles)

    explicit ThreadListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void classBegin() override;
    void componentComplete() override {}

    bool archived() const { return m_archived; }
    void setArchived(bool archived);
    QString filterText() const { return m_filter; }
    void setFilterText(const QString &text);
    int count() const { return int(m_rows.size()); }
    int otherCount() const { return int(m_otherIds.size()); }
    QStringList users() const;
    bool loading() const { return m_loadId > 0; }
    bool hasMore() const { return !m_end; }

    Q_INVOKABLE void reload();
    // The next chats from the server; nothing while loading or when all are there.
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE int indexOf(const QString &threadId) const;
    Q_INVOKABLE QVariantMap get(int row) const;

Q_SIGNALS:
    void archivedChanged();
    void filterTextChanged();
    void countChanged();
    void otherCountChanged();
    void loadingChanged();

private:
    void onEvent(const QString &type, const QJsonObject &payload);
    bool accepts(const QVariantMap &t) const;
    void upsert(const QVariantMap &t);
    void removeThread(const QString &id);
    bool before(const QVariantMap &a, const QVariantMap &b) const;
    void onCommandFinished(qint64 id, bool ok, const QVariantMap &data);
    void noteOther(const QString &id, bool inOther);

    QList<QVariantMap> m_rows;
    bool m_archived = false;
    QString m_filter;
    // Threads of the other list (archived when this one is not, and the other way round).
    QSet<QString> m_otherIds;
    qint64 m_loadId = 0;
    // Loads the first page of the other list, for otherCount.
    qint64 m_otherLoadId = 0;
    bool m_otherAsked = false;
    bool m_end = false;
    bool m_registered = false;
};
