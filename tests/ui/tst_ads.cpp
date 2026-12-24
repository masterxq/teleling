// SPDX-License-Identifier: GPL-3.0-or-later
// Sponsored messages on the real QML: the demo core, with this test answering the commands about them.
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "app/UiSettings.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"
#include "platform/AddressBook.h"
#include "platform/ContactDirectory.h"
#include "platform/Settings.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QAbstractItemModel>
#include <QDesktopServices>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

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

// Hands everything on to the demo core but the commands about ads: those it records and answers itself.
class AdCore : public CoreBackend
{
    Q_OBJECT
public:
    explicit AdCore(CoreBackend *inner, QObject *parent)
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
            }
            deliver(e);
        });
    }

    bool offline = false;
    // By thread
    QHash<QString, QJsonObject> ads;
    QJsonArray searchAds;
    // Answers to ad_report by option
    QHash<QString, QJsonObject> reports;
    // Answers wait for release().
    bool held = false;
    QList<QJsonObject> commands;

    void release()
    {
        held = false;
        const auto waiting = std::exchange(m_waiting, {});
        for (const auto &w : waiting)
            w();
    }
    // Commands about ads other than loading, and what follows a tap.
    QStringList log() const
    {
        QStringList out;
        for (const auto &c : commands)
            out << c.value(u"cmd"_s).toString();
        return out;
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
        if (cmd.startsWith(u"ad"_s) || cmd == u"link_resolve"_s)
            commands << c;
        if (!cmd.startsWith(u"ad_"_s) && !cmd.startsWith(u"ads_"_s)) {
            m_ids.insert(m_inner->command(c), id);
            return id;
        }
        QJsonObject data;
        if (cmd == u"ads_load"_s) {
            const QJsonObject ad = ads.value(c.value(u"thread"_s).toString());
            data.insert(u"ad"_s, ad.isEmpty() ? QJsonValue() : QJsonValue(ad));
        } else if (cmd == u"ads_search"_s) {
            data.insert(u"ads"_s, searchAds);
        } else if (cmd == u"ad_report"_s) {
            data = reports.value(c.value(u"option"_s).toString());
        }
        const auto answer = [this, id, cmd, data, ok = !offline] {
            deliver({{u"ev"_s, u"result"_s}, {u"id"_s, id}, {u"cmd"_s, cmd}, {u"ok"_s, ok}, {u"error"_s, ok ? QString() : u"offline"_s}, {u"data"_s, data}});
        };
        if (held)
            m_waiting << answer;
        else
            QTimer::singleShot(0, this, answer);
        return id;
    }
    QJsonValue runQuery(const QJsonObject &q) override { return m_inner->query(q); }
    bool stopCore() override { return true; }

private:
    CoreBackend *m_inner;
    QHash<qint64, qint64> m_ids;
    QList<std::function<void()>> m_waiting;
    qint64 m_id = 0;
};
}

class TestAds : public QObject
{
    Q_OBJECT

    const QString Channel = u"Tuxling Neuigkeiten"_s;
    const QString Bot = u"Merkzettel"_s;
    // Not joined, so not in the list
    const QString Community = u"-1000000002004"_s;

    QTemporaryDir m_dir;
    DemoSession *session = nullptr;
    AdCore *core = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    QList<QUrl> m_opened;

    TelelingApi *api() const { return TelelingModels::api(); }
    QString thread(const QString &title) const { return session->threadByTitle(title); }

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
    QString text(const char *name) const { return item(name) ? item(name)->property("text").toString() : QString(); }
    // What a LazyPopup of this name has built, while it is open.
    QObject *popup(const char *name) const
    {
        for (QObject *o : window->findChildren<QObject *>(QString::fromLatin1(name))) {
            if (o->property("opened").toBool())
                return o->property("item").value<QObject *>();
        }
        return nullptr;
    }
    static QRectF onScreen(QQuickItem *i) { return i->mapRectToScene(QRectF(0, 0, i->width(), i->height())); }
    void click(QQuickItem *target)
    {
        QVERIFY(target);
        QTest::mouseClick(window, Qt::LeftButton, {}, onScreen(target).center().toPoint());
    }
    static QStringList shownActions(QObject *owner)
    {
        QStringList out;
        QQmlListReference actions(owner, "actions");
        for (int i = 0; i < actions.count(); ++i) {
            if (actions.at(i)->property("visible").toBool())
                out << actions.at(i)->property("text").toString();
        }
        return out;
    }
    void act(QObject *owner, const char *list, const QString &text)
    {
        QVERIFY(owner);
        QQmlListReference actions(owner, list);
        for (int i = 0; i < actions.count(); ++i) {
            if (actions.at(i)->property("text").toString() == text) {
                QMetaObject::invokeMethod(owner, "close");
                QMetaObject::invokeMethod(actions.at(i), "trigger");
                return;
            }
        }
        QFAIL(qPrintable(u"no action "_s + text));
    }

