// SPDX-License-Identifier: GPL-3.0-or-later
#include "MessageModel.h"

#include "TelelingApi.h"
#include "bridge/CoreBackend.h"
#include "platform/MessageText.h"

#include <KLocalizedString>
#include <QDateTime>
#include <QJsonArray>

#include <algorithm>
#include <utility>

namespace
{
constexpr qint64 GroupGapMs = 5 * 60 * 1000;
constexpr int HistoryPage = 100;

qint64 tsOf(const QVariantMap &m)
{
    return m.value(QStringLiteral("ts")).toLongLong();
}

qint64 idOf(const QVariantMap &m)
{
    return m.value(QStringLiteral("id")).toLongLong();
}

QDate dayOf(const QVariantMap &m)
{
    return QDateTime::fromMSecsSinceEpoch(tsOf(m)).date();
}

// Objects that may be null in the core's JSON: the map or an invalid variant, never null.
QVariant objectOrNothing(const QVariant &v)
{
    return v.typeId() == QMetaType::QVariantMap && !v.toMap().isEmpty() ? v : QVariant();
}

const QList<int> EdgeRoles{MessageModel::FirstOfGroupRole, MessageModel::LastOfGroupRole, MessageModel::ShowDayRole};
}

qint64 MessageModel::Row::firstId() const
{
    return idOf(parts.first());
}

qint64 MessageModel::Row::lastId() const
{
    return idOf(parts.last());
}

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
    if (auto *api = TelelingApi::instance()) {
        connect(api, &TelelingApi::coreEvent, this, &MessageModel::onEvent);
        connect(api, &TelelingApi::commandFinished, this, &MessageModel::onCommandFinished);
        connect(api, &TelelingApi::contactsChanged, this, [this] {
            if (!m_rows.isEmpty())
                Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1), {AuthorNameRole, BodyRole, ReplyToRole, MessageRole});
        });
        connect(api, &TelelingApi::typingChanged, this, [this](const QString &thread) {
            if (thread == m_thread)
                Q_EMIT typingChanged();
        });
    }
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

void MessageModel::compose(Row &row)
{
    const auto &parts = row.parts;
    // The caption of an album stands at one of its parts; reactions, replies and edits belong to that one.
    int base = 0;
    for (int i = 0; i < parts.size(); ++i) {
        if (!parts.at(i).value(QStringLiteral("body")).toString().isEmpty()) {
            base = i;
            break;
        }
    }
    QVariantMap out = parts.at(base);
    QVariantList ids;
    QVariantList attachments;
    QString status = out.value(QStringLiteral("status")).toString();
    for (const QVariantMap &p : parts) {
        const QVariant id = p.value(QStringLiteral("id"));
        ids.append(id);
        for (const QVariant &v : p.value(QStringLiteral("attachments")).toList()) {
            QVariantMap a = v.toMap();
            a.insert(QStringLiteral("message_id"), id);
            attachments.append(a);
        }
        const QString s = p.value(QStringLiteral("status")).toString();
        if (s == QLatin1String("failed") || (s == QLatin1String("pending") && status != QLatin1String("failed")))
            status = s;
        for (const QString &key : {QStringLiteral("reactions"), QStringLiteral("reply_to"), QStringLiteral("error")}) {
            const QVariant v = out.value(key);
            if (v.isNull() || (v.typeId() == QMetaType::QVariantList && v.toList().isEmpty()) || (v.typeId() == QMetaType::QString && v.toString().isEmpty()))
                out.insert(key, p.value(key));
        }
    }
    out.insert(QStringLiteral("ids"), ids);
    out.insert(QStringLiteral("attachments"), attachments);
    out.insert(QStringLiteral("status"), status);
    row.shown = out;
}

bool MessageModel::sameAlbum(const Row &row, const QVariantMap &m)
{
    const QString album = m.value(QStringLiteral("album")).toString();
    return !album.isEmpty() && std::any_of(row.parts.cbegin(), row.parts.cend(), [&album](const QVariantMap &p) {
        return p.value(QStringLiteral("album")).toString() == album;
    });
}

