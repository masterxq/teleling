// SPDX-License-Identifier: GPL-3.0-or-later
// Forums on the real QML: the topics of a group in the place of the chat list, a topic as a chat, the way back,
// forwarding into a topic, topics that go away, and groups with hundreds of topics. The demo has a small forum; this
// test records the commands and adds what the demo does not have: many topics, errors, other rights.
#include "MessageSearchModel.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "TopicListModel.h"
#include "app/UiSettings.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"
#include "platform/AddressBook.h"
#include "platform/ContactDirectory.h"
#include "platform/Settings.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointer>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTest>

#include <algorithm>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

using namespace Qt::StringLiterals;

namespace
{
class ForumCore : public CoreBackend
{
    Q_OBJECT
public:
    explicit ForumCore(CoreBackend *inner, QObject *parent)
        : CoreBackend(parent)
        , m_inner(inner)
    {
        connect(inner, &CoreBackend::event, this, [this](const QString &type, const QJsonObject &payload) {
            QJsonObject e = payload;
            if (type == u"result"_s) {
                const auto it = m_ids.constFind(e.value(u"id"_s).toInteger());
                if (it == m_ids.constEnd())
                    return;
                e.insert(u"id"_s, *it);
                m_ids.erase(it);
            } else if (type == u"thread_updated"_s) {
                e.insert(u"thread"_s, changed(e.value(u"thread"_s).toObject()));
            } else if (type == u"notify"_s) {
                notified << e;
            }
            deliver(e);
        });
    }

    // The group with made-up topics besides its own, and how many there are; they come with topics_load.
    QString forum;
    int many = 0;
    // By command: the error it fails with.
    QHash<QString, QString> errors;
    // By thread: fields with other values.
    QHash<QString, QJsonObject> overrides;
    QList<QJsonObject> commands;
    QList<QJsonObject> notified;

    QJsonObject thread(const QString &id) { return query({{u"q"_s, u"thread"_s}, {u"thread"_s, id}}).toObject(); }
    void updated(const QString &id) { deliver({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, thread(id)}}); }
    void removed(const QString &id) { deliver({{u"ev"_s, u"thread_removed"_s}, {u"thread"_s, id}}); }
    // A message in a made-up topic.
    void touchTopic(int n, qint64 ts)
    {
        QJsonObject t = made(n);
        t.insert(u"last_ts"_s, ts);
        t.insert(u"order"_s, u"9%1"_s.arg(ts, 19, 10, QLatin1Char('0')));
        deliver({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, t}});
    }
    QString madeId(int n) const { return forum + u":%1"_s.arg(900000 + n); }
    int shown() const { return m_shown; }
    void reset()
    {
        errors.clear();
        overrides.clear();
        many = 0;
        m_shown = 0;
        commands.clear();
        notified.clear();
    }
    QList<QJsonObject> all(const QString &cmd) const
    {
        QList<QJsonObject> out;
        std::copy_if(commands.cbegin(), commands.cend(), std::back_inserter(out), [&](const QJsonObject &c) { return c.value(u"cmd"_s) == cmd; });
        return out;
    }

