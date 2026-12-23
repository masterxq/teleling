// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ContactDirectory.h"

#include "AddressBook.h"
#include "PhoneNumbers.h"
#include "Settings.h"
#include "bridge/CoreBackend.h"
#include "log/LogCategories.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{
// Thread id of an author that is a chat, else empty.
QString chatOf(const QString &author)
{
    return author.startsWith("chat:"_L1) ? author.mid(5) : QString();
}

QString threadField(CoreBackend *core, const QString &thread, QStringView field)
{
    return core ? core->query(QJsonObject{{u"q"_s, u"thread"_s}, {u"thread"_s, thread}}).toObject().value(field).toString() : QString();
}

QString unknownName()
{
    return i18nc("contact without name or number", "Unknown");
}
}

ContactDirectory::ContactDirectory(CoreBackend *core, AddressBook *book, QObject *parent)
    : QObject(parent)
    , m_core(core)
{
    if (m_core) {
        connect(m_core, &CoreBackend::event, this, &ContactDirectory::onCoreEvent);
    }
    setAddressBook(book);
    reload();
}

void ContactDirectory::setAddressBook(AddressBook *book)
{
    if (m_book == book) {
        return;
    }
    if (m_book) {
        disconnect(m_book, nullptr, this, nullptr);
    }
    m_book = book;
    if (m_book) {
        connect(m_book, &AddressBook::changed, this, &ContactDirectory::onPhoneBookChanged);
        connect(m_book, &AddressBook::enabledChanged, this, &ContactDirectory::onPhoneBookChanged);
        connect(m_book, &QObject::destroyed, this, &ContactDirectory::onPhoneBookChanged);
        m_book->setDefaultCallingCode(defaultCallingCode());
    }
    onPhoneBookChanged();
}

AddressBook *ContactDirectory::addressBook() const
{
    return m_book;
}

void ContactDirectory::onCoreEvent(const QString &type, const QJsonObject &payload)
{
    if (type == "contacts_changed"_L1) {
        // A full query that resets every contact list: changes are gathered for a moment.
        if (!m_reloadPending) {
            m_reloadPending = true;
            QTimer::singleShot(500, this, &ContactDirectory::reload);
        }
    } else if (type == "user_updated"_L1) {
        onUserUpdated(fromJson(payload.value(u"user").toObject()));
    } else if (type == "account_state"_L1) {
        // Also after the account was removed.
        reload();
    }
}

// With an account names are needed at any time, also for a notification without a window: read before the first one.
void ContactDirectory::prepareBook()
{
    if (m_book && m_registered) {
        m_book->prepare();
    }
}

void ContactDirectory::onPhoneBookChanged()
{
    ++m_generation;
    prepareBook();
    Q_EMIT changed();
}

ContactDirectory::Contact ContactDirectory::fromJson(const QJsonObject &o)
{
    Contact c;
    c.user = o.value(u"user").toString();
    c.name = o.value(u"name").toString();
    c.number = o.value(u"number").toString();
    c.username = o.value(u"username").toString();
    c.avatar = o.value(u"avatar").toString();
    c.bio = o.value(u"bio").toString();
    c.blocked = o.value(u"blocked").toBool();
    c.isContact = o.value(u"is_contact").toBool();
    c.bot = o.value(u"bot").toBool();
    return c;
}

void ContactDirectory::onUserUpdated(const Contact &c)
{
    if (c.isEmpty()) {
        return;
    }
    const auto it = m_byUser.constFind(c.user);
    Contact &known = it == m_byUser.cend() ? m_others[c.user] : m_list[*it];
    if (known == c) {
        return;
    }
    known = c;
    // Many people change at once after connecting; everything on screen is looked up again only once.
    if (!m_changePending) {
        m_changePending = true;
        QTimer::singleShot(200, this, [this] {
            m_changePending = false;
            Q_EMIT changed();
        });
    }
}

void ContactDirectory::reload()
{
    m_reloadPending = false;
    QList<Contact> list;
    QHash<QString, int> index;
    if (m_core) {
        // The own number as well: the account may have been registered before this object existed.
        const QJsonObject account = m_core->query(QJsonObject{{u"q"_s, u"account"_s}}).toObject();
        setOwnNumber(account.value(u"number").toString());
        m_registered = account.value(u"state").toString() == "registered"_L1;
        prepareBook();
        const QJsonArray contacts = m_core->query(QJsonObject{{u"q"_s, u"contacts"_s}}).toArray();
        list.reserve(contacts.size());
        for (const QJsonValue &v : contacts) {
            const Contact c = fromJson(v.toObject());
            if (c.isEmpty()) {
                continue;
            }
            index.insert(c.user, int(list.size()));
            list.append(c);
        }
    }
    m_others.clear();
    m_list = list;
    m_byUser = index;
    qCDebug(lcContacts) << "contacts loaded:" << m_list.size();
    Q_EMIT changed();
}

QList<ContactDirectory::Contact> ContactDirectory::contacts() const
{
    return m_list;
}