bool MessageModel::sameGroup(const Row &newer, const Row &older) const
{
    const QVariantMap &n = newer.shown;
    const QVariantMap &o = older.shown;
    const auto system = QLatin1String("system");
    if (n.value(QStringLiteral("kind")).toString() == system || o.value(QStringLiteral("kind")).toString() == system)
        return false;
    if (n.value(QStringLiteral("author")) != o.value(QStringLiteral("author")))
        return false;
    if (dayOf(n) != dayOf(o))
        return false;
    return tsOf(n) - tsOf(o) < GroupGapMs;
}

QString MessageModel::statusOf(const Row &row) const
{
    const QString status = row.shown.value(QStringLiteral("status")).toString();
    return status == QLatin1String("sent") && row.lastId() <= m_readOutbox ? QStringLiteral("read") : status;
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const int row = index.row();
    const auto &m = m_rows.at(row).shown;
    auto *api = TelelingApi::instance();
    switch (role) {
    case IdRole:
        return m.value(QStringLiteral("id"));
    case IdsRole:
        return m.value(QStringLiteral("ids"));
    case AuthorRole:
        return m.value(QStringLiteral("author"));
    case AuthorNameRole: {
        const QString author = m.value(QStringLiteral("author")).toString();
        const QString name = m.value(QStringLiteral("author_name")).toString();
        return !api || author.isEmpty() || m.value(QStringLiteral("outgoing")).toBool() ? name : api->contactName(author, name);
    }
    case OutgoingRole:
        return m.value(QStringLiteral("outgoing"));
    case TimestampRole:
        return m.value(QStringLiteral("ts"));
    case StatusRole:
        return statusOf(m_rows.at(row));
    case KindRole:
        return m.value(QStringLiteral("kind"), QStringLiteral("text"));
    case BodyRole: {
        const QString body = m.value(QStringLiteral("body")).toString();
        const QString kind = m.value(QStringLiteral("kind")).toString();
        if (kind == QLatin1String("system")) {
            // A chat that acts in its own name (channels, anonymous admins) is not named: "Picture changed".
            const bool person = !m.value(QStringLiteral("author")).toString().startsWith(QLatin1String("chat:"));
            return MessageText::systemText(body, m.value(QStringLiteral("outgoing")).toBool(),
                                           person ? data(index, AuthorNameRole).toString() : QString());
        }
        if (kind == QLatin1String("unsupported"))
            return MessageText::unsupportedText(body);
        return body;
    }
    case StylesRole:
        return m.value(QStringLiteral("styles"));
    case MentionsRole:
        return m.value(QStringLiteral("mentions"));
    case EditedRole:
        return m.value(QStringLiteral("edited")).toBool();
    case ReplyToRole: {
        QVariantMap r = m.value(QStringLiteral("reply_to")).toMap();
        if (r.isEmpty())
            return {};
        const QString author = r.value(QStringLiteral("author")).toString();
        if (api && !author.isEmpty()) {
            r.insert(QStringLiteral("author_name"), author == api->user() ? api->displayName(author)
                                                                          : api->contactName(author, r.value(QStringLiteral("author_name")).toString()));
        }
        return r;
    }
    case ForwardedFromRole:
        return m.value(QStringLiteral("forwarded_from")).toString();
    case ReactionsRole:
        return m.value(QStringLiteral("reactions")).toList();
    case AttachmentsRole:
        return m.value(QStringLiteral("attachments")).toList();
    case ViewsRole:
        return m.value(QStringLiteral("views")).toInt();
    case SignatureRole:
        return m.value(QStringLiteral("signature")).toString();
    case ErrorRole:
        return m.value(QStringLiteral("error")).toString();
    case UnopenedRole:
        return m.value(QStringLiteral("unopened")).toBool();
    case SelfDestructRole:
        return objectOrNothing(m.value(QStringLiteral("self_destruct")));
    case LinkPreviewRole:
        return objectOrNothing(m.value(QStringLiteral("link_preview")));
    case LocationRole:
        return objectOrNothing(m.value(QStringLiteral("location")));
    case ContactRole:
        return objectOrNothing(m.value(QStringLiteral("contact")));
    case ButtonsRole:
        return m.value(QStringLiteral("buttons")).toList();
    case PollRole:
        return objectOrNothing(m.value(QStringLiteral("poll")));
    case CanSaveRole:
        return m.value(QStringLiteral("can_save"), true).toBool();
    case FirstOfGroupRole: // visually topmost bubble of a run (older neighbour differs)
        return row + 1 >= m_rows.size() || !sameGroup(m_rows.at(row), m_rows.at(row + 1));
    case LastOfGroupRole: // visually lowest bubble of a run (newer neighbour differs)
        return row == 0 || !sameGroup(m_rows.at(row - 1), m_rows.at(row));
    case ShowDayRole:
        if (row + 1 >= m_rows.size())
            return !m_hasOlder;
        return dayOf(m) != dayOf(m_rows.at(row + 1).shown);
    case DayTextRole:
        return api ? api->formatDay(tsOf(m)) : QString();
    case TimeTextRole:
        if (m.value(QStringLiteral("scheduled")).toMap().value(QStringLiteral("when_online")).toBool())
            return i18nc("time of a scheduled message", "when online");
        return api ? api->formatTime(tsOf(m)) : QString();
    case AuthorColorRole:
        return api ? api->avatarColor(m.value(QStringLiteral("author")).toString()) : QColor();
    case MessageRole:
        return get(row);
    }
    return {};
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {IdRole, "messageId"},
        {IdsRole, "messageIds"},
        {AuthorRole, "author"},
        {AuthorNameRole, "authorName"},
        {OutgoingRole, "outgoing"},
        {TimestampRole, "timestamp"},
        {StatusRole, "status"},
        {KindRole, "kind"},
        {BodyRole, "body"},
        {StylesRole, "styles"},
        {MentionsRole, "mentions"},
        {EditedRole, "edited"},
        {ReplyToRole, "replyTo"},
        {ForwardedFromRole, "forwardedFrom"},
        {ReactionsRole, "reactions"},
        {AttachmentsRole, "attachments"},
        {ViewsRole, "views"},
        {SignatureRole, "signature"},
        {ErrorRole, "error"},
        {UnopenedRole, "unopened"},
        {SelfDestructRole, "selfDestruct"},
        {LinkPreviewRole, "linkPreview"},
        {LocationRole, "place"},
        {ContactRole, "sharedContact"},
        {PollRole, "poll"},
        {ButtonsRole, "buttons"},
        {CanSaveRole, "canSave"},
        {FirstOfGroupRole, "firstOfGroup"},
        {LastOfGroupRole, "lastOfGroup"},
        {ShowDayRole, "showDay"},
        {DayTextRole, "dayText"},
        {TimeTextRole, "timeText"},
        {AuthorColorRole, "authorColor"},
        {MessageRole, "message"},
    };
}