protected:
    qint64 sendCommand(const QJsonObject &c) override
    {
        const qint64 id = ++m_id;
        const QString cmd = c.value(u"cmd"_s).toString();
        commands << c;
        if (errors.contains(cmd)) {
            failLater(id, cmd, errors.value(cmd));
        } else if (many > 0 && cmd == u"topics_load"_s && c.value(u"thread"_s) == forum) {
            const int from = c.value(u"restart"_s).toBool() ? 0 : m_shown;
            const int count = std::min(c.value(u"limit"_s).toInt(), many - from);
            QTimer::singleShot(50, this, [this, id, from, count] {
                m_shown = std::max(m_shown, from + count);
                for (int i = from; i < from + count; ++i)
                    deliver({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, made(i)}});
                deliver({{u"ev"_s, u"result"_s}, {u"id"_s, id}, {u"cmd"_s, u"topics_load"_s}, {u"ok"_s, true}, {u"error"_s, QString()},
                         {u"data"_s, QJsonObject{{u"count"_s, count}, {u"end"_s, m_shown >= many}}}});
            });
        } else if (c.value(u"thread"_s).toString().startsWith(forum + u":900"_s)) {
            QTimer::singleShot(0, this, [this, id, cmd] {
                deliver({{u"ev"_s, u"result"_s}, {u"id"_s, id}, {u"cmd"_s, cmd}, {u"ok"_s, true}, {u"error"_s, QString()}, {u"data"_s, QJsonObject{{u"end"_s, true}}}});
            });
        } else {
            m_ids.insert(m_inner->command(c), id);
        }
        return id;
    }
    QJsonValue runQuery(const QJsonObject &q) override
    {
        const QString id = q.value(u"thread"_s).toString();
        const QString what = q.value(u"q"_s).toString();
        const QString start = forum + u":900"_s;
        if (what == u"thread"_s && !forum.isEmpty() && id.startsWith(start))
            return made(id.mid(forum.size() + 1).toInt() - 900000);
        const QJsonValue out = m_inner->query(q);
        if (what == u"thread"_s)
            return changed(out.toObject());
        if (what == u"topics"_s) {
            QJsonArray topics;
            for (const auto &t : out.toArray())
                topics.append(changed(t.toObject()));
            for (int i = 0; id == forum && i < m_shown; ++i)
                topics.append(made(i));
            return topics;
        }
        return out;
    }
    bool stopCore() override { return true; }

private:
    QJsonObject changed(QJsonObject t) const
    {
        const QJsonObject other = overrides.value(t.value(u"id"_s).toString());
        for (auto it = other.begin(); it != other.end(); ++it)
            t.insert(it.key(), it.value());
        return t;
    }
    QJsonObject made(int n) const
    {
        const qint64 ts = 1'700'000'000'000 - n * 60'000;
        return {{u"id"_s, madeId(n)}, {u"kind"_s, u"group"_s}, {u"title"_s, u"Topic %1"_s.arg(n)}, {u"parent"_s, forum}, {u"joined"_s, true},
                {u"can_send"_s, true}, {u"listed"_s, false}, {u"last_ts"_s, ts}, {u"last_snippet"_s, u"Message %1"_s.arg(n)}, {u"last_kind"_s, u"text"_s},
                {u"order"_s, u"%1"_s.arg(ts, 20, 10, QLatin1Char('0'))}, {u"unread"_s, n % 7}, {u"last_id"_s, n + 1},
                {u"topic"_s, QJsonObject{{u"color"_s, u"#6fb9f0"_s}, {u"emoji"_s, QString()}, {u"general"_s, false}, {u"closed"_s, false}, {u"hidden"_s, false}}}};
    }

    CoreBackend *m_inner;
    QHash<qint64, qint64> m_ids;
    int m_shown = 0;
    qint64 m_id = 0;
};
}

class TestForum : public QObject
{
    Q_OBJECT

    DemoSession *session = nullptr;
    ForumCore *core = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    QPointingDevice *touch = nullptr;
    QString forum;

    TelelingApi *api() const { return TelelingModels::api(); }