    static bool shows(QQuickItem *item, const QString &text)
    {
        if (!item->isVisible())
            return false;
        const auto children = item->childItems();
        return item->property("text").toString() == text || std::any_of(children.cbegin(), children.cend(), [&](QQuickItem *c) { return shows(c, text); });
    }

    QQuickItem *list() const { return item("messageList"); }
    QQuickItem *newest() const
    {
        QQuickItem *out = nullptr;
        QMetaObject::invokeMethod(list(), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, out), Q_ARG(int, 0));
        return out;
    }
    void rest()
    {
        auto *stack = window->property("pageStack").value<QObject *>();
        QTRY_VERIFY(!stack->property("columnView").value<QObject *>()->property("moving").toBool());
        QTRY_VERIFY(!stack->property("layers").value<QObject *>()->property("busy").toBool());
        QTRY_VERIFY(!modalShown());
    }
    bool modalShown() const
    {
        const auto all = window->findChildren<QObject *>();
        return std::any_of(all.cbegin(), all.cend(), [](QObject *o) {
            return o->inherits("QQuickPopup") && o->property("modal").toBool() && o->property("visible").toBool();
        });
    }
    // Opens the chat anew and lets the list settle (it holds the newest message for a second).
    void chat(const QString &title)
    {
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        if (layers->property("depth").toInt() > 1)
            QMetaObject::invokeMethod(layers, "clear");
        rest();
        QMetaObject::invokeMethod(window, "closeThread");
        rest();
        core->commands.clear();
        QVERIFY(QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, thread(title))));
        QTRY_VERIFY(list() && list()->property("count").toInt() > 0);
        rest();
        QTest::qWait(1300);
    }
    void scrollTo(qreal contentY)
    {
        list()->setProperty("contentY", contentY);
    }
    qreal contentY() const { return list()->property("contentY").toDouble(); }
    // As far down as a finger gets: the drag ends at the ad.
    void dragUp()
    {
        const int x = window->width() - 30;
        QTest::mousePress(window, Qt::LeftButton, {}, QPoint(x, 700));
        for (int y = 690; y >= 100; y -= 30) {
            QTest::mouseMove(window, QPoint(x, y));
            QTest::qWait(15);
        }
        QTest::qWait(200);
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(x, 100));
        QTRY_VERIFY(!list()->property("moving").toBool());
    }
    void dragDown()
    {
        const int x = window->width() - 30;
        QTest::mousePress(window, Qt::LeftButton, {}, QPoint(x, 300));
        for (int y = 310; y <= 650; y += 20) {
            QTest::mouseMove(window, QPoint(x, y));
            QTest::qWait(15);
        }
        QTest::qWait(200);
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(x, 650));
        QTRY_VERIFY(!list()->property("moving").toBool());
    }
    void atNewest()
    {
        QVERIFY(newest());
        const qreal gap = onScreen(list()).bottom() - onScreen(newest()).bottom();
        QVERIFY2(gap >= 0 && gap < 12, qPrintable(QString::number(gap)));
    }
    bool jumpButton() const
    {
        const auto buttons = window->findChildren<QQuickItem *>();
        return std::any_of(buttons.cbegin(), buttons.cend(), [](QQuickItem *b) {
            return b->inherits("QQuickRoundButton") && b->isVisible() && b->property("text").toString() == u"Jump to newest"_s;
        });
    }

    QJsonObject ad(const QString &title, const QJsonObject &more = {}) const
    {
        QJsonObject out{{u"id"_s, u"a1"_s}, {u"thread"_s, thread(title)}, {u"recommended"_s, false}, {u"can_report"_s, true},
                        {u"title"_s, u"Musterfirma"_s}, {u"body"_s, u"Ein erfundenes Angebot <b>nur</b> für Pinguine."_s},
                        {u"styles"_s, QJsonArray{QJsonObject{{u"start"_s, 4}, {u"length"_s, 10}, {u"style"_s, u"bold"_s}}}},
                        {u"button"_s, u"Mehr erfahren"_s}, {u"url"_s, u"https://t.me/tuxling_community"_s}, {u"trusted"_s, true},
                        {u"photo"_s, QString()}, {u"sponsor_info"_s, u"Musterfirma, erfunden"_s}, {u"additional_info"_s, QString()},
                        {u"color"_s, 3}, {u"media"_s, QJsonValue()}};
        for (auto it = more.begin(); it != more.end(); ++it)
            out.insert(it.key(), it.value());
        return out;
    }
    QJsonObject media(const QString &kind)
    {
        const QString file = m_dir.filePath(u"bild.png"_s);
        QImage picture(320, 180, QImage::Format_RGB32);
        picture.fill(Qt::darkCyan);
        picture.save(file);
        return {{u"index"_s, 0}, {u"kind"_s, kind}, {u"file"_s, kind == u"image"_s ? file : m_dir.filePath(u"film.mp4"_s)}, {u"thumb"_s, file},
                {u"state"_s, u"ready"_s}, {u"width"_s, 320}, {u"height"_s, 180}, {u"duration_ms"_s, 4000}};
    }
    void showAd()
    {
        QTRY_VERIFY(item("adCard"));
        dragUp();
        QTRY_VERIFY(onScreen(item("adButton")).bottom() <= onScreen(list()).bottom());
    }