void MessageModel::setThread(const QString &thread)
{
    if (thread == m_thread)
        return;
    m_thread = thread;
    m_lastMarked = 0;
    m_group = false;
    m_readOutbox = 0;
    m_locate = 0;
    if (auto *api = TelelingApi::instance(); api && !thread.isEmpty()) {
        const QVariantMap t = api->thread(thread);
        m_group = t.value(QStringLiteral("kind")).toString() == QLatin1String("group");
        m_readOutbox = t.value(QStringLiteral("last_read_outbox_id")).toLongLong();
    }
    Q_EMIT threadChanged();
    reload();
    Q_EMIT typingChanged();
}

void MessageModel::setHasOlder(bool v)
{
    if (v == m_hasOlder)
        return;
    m_hasOlder = v;
    Q_EMIT hasOlderChanged();
    if (!m_rows.isEmpty())
        Q_EMIT dataChanged(index(int(m_rows.size()) - 1), index(int(m_rows.size()) - 1), {ShowDayRole});
}

void MessageModel::reload()
{
    // An answer still on its way belongs to the former rows.
    m_loadId = 0;
    m_replace = false;
    m_loadError.clear();
    m_end = false;
    beginResetModel();
    m_rows.clear();
    m_hasOlder = false;
    endResetModel();
    if (m_scheduled) {
        Q_EMIT hasOlderChanged();
        Q_EMIT countChanged();
        requestScheduled();
        return;
    }
    const int read = m_thread.isEmpty() ? 0 : appendFromMemory();
    m_hasOlder = !m_thread.isEmpty();
    Q_EMIT hasOlderChanged();
    Q_EMIT countChanged();
    Q_EMIT loadingChanged();
    if (m_hasOlder && read < m_pageSize)
        requestHistory(m_rows.isEmpty() ? 0 : m_rows.last().firstId());
}

