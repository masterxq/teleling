// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ThreadRowsModel.h"

// The topics of a forum: pinned ones on top, then the newest activity. Starts with those the core has in memory (query
// "topics"), loads page by page from the server (topics_load) and follows thread_updated and thread_removed.
class TopicListModel : public ThreadRowsModel
{
    Q_OBJECT
    // The group, empty for none.
    Q_PROPERTY(QString forum READ forum WRITE setForum NOTIFY forumChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY loadingChanged)
    // Why loading failed ("" = it did not); retry() or a new connection tries again.
    Q_PROPERTY(QString loadError READ loadError NOTIFY loadingChanged)

public:
    static constexpr int PageSize = 100;

    explicit TopicListModel(QObject *parent = nullptr);

    QString forum() const { return m_forum; }
    void setForum(const QString &forum);
    bool loading() const { return m_loadId > 0; }
    bool hasMore() const { return !m_forum.isEmpty() && !m_end; }
    QString loadError() const { return m_loadError; }

    // The next page; nothing while loading, after an error or when all are there.
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void retry();

Q_SIGNALS:
    void forumChanged();
    void loadingChanged();

protected:
    bool accepts(const QVariantMap &t) const override;
    bool before(const QVariantMap &a, const QVariantMap &b) const override;

private:
    void load();
    void onEvent(const QString &type, const QJsonObject &payload);
    void onCommandFinished(qint64 id, bool ok, const QString &error, const QVariantMap &data);

    QString m_forum;
    qint64 m_loadId = 0;
    // The first page is still to come.
    bool m_fromTop = true;
    bool m_end = false;
    QString m_loadError;
};
