// SPDX-License-Identifier: GPL-3.0-or-later
// MessageModel, ThreadListModel and MessageSearchModel against a stand-in core with a server behind a small memory.
#include "MessageModel.h"
#include "MessageSearchModel.h"
#include "TelelingApi.h"
#include "ThreadListModel.h"
#include "bridge/CoreBackend.h"
#include "platform/ContactDirectory.h"
#include "platform/MessageText.h"

#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

using namespace Qt::StringLiterals;

namespace
{
QJsonObject message(qint64 id, const QString &body, bool outgoing = false, const QString &album = {})
{
    return {{u"id"_s, id}, {u"thread"_s, u"7"_s}, {u"author"_s, outgoing ? u"1"_s : u"7"_s}, {u"outgoing"_s, outgoing},
            {u"ts"_s, 1'700'000'000'000 + id * 1000}, {u"status"_s, outgoing ? u"sent"_s : QString()}, {u"kind"_s, u"text"_s},
            {u"body"_s, body}, {u"album"_s, album},
            {u"attachments"_s, album.isEmpty() ? QJsonArray() : QJsonArray{QJsonObject{{u"index"_s, 0}, {u"kind"_s, u"image"_s}}}}};
}

QJsonObject chat(const QString &id, const QString &order, bool archived = false, bool pinned = false)
{
    return {{u"id"_s, id}, {u"kind"_s, u"contact"_s}, {u"title"_s, QString(u"Chat "_s + id)}, {u"order"_s, order}, {u"last_ts"_s, 1000},
            {u"archived"_s, archived}, {u"listed"_s, true}, {u"pinned"_s, pinned}};
}

// Keeps the newest messages in memory; history_load moves older ones there from the server.
class FakeCore : public CoreBackend
{
    Q_OBJECT
public:
    QList<QJsonObject> server; // ascending
    int memory = 0; // how many of the newest are in memory
    QList<QJsonObject> threads;
    QList<QJsonObject> remoteThreads;
    bool offline = false;
    QStringList log;
    QList<QJsonObject> commands;

    void send(const QJsonObject &e) { deliver(e); }

protected:
    qint64 sendCommand(const QJsonObject &c) override
    {
        const qint64 id = ++m_id;
        commands << c;
        log << c.value(u"cmd").toString();
        QTimer::singleShot(0, this, [this, id, c] { answer(id, c); });
        return id;
    }
    QJsonValue runQuery(const QJsonObject &q) override
    {
        const QString what = q.value(u"q").toString();
        if (what == u"account")
            return QJsonObject{{u"state"_s, u"registered"_s}, {u"user"_s, u"1"_s}};
        if (what == u"threads") {
            QJsonArray a;
            for (const auto &t : threads) {
                if (!q.contains(u"archived") || q.value(u"archived").toBool() == t.value(u"archived").toBool())
                    a.append(t);
            }
            return a;
        }
        if (what == u"thread")
            return QJsonObject{{u"id"_s, u"7"_s}, {u"kind"_s, u"contact"_s}, {u"last_read_outbox_id"_s, 0}, {u"unread"_s, 3}};
        if (what == u"messages") {
            const qint64 before = q.value(u"before_id").toInteger();
            QList<QJsonObject> hit;
            for (qsizetype i = qMax<qsizetype>(0, server.size() - memory); i < server.size(); ++i) {
                if (before == 0 || server.at(i).value(u"id").toInteger() < before)
                    hit << server.at(i);
            }
            QJsonArray a;
            for (const auto &m : hit.last(qMin<qsizetype>(hit.size(), q.value(u"limit").toInt(40))))
                a.append(m);
            return a;
        }
        return {};
    }
    bool stopCore() override { return true; }

private:
    void answer(qint64 id, const QJsonObject &c)
    {
        const QString cmd = c.value(u"cmd").toString();
        QJsonObject data;
        QString error;
        if (offline) {
            error = u"offline"_s;
        } else if (cmd == u"history_load") {
            const qint64 until = c.value(u"until_id").toInteger();
            const int had = memory;
            do {
                memory = qMin(int(server.size()), memory + c.value(u"limit").toInt());
            } while (until > 0 && memory < server.size() && server.at(server.size() - memory).value(u"id").toInteger() > until);
            data = {{u"count"_s, memory - had}, {u"end"_s, memory == server.size()}};
        } else if (cmd == u"threads_load") {
            const bool archived = c.value(u"archived").toBool();
            for (const auto &t : std::as_const(remoteThreads)) {
                if (t.value(u"archived").toBool() == archived) {
                    threads << t;
                    deliver({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, t}});
                }
            }
            data = {{u"end"_s, true}};
        } else if (cmd == u"search") {
            data = {{u"messages"_s, QJsonArray{message(3, u"Meeting point at nine"_s)}},
                    {u"threads"_s, QJsonArray{chat(u"99"_s, u"0"_s)}},
                    {u"next"_s, c.value(u"from").toString().isEmpty() ? u"more"_s : QString()}};
        }
        deliver({{u"ev"_s, u"result"_s}, {u"id"_s, id}, {u"cmd"_s, cmd}, {u"ok"_s, error.isEmpty()}, {u"error"_s, error}, {u"data"_s, data}});
    }
    qint64 m_id = 0;
};
}