    static void collect(QQuickItem *item, const QString &name, QList<QQuickItem *> &out)
    {
        if (!item || !item->isVisible())
            return;
        if (item->objectName() == name)
            out << item;
        for (QQuickItem *child : item->childItems())
            collect(child, name, out);
    }
    static QList<QQuickItem *> items(QQuickItem *below, const char *name)
    {
        QList<QQuickItem *> out;
        collect(below, QString::fromLatin1(name), out);
        return out;
    }
    QQuickItem *item(const char *name) const
    {
        const auto all = items(window->contentItem(), name);
        return all.isEmpty() ? nullptr : all.constLast();
    }
    QString text(const char *name) const { return item(name) ? item(name)->property("text").toString() : QString(); }
    QObject *object(const char *property) const { return window->property(property).value<QObject *>(); }
    QObject *page() const { return object("chatPage"); }
    QObject *list() const { return object("chatListPage"); }
    QString shownForum() const { return window->property("shownForum").toString(); }
    QObject *layers() const { return object("pageStack")->property("layers").value<QObject *>(); }
    bool modalShown() const
    {
        const auto all = window->findChildren<QObject *>();
        return std::any_of(all.cbegin(), all.cend(), [](QObject *o) {
            return o->inherits("QQuickPopup") && o->property("modal").toBool() && o->property("visible").toBool();
        });
    }
    void rest()
    {
        QTRY_VERIFY(!object("pageStack")->property("columnView").value<QObject *>()->property("moving").toBool());
        QTRY_VERIFY(!layers()->property("busy").toBool());
        QTRY_VERIFY(!modalShown());
    }
    TopicListModel *topics() const { return list()->property("topics").value<TopicListModel *>(); }
    static QString title(const TopicListModel *m, int row) { return m->index(row).data(TopicListModel::TitleRole).toString(); }
    QString topic(const QString &name) const
    {
        const auto all = core->query({{u"q"_s, u"topics"_s}, {u"thread"_s, forum}}).toArray();
        for (const auto &t : all) {
            if (t.toObject().value(u"title"_s) == name)
                return t.toObject().value(u"id"_s).toString();
        }
        return {};
    }
    int unread(const QString &id) const { return core->thread(id).value(u"unread"_s).toInt(); }
    // The row of a list with this name, once it rests.
    QQuickItem *row(const QString &title, const char *name = "topicRow") const
    {
        QPointer<QQuickItem> last;
        QPointF at;
        for (int same = 0, tries = 0; tries < 100; ++tries) {
            QQuickItem *found = nullptr;
            for (QQuickItem *i : items(window->contentItem(), name)) {
                if (i->property("title").toString() == title && i->height() > 0)
                    found = i;
            }
            const QPointF now = found ? found->mapToScene(QPointF()) : QPointF();
            same = found && found == last && now == at && !modalShown() ? same + 1 : 0;
            if (same >= 4)
                return found;
            last = found;
            at = now;
            QTest::qWait(60);
        }
        return nullptr;
    }
    void tap(QQuickItem *target)
    {
        QVERIFY(target);
        const QPointF center = target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
        QVERIFY2(QRectF(QPointF(), QSizeF(window->size())).contains(center), "on screen");
        QTest::touchEvent(window, touch).press(0, center.toPoint(), window);
        QTest::qWait(60);
        QTest::touchEvent(window, touch).release(0, center.toPoint(), window);
    }
    void open(const QString &id)
    {
        QVERIFY(QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, id)));
        QTRY_COMPARE(api()->activeThread(), id);
        rest();
    }
    // The system-wide back of the page in front.
    void back(QObject *owner, const char *name)
    {
        auto *handler = owner->findChild<QObject *>(QString::fromLatin1(name));
        QVERIFY(handler);
        QTRY_VERIFY(handler->property("active").toBool());
        QMetaObject::invokeMethod(handler, "triggered");
        rest();
    }
    // The back button or key in a chat, which Kirigami handles.
    void leaveChat()
    {
        QVERIFY(QMetaObject::invokeMethod(object("pageStack"), "goBack", Q_ARG(QVariant, QVariant())));
        rest();
    }
    // The texts of the menu of a topic.
    QStringList menu(int row)
    {
        QMetaObject::invokeMethod(list(), "previewTopicMenu", Q_ARG(QVariant, row));
        QStringList out;
        for (QObject *o : window->findChildren<QObject *>(u"topicSheet"_s)) {
            QQmlListReference actions(o, "actions");
            for (int i = 0; i < actions.count(); ++i) {
                if (actions.at(i)->property("visible").toBool())
                    out << actions.at(i)->property("text").toString();
            }
            QMetaObject::invokeMethod(o, "close");
        }
        return out;
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(u"org.kde.breeze"_s);
        QCoreApplication::setOrganizationName(u"teleling-test"_s);
        QCoreApplication::setApplicationName(u"tst_forum"_s);
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        touch = QTest::createTouchDevice();

        session = new DemoSession(DemoSession::Options(), this);
        core = new ForumCore(session->core(), this);
        auto *book = new AddressBook(this);
        book->setSourceModel(session->phoneBook());
        auto *contacts = new ContactDirectory(core, book, this);
        contacts->followSettings(session->settings());
        TelelingModels::initialize(core, contacts);
        api()->setSettings(new UiSettings(session->settings(), this));
        api()->setUiSettingsLocation(QUrl::fromLocalFile(session->filePath(u"ui.conf"_s)));
        core->command({{u"cmd"_s, u"connect"_s}, {u"mode"_s, u"persistent"_s}});
        QTRY_VERIFY(api()->registered());
        QTRY_COMPARE(api()->connectionState(), u"online"_s);

        engine = new QQmlApplicationEngine(this);
        KLocalization::setupLocalizedContext(engine);
        engine->loadFromModule("org.teleling.ui", "Main");
        QVERIFY(!engine->rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst());
        QVERIFY(window);
        window->resize(415, 920);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QTRY_VERIFY(api()->windowActive());

        // Not on the first page of the chat list
        for (int i = 0; i < 10 && forum.isEmpty(); ++i) {
            core->command({{u"cmd"_s, u"threads_load"_s}, {u"limit"_s, 50}});
            QTest::qWait(500);
            forum = session->threadByTitle(u"Tuxling Forum"_s);
        }
        QVERIFY(!forum.isEmpty());
        core->forum = forum;
    }
    void init()
    {
        if (layers()->property("depth").toInt() > 1)
            QMetaObject::invokeMethod(layers(), "clear");
        rest();
        window->resize(415, 920);
        QMetaObject::invokeMethod(window, "closeThread");
        QMetaObject::invokeMethod(window, "closeForum");
        rest();
        QCOMPARE(api()->activeThread(), QString());
        core->reset();
    }

    // Tapping the group in the chat list leads to its topics: pinned first, then by time.
    void topicsOfAForum()
    {
        open(forum);
        QVERIFY(!page());
        QCOMPARE(shownForum(), forum);
        QTRY_COMPARE(topics()->rowCount(), 5);
        QTRY_VERIFY(!topics()->loading());
        QStringList names;
        for (int i = 0; i < 5; ++i)
            names << title(topics(), i);
        QCOMPARE(names, (QStringList{u"Announcements"_s, u"Help"_s, u"General"_s, u"Off-topic"_s, u"Hardware"_s}));
        QCOMPARE(items(row(u"Announcements"_s), "closedMark").size(), 1);
        QVERIFY(items(row(u"Help"_s), "closedMark").isEmpty());
        QCOMPARE(row(u"Help"_s)->property("unread").toInt(), 2);
        QCOMPARE(row(u"Help"_s)->property("unreadMentions").toInt(), 1);
        QVERIFY(row(u"Off-topic"_s)->property("muted").toBool());
        QCOMPARE(text("forumTitle"), u"Tuxling Forum"_s);
        QVERIFY(!item("listSearchButton"));
        // The chats are still below.
        QMetaObject::invokeMethod(window, "closeForum");
        QTRY_VERIFY(item("listSearchButton"));
    }

    // Looking at the topics reads nothing, and messages in topics that are not open are notified.
    void nothingReadByLooking()
    {
        open(forum);
        QTRY_VERIFY(!topics()->loading());
        const QString help = topic(u"Help"_s);
        const QString hardware = topic(u"Hardware"_s);
        const int before = unread(help);
        const int group = unread(forum);
        // The group counts topics, not messages.
        QVERIFY(before > 1 && group == 1);
        QCOMPARE(core->all(u"thread_open"_s).size(), 1);
        QCOMPARE(core->all(u"thread_open"_s).first().value(u"thread"_s).toString(), forum);
        QTest::qWait(1500);
        QVERIFY(core->all(u"mark_read"_s).isEmpty());
        QCOMPARE(unread(help), before);
        QCOMPARE(unread(forum), group);

        // A message while the topics are on screen
        session->incoming(help, u"Anybody?"_s);
        QTRY_COMPARE(unread(help), before + 1);
        QTRY_COMPARE(core->notified.size(), 1);
        QCOMPARE(core->notified.first().value(u"thread"_s).toString(), help);
        QCOMPARE(core->notified.first().value(u"topic"_s).toString(), u"Help"_s);
        QCOMPARE(row(u"Help"_s)->property("unread").toInt(), before + 1);

        // The same with another topic open, which is the only one that is read
        open(hardware);
        QTest::qWait(1500);
        session->incoming(help, u"Hello?"_s);
        QTRY_COMPARE(unread(help), before + 2);
        QTRY_COMPARE(core->notified.size(), 2);
        QCOMPARE(core->notified.last().value(u"thread"_s).toString(), help);
        QTest::qWait(1500);
        QCOMPARE(unread(help), before + 2);
        for (const auto &c : core->all(u"mark_read"_s))
            QCOMPARE(c.value(u"thread"_s).toString(), hardware);
    }

    // Something unread that nobody can count: a dot in both lists; opening the topic reads it, opening the list does not.
    void unreadWithoutNumber()
    {
        open(forum);
        QTRY_VERIFY(!topic(u"Off-topic"_s).isEmpty());
        const QString fun = topic(u"Off-topic"_s);
        core->overrides.insert(fun, {{u"marked_unread"_s, true}, {u"unread"_s, 0}});
        core->updated(fun);
        QTRY_VERIFY(core->thread(fun).value(u"marked_unread"_s).toBool());
        QCOMPARE(unread(fun), 0);
        const auto dot = [this](QQuickItem *of) {
            const auto all = of ? items(of, "unreadBadge") : QList<QQuickItem *>();
            return std::any_of(all.cbegin(), all.cend(), [](QQuickItem *b) { return b->property("dot").toBool() && b->property("count").toInt() == 0; });
        };
        QVERIFY(dot(row(u"Off-topic"_s)));
        QVERIFY(!dot(row(u"Hardware"_s)));
        QCOMPARE(menu(topics()->indexOf(fun)).filter(u"Mark as read"_s).size(), 1);
        rest();
        QTest::qWait(1000);
        QVERIFY(core->thread(fun).value(u"marked_unread"_s).toBool());
        QVERIFY(core->all(u"mark_read"_s).isEmpty() && core->all(u"thread_mark_unread"_s).isEmpty());

        // The group with a mark but no number, as before its topics are loaded; its menu reads the group.
        core->overrides.insert(forum, {{u"marked_unread"_s, true}, {u"unread"_s, 0}});
        core->updated(forum);
        QMetaObject::invokeMethod(window, "closeForum");
        const auto rowOfForum = [this]() -> QQuickItem * {
            for (QQuickItem *i : items(window->contentItem(), "threadRow")) {
                if (i->property("threadId").toString() == forum)
                    return i;
            }
            return nullptr;
        };
        QQuickItem *view = item("threadList");
        QVERIFY(view);
        for (int i = 0; i < 60 && !rowOfForum(); ++i) {
            view->setProperty("contentY", view->property("contentY").toReal() + 400);
            QTest::qWait(60);
        }
        QVERIFY(dot(rowOfForum()));
        QVERIFY(QMetaObject::invokeMethod(rowOfForum(), "longPressed"));
        for (QObject *o : window->findChildren<QObject *>(u"threadSheet"_s)) {
            QQmlListReference actions(o, "actions");
            QVERIFY(actions.at(0)->property("visible").toBool());
            core->errors.insert(u"mark_read"_s, u"offline"_s);
            QMetaObject::invokeMethod(actions.at(0), "trigger");
            QMetaObject::invokeMethod(o, "close");
        }
        QCOMPARE(core->all(u"mark_read"_s).size(), 1);
        QCOMPARE(core->all(u"mark_read"_s).first().value(u"thread"_s).toString(), forum);
        QVERIFY(core->all(u"thread_mark_unread"_s).isEmpty());
        rest();
        core->errors.clear();
        core->overrides.remove(forum);
        core->updated(forum);

        open(fun);
        QTRY_VERIFY(!core->all(u"thread_mark_unread"_s).isEmpty());
        QCOMPARE(core->all(u"thread_mark_unread"_s).first().value(u"thread"_s).toString(), fun);
        QCOMPARE(core->all(u"thread_mark_unread"_s).first().value(u"marked"_s).toBool(true), false);
        core->overrides.clear();
        core->updated(fun);
    }

    // A topic is a chat with the group in its header; back leads to the topics, then to the chats.
    void topicAndBack()
    {
        open(forum);
        tap(row(u"Hardware"_s));
        const QString hardware = topic(u"Hardware"_s);
        QTRY_COMPARE(api()->activeThread(), hardware);
        rest();
        QVERIFY(page());
        QCOMPARE(page()->property("displayTitle").toString(), u"Hardware"_s);
        QCOMPARE(text("chatSubtitle"), u"Tuxling Forum"_s);
        QVERIFY(item("composerField"));
        QTRY_VERIFY(item("messageList")->property("count").toInt() > 20);

        leaveChat();
        QTRY_COMPARE(api()->activeThread(), forum);
        QCOMPARE(shownForum(), forum);
        back(list(), "listSystemBack");
        QTRY_COMPARE(api()->activeThread(), QString());
        QVERIFY(shownForum().isEmpty());
        QVERIFY(!list()->findChild<QObject *>(u"listSystemBack"_s)->property("active").toBool());

        // As from a notification: straight into the topic, the same way back
        open(hardware);
        leaveChat();
        QTRY_COMPARE(api()->activeThread(), forum);
        QTRY_VERIFY(item("topicList"));

        // A chat of its own leads back to the chats.
        open(session->threadByTitle(u"Mia"_s));
        QVERIFY(shownForum().isEmpty());
    }

    // A hit in a topic names the group as well.
    void searchHits()
    {
        MessageSearchModel hits;
        hits.setFilterText(u"ringtone"_s);
        QTRY_VERIFY(!hits.searching() && hits.rowCount() > 0);
        QCOMPARE(hits.index(0).data(MessageSearchModel::ThreadIdRole).toString(), topic(u"Help"_s));
        QCOMPARE(hits.index(0).data(MessageSearchModel::TitleRole).toString(), u"Tuxling Forum › Help"_s);
        QVERIFY(!hits.index(0).data(MessageSearchModel::TopicRole).toMap().isEmpty());
    }

    // What concerns members goes to the group; a closed topic says why nothing can be written.
    void groupOfATopic()
    {
        open(forum);
        const QString hardware = topic(u"Hardware"_s);
        open(hardware);
        QCOMPARE(page()->property("groupId").toString(), forum);
        QMetaObject::invokeMethod(window, "openDetails", Q_ARG(QVariant, hardware));
        rest();
        QTRY_VERIFY(item("topicGroupButton"));
        QCOMPARE(text("topicGroupButton"), u"Tuxling Forum"_s);
        for (const auto &c : core->all(u"group_load"_s))
            QCOMPARE(c.value(u"thread"_s).toString(), forum);
        QMetaObject::invokeMethod(layers(), "clear");
        rest();

        open(topic(u"Announcements"_s));
        QVERIFY(!item("composerField"));

        // Not a member yet: joining concerns the group.
        core->overrides.insert(hardware, {{u"joined"_s, false}, {u"can_send"_s, false}});
        open(hardware);
        QTRY_VERIFY(item("joinButton"));
        core->errors.insert(u"thread_join"_s, u"offline"_s);
        QVERIFY(QMetaObject::invokeMethod(item("joinButton"), "clicked"));
        QTRY_COMPARE(core->all(u"thread_join"_s).size(), 1);
        QCOMPARE(core->all(u"thread_join"_s).first().value(u"thread"_s).toString(), forum);
    }

    // Pinning needs the right to manage topics; without the field there is none.
    void menuOfATopic()
    {
        core->overrides.insert(forum, {{u"can_manage_topics"_s, QJsonValue(QJsonValue::Undefined)}});
        open(forum);
        QTRY_VERIFY(!topics()->loading());
        QCOMPARE(title(topics(), 1), u"Help"_s);
        QCOMPARE(menu(1), (QStringList{u"Mark as read"_s, u"Mute…"_s}));
        rest();
        core->overrides.insert(forum, {{u"can_manage_topics"_s, false}});
        core->updated(forum);
        QCOMPARE(menu(1), (QStringList{u"Mark as read"_s, u"Mute…"_s}));
        rest();
        core->overrides.insert(forum, {{u"can_manage_topics"_s, true}});
        core->updated(forum);
        QCOMPARE(menu(1), (QStringList{u"Mark as read"_s, u"Pin"_s, u"Mute…"_s}));
        rest();
        QCOMPARE(menu(0).filter(u"Unpin"_s).size(), 1);
    }

    // Forwarding to a forum asks for the topic; those nobody may write to are not offered.
    void forwarding()
    {
        const QString mia = session->threadByTitle(u"Mia"_s);
        open(mia);
        const auto messages = core->query({{u"q"_s, u"messages"_s}, {u"thread"_s, mia}, {u"limit"_s, 5}}).toArray();
        const QVariantMap props{{u"fromThread"_s, mia}, {u"ids"_s, QVariantList{messages.last().toObject().value(u"id"_s).toVariant()}}};
        QMetaObject::invokeMethod(window, "openLayer", Q_ARG(QVariant, u"pages/ForwardPage.qml"_s), Q_ARG(QVariant, props));
        rest();
        item("forwardSearch")->setProperty("text", u"Tuxling F"_s);
        QQuickItem *group = row(u"Tuxling Forum"_s, "forwardRow");
        tap(group);
        QTRY_COMPARE(layers()->property("depth").toInt(), 3);
        rest();
        QVERIFY(core->all(u"forward"_s).isEmpty());
        QQuickItem *hardware = row(u"Hardware"_s, "forwardRow");
        QVERIFY(hardware);
        for (QQuickItem *i : items(window->contentItem(), "forwardRow"))
            QVERIFY(i->property("title").toString() != u"Announcements"_s);
        tap(hardware);
        const QString to = topic(u"Hardware"_s);
        QTRY_COMPARE(api()->activeThread(), to);
        rest();
        QCOMPARE(layers()->property("depth").toInt(), 1);
        QCOMPARE(core->all(u"forward"_s).size(), 1);
        QCOMPARE(core->all(u"forward"_s).first().value(u"to"_s).toString(), to);
    }

    // The topic was deleted, the group left, the group is no forum any more or becomes one.
    void disappearing()
    {
        open(forum);
        const QString hardware = topic(u"Hardware"_s);
        const QString help = topic(u"Help"_s);
        open(hardware);
        core->removed(help);
        QTest::qWait(200);
        QVERIFY(page());
        core->removed(hardware);
        QTRY_VERIFY(!page());
        QCOMPARE(shownForum(), forum);
        QCOMPARE(api()->activeThread(), forum);
        QVERIFY(topics()->indexOf(hardware) < 0);

        open(help);
        core->overrides.insert(forum, {{u"joined"_s, false}});
        core->updated(forum);
        QTRY_VERIFY(!page());
        QVERIFY(shownForum().isEmpty());
        QCOMPARE(api()->activeThread(), QString());

        // Reading a public group without being a member is no reason to close it.
        open(forum);
        core->updated(forum);
        QTest::qWait(200);
        QCOMPARE(shownForum(), forum);
        QVERIFY(item("joinForumButton"));
        core->overrides.clear();
        core->updated(forum);
        QTRY_VERIFY(!item("joinForumButton"));

        core->removed(forum);
        QTRY_VERIFY(shownForum().isEmpty());
    }
    void switchedOffAndOn()
    {
        open(forum);
        QTRY_VERIFY(!topics()->loading());
        open(topic(u"Hardware"_s));
        const auto turn = [this](bool on) {
            core->command({{u"cmd"_s, u"demo"_s}, {u"action"_s, u"forum"_s}, {u"thread"_s, forum}, {u"on"_s, on}});
        };
        turn(false);
        QTRY_VERIFY(!page());
        QTRY_VERIFY(shownForum().isEmpty());
        QTRY_VERIFY(!core->thread(forum).value(u"forum"_s).toBool());
        open(forum);
        QVERIFY(page());
        turn(true);
        QTRY_COMPARE(shownForum(), forum);
        QVERIFY(!page());
        QTRY_COMPARE(topics()->rowCount(), 5);
    }

    // The topics could not be loaded: what is stored stays, a tap tries again.
    void errorAndRetry()
    {
        core->errors.insert(u"topics_load"_s, u"offline"_s);
        open(forum);
        QTRY_VERIFY(!topics()->loadError().isEmpty());
        QTest::qWait(500);
        QCOMPARE(core->all(u"topics_load"_s).size(), 1);
        core->errors.clear();
        topics()->retry();
        QTRY_VERIFY(!topics()->loading() && topics()->loadError().isEmpty());
        QVERIFY(!topics()->hasMore());
        QTRY_COMPARE(topics()->rowCount(), 5);
    }

    // Hundreds of topics come page by page while scrolling, each step stays short, and rows are used again.
    void manyTopics()
    {
        core->many = 700;
        open(forum);
        QTRY_COMPARE(core->shown(), 100);
        QTest::qWait(700);
        QCOMPARE(core->all(u"topics_load"_s).size(), 1);
        auto *view = item("topicList");
        QVERIFY(view);

        // A page of topics and a message in one of them, without the work of the core
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 100; ++i)
            core->touchTopic(i, 1'800'000'000'000 + i);
        const qint64 updates = t.elapsed();
        QCOMPARE(title(topics(), 1), u"Topic 99"_s);

        qint64 worst = 0;
        int steps = 0;
        while (steps < 4000 && (topics()->hasMore() || !view->property("atYEnd").toBool())) {
            const qreal limit = view->property("contentHeight").toReal() + view->property("originY").toReal() - view->height();
            view->setProperty("contentY", std::min(limit, view->property("contentY").toReal() + 300));
            t.start();
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            worst = std::max(worst, t.elapsed());
            QTest::qWait(5);
            ++steps;
        }
        qInfo("100 changed topics: %lld ms, longest step while scrolling: %lld ms, %d steps", updates, worst, steps);
        QCOMPARE(core->shown(), 700);
        QCOMPARE(topics()->rowCount(), 705);
        QCOMPARE(core->all(u"topics_load"_s).size(), 7);
        const auto rows = items(window->contentItem(), "topicRow").size();
        // Also those kept for reuse, about one page of topics
        QVERIFY2(rows < 200, qPrintable(u"%1 rows built"_s.arg(rows)));
        open(core->madeId(650));
        QCOMPARE(page()->property("displayTitle").toString(), u"Topic 650"_s);
    }

    // Wide window: the topics stay beside the open topic.
    void twoColumns()
    {
        window->resize(1200, 800);
        QTRY_VERIFY(window->property("twoColumns").toBool());
        open(forum);
        QTRY_VERIFY(row(u"Hardware"_s));
        tap(row(u"Hardware"_s));
        const QString hardware = topic(u"Hardware"_s);
        QTRY_COMPARE(api()->activeThread(), hardware);
        rest();
        // Opening one makes the list narrow, as with the chats.
        window->setProperty("listMode", u"full"_s);
        QVERIFY(row(u"Help"_s));
        QVERIFY(row(u"Hardware"_s)->property("current").toBool());
        // Back to the chats, the topic stays open and its group is marked.
        QMetaObject::invokeMethod(list(), "goBack");
        QTRY_VERIFY(shownForum().isEmpty());
        QCOMPARE(api()->activeThread(), hardware);
        // The group again: the topic is still there.
        QVERIFY(QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, forum)));
        QTRY_COMPARE(shownForum(), forum);
        QCOMPARE(api()->activeThread(), hardware);
        core->removed(hardware);
        QTRY_VERIFY(!page());
        QCOMPARE(api()->activeThread(), forum);
    }
};

QTEST_MAIN(TestForum)
#include "tst_forum.moc"
