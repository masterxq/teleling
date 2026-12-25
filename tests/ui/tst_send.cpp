// SPDX-License-Identifier: GPL-3.0-or-later
// Sending on the real QML in the demo mode: original files, silent and scheduled messages, stickers and GIFs, the own
// position (a source from the environment instead of the portal) and polls.
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "demo/DemoSession.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QImage>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

using namespace Qt::StringLiterals;

namespace
{
QStringList g_log;
QtMessageHandler g_previous = nullptr;

void keepLog(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    g_log << msg;
    if (g_previous)
        g_previous(type, ctx, msg);
}
}

class TestSend : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    DemoSession *session = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    // Messages of the user as they appeared in the open chat.
    QList<QVariantMap> m_new;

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
    QList<QQuickItem *> items(const char *name) const
    {
        QList<QQuickItem *> out;
        collect(window->contentItem(), QString::fromLatin1(name), out);
        return out;
    }
    QQuickItem *item(const char *name) const
    {
        const auto all = items(name);
        return all.isEmpty() ? nullptr : all.constLast();
    }
    // Popups are QObjects beside the items: by name, or the one a LazyPopup of this name has built.
    QObject *popup(const char *name) const
    {
        for (QObject *o : window->findChildren<QObject *>(QString::fromLatin1(name))) {
            if (!o->property("opened").toBool())
                continue;
            auto *built = o->property("item").value<QObject *>();
            return built ? built : o;
        }
        return nullptr;
    }
    QPoint middle(QQuickItem *target) const { return target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint(); }
    void click(QQuickItem *target)
    {
        QVERIFY(target);
        QTest::mouseClick(window, Qt::LeftButton, {}, middle(target));
    }
    void hold(QQuickItem *target)
    {
        QVERIFY(target);
        const QPoint at = middle(target);
        QTest::mousePress(window, Qt::LeftButton, {}, at);
        QTest::qWait(1000);
        QTest::mouseRelease(window, Qt::LeftButton, {}, at);
    }
    // Triggers the action with this text in a list property of a popup.
    void act(QObject *owner, const char *list, const QString &text)
    {
        QVERIFY(owner);
        QQmlListReference actions(owner, list);
        for (int i = 0; i < actions.count(); ++i) {
            QObject *a = actions.at(i);
            if (a->property("text").toString() == text) {
                QVERIFY2(a->property("visible").toBool() && a->property("enabled").toBool(), qPrintable(text));
                QMetaObject::invokeMethod(owner, "close");
                QMetaObject::invokeMethod(a, "trigger");
                return;
            }
        }
        QFAIL(qPrintable(u"no action "_s + text));
    }
    QStringList shownActions(QObject *owner) const
    {
        QStringList out;
        QQmlListReference actions(owner, "actions");
        for (int i = 0; i < actions.count(); ++i) {
            if (actions.at(i)->property("visible").toBool())
                out << actions.at(i)->property("text").toString();
        }
        return out;
    }
    void chat(const QString &title)
    {
        closeLayers();
        QVERIFY(QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(title))));
        QTRY_VERIFY(item("composerField"));
        pagesRest();
        m_new.clear();
    }
    void closeLayers()
    {
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        if (layers->property("depth").toInt() > 1) {
            QMetaObject::invokeMethod(layers, "clear");
            QTRY_VERIFY(!layers->property("busy").toBool());
        }
    }
    // No page slides and no dialog fades any more: a click meets what is there.
    void pagesRest()
    {
        auto *stack = window->property("pageStack").value<QObject *>();
        QTRY_VERIFY(!stack->property("columnView").value<QObject *>()->property("moving").toBool());
        QTRY_VERIFY(!stack->property("layers").value<QObject *>()->property("busy").toBool());
        // A dialog that fades out still takes the clicks.
        QTRY_VERIFY(!modalShown());
    }
    bool modalShown() const
    {
        const auto all = window->findChildren<QObject *>();
        return std::any_of(all.cbegin(), all.cend(), [](QObject *o) {
            return o->inherits("QQuickPopup") && o->property("modal").toBool() && o->property("visible").toBool();
        });
    }
    QObject *composer() const
    {
        for (QObject *o : window->findChildren<QObject *>()) {
            if (QByteArray(o->metaObject()->className()).startsWith("Composer_QMLTYPE") && o->property("visible").toBool())
                return o;
        }
        return nullptr;
    }
    QVariantMap result(qint64 id)
    {
        QSignalSpy done(api(), &TelelingApi::commandFinished);
        api()->claim(id);
        for (int i = 0; i < 100; ++i) {
            for (const auto &e : std::as_const(done)) {
                if (e.at(0).toLongLong() == id)
                    return e.at(1).toBool() ? e.at(3).toMap() : QVariantMap{{u"error"_s, e.at(2)}};
            }
            QTest::qWait(50);
        }
        return {{u"error"_s, u"no answer"_s}};
    }
    QVariantList scheduled(const QString &title)
    {
        return result(api()->request(u"scheduled_load"_s, {{u"thread"_s, session->threadByTitle(title)}})).value(u"messages"_s).toList();
    }
    static QVariantMap part(const QVariantMap &m) { return m.value(u"attachments"_s).toList().value(0).toMap(); }

