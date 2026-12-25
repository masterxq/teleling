// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ThreadRowsModel.h"

#include <QSet>

// Conversations in the order of the core (pinned ones on top, then the newest activity). Starts with the chats the core
// has in memory (query "threads"), has it load more with loadMore() and follows thread_updated, thread_removed and
// typing events. With a filter text it searches all chats in memory by title, archived ones included, newest first.
class ThreadListModel : public ThreadRowsModel
{
    Q_OBJECT
    Q_PROPERTY(bool archived READ archived WRITE setArchived NOTIFY archivedChanged)
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterTextChanged)
    // Number of threads in the other list (archived ones when archived == false).
    Q_PROPERTY(int otherCount READ otherCount NOTIFY otherCountChanged)
    // People of the one-to-one chats in the list (search: they need no extra contact row).
    Q_PROPERTY(QStringList users READ users NOTIFY countChanged)
    // The core loads more chats; whether there are any left (or it is not known yet).
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY loadingChanged)

public:
    explicit ThreadListModel(QObject *parent = nullptr);

    bool archived() const { return m_archived; }
    void setArchived(bool archived);
    QString filterText() const { return m_filter; }
    void setFilterText(const QString &text);
    int otherCount() const { return int(m_otherIds.size()); }
    QStringList users() const;
    bool loading() const { return m_loadId > 0; }
    bool hasMore() const { return !m_end; }

    Q_INVOKABLE void reload();
    // The next chats from the server; nothing while loading or when all are there.
    Q_INVOKABLE void loadMore();

Q_SIGNALS:
    void archivedChanged();
    void filterTextChanged();
    void otherCountChanged();
    void loadingChanged();

protected:
    bool accepts(const QVariantMap &t) const override;
    bool before(const QVariantMap &a, const QVariantMap &b) const override;
    void refreshNames() override;

private:
    void onEvent(const QString &type, const QJsonObject &payload);
    void onCommandFinished(qint64 id, bool ok, const QVariantMap &data);
    void noteOther(const QString &id, bool inOther);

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