int MessageModel::appendFromMemory()
{
    auto *api = TelelingApi::instance();
    if (!api || !api->core())
        return 0;
    QJsonObject q{{QStringLiteral("q"), QStringLiteral("messages")}, {QStringLiteral("thread"), m_thread}, {QStringLiteral("limit"), m_pageSize}};
    if (!m_rows.isEmpty())
        q.insert(QStringLiteral("before_id"), m_rows.last().firstId());
    const auto list = api->core()->query(q).toArray();
    // The core returns oldest first; the model holds newest first.
    QList<Row> fresh;
    bool grown = false;
    for (qsizetype i = list.size() - 1; i >= 0; --i) {
        const QVariantMap m = list.at(i).toObject().toVariantMap();
        if (!fresh.isEmpty() && sameAlbum(fresh.last(), m)) {
            fresh.last().parts.prepend(m);
        } else if (fresh.isEmpty() && !m_rows.isEmpty() && sameAlbum(m_rows.last(), m)) {
            // The page before ended inside an album.
            m_rows.last().parts.prepend(m);
            grown = true;
        } else {
            fresh.append(Row{{m}, {}});
        }
    }
    const int last = int(m_rows.size()) - 1;
    if (grown) {
        compose(m_rows.last());
        Q_EMIT dataChanged(index(last), index(last));
    }
    if (!fresh.isEmpty()) {
        for (Row &r : fresh)
            compose(r);
        beginInsertRows({}, last + 1, last + int(fresh.size()));
        m_rows += fresh;
        endInsertRows();
        // The previous oldest row may now get or lose its day separator and group edge.
        if (last >= 0)
            Q_EMIT dataChanged(index(last), index(last), EdgeRoles);
        Q_EMIT countChanged();
    }
    return int(list.size());
}

void MessageModel::requestHistory(qint64 beforeId, qint64 untilId)
{
    auto *api = TelelingApi::instance();
    if (!api || m_loadId > 0)
        return;
    QJsonObject f{{QStringLiteral("thread"), m_thread}, {QStringLiteral("before_id"), beforeId}, {QStringLiteral("limit"), HistoryPage}};
    if (untilId > 0)
        f.insert(QStringLiteral("until_id"), untilId);
    m_loadError.clear();
    m_loadId = api->command(QStringLiteral("history_load"), f);
    Q_EMIT loadingChanged();
}