class TestHistory : public QObject
{
    Q_OBJECT
    FakeCore *m_core = nullptr;
    ContactDirectory *m_contacts = nullptr;
    TelelingApi *m_api = nullptr;

    static QVariant at(const QAbstractItemModel &m, int row, int role) { return m.data(m.index(row, 0), role); }
    void fill(int count)
    {
        for (int i = 1; i <= count; ++i)
            m_core->server << message(i * 10, QString::number(i));
    }

private Q_SLOTS:
    void init()
    {
        m_core = new FakeCore;
        m_contacts = new ContactDirectory(m_core);
        m_api = new TelelingApi(m_core, m_contacts);
    }
    void cleanup()
    {
        delete m_api;
        delete m_contacts;
        delete m_core;
    }

    void loadsOlderFromMemoryThenServer()
    {
        fill(250);
        m_core->memory = 60;
        MessageModel m;
        QAbstractItemModelTester tester(&m);
        m.setThread(u"7"_s);
        QCOMPARE(m.count(), 40);
        QVERIFY(!m.loading());
        QCOMPARE(m.get(0).value(u"id"_s).toLongLong(), 2500);
        m.loadOlder(); // the rest of the memory, and more from the server
        QCOMPARE(m.count(), 60);
        QVERIFY(m.loading());
        QTRY_VERIFY(!m.loading());
        QCOMPARE(m.count(), 100);
        for (int i = 0; i < 10 && m.hasOlder(); ++i) {
            m.loadOlder();
            QTRY_VERIFY(!m.loading());
        }
        QCOMPARE(m.count(), 250);
        QVERIFY(!m.hasOlder());
        for (int i = 1; i < m.count(); ++i)
            QVERIFY(m.get(i).value(u"id"_s).toLongLong() < m.get(i - 1).value(u"id"_s).toLongLong());
        const auto before = m_core->log.count(u"history_load"_s);
        m.loadOlder();
        QCOMPARE(m_core->log.count(u"history_load"_s), before);
    }

    void emptyMemoryAndEmptyChat()
    {
        fill(5);
        MessageModel m;
        m.setThread(u"7"_s);
        QCOMPARE(m.count(), 0);
        QVERIFY(m.loading());
        QTRY_COMPARE(m.count(), 5);
        QVERIFY(!m.hasOlder());
        m_core->server.clear();
        m_core->memory = 0;
        MessageModel empty;
        empty.setThread(u"7"_s);
        QTRY_VERIFY(!empty.loading());
        QVERIFY(!empty.hasOlder());
        QCOMPARE(empty.count(), 0);
    }

    void failedLoadWaitsForConnection()
    {
        fill(80);
        m_core->memory = 10;
        m_core->offline = true;
        MessageModel m;
        m.setThread(u"7"_s);
        QTRY_VERIFY(!m.loadError().isEmpty());
        const auto sent = m_core->log.count(u"history_load"_s);
        m.loadOlder(); // no storm of commands while the view stands at the top
        QCOMPARE(m_core->log.count(u"history_load"_s), sent);
        m_core->offline = false;
        m_core->send({{u"ev"_s, u"connection"_s}, {u"state"_s, u"online"_s}});
        QTRY_COMPARE(m.count(), 50);
        QVERIFY(m.loadError().isEmpty());
    }

