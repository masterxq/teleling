// SPDX-License-Identifier: AGPL-3.0-or-later
#include "GroupMemberModel.h"

#include "TelelingApi.h"

#include <KLocalizedString>

#include <QHash>

#include <algorithm>

GroupMemberModel::GroupMemberModel(QObject *parent)
    : QAbstractListModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::coreEvent, this, &GroupMemberModel::onEvent);
        connect(api, &TelelingApi::commandFinished, this, [this](qint64 id, bool ok, const QString &, const QVariantMap &data) {
            if (id <= 0 || id != m_loadId)
                return;
            m_loadId = 0;
            // After an error the list ends here; opening the page again tries anew.
            m_end = !ok || data.value(QStringLiteral("end")).toBool();
            reload();
            Q_EMIT loadingChanged();
        });
        // Names and pictures only: the rows stay.
        connect(api, &TelelingApi::contactsChanged, this, [this] {
            if (!m_rows.isEmpty())
                Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1), {NameRole, AvatarRole, SubtitleRole});
        });
    }
}

int GroupMemberModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

int GroupMemberModel::memberCount() const
{
    return qMax(m_info.value(QStringLiteral("member_count")).toInt(), int(m_rows.size()));
}

QVariant GroupMemberModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const auto &m = m_rows.at(index.row());
    auto *api = TelelingApi::instance();
    const QString user = m.value(QStringLiteral("user")).toString();
    const QString memberRole = m.value(QStringLiteral("role")).toString();
    const bool isSelf = api && user == api->user();
    switch (role) {
    case UserRole:
        return user;
    case NameRole:
        if (isSelf)
            return i18nc("the user themself in a member list", "You");
        return api ? api->contactName(user, m.value(QStringLiteral("name")).toString()) : m.value(QStringLiteral("name")).toString();
    case RoleRole:
        return memberRole;
    case RoleTextRole: {
        // Groups may give admins and members a title of their own.
        const QString tag = m.value(QStringLiteral("tag")).toString();
        if (!tag.isEmpty())
            return tag;
        if (memberRole == QLatin1String("owner"))
            return i18nc("role in a group", "Owner");
        if (memberRole == QLatin1String("admin"))
            return i18nc("role in a group", "Admin");
        return QString();
    }
    case AvatarRole:
        if (isSelf)
            return api->profile().value(QStringLiteral("avatar")).toString();
        return api ? api->contactAvatar(user, m.value(QStringLiteral("avatar")).toString()) : QString();
    case IsSelfRole:
        return isSelf;
    case ColorRole:
        return api ? api->avatarColor(user) : QColor();
    case SubtitleRole:
        if (m.value(QStringLiteral("online")).toBool())
            return i18nc("person", "online");
        return QString();
    }
    return {};
}

QHash<int, QByteArray> GroupMemberModel::roleNames() const
{
    return {
        {UserRole, "user"},         {NameRole, "name"},     {RoleRole, "role"},
        {RoleTextRole, "roleText"}, {AvatarRole, "avatar"}, {IsSelfRole, "isSelf"},
        {ColorRole, "avatarColor"}, {SubtitleRole, "subtitle"},
    };
}

void GroupMemberModel::setGroup(const QString &group)
{
    if (group == m_group)
        return;
    m_group = group;
    m_end = false;
    m_loadId = 0;
    Q_EMIT groupChanged();
    reload();
    // What the core had shows at once; the server's answer follows as group_updated.
    if (!m_group.isEmpty())
        request(0);
}

void GroupMemberModel::request(int offset)
{
    auto *api = TelelingApi::instance();
    if (!api)
        return;
    m_loadId = api->loadGroup(m_group, offset);
    Q_EMIT loadingChanged();
}

void GroupMemberModel::loadMore()
{
    if (!m_group.isEmpty() && m_loadId <= 0 && hasMore())
        request(int(m_rows.size()));
}

void GroupMemberModel::reload()
{
    auto *api = TelelingApi::instance();
    m_info = api && !m_group.isEmpty() ? api->group(m_group) : QVariantMap();
    QHash<QString, QVariantMap> fresh;
    for (const auto &v : m_info.value(QStringLiteral("members")).toList()) {
        const QVariantMap m = v.toMap();
        fresh.insert(m.value(QStringLiteral("user")).toString(), m);
    }
    // Rows on screen keep their place, new ones follow below: the list does not jump while more members load.
    for (int row = int(m_rows.size()) - 1; row >= 0; --row) {
        const QString user = m_rows.at(row).value(QStringLiteral("user")).toString();
        const auto it = fresh.constFind(user);
        if (it == fresh.cend()) {
            beginRemoveRows({}, row, row);
            m_rows.removeAt(row);
            endRemoveRows();
        } else if (*it != m_rows.at(row)) {
            m_rows[row] = *it;
            Q_EMIT dataChanged(index(row), index(row));
        }
        fresh.remove(user);
    }
    if (!fresh.isEmpty()) {
        const QString self = api ? api->user() : QString();
        const auto rank = [&self](const QVariantMap &m) {
            if (m.value(QStringLiteral("user")).toString() == self)
                return 0;
            const QString role = m.value(QStringLiteral("role")).toString();
            return role == QLatin1String("owner") ? 1 : role == QLatin1String("admin") ? 2 : 3;
        };
        QList<QVariantMap> added = fresh.values();
        std::sort(added.begin(), added.end(), [&rank](const auto &a, const auto &b) {
            const int ra = rank(a);
            const int rb = rank(b);
            if (ra != rb)
                return ra < rb;
            return QString::localeAwareCompare(a.value(QStringLiteral("name")).toString(), b.value(QStringLiteral("name")).toString()) < 0;
        });
        beginInsertRows({}, int(m_rows.size()), int(m_rows.size() + added.size()) - 1);
        m_rows += added;
        endInsertRows();
    }
    Q_EMIT loaded();
}

void GroupMemberModel::onEvent(const QString &type, const QJsonObject &p)
{
    // Membership changes come as group_updated; thread_updated follows every message and changes no member.
    if (!m_group.isEmpty() && type == QLatin1String("group_updated") && p.value(QStringLiteral("thread")).toString() == m_group)
        reload();
}
