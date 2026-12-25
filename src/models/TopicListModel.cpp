// SPDX-License-Identifier: GPL-3.0-or-later
#include "TopicListModel.h"

#include "TelelingApi.h"
#include "bridge/CoreBackend.h"

#include <QJsonArray>

#include <algorithm>

TopicListModel::TopicListModel(QObject *parent)
    : ThreadRowsModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::coreEvent, this, &TopicListModel::onEvent);
        connect(api, &TelelingApi::commandFinished, this, &TopicListModel::onCommandFinished);
    }
}

void TopicListModel::setForum(const QString &forum)
{
    if (forum == m_forum)
        return;
    m_forum = forum;
    m_loadId = 0;
    m_fromTop = true;
    m_end = false;
    m_loadError.clear();
    QList<QVariantMap> rows;
    if (auto *api = TelelingApi::instance(); !forum.isEmpty() && api && api->core()) {
        for (const auto &v : api->core()->query({{QStringLiteral("q"), QStringLiteral("topics")}, {QStringLiteral("thread"), forum}}).toArray()) {
            const auto t = v.toObject().toVariantMap();
            if (accepts(t))
                rows.append(t);
        }
    }
    reset(rows);
    Q_EMIT forumChanged();
    if (m_forum.isEmpty())
        Q_EMIT loadingChanged();
    else
        load();
}

bool TopicListModel::accepts(const QVariantMap &t) const
{
    return !m_forum.isEmpty() && t.value(QStringLiteral("parent")).toString() == m_forum
        && !t.value(QStringLiteral("topic")).toMap().value(QStringLiteral("hidden")).toBool();
}

bool TopicListModel::before(const QVariantMap &a, const QVariantMap &b) const
{
    const bool pinned = a.value(QStringLiteral("pinned")).toBool();
    if (pinned != b.value(QStringLiteral("pinned")).toBool())
        return pinned;
    const QString oa = a.value(QStringLiteral("order")).toString();
    const QString ob = b.value(QStringLiteral("order")).toString();
    return oa != ob ? oa > ob : idOf(a) > idOf(b);
}

void TopicListModel::load()
{
    auto *api = TelelingApi::instance();
    if (!api || !api->registered())
        return;
    m_loadError.clear();
    m_loadId = api->command(QStringLiteral("topics_load"),
                            {{QStringLiteral("thread"), m_forum}, {QStringLiteral("limit"), PageSize}, {QStringLiteral("restart"), m_fromTop}});
    Q_EMIT loadingChanged();
}

void TopicListModel::loadMore()
{
    if (hasMore() && !loading() && m_loadError.isEmpty())
        load();
}

void TopicListModel::retry()
{
    if (hasMore() && !loading())
        load();
}

void TopicListModel::onCommandFinished(qint64 id, bool ok, const QString &error, const QVariantMap &data)
{
    if (id <= 0 || id != m_loadId)
        return;
    m_loadId = 0;
    if (ok) {
        m_fromTop = false;
        m_end = data.value(QStringLiteral("end")).toBool();
    } else if (auto *api = TelelingApi::instance()) {
        m_loadError = api->errorText({}, error);
    }
    Q_EMIT loadingChanged();
}

void TopicListModel::onEvent(const QString &type, const QJsonObject &p)
{
    if (m_forum.isEmpty())
        return;
    if (type == QLatin1String("thread_updated")) {
        const QJsonObject t = p.value(QStringLiteral("thread")).toObject();
        if (t.value(QStringLiteral("parent")).toString() == m_forum)
            upsert(t.toVariantMap());
    } else if (type == QLatin1String("thread_removed")) {
        removeThread(p.value(QStringLiteral("thread")).toString());
    } else if (type == QLatin1String("connection") && p.value(QStringLiteral("state")).toString() == QLatin1String("online") && !m_loadError.isEmpty()) {
        retry();
    }
}