void MessageModel::onCommandFinished(qint64 id, bool ok, const QString &error, const QVariantMap &data)
{
    if (id != m_loadId || m_loadId <= 0)
        return;
    m_loadId = 0;
    if (m_scheduled) {
        if (ok)
            takeScheduled(data.value(QStringLiteral("messages")).toList());
        else if (auto *api = TelelingApi::instance())
            m_loadError = api->errorText({}, error);
        if (std::exchange(m_again, false) && ok)
            requestScheduled();
        Q_EMIT loadingChanged();
        return;
    }
    if (!ok) {
        // A jump that led nowhere is no reason to stop loading page by page.
        const bool jump = m_locate > 0;
        if (jump)
            finishLocate(-1);
        else if (auto *api = TelelingApi::instance())
            m_loadError = api->errorText({}, error);
        Q_EMIT loadingChanged();
        return;
    }
    if (std::exchange(m_replace, false)) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
    }
    m_end = data.value(QStringLiteral("end")).toBool();
    int read = appendFromMemory();
    while (m_locate > 0) {
        const int row = indexOfId(m_locate);
        // Ids fall towards the end: once past the message it is not there (deleted).
        const bool past = !m_rows.isEmpty() && m_rows.last().firstId() < m_locate;
        if (row >= 0 || past || read == 0)
            finishLocate(row);
        else
            read = appendFromMemory();
    }
    setHasOlder(!(m_end && read < m_pageSize));
    Q_EMIT countChanged();
    Q_EMIT loadingChanged();
}

void MessageModel::requestScheduled()
{
    auto *api = TelelingApi::instance();
    if (!api || m_thread.isEmpty())
        return;
    if (m_loadId > 0) {
        m_again = true;
        return;
    }
    m_loadError.clear();
    m_loadId = api->request(QStringLiteral("scheduled_load"), {{QStringLiteral("thread"), m_thread}});
    api->claim(m_loadId);
    Q_EMIT loadingChanged();
}

void MessageModel::takeScheduled(const QVariantList &messages)
{
    QList<Row> rows;
    for (const QVariant &v : messages) {
        const QVariantMap m = v.toMap();
        if (!rows.isEmpty() && sameAlbum(rows.first(), m))
            rows.first().parts.append(m);
        else
            rows.prepend(Row{{m}, {}});
    }
    bool same = rows.size() == m_rows.size();
    for (qsizetype i = 0; i < rows.size(); ++i) {
        compose(rows[i]);
        same = same && rows.at(i).firstId() == m_rows.at(i).firstId();
    }
    if (same) {
        // Only their content changed (a file arrived): the view stays where it is.
        m_rows = rows;
        if (!m_rows.isEmpty())
            Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1));
        return;
    }
    beginResetModel();
    m_rows = rows;
    endResetModel();
    Q_EMIT countChanged();
}

void MessageModel::loadOlder()
{
    if (!m_hasOlder || m_loadId > 0 || !m_loadError.isEmpty() || m_thread.isEmpty())
        return;
    const int read = appendFromMemory();
    if (m_end) {
        setHasOlder(read >= m_pageSize);
        return;
    }
    if (read < m_pageSize)
        requestHistory(m_rows.isEmpty() ? 0 : m_rows.last().firstId());
}

void MessageModel::retry()
{
    if (m_loadError.isEmpty())
        return;
    m_loadError.clear();
    if (m_scheduled) {
        requestScheduled();
        return;
    }
    requestHistory(m_rows.isEmpty() || m_replace ? 0 : m_rows.last().firstId());
}

QVariantMap MessageModel::get(int row) const
{
    if (row < 0 || row >= m_rows.size())
        return {};
    QVariantMap m = m_rows.at(row).shown;
    const QModelIndex i = index(row);
    m.insert(QStringLiteral("author_name"), data(i, AuthorNameRole));
    m.insert(QStringLiteral("body"), data(i, BodyRole));
    m.insert(QStringLiteral("status"), statusOf(m_rows.at(row)));
    m.insert(QStringLiteral("reply_to"), data(i, ReplyToRole));
    return m;
}

int MessageModel::indexOfId(qint64 id) const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        for (const QVariantMap &p : m_rows.at(i).parts) {
            if (idOf(p) == id)
                return i;
        }
    }
    return -1;
}

int MessageModel::locate(qint64 id)
{
    const int row = indexOfId(id);
    if (row >= 0 || id <= 0)
        return row;
    // The newest loaded page reaches further back: the message is gone. Answer asynchronously all the same.
    if (!m_hasOlder || (!m_rows.isEmpty() && m_rows.last().firstId() < id)) {
        QMetaObject::invokeMethod(this, [this, id] { Q_EMIT located(id, -1); }, Qt::QueuedConnection);
        return -1;
    }
    m_locate = id;
    // A page on its way is dropped in favour of the jump; the core keeps what it loaded.
    m_loadId = 0;
    requestHistory(m_rows.isEmpty() ? 0 : m_rows.last().firstId(), id);
    return -1;
}