private Q_SLOTS:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler(keepLog);
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(u"org.kde.breeze"_s);
        QCoreApplication::setOrganizationName(u"teleling-test"_s);
        QCoreApplication::setApplicationName(u"tst_send"_s);
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        session = new DemoSession(DemoSession::Options(), this);
        session->setUpModels();
        QTRY_VERIFY(api()->registered());
        QTRY_COMPARE(api()->connectionState(), u"online"_s);
        connect(api(), &TelelingApi::coreEvent, this, [this](const QString &type, const QJsonObject &payload) {
            const QVariantMap m = payload.value(u"message"_s).toObject().toVariantMap();
            if (type == u"message_new"_s && m.value(u"outgoing"_s).toBool())
                m_new << m;
        });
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
    }

    void original_data()
    {
        QTest::addColumn<bool>("asFile");
        QTest::addColumn<QString>("kind");
        QTest::newRow("picture") << false << u"image"_s;
        QTest::newRow("original") << true << u"file"_s;
    }
    void original()
    {
        QFETCH(bool, asFile);
        QFETCH(QString, kind);
        chat(u"Mia Sommer"_s);
        QVERIFY(!item("asFileSwitch"));
        const QString file = m_dir.filePath(u"Picture.jpg"_s);
        QImage picture(320, 200, QImage::Format_RGB32);
        picture.fill(Qt::darkGreen);
        QVERIFY(picture.save(file));
        QMetaObject::invokeMethod(composer(), "addFiles", Q_ARG(QVariant, QStringList{file}));
        QTRY_VERIFY(item("asFileSwitch"));
        QVERIFY(!item("asFileHint"));
        QTest::qWait(200);
        if (asFile) {
            click(item("asFileSwitch"));
            QTRY_VERIFY(item("asFileHint"));
        }
        click(item("sendButton"));
        QTRY_COMPARE(m_new.size(), 1);
        QCOMPARE(part(m_new.first()).value(u"kind"_s).toString(), kind);
        if (asFile)
            QCOMPARE(part(m_new.first()).value(u"name"_s).toString(), u"Picture.jpg"_s);
        QVERIFY(!composer()->property("asFileChosen").toBool());
        QVERIFY(!item("asFileSwitch"));
    }

    // A long press offers the ways to send; the tap that ends it sends nothing.
    void silent()
    {
        chat(u"Mia Sommer"_s);
        composer()->setProperty("text", u"quietly"_s);
        QTest::qWait(200);
        hold(item("sendButton"));
        QTRY_VERIFY(popup("sendMenu"));
        QVERIFY(m_new.isEmpty());
        QCOMPARE(shownActions(popup("sendMenu")).size(), 3);
        act(popup("sendMenu"), "actions", u"Send without sound"_s);
        QTRY_COMPARE(m_new.size(), 1);
        QCOMPARE(m_new.first().value(u"body"_s).toString(), u"quietly"_s);
        QVERIFY(composer()->property("text").toString().isEmpty());
    }

    void schedule()
    {
        chat(u"Lena Vogt"_s);
        QVERIFY(!item("scheduledButton"));
        composer()->setProperty("text", u"later"_s);
        QTest::qWait(200);
        hold(item("sendButton"));
        QTRY_VERIFY(popup("sendMenu"));
        act(popup("sendMenu"), "actions", u"Send later…"_s);
        QTRY_VERIFY(popup("scheduleDialog"));
        QObject *dialog = popup("scheduleDialog");
        // In an hour at first; a time that has passed cannot be chosen.
        const qint64 first = dialog->property("chosenTs").toLongLong();
        QVERIFY(qAbs(first - QDateTime::currentMSecsSinceEpoch() - 3600000) < 61000);
        QMetaObject::invokeMethod(dialog, "show", Q_ARG(QVariant, QDateTime::currentDateTime().addSecs(-120)));
        QVERIFY(!dialog->property("possible").toBool() || QTime::currentTime() < QTime(0, 3));
        const QDateTime tomorrow = QDateTime(QDate::currentDate().addDays(1), QTime(9, 5));
        QMetaObject::invokeMethod(dialog, "show", Q_ARG(QVariant, tomorrow));
        QVERIFY(dialog->property("possible").toBool());
        QCOMPARE(dialog->property("chosenTs").toLongLong(), tomorrow.toMSecsSinceEpoch());
        act(dialog, "customFooterActions", u"Schedule"_s);
        QTRY_VERIFY(item("scheduledButton"));
        QVERIFY(m_new.isEmpty());
        QTRY_COMPARE(scheduled(u"Lena Vogt"_s).size(), 1);
        QCOMPARE(scheduled(u"Lena Vogt"_s).first().toMap().value(u"scheduled"_s).toMap().value(u"ts"_s).toLongLong(), tomorrow.toMSecsSinceEpoch());
    }

    // The scheduled message of the test before: changed, moved and sent; another one is deleted.
    void scheduledPage()
    {
        chat(u"Lena Vogt"_s);
        click(item("scheduledButton"));
        QTRY_COMPARE(items("scheduledRow").size(), 1);
        QTest::qWait(400);
        const auto menu = [this](const QString &entry) {
            // On the bubble, not beside it
            QQuickItem *row = item("scheduledRow");
            QTest::mouseClick(window, Qt::LeftButton, {}, row->mapToScene(QPointF(row->width() - 40, row->height() - 20)).toPoint());
            QTRY_VERIFY(popup("scheduledMenu"));
            act(popup("scheduledMenu"), "actions", entry);
            QTRY_VERIFY(!popup("scheduledMenu"));
        };
        menu(u"Edit"_s);
        QTRY_VERIFY(item("scheduledComposer"));
        item("scheduledComposer")->setProperty("text", u"even later"_s);
        QMetaObject::invokeMethod(item("scheduledComposer"), "send", Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(!item("scheduledComposer"));
        QTRY_COMPARE(item("scheduledRow") ? item("scheduledRow")->property("body").toString() : QString(), u"even later"_s);

        QTest::qWait(300);
        menu(u"Change the time…"_s);
        QTRY_VERIFY(popup("rescheduleDialog"));
        const QDateTime later = QDateTime(QDate::currentDate().addDays(3), QTime(18, 30));
        QMetaObject::invokeMethod(popup("rescheduleDialog"), "show", Q_ARG(QVariant, later));
        act(popup("rescheduleDialog"), "customFooterActions", u"Schedule"_s);
        QTRY_COMPARE(scheduled(u"Lena Vogt"_s).value(0).toMap().value(u"scheduled"_s).toMap().value(u"ts"_s).toLongLong(), later.toMSecsSinceEpoch());

        QTest::qWait(500);
        menu(u"Send now"_s);
        QTRY_COMPARE(m_new.size(), 1);
        QCOMPARE(m_new.first().value(u"body"_s).toString(), u"even later"_s);
        QTRY_VERIFY(!item("scheduledRow"));

        QVERIFY(!result(api()->send({{u"thread"_s, session->threadByTitle(u"Lena Vogt"_s)}, {u"body"_s, u"away with it"_s},
                                     {u"send_at"_s, later.toMSecsSinceEpoch()}})).contains(u"error"_s));
        QTRY_VERIFY(item("scheduledRow"));
        QTest::qWait(500);
        menu(u"Delete"_s);
        QTRY_VERIFY(popup("deleteScheduled"));
        QCOMPARE(scheduled(u"Lena Vogt"_s).size(), 1);
        act(popup("deleteScheduled"), "customFooterActions", u"Delete"_s);
        QTRY_VERIFY(!item("scheduledRow"));
        closeLayers();
        QTRY_VERIFY(!item("scheduledButton"));
    }

    void stickers()
    {
        chat(u"Mia Sommer"_s);
        click(item("stickerButton"));
        QTRY_VERIFY(popup("stickerPicker"));
        QTRY_VERIFY(!items("setTab").isEmpty());
        QTest::qWait(500);
        // A large set: only what is on screen has cells and asks for its file.
        QSignalSpy files(api(), &TelelingApi::fileReady);
        click(items("setTab").constFirst());
        QTRY_VERIFY(items("stickerTile").size() > 10);
        QTest::qWait(1000);
        QVERIFY2(items("stickerTile").size() < 90, qPrintable(QString::number(items("stickerTile").size())));
        QVERIFY2(!files.isEmpty() && files.size() < 90, qPrintable(QString::number(files.size())));
        click(items("stickerTile").at(4));
        QTRY_COMPARE(m_new.size(), 1);
        QCOMPARE(part(m_new.first()).value(u"kind"_s).toString(), u"sticker"_s);
        QTRY_VERIFY(!popup("stickerPicker"));

        QTest::qWait(400);
        click(item("stickerButton"));
        QTRY_VERIFY(popup("stickerPicker"));
        QTest::qWait(400);
        click(item("gifTab"));
        QTRY_COMPARE(popup("stickerPicker")->property("source").toString(), u"gifs"_s);
        QTRY_VERIFY(items("stickerTile").size() >= 1);
        QTest::qWait(500);
        QVERIFY(!item("stickerSearch"));
        click(items("stickerTile").constFirst());
        QTRY_COMPARE(m_new.size(), 2);
        QCOMPARE(part(m_new.last()).value(u"kind"_s).toString(), u"animation"_s);
    }

    // Moving stickers move in the chat only, a few times, and again after a tap.
    void movingSticker_data()
    {
        QTest::addColumn<QString>("set");
        QTest::newRow("tgs") << u"Moving"_s;
        QTest::newRow("webm") << u"Clips"_s;
    }
    void movingSticker()
    {
        QFETCH(QString, set);
        if (set == u"Clips") {
            const QVariantMap found = result(api()->request(u"sticker_set_load"_s, {{u"name"_s, u"tuxling_demo"_s}})).value(u"set"_s).toMap();
            result(api()->request(u"sticker_set_install"_s, {{u"set"_s, found.value(u"id"_s)}, {u"installed"_s, true}}));
        }
        chat(u"Mia Sommer"_s);
        click(item("stickerButton"));
        QTRY_VERIFY(popup("stickerPicker"));
        const auto tab = [&]() -> QQuickItem * {
            const auto tabs = items("setTab");
            const auto it = std::find_if(tabs.cbegin(), tabs.cend(), [&](QQuickItem *t) { return t->property("text").toString() == set; });
            return it == tabs.cend() ? nullptr : *it;
        };
        QTRY_VERIFY(tab());
        QTest::qWait(500);
        click(tab());
        QTRY_VERIFY(items("stickerTile").size() > 4);
        QTest::qWait(500);
        click(items("stickerTile").at(2));
        QTRY_VERIFY(!popup("stickerPicker"));
        QTRY_VERIFY_WITH_TIMEOUT(item("stickerAnimation"), 8000);
        QQuickItem *moving = item("stickerAnimation");
        QTRY_VERIFY(moving->property("pictures").toInt() > 5);
        QTRY_VERIFY_WITH_TIMEOUT(moving->property("finished").toBool(), 15000);
        QTest::qWait(300);
        click(moving);
        QTRY_VERIFY(!moving->property("finished").toBool());
        QTest::qWait(600);
        QVERIFY(!popup("messageMenu"));
        // The page of another chat covers it, or the window is left: it rests.
        window->hide();
        QTRY_VERIFY(!moving->property("running").toBool());
        window->show();
        window->requestActivate();
        QTRY_VERIFY(moving->property("running").toBool());
    }
    void movingStickerSetGone()
    {
        const QVariantMap found = result(api()->request(u"sticker_set_load"_s, {{u"name"_s, u"tuxling_demo"_s}})).value(u"set"_s).toMap();
        QVERIFY(!result(api()->request(u"sticker_set_install"_s, {{u"set"_s, found.value(u"id"_s)}, {u"installed"_s, false}})).contains(u"error"_s));
    }

    void stickerSearchAndSet()
    {
        chat(u"Mia Sommer"_s);
        click(item("stickerButton"));
        QTRY_VERIFY(popup("stickerPicker"));
        QTest::qWait(500);
        click(item("recentTab"));
        QTRY_VERIFY(item("stickerSearch"));
        item("stickerSearch")->setProperty("text", u"😀"_s);
        QTRY_COMPARE(popup("stickerPicker")->property("source").toString(), u"search"_s);
        QTRY_VERIFY(popup("stickerPicker")->property("online").toBool());
        QTRY_VERIFY(popup("stickerPicker")->property("atEnd").toBool());
        QMetaObject::invokeMethod(popup("stickerPicker"), "close");

        // A set by its link: add it, take it away again
        QMetaObject::invokeMethod(window, "openTelegramLink", Q_ARG(QVariant, u"https://t.me/addstickers/tuxling_demo"_s));
        QTRY_VERIFY(!items("setSticker").isEmpty());
        QTest::qWait(500);
        const auto total = [this] { return result(api()->request(u"sticker_sets_load"_s, {{u"offset"_s, 0}, {u"limit"_s, 100}})).value(u"total"_s).toInt(); };
        const int before = total();
        click(item("installSet"));
        QTRY_COMPARE(total(), before + 1);
        QTRY_VERIFY(item("installSet")->isEnabled());
        click(item("installSet"));
        QTRY_COMPARE(total(), before);
        closeLayers();
    }

    void location_data()
    {
        QTest::addColumn<QByteArray>("source");
        QTest::addColumn<QString>("shown");
        QTest::addColumn<bool>("warns");
        QTest::addColumn<bool>("sends");
        QTest::newRow("found") << QByteArray("51.79911,10.61563,24") << u"51.79911, 10.61563"_s << false << true;
        QTest::newRow("inaccurate") << QByteArray("51.79911,10.61563,3000") << u"km"_s << true << true;
        QTest::newRow("denied") << QByteArray("denied") << u"may not know"_s << false << false;
        QTest::newRow("none") << QByteArray("none") << u"not available"_s << false << false;
    }
    void location()
    {
        QFETCH(QByteArray, source);
        QFETCH(QString, shown);
        QFETCH(bool, warns);
        QFETCH(bool, sends);
        qputenv("TELELING_LOCATION_SOURCE", source);
        chat(u"Mia Sommer"_s);
        click(item("attachButton"));
        QTRY_VERIFY(popup("attachSheet"));
        // No polls in a private chat
        QCOMPARE(shownActions(popup("attachSheet")).size(), 2);
        act(popup("attachSheet"), "actions", u"My location…"_s);
        QTRY_VERIFY(popup("locationDialog"));
        QTRY_VERIFY(item("locationText") && item("locationText")->property("text").toString().contains(shown));
        QCOMPARE(item("locationWarning") != nullptr, warns);
        QTest::qWait(500);
        QVERIFY(m_new.isEmpty());
        QObject *dialog = popup("locationDialog");
        if (sends) {
            act(dialog, "customFooterActions", u"Send"_s);
            QTRY_COMPARE(m_new.size(), 1);
            QCOMPARE(m_new.first().value(u"location"_s).toMap().value(u"lat"_s).toDouble(), 51.79911);
        } else {
            QVERIFY(!QQmlListReference(dialog, "customFooterActions").at(1)->property("enabled").toBool());
            QMetaObject::invokeMethod(dialog, "close");
        }
        QTRY_VERIFY(!popup("locationDialog"));
        QVERIFY(g_log.filter(u"51.799"_s).isEmpty());
    }

    void poll()
    {
        chat(u"Hiking group"_s);
        click(item("attachButton"));
        QTRY_VERIFY(popup("attachSheet"));
        act(popup("attachSheet"), "actions", u"Poll…"_s);
        QTRY_VERIFY(item("pollQuestion"));
        QTest::qWait(500);
        item("pollQuestion")->setProperty("text", u"Where to?"_s);
        QCOMPARE(items("pollOption").size(), 2);
        items("pollOption").at(0)->setProperty("text", u"Mountain"_s);
        QVERIFY(!item("formSubmit")->isEnabled());
        items("pollOption").at(1)->setProperty("text", u"See"_s);
        QTRY_COMPARE(items("pollOption").size(), 3); // one more to go on with
        QVERIFY(item("formSubmit")->isEnabled());
        item("pollQuiz")->setProperty("checked", true);
        QVERIFY(!item("formSubmit")->isEnabled());
        QTRY_COMPARE(items("pollCorrect").size(), 3);
        QTest::qWait(200);
        click(items("pollCorrect").at(1));
        QTRY_VERIFY(item("formSubmit")->isEnabled());
        click(item("formSubmit"));
        QTRY_COMPARE(m_new.size(), 1);
        const QVariantMap sent = m_new.first().value(u"poll"_s).toMap();
        QCOMPARE(sent.value(u"options"_s).toList().size(), 2);
        QVERIFY(sent.value(u"quiz"_s).toBool());
        QTRY_VERIFY(!item("pollQuestion"));

        // End it
        QTest::qWait(1200);
        QTRY_VERIFY(item("messageList"));
        QMetaObject::invokeMethod(window->property("chatPage").value<QObject *>(), "openMenu", Q_ARG(QVariant, 0), Q_ARG(QVariant, false));
        QTRY_VERIFY(popup("messageMenu"));
        act(popup("messageMenu"), "actions", u"End the poll…"_s);
        QTRY_VERIFY(popup("stopPollDialog"));
        QSignalSpy events(api(), &TelelingApi::coreEvent);
        act(popup("stopPollDialog"), "customFooterActions", u"End poll"_s);
        QTRY_VERIFY(std::any_of(events.cbegin(), events.cend(), [](const auto &e) {
            return e.at(1).toJsonObject().value(u"message"_s).toObject().toVariantMap().value(u"poll"_s).toMap().value(u"ended"_s).toBool();
        }));
    }

    // Nothing is offered that the chat does not take.
    void textOnly()
    {
        chat(u"Text only"_s);
        QVERIFY(!item("stickerButton"));
        QVERIFY(item("composerField")->isEnabled());
        const QVariantMap can = api()->thread(session->threadByTitle(u"Text only"_s)).value(u"can"_s).toMap();
        QCOMPARE(item("attachButton") != nullptr, can.value(u"location"_s).toBool());
        if (item("attachButton")) {
            click(item("attachButton"));
            QTRY_VERIFY(popup("attachSheet"));
            QCOMPARE(shownActions(popup("attachSheet")), QStringList{u"My location…"_s});
            QMetaObject::invokeMethod(popup("attachSheet"), "close");
        }
    }

    // Who writes as a channel is blocked and unblocked by the chat.
    void blockedChannel()
    {
        const QString channel = session->threadByTitle(u"Tuxling"_s);
        const auto blocked = [&] {
            const QVariantList entries = result(api()->account(u"blocked_load"_s, {{u"offset"_s, 0}, {u"limit"_s, 100}})).value(u"entries"_s).toList();
            return std::any_of(entries.cbegin(), entries.cend(), [&](const QVariant &e) { return e.toMap().value(u"thread"_s).toString() == channel; });
        };
        QVERIFY(!blocked());
        api()->setBlocked(channel, true);
        QTRY_VERIFY(blocked());
        api()->setBlocked(channel, false);
        QTRY_VERIFY(!blocked());
    }

    void noWarnings()
    {
        const QStringList bad = g_log.filter(u"org/teleling"_s).filter(QRegularExpression(u"Error|Unable|undefined"_s));
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(u'\n')));
    }
};

QTEST_MAIN(TestSend)
#include "tst_send.moc"
