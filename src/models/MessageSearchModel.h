// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QTimer>
#include <QVariantMap>

// Messages of all chats that contain a text (command "search": server and local), newest first, for the search in the
// chat list, and the public chats found with it (threads). A row
// has the roles of a chat list row (ThreadDelegate): the chat's title and picture, the author, and as snippet the
// part of the message around the hit, with names for mentions.
class MessageSearchModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterTextChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // Chats the server found (thread objects with title and avatar resolved): own ones and public ones.
    Q_PROPERTY(QVariantList threads READ threads NOTIFY countChanged)
    // Sponsored chats for the text (search_ad objects, thread resolved).
    Q_PROPERTY(QVariantList ads READ ads NOTIFY adsChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)

public:
    enum Roles {
        MessageIdRole = Qt::UserRole + 1,
        ThreadIdRole,
        KindRole,
        TitleRole,
        AvatarRole,
        AuthorRole,
        AuthorNameRole,
        TimestampRole,
        TimeTextRole,
        SnippetRole,
        // Constant roles a chat list row expects.
        UnreadRole,
        MutedRole,
        DraftRole,
        TypingRole,
        BlockedRole,
        JoinedRole,
        LastStatusRole,
        PinnedRole,
        UnreadMentionsRole,
        MarkedUnreadRole,
        VerifiedRole,
        OnlineRole,
        TopicRole,
    };
    Q_ENUM(Roles)

    // Shorter texts match nearly every message.
    static constexpr int MinLength = 2;
    static constexpr int PageSize = 50;

    explicit MessageSearchModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString filterText() const { return m_filter; }
    // Searches shortly after the last change (typing).
    void setFilterText(const QString &text);
    int count() const { return int(m_rows.size()); }
    QVariantList threads() const { return m_threads; }
    QVariantList ads() const { return m_ads; }
    bool searching() const { return m_searchId > 0; }
    // More hits when the view reaches the end.
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;

    Q_INVOKABLE void reload();
    Q_INVOKABLE QVariantMap get(int row) const;

    // The part of text to show for a hit of needle: from a little before the hit (at a word start, with "…"),
    // on one line.
    static QString excerpt(const QString &text, const QString &needle);

Q_SIGNALS:
    void filterTextChanged();
    void countChanged();
    void searchingChanged();
    void adsChanged();

private:
    void loadAds();
    void setAds(const QVariantList &ads);
    void onResult(const QVariantMap &data);
    void send(const QString &from);

    QList<QVariantMap> m_rows;
    QVariantList m_threads;
    QVariantList m_ads;
    QString m_adsText;
    qint64 m_adsId = 0;
    QString m_filter;
    // Continues the search ("" = no more hits)
    QString m_next;
    qint64 m_searchId = 0;
    bool m_append = false;
    QTimer m_delay;
};