void MessageModel::finishLocate(int row)
{
    Q_EMIT located(std::exchange(m_locate, 0), row);
}

QStringList MessageModel::typingNames() const
{
    auto *api = TelelingApi::instance();
    return api ? api->typingNames(m_thread) : QStringList();
}

qint64 MessageModel::newestIncomingId() const
{
    for (const auto &r : m_rows) {
        if (!r.shown.value(QStringLiteral("outgoing")).toBool())
            return r.lastId();
    }
    return 0;
}

void MessageModel::markRead()
{
    auto *api = TelelingApi::instance();
    if (!api || m_thread.isEmpty())
        return;
    const qint64 id = newestIncomingId();
    const QVariantMap t = api->thread(m_thread);
    if (t.value(QStringLiteral("marked_unread")).toBool())
        api->markThreadUnread(m_thread, false);
    if (id <= m_lastMarked)
        return;
    const bool first = m_lastMarked == 0;
    m_lastMarked = id;
    if (first && t.value(QStringLiteral("unread")).toInt() == 0 && t.value(QStringLiteral("unread_mentions")).toInt() == 0)
        return;
    api->markRead(m_thread, id);
}

void MessageModel::touchNeighbours(int row)
{
    if (row - 1 >= 0 && row - 1 < m_rows.size())
        Q_EMIT dataChanged(index(row - 1), index(row - 1), EdgeRoles);
    if (row + 1 < m_rows.size())
        Q_EMIT dataChanged(index(row + 1), index(row + 1), EdgeRoles);
}

void MessageModel::insertMessage(const QVariantMap &m, bool added)
{
    const qint64 id = idOf(m);
    // Insert by id; normally at the bottom of the chat (row 0).
    int row = 0;
    while (row < m_rows.size() && m_rows.at(row).firstId() > id)
        ++row;
    if (row == m_rows.size() && m_hasOlder && !m_rows.isEmpty())
        return; // older than everything loaded; it will come with the next page
    // Next to (row) or inside (row - 1) its album.
    for (const int at : {row, row - 1}) {
        if (at < 0 || at >= m_rows.size() || !sameAlbum(m_rows.at(at), m))
            continue;
        auto &parts = m_rows[at].parts;
        const auto pos = std::find_if(parts.begin(), parts.end(), [id](const QVariantMap &p) { return idOf(p) > id; });
        parts.insert(pos, m);
        compose(m_rows[at]);
        Q_EMIT dataChanged(index(at), index(at));
        Q_EMIT countChanged();
        if (added)
            Q_EMIT messageAdded(m.value(QStringLiteral("outgoing")).toBool());
        return;
    }
    Row r{{m}, {}};
    compose(r);
    beginInsertRows({}, row, row);
    m_rows.insert(row, r);
    endInsertRows();
    touchNeighbours(row);
    Q_EMIT countChanged();
    if (added)
        Q_EMIT messageAdded(m.value(QStringLiteral("outgoing")).toBool());
}

