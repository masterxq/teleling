// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QJsonObject>
#include <QVariantMap>

// Messages of one thread, newest first (row 0 is the newest; meant for a ListView with verticalLayoutDirection
// BottomToTop), sorted by id. The parts of an album (messages with the same album id) share one row.
//
// The core keeps the newest part of a chat in memory (query "messages"); loadOlder() reads on from there and, where it
// ends, has the core load more (command "history_load"), see loading, loadError and hasOlder. Follows message_new,
// message_updated, message_id_changed (a message that was sent keeps its place), message_removed and history_reset.
class MessageModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString thread READ thread WRITE setThread NOTIFY threadChanged)
    // Several people write here: names and pictures at their messages.
    Q_PROPERTY(bool isGroup READ isGroup NOTIFY threadChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    // There are older messages than the loaded ones (or it is not known yet).
    Q_PROPERTY(bool hasOlder READ hasOlder NOTIFY hasOlderChanged)
    // The core loads older messages.
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    // Why loading older messages failed ("" = it did not); retry() or a new connection tries again.
    Q_PROPERTY(QString loadError READ loadError NOTIFY loadingChanged)
    Q_PROPERTY(QStringList typingNames READ typingNames NOTIFY typingChanged)
    // Id of the newest message from someone else, 0 if none.
    Q_PROPERTY(qint64 newestIncomingId READ newestIncomingId NOTIFY countChanged)
    // The scheduled messages of the chat instead of the sent ones, the last to be sent first. They are read again as a
    // whole when they change; set before thread.
    Q_PROPERTY(bool scheduled MEMBER m_scheduled NOTIFY threadChanged)
    Q_PROPERTY(int pageSize MEMBER m_pageSize NOTIFY pageSizeChanged)

public:
    enum Roles {
        // The message that text, reactions and replies of the row belong to (in an album the one with the caption).
        IdRole = Qt::UserRole + 1,
        // Ids of all messages of the row (one, or the parts of an album).
        IdsRole,
        AuthorRole,
        AuthorNameRole,
        OutgoingRole,
        TimestampRole,
        StatusRole,
        // text, system, sticker, poll, location, contact, unsupported
        KindRole,
        // Text; for "system" and "unsupported" the sentence to show
        BodyRole,
        StylesRole,
        MentionsRole,
        EditedRole,
        ReplyToRole,
        ForwardedFromRole,
        ReactionsRole,
        // Attachments of all parts, each with message_id
        AttachmentsRole,
        ViewsRole,
        SignatureRole,
        ErrorRole,
        UnopenedRole,
        SelfDestructRole,
        LinkPreviewRole,
        LocationRole,
        ContactRole,
        PollRole,
        ButtonsRole,
        CanSaveRole,
        FirstOfGroupRole,
        LastOfGroupRole,
        ShowDayRole,
        DayTextRole,
        TimeTextRole,
        AuthorColorRole,
        MessageRole,
    };
    Q_ENUM(Roles)

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString thread() const { return m_thread; }
    void setThread(const QString &thread);
    bool isGroup() const { return m_group; }
    int count() const { return int(m_rows.size()); }
    bool hasOlder() const { return m_hasOlder; }
    bool loading() const { return m_loadId > 0; }
    QString loadError() const { return m_loadError; }
    QStringList typingNames() const;
    qint64 newestIncomingId() const;

    // The next page; from the core's memory at once, else through history_load. Nothing while loading or after an
    // error (retry()).
    Q_INVOKABLE void loadOlder();
    Q_INVOKABLE void retry();
    // The message of a row as the roles show it, plus "ids".
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE int indexOfId(qint64 id) const;
    // Row of a message, loading older ones if needed: the row is returned when it is there, else -1 and located()
    // follows with the row, or -1 when it cannot be reached (deleted, too far back, no connection).
    Q_INVOKABLE int locate(qint64 id);
    // Marks everything up to the newest message of others as read.
    Q_INVOKABLE void markRead();

Q_SIGNALS:
    void threadChanged();
    void countChanged();
    void hasOlderChanged();
    void loadingChanged();
    void typingChanged();
    void pageSizeChanged();
    void located(qint64 id, int row);
    // A message arrived in this thread (incoming or sent from this or another device).
    void messageAdded(bool outgoing);

private:
    struct Row {
        QList<QVariantMap> parts; // as from the core, ascending by id; several only for an album
        QVariantMap shown; // what the roles read
        qint64 firstId() const;
        qint64 lastId() const;
    };

    void reload();
    // Appends a page from the core's memory (messages older than the loaded ones); the number of messages.
    int appendFromMemory();
    void requestScheduled();
    void takeScheduled(const QVariantList &messages);
    void requestHistory(qint64 beforeId, qint64 untilId = 0);
    void onCommandFinished(qint64 id, bool ok, const QString &error, const QVariantMap &data);
    void finishLocate(int row);
    void onEvent(const QString &type, const QJsonObject &payload);
    void insertMessage(const QVariantMap &m, bool added);
    void replaceMessage(qint64 oldId, const QVariantMap &m);
    void removeMessage(qint64 id);
    // Rebuilds shown from the parts.
    static void compose(Row &row);
    static bool sameAlbum(const Row &row, const QVariantMap &m);
    bool sameGroup(const Row &newer, const Row &older) const;
    QString statusOf(const Row &row) const;
    void touchNeighbours(int row);
    void setHasOlder(bool v);

    QString m_thread;
    bool m_group = false;
    bool m_scheduled = false;
    // The scheduled messages changed while they were being read.
    bool m_again = false;
    QList<Row> m_rows;
    bool m_hasOlder = false;
    // The core has reached the beginning of the chat.
    bool m_end = false;
    int m_pageSize = 40;
    qint64 m_loadId = 0;
    // The running load replaces the rows (the core dropped its copy of the chat).
    bool m_replace = false;
    QString m_loadError;
    qint64 m_locate = 0;
    qint64 m_lastMarked = 0;
    // Outgoing messages up to here were read.
    qint64 m_readOutbox = 0;
};
