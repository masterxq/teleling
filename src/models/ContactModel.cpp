// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ContactModel.h"

#include "TelelingApi.h"
#include "TelelingModels.h"
#include "platform/ContactDirectory.h"
#include "platform/PhoneNumbers.h"

#include <algorithm>
#include <utility>

ContactModel::ContactModel(QObject *parent)
    : QAbstractListModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::contactsChanged, this, &ContactModel::reload);
    }
    connect(this, &ContactModel::includeBlockedChanged, this, &ContactModel::reload);
    connect(this, &ContactModel::includePhoneBookChanged, this, &ContactModel::reload);
    reload();
}

void ContactModel::classBegin()
{
    TelelingModels::ensureImageProviders(this);
}

int ContactModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant ContactModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const auto &c = m_rows.at(index.row());
    const QString user = c.value(QStringLiteral("user")).toString();
    const bool phoneBook = c.value(QStringLiteral("kind")).toString() == QLatin1String("phonebook");
    switch (role) {
    case KindRole:
        return phoneBook ? QStringLiteral("phonebook") : QStringLiteral("contact");
    case UserRole:
        return user;
    case NameRole:
        return c.value(QStringLiteral("name"));
    case NumberRole:
        return c.value(QStringLiteral("number")).toString();
    case UsernameRole:
        return c.value(QStringLiteral("username")).toString();
    case AvatarRole: {
        // Asked per row on screen: the first question for a phone book picture reads it.
        ContactDirectory *dir = TelelingApi::instance() ? TelelingApi::instance()->contacts() : nullptr;
        if (!dir)
            return QString();
        return phoneBook ? dir->phoneBookPhotoUrl(c.value(QStringLiteral("number")).toString())
                         : dir->avatar(user, c.value(QStringLiteral("avatar")).toString());
    }
    case BlockedRole:
        return c.value(QStringLiteral("blocked")).toBool();
    case ColorRole:
        // A chat with a person has the person's id: list and chat avatars match.
        if (!TelelingApi::instance())
            return QColor();
        return TelelingApi::instance()->avatarColor(phoneBook ? QStringLiteral("p:") + c.value(QStringLiteral("number")).toString() : user);
    case SectionRole: {
        const QString name = c.value(QStringLiteral("name")).toString();
        const QString letter = name.isEmpty() || !name.at(0).isLetter() ? QStringLiteral("#") : name.left(1).toUpper();
        return phoneBook ? QString(QStringLiteral("pb:") + letter) : letter;
    }
    case SubtitleRole: {
        const QString number = c.value(QStringLiteral("number")).toString();
        if (!number.isEmpty())
            return TelelingApi::instance() ? TelelingApi::instance()->formatPhone(number) : number;
        const QString username = c.value(QStringLiteral("username")).toString();
        return username.isEmpty() ? QString() : QStringLiteral("@") + username;
    }
    }
    return {};
}

QHash<int, QByteArray> ContactModel::roleNames() const
{
    return {
        {UserRole, "user"},        {NameRole, "name"},       {NumberRole, "number"},
        {UsernameRole, "username"}, {AvatarRole, "avatar"}, {BlockedRole, "blocked"},
        {ColorRole, "avatarColor"}, {SectionRole, "section"},
        {SubtitleRole, "subtitle"}, {KindRole, "kind"},
    };
}

void ContactModel::setFilterText(const QString &text)
{
    if (text == m_filter)
        return;
    m_filter = text;
    m_restart = true;
    Q_EMIT filterTextChanged();
    reload();
}

void ContactModel::setExcluded(const QStringList &list)
{
    if (list == m_excluded)
        return;
    m_excluded = list;
    Q_EMIT excludedChanged();
    reload();
}

