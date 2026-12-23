// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QJsonObject>
#include <QVariantMap>

// Members of a group or channel (query "group"), loaded from the server in steps (loadMore); refreshes on
// group_updated. Each step is sorted: you first, then the owner and admins, then by name.
class GroupMemberModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString group READ group WRITE setGroup NOTIFY groupChanged)
    Q_PROPERTY(QString title READ title NOTIFY loaded)
    Q_PROPERTY(QString description READ description NOTIFY loaded)
    Q_PROPERTY(QString avatar READ avatar NOTIFY loaded)
    Q_PROPERTY(QString username READ username NOTIFY loaded)
    Q_PROPERTY(QString inviteLink READ inviteLink NOTIFY loaded)
    // Number of members as Telegram counts them; count is what is loaded.
    Q_PROPERTY(int memberCount READ memberCount NOTIFY loaded)
    Q_PROPERTY(int count READ count NOTIFY loaded)
    // The member list may be hidden to normal members (always in channels).
    Q_PROPERTY(bool canGetMembers READ canGetMembers NOTIFY loaded)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY loaded)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)

public:
    enum Roles {
        UserRole = Qt::UserRole + 1,
        NameRole,
        // owner, admin, member, restricted
        RoleRole,
        RoleTextRole,
        AvatarRole,
        IsSelfRole,
        ColorRole,
        SubtitleRole,
    };
    Q_ENUM(Roles)

    explicit GroupMemberModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString group() const { return m_group; }
    void setGroup(const QString &group);
    QString title() const { return m_info.value(QStringLiteral("title")).toString(); }
    QString description() const { return m_info.value(QStringLiteral("description")).toString(); }
    QString avatar() const { return m_info.value(QStringLiteral("avatar")).toString(); }
    QString username() const { return m_info.value(QStringLiteral("username")).toString(); }
    QString inviteLink() const { return m_info.value(QStringLiteral("invite_link")).toString(); }
    int memberCount() const;
    int count() const { return int(m_rows.size()); }
    bool canGetMembers() const { return m_info.value(QStringLiteral("can_get_members"), true).toBool(); }
    bool hasMore() const { return canGetMembers() && !m_end && !m_info.value(QStringLiteral("members_complete")).toBool(); }
    bool loading() const { return m_loadId > 0; }

    Q_INVOKABLE void reload();
    // The next members; nothing while loading or when all are there.
    Q_INVOKABLE void loadMore();

Q_SIGNALS:
    void groupChanged();
    void loaded();
    void loadingChanged();

private:
    void onEvent(const QString &type, const QJsonObject &payload);
    void request(int offset);

    QString m_group;
    QVariantMap m_info;
    QList<QVariantMap> m_rows;
    qint64 m_loadId = 0;
    bool m_end = false;
};
