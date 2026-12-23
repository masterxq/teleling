// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QQmlParserStatus>
#include <QSet>
#include <QVariantMap>

// Phone book entries (one row per number) for "New chat". Numbers that already belong to a contact on Telegram are
// left out by default; those appear in the contact list under their phone book name. Empty unless a phone book
// is attached to the Teleling singleton and enabled.
class PhoneBookModel : public QAbstractListModel, public QQmlParserStatus
{
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterTextChanged)
    Q_PROPERTY(bool excludeKnownContacts READ excludeKnownContacts WRITE setExcludeKnownContacts NOTIFY excludeKnownContactsChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        NumberRole,
        SubtitleRole,
        PhotoRole,
        SectionRole,
        ColorKeyRole,
    };
    Q_ENUM(Roles)

    explicit PhoneBookModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    void classBegin() override;
    void componentComplete() override;

    QString filterText() const { return m_filter; }
    void setFilterText(const QString &text);
    bool excludeKnownContacts() const { return m_excludeKnown; }
    void setExcludeKnownContacts(bool exclude);
    int count() const { return int(m_rows.size()); }
    bool active() const { return m_active; }

    Q_INVOKABLE void reload();
    Q_INVOKABLE QVariantMap get(int row) const;


Q_SIGNALS:
    void filterTextChanged();
    void excludeKnownContactsChanged();
    void countChanged();
    void activeChanged();

private:

    QList<QVariantMap> m_rows;
    QString m_filter;
    bool m_excludeKnown = true;
    bool m_active = false;
    bool m_complete = true;
};