public Q_SLOTS:
    void opened(const QUrl &url) { m_opened << url; }

private Q_SLOTS:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler(keepLog);
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(u"org.kde.breeze"_s);
        QCoreApplication::setOrganizationName(u"teleling-test"_s);
        QCoreApplication::setApplicationName(u"tst_ads"_s);
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        QDesktopServices::setUrlHandler(u"https"_s, this, "opened");

        session = new DemoSession(DemoSession::Options(), this);
        core = new AdCore(session->core(), this);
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
        QTRY_VERIFY(!thread(Channel).isEmpty() && !thread(Bot).isEmpty());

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
    void init()
    {
        core->held = false;
        core->offline = false;
        core->ads.clear();
        core->searchAds = {};
        core->reports.clear();
        m_opened.clear();
    }

    // Channels and bots without one, and all other chats, are as before.
    void none()
    {
        chat(Channel);
        QCOMPARE(core->log(), QStringList{u"ads_load"_s});
        QVERIFY(!item("adCard") && !item("adBar"));
        QCOMPARE(list()->property("bottomMargin").toDouble(), 0.0);
        atNewest();
        const qreal y = contentY();
        dragUp();
        QCOMPARE(contentY(), y);
        chat(u"Mia Sommer"_s);
        QVERIFY(core->commands.isEmpty());
        QVERIFY(!item("adBar"));
    }

    // It comes late and stays out of sight until the user scrolls on; only then, and once, it counts as seen.
    void belowTheNewest()
    {
        core->ads.insert(thread(Channel), ad(Channel, {{u"media"_s, media(u"image"_s)}}));
        core->held = true;
        chat(Channel);
        atNewest();
        QVERIFY(!item("adCard"));
        const qreal before = onScreen(newest()).top();
        core->release();
        QTRY_VERIFY(item("adCard"));
        QTest::qWait(1500);
        QCOMPARE(onScreen(newest()).top(), before);
        QVERIFY(onScreen(item("adCard")).top() >= onScreen(newest()).bottom());
        QVERIFY(onScreen(item("adCard")).top() >= onScreen(list()).bottom() - 1);
        QVERIFY(core->all(u"ad_viewed"_s).isEmpty());
        QVERIFY(!jumpButton());

        // Its beginning only
        scrollTo(contentY() + 80);
        QTest::qWait(900);
        QVERIFY(core->all(u"ad_viewed"_s).isEmpty());
        // All of the text, the button still below: enough
        const qreal hidden = onScreen(item("adBody")).bottom() - onScreen(list()).bottom();
        QVERIFY(hidden > 0);
        scrollTo(contentY() + hidden + 2);
        QVERIFY(onScreen(item("adButton")).bottom() > onScreen(list()).bottom());
        QTRY_COMPARE(core->all(u"ad_viewed"_s).size(), 1);
        QCOMPARE(core->all(u"ad_viewed"_s).first().value(u"id"_s).toString(), u"a1"_s);
        QCOMPARE(core->all(u"ad_viewed"_s).first().value(u"thread"_s).toString(), thread(Channel));

        QCOMPARE(text("adLabel"), u"Sponsored"_s);
        QCOMPARE(text("adTitle"), u"Musterfirma"_s);
        QVERIFY(text("adBody").contains(u"<b>erfundenes</b>"_s) && text("adBody").contains(u"&lt;b&gt;nur"_s));
        QCOMPARE(text("adButton"), u"Mehr erfahren"_s);
        QVERIFY(!jumpButton());
        // Up and down again
        dragUp();
        QMetaObject::invokeMethod(list(), "toNewest");
        atNewest();
        dragUp();
        QTest::qWait(700);
        QCOMPARE(core->all(u"ad_viewed"_s).size(), 1);
    }

    // Opened without a connection: asked for again once there is one.
    void afterOffline()
    {
        core->ads.insert(thread(Channel), ad(Channel));
        core->offline = true;
        chat(Channel);
        QVERIFY(!item("adCard"));
        core->offline = false;
        core->command({{u"cmd"_s, u"disconnect"_s}});
        QTRY_VERIFY(api()->connectionState() != u"online"_s);
        core->command({{u"cmd"_s, u"connect"_s}, {u"mode"_s, u"persistent"_s}});
        QTRY_COMPARE(api()->connectionState(), u"online"_s);
        QTRY_VERIFY(item("adCard"));
        QTest::qWait(300);
        atNewest();
    }

    // Not while the window is in the background or a page covers the chat.
    void unseenBehind()
    {
        core->ads.insert(thread(Channel), ad(Channel));
        chat(Channel);
        QTRY_VERIFY(item("adCard"));
        QQuickItem *l = list();
        QMetaObject::invokeMethod(window, "openLayer", Q_ARG(QVariant, u"pages/SettingsPage.qml"_s), Q_ARG(QVariant, QVariantMap()));
        l->setProperty("contentY", l->property("contentY").toDouble() + 200);
        QTest::qWait(900);
        QVERIFY(core->all(u"ad_viewed"_s).isEmpty());
        QMetaObject::invokeMethod(window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>(), "clear");
        QTRY_COMPARE(core->all(u"ad_viewed"_s).size(), 1);
    }

    // New posts: at the newest one the chat follows and the ad stays below; at the ad, and further up, nothing moves.
    void newPosts()
    {
        core->ads.insert(thread(Channel), ad(Channel));
        chat(Channel);
        QTRY_VERIFY(item("adCard"));
        const auto post = [this](const QString &body) {
            const int had = list()->property("count").toInt();
            session->incoming(thread(Channel), body);
            QTRY_VERIFY(list()->property("count").toInt() > had);
        };
        for (int i = 0; i < 12; ++i)
            post(u"Beitrag %1\nmit\nmehreren\nZeilen"_s.arg(i));
        QTest::qWait(1300);
        atNewest();
        QVERIFY(onScreen(item("adCard")).top() >= onScreen(list()).bottom() - 1);
        QTRY_COMPARE(api()->thread(thread(Channel)).value(u"unread"_s).toInt(), 0);

        dragUp();
        const qreal adTop = onScreen(item("adCard")).top();
        QVERIFY(adTop < onScreen(list()).bottom() - 100);
        post(u"Während die Anzeige zu sehen ist"_s);
        QCOMPARE(onScreen(item("adCard")).top(), adTop);
        QTest::qWait(1300);
        QCOMPARE(onScreen(item("adCard")).top(), adTop);
        QVERIFY(onScreen(newest()).bottom() <= adTop);
        QVERIFY(!jumpButton());
        // The new post is on screen as well.
        QTRY_COMPARE(api()->thread(thread(Channel)).value(u"unread"_s).toInt(), 0);

        scrollTo(contentY() - 700);
        QTest::qWait(300);
        QVERIFY(jumpButton());
        QQuickItem *read = nullptr;
        QMetaObject::invokeMethod(list(), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, read), Q_ARG(int, 8));
        QVERIFY(read);
        const qreal top = onScreen(read).top();
        post(u"Weiter unten"_s);
        QTest::qWait(1300);
        QCOMPARE(onScreen(read).top(), top);
        QCOMPARE(api()->thread(thread(Channel)).value(u"unread"_s).toInt(), 1);
    }

    void trusted()
    {
        core->ads.insert(thread(Channel), ad(Channel));
        chat(Channel);
        showAd();
        click(item("adButton"));
        QTRY_VERIFY(core->log().contains(u"link_resolve"_s));
        QCOMPARE(core->log().filter(u"ad_viewed"_s, Qt::CaseSensitive).size() + 3, core->log().size());
        QVERIFY(core->log().indexOf(u"ad_clicked"_s) < core->log().indexOf(u"link_resolve"_s));
        QCOMPARE(core->all(u"ad_clicked"_s).first().value(u"media"_s), QJsonValue(false));
        QCOMPARE(core->all(u"link_resolve"_s).first().value(u"url"_s).toString(), u"https://t.me/tuxling_community"_s);
        QTRY_COMPARE(api()->activeThread(), Community);
        QVERIFY(m_opened.isEmpty());
    }

    // The address is shown whole, and opens only when the user agrees.
    void untrusted()
    {
        const QString url = u"https://angebot.example.org/pinguine?von=<b>werbung</b>&n=1"_s;
        core->ads.insert(thread(Channel), ad(Channel, {{u"trusted"_s, false}, {u"url"_s, url}}));
        chat(Channel);
        showAd();
        click(item("adBody"));
        QTRY_VERIFY(popup("adLinkDialog"));
        QCOMPARE(core->all(u"ad_clicked"_s).size(), 1);
        QTRY_VERIFY(item("adAddress"));
        QCOMPARE(text("adAddress"), url);
        QCOMPARE(item("adAddress")->property("textFormat").toInt(), int(Qt::PlainText));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!popup("adLinkDialog"));
        rest();
        QVERIFY(m_opened.isEmpty());

        click(item("adButton"));
        QTRY_VERIFY(popup("adLinkDialog"));
        act(popup("adLinkDialog"), "customFooterActions", u"Open"_s);
        QTRY_COMPARE(m_opened.size(), 1);
        QCOMPARE(m_opened.first(), QUrl(url));
        QVERIFY(core->all(u"link_resolve"_s).isEmpty());
        rest();
    }

    void mediaTap_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<bool>("viewer");
        QTest::newRow("image") << u"image"_s << false;
        QTest::newRow("animation") << u"animation"_s << false;
        QTest::newRow("video") << u"video"_s << true;
    }
    void mediaTap()
    {
        QFETCH(QString, kind);
        QFETCH(bool, viewer);
        core->ads.insert(thread(Channel), ad(Channel, {{u"media"_s, media(kind)}}));
        chat(Channel);
        showAd();
        click(item("adMedia"));
        QTRY_COMPARE(core->all(u"ad_clicked"_s).size(), 1);
        QCOMPARE(core->all(u"ad_clicked"_s).first().value(u"media"_s), QJsonValue(true));
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        if (viewer) {
            QTRY_COMPARE(layers->property("depth").toInt(), 2);
            QTest::qWait(300);
            QVERIFY(core->all(u"link_resolve"_s).isEmpty());
        } else {
            QTRY_COMPARE(core->all(u"link_resolve"_s).size(), 1);
            QCOMPARE(layers->property("depth").toInt(), 1);
        }
    }

    void menu()
    {
        core->ads.insert(thread(Channel), ad(Channel, {{u"can_report"_s, false}}));
        chat(Channel);
        showAd();
        click(item("adMenuButton"));
        QTRY_VERIFY(popup("adMenu"));
        QCOMPARE(shownActions(popup("adMenu")), QStringList{u"Sponsor info"_s});
        act(popup("adMenu"), "actions", u"Sponsor info"_s);
        QTRY_COMPARE(text("adSponsorInfo"), u"Musterfirma, erfunden"_s);
        QTest::keyClick(window, Qt::Key_Escape);
        rest();

        // A long press opens it as well and does not open the ad.
        const QPoint at = onScreen(item("adTitle")).center().toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, at);
        QTest::qWait(1000);
        QTest::mouseRelease(window, Qt::LeftButton, {}, at);
        QTRY_VERIFY(popup("adMenu"));
        QVERIFY(core->all(u"ad_clicked"_s).isEmpty());
        QMetaObject::invokeMethod(popup("adMenu"), "close");
        rest();

        // Nothing to offer, no button
        core->ads.insert(thread(Channel), ad(Channel, {{u"can_report"_s, false}, {u"sponsor_info"_s, QString()}}));
        chat(Channel);
        showAd();
        QVERIFY(!item("adMenuButton"));
    }

    void report_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("message");
        QTest::addColumn<bool>("stays");
        QTest::newRow("reported") << u"reported"_s << u"Thank you, the ad was reported."_s << false;
        QTest::newRow("hidden") << u"hidden"_s << u"Ads are hidden from now on."_s << false;
        QTest::newRow("expired") << u"expired"_s << u"This ad is no longer shown."_s << false;
        QTest::newRow("premium") << u"premium_required"_s << u"Only subscribers of Telegram Premium can hide ads."_s << true;
    }
    void report()
    {
        QFETCH(QString, state);
        QFETCH(QString, message);
        QFETCH(bool, stays);
        const auto choose = [](const QString &title, const QString &id, const QString &text) {
            return QJsonObject{{u"state"_s, u"choose"_s}, {u"title"_s, title}, {u"options"_s, QJsonArray{QJsonObject{{u"id"_s, id}, {u"text"_s, text}}}}};
        };
        core->reports = {{QString(), choose(u"Was ist?"_s, u"x"_s, u"Etwas anderes"_s)}, {u"x"_s, choose(u"Genauer?"_s, u"y"_s, u"Falsche Angaben"_s)},
                         {u"y"_s, {{u"state"_s, state}}}};
        core->ads.insert(thread(Channel), ad(Channel));
        chat(Channel);
        showAd();
        click(item("adMenuButton"));
        QTRY_VERIFY(popup("adMenu"));
        act(popup("adMenu"), "actions", u"Report ad"_s);
        QTRY_VERIFY(popup("adReportDialog"));
        QCOMPARE(popup("adReportDialog")->property("title").toString(), u"Was ist?"_s);
        QTRY_COMPARE(text("adReportOption"), u"Etwas anderes"_s);
        QTest::qWait(400);
        click(item("adReportOption"));
        QTRY_COMPARE(text("adReportOption"), u"Falsche Angaben"_s);
        QCOMPARE(popup("adReportDialog")->property("title").toString(), u"Genauer?"_s);
        click(item("adReportOption"));
        QTRY_VERIFY(!popup("adReportDialog"));
        QTRY_VERIFY(shows(window->contentItem(), message));
        QStringList options;
        for (const auto &c : core->all(u"ad_report"_s))
            options << c.value(u"option"_s).toString();
        QCOMPARE(options, (QStringList{QString(), u"x"_s, u"y"_s}));
        rest();
        if (stays) {
            QVERIFY(item("adCard"));
        } else {
            QTRY_VERIFY(!item("adCard"));
            QTest::qWait(200);
            atNewest();
        }
    }

    // A bar above the messages of a bot, not over them.
    void bot()
    {
        core->ads.insert(thread(Bot), ad(Bot, {{u"recommended"_s, true}, {u"media"_s, media(u"image"_s)}}));
        core->held = true;
        chat(Bot);
        for (int i = 0; i < 12; ++i)
            session->incoming(thread(Bot), u"Notiz %1\nmit\nmehreren\nZeilen"_s.arg(i));
        QTRY_VERIFY(list()->property("count").toInt() >= 13);
        QTest::qWait(1300);
        atNewest();
        QVERIFY(!item("adBar"));
        const qreal newestTop = onScreen(newest()).top();
        core->release();
        QTRY_VERIFY(item("adBar"));
        QTRY_COMPARE(core->all(u"ad_viewed"_s).size(), 1);
        QCOMPARE(onScreen(newest()).top(), newestTop);
        QVERIFY(onScreen(item("adBar")).height() > 20);
        QCOMPARE(onScreen(item("adBar")).bottom(), onScreen(list()).top());
        QCOMPARE(text("adLabel"), u"Recommended"_s);
        QVERIFY(onScreen(item("adPhoto")).left() > onScreen(item("adBody")).right());
        QVERIFY(!item("adCard"));
        click(item("adBody"));
        QTRY_COMPARE(core->all(u"link_resolve"_s).size(), 1);

        // Scrolled up when it comes
        core->ads.insert(thread(Bot), ad(Bot));
        core->held = true;
        chat(Bot);
        dragDown();
        QQuickItem *read = nullptr;
        QMetaObject::invokeMethod(list(), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, read), Q_ARG(int, 5));
        QVERIFY(read);
        const qreal top = onScreen(read).top();
        core->release();
        QTRY_VERIFY(item("adBar"));
        QTest::qWait(500);
        QCOMPARE(text("adLabel"), u"Ad"_s);
        QCOMPARE(onScreen(read).top(), top);
    }
    void search()
    {
        core->searchAds = {QJsonObject{{u"id"_s, u"s1"_s}, {u"thread"_s, session->core()->query({{u"q"_s, u"thread"_s}, {u"thread"_s, Community}})},
                                       {u"sponsor_info"_s, u"Verein"_s}, {u"additional_info"_s, QString()}}};
        QMetaObject::invokeMethod(window, "closeThread");
        rest();
        core->commands.clear();
        click(item("listSearchButton"));
        QTRY_VERIFY(item("listSearchField"));
        QTest::qWait(600);
        QVERIFY(core->commands.isEmpty() && !item("adHit"));
        item("listSearchField")->setProperty("text", u"tux"_s);
        QTRY_COMPARE(core->all(u"ads_search"_s).size(), 1);
        QCOMPARE(core->all(u"ads_search"_s).first().value(u"text"_s).toString(), u"tux"_s);
        QTRY_VERIFY(item("adHitRow"));
        QCOMPARE(item("adHitRow")->property("trailingText").toString(), u"Sponsored"_s);
        QCOMPARE(item("adHitRow")->property("name").toString(), u"Tuxling Community"_s);
        QTRY_COMPARE(core->all(u"ad_viewed"_s).size(), 1);
        QVERIFY(!core->all(u"ad_viewed"_s).first().contains(u"thread"_s));
        // After the own chats, before what else was found
        for (QQuickItem *hit : items("messageHit") + items("publicHit"))
            QVERIFY(onScreen(hit).top() >= onScreen(item("adHitRow")).bottom());
        QVERIFY(onScreen(item("adHitRow")).top() > onScreen(item("threadList")).top() + 40);

        click(item("adMenuButton"));
        QTRY_VERIFY(popup("adMenu"));
        QCOMPARE(shownActions(popup("adMenu")), (QStringList{u"Sponsor info"_s, u"Report ad"_s}));
        core->reports = {{QString(), {{u"state"_s, u"expired"_s}}}};
        act(popup("adMenu"), "actions", u"Report ad"_s);
        QTRY_VERIFY(!item("adHit"));
        QVERIFY(!core->all(u"ad_report"_s).first().contains(u"thread"_s));
        rest();

        item("listSearchField")->setProperty("text", u"tuxl"_s);
        QTRY_VERIFY(item("adHitRow"));
        rest();
        click(item("adHitRow"));
        QTRY_COMPARE(core->all(u"ad_clicked"_s).size(), 1);
        QVERIFY(!core->all(u"ad_clicked"_s).first().contains(u"thread"_s));
        QTRY_COMPARE(api()->activeThread(), Community);

        QMetaObject::invokeMethod(window, "closeThread");
        rest();
        item("listSearchField")->setProperty("text", QString());
        QTRY_VERIFY(!item("adHit"));
        QCOMPARE(core->all(u"ads_search"_s).size(), 2);
    }

    void noWarnings()
    {
        const QStringList bad = g_log.filter(u"org/teleling"_s).filter(QRegularExpression(u"Error|Unable|undefined|loop"_s));
        QVERIFY2(bad.isEmpty(), qPrintable(bad.join(u'\n')));
    }
};

QTEST_MAIN(TestAds)
#include "tst_ads.moc"
