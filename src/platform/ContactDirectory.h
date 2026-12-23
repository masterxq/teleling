// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVariantMap>

class AddressBook;
class CoreBackend;
class Settings;

// The one place that knows people: the core's contacts (query "contacts", reloaded on contacts_changed and when the
// account becomes ready), everyone else the core has seen (query "user", on demand) and the phone book (AddressBook,
// optional). Everything that shows a name or picture for a user asks here: TelelingApi and the models, the
// notifications. An author is a user id or "chat:<thread>" when a chat sends in its own name. Also holds the default calling code for numbers typed
// without one (setting, else the own number's, else the locale's).
class ContactDirectory : public QObject
{
    Q_OBJECT
public:
    struct Contact {
        QString user;
        QString name; // as the core has it (contact or profile name)
        QString number; // E.164 or empty
        QString username;
        QString avatar; // local path or empty
        QString bio; // empty when unknown
        bool blocked = false;
        bool isContact = false;
        bool bot = false;
        bool isEmpty() const { return user.isEmpty(); }
        bool operator==(const Contact &) const = default;
    };

    // core and book may be null; neither is owned.
    explicit ContactDirectory(CoreBackend *core, AddressBook *book = nullptr, QObject *parent = nullptr);

    void setAddressBook(AddressBook *book);
    AddressBook *addressBook() const;
    // Applies the contact settings now and on every change: phone book on or off, configured calling code.
    void followSettings(Settings *settings);

    // Contacts of the core, as delivered (sorted by name).
    QList<Contact> contacts() const;
    // A contact or anyone else the core knows; empty when it does not.
    Contact contact(const QString &user) const;

    // Display name: phone book name for the contact's number, then coreName (what the core put into the object at
    // hand; a phone number is formatted), then the contact's name, number or user name, else "Unknown". A chat as
    // author has its title.
    QString displayName(const QString &author, const QString &coreName = {}) const;
    // Picture: the Telegram picture (coreAvatar, else the user's or chat's), else the phone book photo as image:// URL.
    QString avatar(const QString &author, const QString &coreAvatar = {}) const;
    // Title for a thread object of the core: people resolved as above, the own chat translated.
    QString threadTitle(const QVariantMap &thread) const;

    // Phone book (empty while disabled).
    bool phoneBookActive() const;
    QString phoneBookName(const QString &e164) const;
    // "image://teleling-phonebook/<e164>/<generation>" when the phone book has a photo for the number, else "".
    QString phoneBookPhotoUrl(const QString &e164) const;
    QImage phoneBookImage(const QString &e164) const;
    // [{name, number, uri}] sorted by name, without the numbers of contacts when skipKnown is set.
    QList<QVariantMap> phoneBookEntries(const QString &filter, bool skipKnown) const;
    // Numbers of all contacts and the own one.
    QSet<QString> knownNumbers() const;

    // Calling code for numbers without one: the configured one, else the own number's, else the locale's.
    void setConfiguredCallingCode(const QString &code);
    void setOwnNumber(const QString &e164);
    QString defaultCallingCode() const;

public Q_SLOTS:
    void reload();

Q_SIGNALS:
    // Contacts or phone book changed: names and pictures may differ.
    void changed();

private:
    void onCoreEvent(const QString &type, const QJsonObject &payload);
    void onPhoneBookChanged();
    void onUserUpdated(const Contact &c);
    static Contact fromJson(const QJsonObject &o);

    QPointer<CoreBackend> m_core;
    QPointer<AddressBook> m_book;
    QList<Contact> m_list;
    QHash<QString, int> m_byUser;
    // People who are not contacts, as asked for; follows user_updated.
    mutable QHash<QString, Contact> m_others;
    QString m_configuredCode;
    QString m_ownNumber;
    int m_generation = 0;
    void prepareBook();
    bool m_registered = false;
    bool m_reloadPending = false;
    bool m_changePending = false;
};