void MessageModel::replaceMessage(qint64 oldId, const QVariantMap &m)
{
    // Should the message have arrived under its new id already, the one that was sent stays.
    if (oldId != idOf(m) && indexOfId(oldId) >= 0 && indexOfId(idOf(m)) >= 0)
        removeMessage(idOf(m));
    const int row = indexOfId(oldId);
    if (row < 0) {
        insertMessage(m, false);
        return;
    }
    // Stays where it is, also in its album: the parts get their final album id one after the other.
    auto &parts = m_rows[row].parts;
    for (QVariantMap &p : parts) {
        if (idOf(p) == oldId)
            p = m;
    }
    std::sort(parts.begin(), parts.end(), [](const QVariantMap &a, const QVariantMap &b) { return idOf(a) < idOf(b); });
    compose(m_rows[row]);
    // Messages that came in while it was being sent have smaller ids, or larger ones: move only if they do.
    int dest = row;
    const qint64 id = m_rows.at(row).firstId();
    while (dest > 0 && m_rows.at(dest - 1).firstId() < id)
        --dest;
    while (dest + 1 < m_rows.size() && m_rows.at(dest + 1).firstId() > id)
        ++dest;
    if (dest != row) {
        beginMoveRows({}, row, row, {}, dest > row ? dest + 1 : dest);
        m_rows.move(row, dest);
        endMoveRows();
        touchNeighbours(row);
        if (row < m_rows.size())
            Q_EMIT dataChanged(index(row), index(row), EdgeRoles);
        touchNeighbours(dest);
    }
    Q_EMIT dataChanged(index(dest), index(dest));
}

void MessageModel::removeMessage(qint64 id)
{
    const int row = indexOfId(id);
    if (row < 0)
        return;
    auto &parts = m_rows[row].parts;
    if (parts.size() > 1) {
        parts.removeIf([id](const QVariantMap &p) { return idOf(p) == id; });
        compose(m_rows[row]);
        Q_EMIT dataChanged(index(row), index(row));
        return;
    }
    beginRemoveRows({}, row, row);
    m_rows.removeAt(row);
    endRemoveRows();
    // Former neighbours are now row-1 and row.
    for (const int r : {row - 1, row}) {
        if (r >= 0 && r < m_rows.size())
            Q_EMIT dataChanged(index(r), index(r), EdgeRoles);
    }
    Q_EMIT countChanged();
}

void MessageModel::onEvent(const QString &type, const QJsonObject &p)
{
    if (m_thread.isEmpty())
        return;
    if (m_scheduled) {
        if (type == QLatin1String("scheduled_changed") && p.value(QStringLiteral("thread")).toString() == m_thread)
            requestScheduled();
        else if (type == QLatin1String("connection") && p.value(QStringLiteral("state")).toString() == QLatin1String("online"))
            retry();
        return;
    }
    if (type == QLatin1String("message_new") || type == QLatin1String("message_updated")) {
        const auto m = p.value(QStringLiteral("message")).toObject().toVariantMap();
        if (m.value(QStringLiteral("thread")).toString() != m_thread)
            return;
        if (indexOfId(idOf(m)) >= 0)
            replaceMessage(idOf(m), m);
        else if (type == QLatin1String("message_new"))
            insertMessage(m, true);
    } else if (type == QLatin1String("connection")) {
        if (p.value(QStringLiteral("state")).toString() == QLatin1String("online"))
            retry();
    } else if (type == QLatin1String("thread_updated")) {
        const auto t = p.value(QStringLiteral("thread")).toObject();
        const qint64 read = t.value(QStringLiteral("last_read_outbox_id")).toInteger();
        if (t.value(QStringLiteral("id")).toString() == m_thread && read > m_readOutbox) {
            m_readOutbox = read;
            if (!m_rows.isEmpty())
                Q_EMIT dataChanged(index(0), index(int(m_rows.size()) - 1), {StatusRole});
        }
    } else if (p.value(QStringLiteral("thread")).toString() != m_thread) {
        return;
    } else if (type == QLatin1String("message_id_changed")) {
        replaceMessage(p.value(QStringLiteral("old_id")).toInteger(), p.value(QStringLiteral("message")).toObject().toVariantMap());
    } else if (type == QLatin1String("message_removed")) {
        for (const auto &id : p.value(QStringLiteral("ids")).toArray())
            removeMessage(id.toInteger());
    } else if (type == QLatin1String("history_reset")) {
        // The rows stay until the core has the newest messages again.
        if (m_locate > 0)
            finishLocate(-1);
        m_loadId = 0;
        m_replace = true;
        m_end = false;
        requestHistory(0);
    } else if (type == QLatin1String("thread_removed")) {
        reload();
    }
}