void ContactModel::reload()
{
    QList<QVariantMap> rows;
    auto *api = TelelingApi::instance();
    ContactDirectory *dir = api ? api->contacts() : nullptr;
    if (dir) {
        // Filtered here rather than by the core: the shown name may come from the phone book.
        const QString self = api->user();
        const QString filter = m_filter.trimmed();
        for (const ContactDirectory::Contact &c : dir->contacts()) {
            if (c.user == self || m_excluded.contains(c.user))
                continue;
            if (!m_includeBlocked && c.blocked)
                continue;
            const QString name = dir->displayName(c.user, c.name);
            if (!filter.isEmpty()) {
                const bool hit = name.contains(filter, Qt::CaseInsensitive) || c.name.contains(filter, Qt::CaseInsensitive)
                    || c.username.contains(filter, Qt::CaseInsensitive) || PhoneNumbers::matchesDigits(c.number, filter);
                if (!hit)
                    continue;
            }
            rows.append(QVariantMap{{QStringLiteral("user"), c.user},
                                      {QStringLiteral("name"), name},
                                      {QStringLiteral("number"), c.number},
                                      {QStringLiteral("username"), c.username},
                                      {QStringLiteral("avatar"), c.avatar},
                                      {QStringLiteral("blocked"), c.blocked}});
        }
        std::sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
            return QString::localeAwareCompare(a.value(QStringLiteral("name")).toString(), b.value(QStringLiteral("name")).toString()) < 0;
        });
    }
    int phoneBookCount = 0;
    if (m_includePhoneBook && dir && dir->phoneBookActive()) {
        for (auto e : dir->phoneBookEntries(m_filter, true)) {
            e.insert(QStringLiteral("kind"), QStringLiteral("phonebook"));
            rows.append(e);
            ++phoneBookCount;
        }
    }
    setRows(std::move(rows), phoneBookCount);
}

// Replaces what differs between the unchanged rows at both ends, so a list on screen keeps its place.
void ContactModel::setRows(QList<QVariantMap> &&rows, int phoneBookCount)
{
    const auto same = [](const QVariantMap &a, const QVariantMap &b) {
        return a.value(QStringLiteral("user")) == b.value(QStringLiteral("user")) && a.value(QStringLiteral("number")) == b.value(QStringLiteral("number"))
            && a.value(QStringLiteral("name")) == b.value(QStringLiteral("name")) && a.value(QStringLiteral("kind")) == b.value(QStringLiteral("kind"));
    };
    const int before = int(m_rows.size());
    const int after = int(rows.size());
    const int shorter = std::min(before, after);
    int head = 0;
    while (head < shorter && same(m_rows.at(head), rows.at(head)))
        ++head;
    int tail = 0;
    while (tail < shorter - head && same(m_rows.at(before - 1 - tail), rows.at(after - 1 - tail)))
        ++tail;
    // Another search: nothing to keep, and the list starts at its beginning.
    if (std::exchange(m_restart, false) || (head == 0 && tail == 0)) {
        beginResetModel();
        m_rows = std::move(rows);
        m_phoneBookCount = phoneBookCount;
        endResetModel();
        Q_EMIT countChanged();
        return;
    }
    if (before > head + tail) {
        beginRemoveRows({}, head, before - tail - 1);
        m_rows.remove(head, before - tail - head);
        endRemoveRows();
    }
    if (after > head + tail) {
        beginInsertRows({}, head, after - tail - 1);
        m_rows = std::move(rows);
        endInsertRows();
    } else {
        m_rows = std::move(rows);
    }
    m_phoneBookCount = phoneBookCount;
    Q_EMIT dataChanged(index(0), index(after - 1), {AvatarRole, UsernameRole, SubtitleRole, BlockedRole});
    Q_EMIT countChanged();
}

QString ContactModel::firstPhoneBookSection() const
{
    if (m_phoneBookCount == 0)
        return {};
    return data(index(int(m_rows.size()) - m_phoneBookCount), SectionRole).toString();
}

QVariantMap ContactModel::get(int row) const
{
    return row >= 0 && row < m_rows.size() ? m_rows.at(row) : QVariantMap();
}
