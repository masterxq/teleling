// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ContactModel.h"

#include "TelelingApi.h"
#include "TelelingModels.h"
#include "platform/ContactDirectory.h"
#include "platform/PhoneNumbers.h"

#include <algorithm>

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
    case AvatarRole:
        return c.value(QStringLiteral("avatar")).toString();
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
    beginResetModel();
    m_rows.clear();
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
            m_rows.append(QVariantMap{{QStringLiteral("user"), c.user},
                                      {QStringLiteral("name"), name},
                                      {QStringLiteral("number"), c.number},
                                      {QStringLiteral("username"), c.username},
                                      {QStringLiteral("avatar"), dir->avatar(c.user, c.avatar)},
                                      {QStringLiteral("blocked"), c.blocked}});
        }
        std::sort(m_rows.begin(), m_rows.end(), [](const auto &a, const auto &b) {
            return QString::localeAwareCompare(a.value(QStringLiteral("name")).toString(), b.value(QStringLiteral("name")).toString()) < 0;
        });
    }
    m_phoneBookCount = 0;
    if (m_includePhoneBook && dir && dir->phoneBookActive()) {
        for (auto e : dir->phoneBookEntries(m_filter, true)) {
            e.insert(QStringLiteral("kind"), QStringLiteral("phonebook"));
            e.insert(QStringLiteral("avatar"), dir->phoneBookPhotoUrl(e.value(QStringLiteral("number")).toString()));
            m_rows.append(e);
            ++m_phoneBookCount;
        }
    }
    endResetModel();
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