ContactDirectory::Contact ContactDirectory::contact(const QString &user) const
{
    if (const auto it = m_byUser.constFind(user); it != m_byUser.cend()) {
        return m_list.at(*it);
    }
    if (const auto it = m_others.constFind(user); it != m_others.cend()) {
        return *it;
    }
    if (!m_core || user.isEmpty()) {
        return {};
    }
    const Contact c = fromJson(m_core->query(QJsonObject{{u"q"_s, u"user"_s}, {u"user"_s, user}}).toObject());
    if (!c.isEmpty()) {
        m_others.insert(user, c);
    }
    return c;
}

QString ContactDirectory::displayName(const QString &author, const QString &coreName) const
{
    if (const QString chat = chatOf(author); !chat.isEmpty()) {
        const QString title = coreName.isEmpty() ? threadField(m_core, chat, u"title") : coreName;
        return title.isEmpty() ? unknownName() : title;
    }
    const Contact c = contact(author);
    const QString book = phoneBookName(c.number);
    if (!book.isEmpty()) {
        return book;
    }
    for (const QString &name : {coreName, c.name, c.number}) {
        if (!name.isEmpty()) {
            return PhoneNumbers::format(name);
        }
    }
    return c.username.isEmpty() ? unknownName() : u'@' + c.username;
}

QString ContactDirectory::avatar(const QString &author, const QString &coreAvatar) const
{
    if (!coreAvatar.isEmpty()) {
        return coreAvatar;
    }
    if (const QString chat = chatOf(author); !chat.isEmpty()) {
        return threadField(m_core, chat, u"avatar");
    }
    const Contact c = contact(author);
    return c.avatar.isEmpty() ? phoneBookPhotoUrl(c.number) : c.avatar;
}

QString ContactDirectory::threadTitle(const QVariantMap &thread) const
{
    if (thread.value(u"kind"_s).toString() == "self"_L1) {
        return i18nc("chat with oneself", "Saved Messages");
    }
    const QString user = thread.value(u"user"_s).toString();
    const QString title = thread.value(u"title"_s).toString();
    return user.isEmpty() ? title : displayName(user, title);
}

bool ContactDirectory::phoneBookActive() const
{
    return m_book && m_book->isEnabled();
}

QString ContactDirectory::phoneBookName(const QString &e164) const
{
    return e164.isEmpty() || !phoneBookActive() ? QString() : m_book->nameFor(e164);
}

QString ContactDirectory::phoneBookPhotoUrl(const QString &e164) const
{
    if (e164.isEmpty() || !phoneBookActive() || !m_book->hasPhoto(e164)) {
        return {};
    }
    return u"image://teleling-phonebook/%1/%2"_s.arg(e164).arg(m_generation);
}

QImage ContactDirectory::phoneBookImage(const QString &e164) const
{
    return e164.isEmpty() || !phoneBookActive() ? QImage() : m_book->photoImage(e164);
}

QList<QVariantMap> ContactDirectory::phoneBookEntries(const QString &filter, bool skipKnown) const
{
    QList<QVariantMap> rows;
    if (!phoneBookActive()) {
        return rows;
    }
    QSet<QString> skip;
    if (skipKnown) {
        skip = knownNumbers();
    } else if (!m_ownNumber.isEmpty()) {
        skip.insert(m_ownNumber);
    }
    const QList<AddressBook::Entry> found = m_book->entries(filter, skip);
    rows.reserve(found.size());
    for (const AddressBook::Entry &e : found) {
        rows.append(QVariantMap{{u"name"_s, e.name}, {u"number"_s, e.number}, {u"uri"_s, e.personUri}});
    }
    return rows;
}

QSet<QString> ContactDirectory::knownNumbers() const
{
    QSet<QString> numbers;
    for (const Contact &c : m_list) {
        if (!c.number.isEmpty()) {
            numbers.insert(c.number);
        }
    }
    if (!m_ownNumber.isEmpty()) {
        numbers.insert(m_ownNumber);
    }
    return numbers;
}

void ContactDirectory::followSettings(Settings *settings)
{
    const auto apply = [this, settings] {
        if (m_book) {
            m_book->setEnabled(settings->addressBookEnabled());
        }
        setConfiguredCallingCode(settings->defaultCallingCode());
    };
    connect(settings, &Settings::addressBookEnabledChanged, this, apply);
    connect(settings, &Settings::defaultCallingCodeChanged, this, apply);
    apply();
}

void ContactDirectory::setConfiguredCallingCode(const QString &code)
{
    if (code == m_configuredCode) {
        return;
    }
    m_configuredCode = code;
    if (m_book) {
        m_book->setDefaultCallingCode(defaultCallingCode());
    }
}

void ContactDirectory::setOwnNumber(const QString &e164)
{
    if (e164.isEmpty() || e164 == m_ownNumber) {
        return;
    }
    m_ownNumber = e164;
    if (m_book) {
        m_book->setDefaultCallingCode(defaultCallingCode());
    }
}

QString ContactDirectory::defaultCallingCode() const
{
    if (!m_configuredCode.isEmpty()) {
        return m_configuredCode;
    }
    const QString own = PhoneNumbers::callingCode(m_ownNumber);
    return own.isEmpty() ? PhoneNumbers::localeCallingCode() : own;
}
