// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QJsonObject>
#include <QQmlParserStatus>
#include <QVariantMap>

// Threads as the rows of a sorted list, with the roles a ThreadDelegate shows: the base of the chat list and of the list
// of topics, which decide what belongs in the list and in which order.
class ThreadRowsModel : public QAbstractListModel, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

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
        LastAuthorUserRole,
        // The last message is an own one.
        LastFromSelfRole,
        LastStatusRole,
        PinnedRole,
        UnreadMentionsRole,
        UnreadReactionsRole,
        MarkedUnreadRole,
        VerifiedRole,
        OnlineRole,
        // A group that only holds topics.
        ForumRole,
        // The topic object, null for chats.
        TopicRole,
    };
    Q_ENUM(Roles)

    explicit ThreadRowsModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void classBegin() override;
    void componentComplete() override {}

    int count() const { return int(m_rows.size()); }
    Q_INVOKABLE int indexOf(const QString &threadId) const;
    Q_INVOKABLE QVariantMap get(int row) const;

Q_SIGNALS:
    void countChanged();

protected:
    virtual bool accepts(const QVariantMap &t) const = 0;
    virtual bool before(const QVariantMap &a, const QVariantMap &b) const = 0;
    // Names or pictures from the phone book have changed.
    virtual void refreshNames();

    static QString idOf(const QVariantMap &t);
    static qint64 lastTs(const QVariantMap &t);
    const QList<QVariantMap> &rows() const { return m_rows; }
    // All rows at once, in any order.
    void reset(QList<QVariantMap> rows);
    // Puts a thread in its place, or takes it out when it does not belong in the list (any more).
    void upsert(const QVariantMap &t);
    void removeThread(const QString &id);

private:
    QList<QVariantMap> m_rows;
    // The ids of the rows, to find one quickly among many.
    QStringList m_ids;
};
