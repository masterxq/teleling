// SPDX-License-Identifier: GPL-3.0-or-later
#include "ThreadListModel.h"

#include "TelelingApi.h"
#include "bridge/CoreBackend.h"

#include <QJsonArray>

namespace
{
constexpr int PageSize = 50;
}

ThreadListModel::ThreadListModel(QObject *parent)
    : ThreadRowsModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::coreEvent, this, &ThreadListModel::onEvent);
        connect(api, &TelelingApi::accountChanged, this, [this, api] {
            if (api->registered() != m_registered)
                reload();
        });
        connect(api, &TelelingApi::commandFinished, this,
                [this](qint64 id, bool ok, const QString &, const QVariantMap &data) { onCommandFinished(id, ok, data); });
    }
    reload();
}

void ThreadListModel::refreshNames()
{
    // A search goes by them.
    if (m_filter.isEmpty())
        ThreadRowsModel::refreshNames();
    else
        reload();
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
    QList<QVariantMap> found;
    m_otherIds.clear();
    if (m_registered && api->core()) {
        for (const auto &v : api->core()->query({{QStringLiteral("q"), QStringLiteral("threads")}}).toArray()) {
            const auto t = v.toObject().toVariantMap();
            if (t.value(QStringLiteral("listed"), true).toBool() && t.value(QStringLiteral("archived")).toBool() != m_archived)
                m_otherIds.insert(idOf(t));
            if (accepts(t))
                found.append(t);
        }
    }
    reset(found);
    Q_EMIT otherCountChanged();
    // The first page of a list the core has not looked at yet.
    if (!m_registered || !m_filter.isEmpty())
        return;
    if (count() < PageSize)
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
    for (const auto &t : rows()) {
        const QString user = t.value(QStringLiteral("user")).toString();
        if (!user.isEmpty())
            list << user;
    }
    return list;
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
        if (p.value(QStringLiteral("state")).toString() == QLatin1String("online") && m_filter.isEmpty() && count() < PageSize)
            loadMore();
    }
}