    void sentMessageKeepsItsPlace()
    {
        fill(3);
        m_core->memory = 3;
        MessageModel m;
        QAbstractItemModelTester tester(&m);
        m.setThread(u"7"_s);
        QTRY_VERIFY(!m.loading());
        QJsonObject pending = message(1000, u"Hello"_s, true);
        pending[u"status"_s] = u"pending"_s;
        m_core->send({{u"ev"_s, u"message_new"_s}, {u"message"_s, pending}});
        QCOMPARE(m.count(), 4);
        QSignalSpy moved(&m, &QAbstractItemModel::rowsMoved);
        QSignalSpy inserted(&m, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&m, &QAbstractItemModel::rowsRemoved);
        m_core->send({{u"ev"_s, u"message_id_changed"_s}, {u"thread"_s, u"7"_s}, {u"old_id"_s, 1000}, {u"message"_s, message(40, u"Hello"_s, true)}});
        QCOMPARE(m.count(), 4);
        QCOMPARE(m.indexOfId(40), 0);
        QCOMPARE(m.indexOfId(1000), -1);
        QCOMPARE(moved.count() + inserted.count() + removed.count(), 0);
        QCOMPARE(at(m, 0, MessageModel::StatusRole).toString(), u"sent"_s);
        // Read by the other side: comes with the thread.
        m_core->send({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, QJsonObject{{u"id"_s, u"7"_s}, {u"last_read_outbox_id"_s, 40}}}});
        QCOMPARE(at(m, 0, MessageModel::StatusRole).toString(), u"read"_s);
    }

    void sentMessageMovesBehindOneThatOvertookIt()
    {
        fill(2);
        m_core->memory = 2;
        MessageModel m;
        QAbstractItemModelTester tester(&m);
        m.setThread(u"7"_s);
        QTRY_VERIFY(!m.loading());
        m_core->send({{u"ev"_s, u"message_new"_s}, {u"message"_s, message(25, u"waiting"_s, true)}});
        m_core->send({{u"ev"_s, u"message_new"_s}, {u"message"_s, message(30, u"new"_s)}});
        QCOMPARE(m.indexOfId(25), 1);
        m_core->send({{u"ev"_s, u"message_id_changed"_s}, {u"thread"_s, u"7"_s}, {u"old_id"_s, 25}, {u"message"_s, message(35, u"waiting"_s, true)}});
        QCOMPARE(m.indexOfId(35), 0);
        QCOMPARE(m.indexOfId(30), 1);
        QCOMPARE(m.count(), 4);
    }

    void albumsShareARow()
    {
        fill(2);
        m_core->server << message(30, QString(), false, u"a"_s) << message(31, u"Three pictures"_s, false, u"a"_s) << message(32, QString(), false, u"a"_s)
                       << message(40, u"after that"_s);
        m_core->memory = 6;
        MessageModel m;
        QAbstractItemModelTester tester(&m);
        m.setThread(u"7"_s);
        QTRY_VERIFY(!m.loading());
        QCOMPARE(m.count(), 4);
        QCOMPARE(at(m, 1, MessageModel::BodyRole).toString(), u"Three pictures"_s);
        QCOMPARE(at(m, 1, MessageModel::IdRole).toLongLong(), 31);
        QCOMPARE(at(m, 1, MessageModel::IdsRole).toList().size(), 3);
        const QVariantList atts = at(m, 1, MessageModel::AttachmentsRole).toList();
        QCOMPARE(atts.size(), 3);
        QCOMPARE(atts.at(2).toMap().value(u"message_id"_s).toLongLong(), 32);
        // One part goes, then the rest.
        m_core->send({{u"ev"_s, u"message_removed"_s}, {u"thread"_s, u"7"_s}, {u"ids"_s, QJsonArray{30}}});
        QCOMPARE(m.count(), 4);
        QCOMPARE(at(m, 1, MessageModel::AttachmentsRole).toList().size(), 2);
        m_core->send({{u"ev"_s, u"message_removed"_s}, {u"thread"_s, u"7"_s}, {u"ids"_s, QJsonArray{31, 32}}});
        QCOMPARE(m.count(), 3);
        // An own album: parts arrive one by one and get their ids and album one by one.
        for (int i = 0; i < 3; ++i)
            m_core->send({{u"ev"_s, u"message_new"_s}, {u"message"_s, message(100 + i, QString(), true, u"tmp"_s)}});
        QCOMPARE(m.count(), 4);
        for (int i = 0; i < 3; ++i) {
            m_core->send({{u"ev"_s, u"message_id_changed"_s}, {u"thread"_s, u"7"_s}, {u"old_id"_s, 100 + i}, {u"message"_s, message(50 + i, QString(), true, u"b"_s)}});
            QCOMPARE(m.count(), 4);
        }
        QCOMPARE(at(m, 0, MessageModel::IdsRole).toList().size(), 3);
    }

    void albumAcrossPages()
    {
        for (int i = 1; i <= 100; ++i)
            m_core->server << message(i, QString::number(i), false, i > 55 && i <= 65 ? u"a"_s : QString());
        m_core->memory = 100;
        MessageModel m;
        QAbstractItemModelTester tester(&m);
        m.setThread(u"7"_s);
        m.loadOlder();
        QTRY_VERIFY(!m.loading());
        QCOMPARE(at(m, m.indexOfId(60), MessageModel::IdsRole).toList().size(), 10);
    }

    void locatesOldMessages()
    {
        fill(600);
        m_core->memory = 50;
        MessageModel m;
        QSignalSpy located(&m, &MessageModel::located);
        m.setThread(u"7"_s);
        QCOMPARE(m.locate(6000), 0);
        QCOMPARE(m.locate(500), -1);
        QTRY_COMPARE(located.count(), 1);
        const int row = located.first().at(1).toInt();
        QCOMPARE(m.get(row).value(u"id"_s).toLongLong(), 500);
        QCOMPARE(m_core->log.count(u"history_load"_s), 1);
        // Deleted: a hole in the ids
        located.clear();
        QCOMPARE(m.locate(505), -1);
        QTRY_COMPARE(located.count(), 1);
        QCOMPARE(located.first().at(1).toInt(), -1);
        // No connection
        located.clear();
        m_core->offline = true;
        QCOMPARE(m.locate(1), -1);
        QTRY_COMPARE(located.count(), 1);
        QCOMPARE(located.first().at(1).toInt(), -1);
        QVERIFY(m.loadError().isEmpty());
    }

    void historyReset()
    {
        fill(100);
        m_core->memory = 100;
        MessageModel m;
        m.setThread(u"7"_s);
        m_core->memory = 0;
        m_core->server << message(2000, u"after the gap"_s);
        m_core->send({{u"ev"_s, u"history_reset"_s}, {u"thread"_s, u"7"_s}});
        QCOMPARE(m.count(), 40); // nothing flashes away
        QTRY_COMPARE(m.indexOfId(2000), 0);
        QCOMPARE(m.count(), 40);
    }

    void chatListFollowsOrder()
    {
        m_core->threads = {chat(u"2"_s, u"00000000000000000500"_s), chat(u"3"_s, u"00000000000000000900"_s)};
        m_core->remoteThreads = {chat(u"4"_s, u"00000000000000000100"_s), chat(u"5"_s, u"00000000000000000700"_s, true)};
        ThreadListModel m;
        QAbstractItemModelTester tester(&m);
        QTRY_COMPARE(m.count(), 3);
        QTRY_COMPARE(m.otherCount(), 1);
        QVERIFY(!m.hasMore());
        QCOMPARE(m.indexOf(u"3"_s), 0);
        QCOMPARE(m.indexOf(u"4"_s), 2);
        // Pinned: the core puts it on top through the order.
        m_core->send({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, chat(u"4"_s, u"09000000000000000000"_s, false, true)}});
        QCOMPARE(m.indexOf(u"4"_s), 0);
        QVERIFY(at(m, 0, ThreadListModel::PinnedRole).toBool());
        QJsonObject gone = chat(u"2"_s, u"0"_s);
        gone[u"listed"_s] = false;
        m_core->send({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, gone}});
        QCOMPARE(m.indexOf(u"2"_s), -1);
        m.setArchived(true);
        QCOMPARE(m.indexOf(u"5"_s), 0);
    }

    void searchPages()
    {
        MessageSearchModel m;
        m.setFilterText(u"meet"_s);
        QTRY_COMPARE(m.count(), 1);
        QCOMPARE(m.threads().size(), 1);
        QVERIFY(m.canFetchMore({}));
        m.fetchMore({});
        QTRY_COMPARE(m.count(), 2);
        QVERIFY(!m.canFetchMore({}));
        m.setFilterText(u"t"_s);
        QTRY_COMPARE(m.count(), 0);
    }

    void activeThreadOpensAndCloses()
    {
        m_api->setActiveThread(u"7"_s);
        m_api->setActiveThread(u"8"_s);
        m_api->setActiveThread({});
        QStringList seen;
        for (const auto &c : std::as_const(m_core->commands)) {
            if (c.value(u"cmd").toString().startsWith(u"thread_"))
                seen << c.value(u"cmd").toString() + u' ' + c.value(u"thread").toString();
        }
        QCOMPARE(seen, (QStringList{u"thread_open 7"_s, u"thread_close 7"_s, u"thread_open 8"_s, u"thread_close 8"_s}));
    }

    // Pictures are asked for in one command per page, once per person.
    void picturesOnRequest()
    {
        m_core->commands.clear();
        for (const QString &key : {u"11"_s, u"12"_s, u"-1005"_s, u"11"_s, u"p:+491701"_s, QString()})
            m_api->wantAvatar(key);
        QTRY_COMPARE(m_core->commands.size(), 1);
        QCOMPARE(m_core->commands.constFirst().value(u"cmd").toString(), u"avatar_load"_s);
        QCOMPARE(m_core->commands.constFirst().value(u"ids").toArray(), (QJsonArray{u"11"_s, u"12"_s, u"chat:-1005"_s}));
        m_api->wantAvatar(u"12"_s);
        QTest::qWait(200);
        QCOMPARE(m_core->commands.size(), 1);
    }

    void errorTexts()
    {
        QCOMPARE(m_api->errorText({}, u"wrong_code"_s), u"the code is wrong"_s);
        QVERIFY(m_api->errorText({}, u"rate_limited:125"_s).contains(u"3 minutes"_s));
        QVERIFY(m_api->errorText(u"send"_s, u"telegram:400 PEER_FLOOD"_s).contains(u"PEER_FLOOD"_s));
        QVERIFY(m_api->isTelegramLink(u"https://t.me/tuxling"_s));
        QVERIFY(m_api->isTelegramLink(u"tg://resolve?domain=x"_s));
        QVERIFY(!m_api->isTelegramLink(u"https://nott.me/x"_s));
    }

    void systemTexts()
    {
        QCOMPARE(MessageText::systemText(u"group_title:A: B"_s, false, u"Mia"_s), u"Mia changed the name to “A: B”"_s);
        QCOMPARE(MessageText::systemText(u"group_avatar"_s, false, {}), u"Picture changed"_s);
        QCOMPARE(MessageText::systemText(u"topic_created:Help"_s, false, u"Mia"_s), u"Mia created the topic"_s);
        QCOMPARE(MessageText::systemText(u"topic_edited:Off-topic: music"_s, false, {}), u"New name of the topic: “Off-topic: music”"_s);
        QCOMPARE(MessageText::systemText(u"topic_edited:"_s, false, {}), u"The topic has a new icon"_s);
        for (const auto &code : {u"topic_closed"_s, u"topic_reopened"_s, u"topic_hidden"_s, u"topic_shown"_s})
            QVERIFY(MessageText::systemText(code, false, {}) != MessageText::systemText(u"weird"_s, false, {}));
        QCOMPARE(MessageText::systemText(u"weird"_s, false, {}), u"Service message"_s);
        QCOMPARE(MessageText::snippet({}, u"voice"_s), u"🎤 Voice message"_s);
        QCOMPARE(MessageText::snippet(u"Am\nSee"_s, u"image"_s), u"📷 Am See"_s);
    }
};

QTEST_MAIN(TestHistory)
#include "tst_history.moc"
