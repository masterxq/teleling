// SPDX-License-Identifier: GPL-3.0-or-later
// Bots on the real QML with taps: buttons below messages, keyboards, "Start" and commands. The bots of the demo answer;
// this test records the commands and stands in where they do not suffice: late and failing answers, other keyboards.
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
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonObject>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QPointer>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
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

class BotCore : public CoreBackend
{
    Q_OBJECT
public:
    explicit BotCore(CoreBackend *inner, QObject *parent)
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

    // Buttons wait for answer().
    bool held = false;
    // By command: the error it fails with.
    QHash<QString, QString> errors;
    // By thread, instead of the real one.
    QHash<QString, QJsonObject> keyboards;
    QList<QJsonObject> commands;

    void answer(const QString &text, bool alert, const QString &url = {})
    {
        QVERIFY(!m_waiting.isEmpty());
        deliver({{u"ev"_s, u"result"_s}, {u"id"_s, m_waiting.takeFirst()}, {u"cmd"_s, u"button_press"_s}, {u"ok"_s, true}, {u"error"_s, QString()},
                 {u"data"_s, QJsonObject{{u"text"_s, text}, {u"alert"_s, alert}, {u"url"_s, url}}}});
    }
    QJsonObject thread(const QString &id) { return query({{u"q"_s, u"thread"_s}, {u"thread"_s, id}}).toObject(); }
    void updated(const QString &id) { deliver({{u"ev"_s, u"thread_updated"_s}, {u"thread"_s, thread(id)}}); }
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
        if (errors.contains(cmd))
            failLater(id, cmd, errors.value(cmd));
        else if (held && cmd == u"button_press"_s)
            m_waiting << id;
        else
            m_ids.insert(m_inner->command(c), id);
        return id;
    }
    QJsonValue runQuery(const QJsonObject &q) override
    {
        const QJsonValue out = m_inner->query(q);
        const QString id = q.value(u"thread"_s).toString();
        if (q.value(u"q"_s) != u"thread"_s || !keyboards.contains(id))
            return out;
        QJsonObject thread = out.toObject();
        thread.insert(u"keyboard"_s, keyboards.value(id));
        return thread;
    }
    bool stopCore() override { return true; }

private:
    CoreBackend *m_inner;
    QHash<qint64, qint64> m_ids;
    QList<qint64> m_waiting;
    qint64 m_id = 0;
};
}

class TestBots : public QObject
{
    Q_OBJECT

    const QString Bot = u"Notepad"_s;
    const QString Group = u"Hiking group"_s;
    const QString NewBotLink = u"https://t.me/sample_weather_bot?start=from_notepad"_s;

    DemoSession *session = nullptr;
    BotCore *core = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    QPointingDevice *touch = nullptr;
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
    static QRectF onScreen(QQuickItem *i) { return i->mapRectToScene(QRectF(0, 0, i->width(), i->height())); }
    // The button with this text once it rests: lists and pages still glide on a slow machine.
    QQuickItem *button(const QString &text, const char *name = "botButton") const
    {
        QPointer<QQuickItem> last;
        QRectF at;
        for (int same = 0, tries = 0; tries < 100; ++tries) {
            const auto all = items(name);
            const auto it = std::find_if(all.cbegin(), all.cend(), [&](QQuickItem *b) { return b->property("text").toString() == text; });
            QQuickItem *found = it == all.cend() ? nullptr : *it;
            const QRectF now = found ? onScreen(found) : QRectF();
            same = found && found == last && now == at && !modalShown() ? same + 1 : 0;
            if (same >= 4)
                return found;
            last = found;
            at = now;
            QTest::qWait(60);
        }
        return nullptr;
    }
    void tapAt(const QPoint &pt)
    {
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTest::qWait(60);
        QTest::touchEvent(window, touch).release(0, pt, window);
    }
    void tap(QQuickItem *target)
    {
        QVERIFY(target);
        const QPointF center = onScreen(target).center();
        QVERIFY2(QRectF(QPointF(), QSizeF(window->size())).contains(center), "on screen");
        tapAt(center.toPoint());
    }
    void tap(const QString &text)
    {
        QQuickItem *b = button(text);
        QVERIFY2(b, qPrintable(text));
        tap(b);
    }
    // Whether the button shows that it waits.
    bool busy(const QString &text) const
    {
        QList<QQuickItem *> spinner;
        collect(button(text), u"botButtonBusy"_s, spinner);
        return !spinner.isEmpty();
    }
    QString notice() const
    {
        const auto *n = window->findChild<QObject *>(u"confirmation"_s);
        return n && n->property("opened").toBool() ? n->property("text").toString() : QString();
    }
    QObject *page() const { return window->property("chatPage").value<QObject *>(); }
    QObject *composer() const
    {
        QQuickItem *at = item("composerField");
        while (at && at->metaObject()->indexOfProperty("keyboardOpen") < 0)
            at = at->parentItem();
        return at;
    }
    QString placeholder() const { return item("composerField") ? item("composerField")->property("placeholderText").toString() : QString(); }
    bool keyboardOpen() const { return item("botKeyboard") != nullptr; }
    // The chat would take the system back for itself.
    bool takesBack() const { return page()->findChild<QObject *>(u"chatSystemBack"_s)->property("active").toBool(); }
    void back()
    {
        QVERIFY(takesBack());
        QMetaObject::invokeMethod(page()->findChild<QObject *>(u"chatSystemBack"_s), "triggered");
    }
    // Opens the chat anew.
    void chat(const QString &id)
    {
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        if (layers->property("depth").toInt() > 1)
            QMetaObject::invokeMethod(layers, "clear");
        rest();
        QMetaObject::invokeMethod(window, "closeThread");
        rest();
        core->commands.clear();
        QVERIFY(QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, id)));
        QTRY_COMPARE(api()->activeThread(), id);
        rest();
    }
    // The message with all kinds of buttons; what other tests wrote is below it.
    void showButtons()
    {
        QTRY_VERIFY(item("messageList") && item("messageList")->property("count").toInt() > 0);
        qint64 id = 0;
        const auto messages = core->query({{u"q"_s, u"messages"_s}, {u"thread"_s, thread(Bot)}, {u"limit"_s, 100}}).toArray();
        for (const auto &m : messages) {
            if (!m.toObject().value(u"buttons"_s).toArray().isEmpty())
                id = m.toObject().value(u"id"_s).toInteger();
        }
        QVERIFY(id != 0);
        // The list holds the newest message for a second.
        QTest::qWait(1300);
        QMetaObject::invokeMethod(page(), "showMessage", Q_ARG(QVariant, double(id)));
        QVERIFY(button(u"Short notice"_s));
    }
    void say(const QString &text)
    {
        QVERIFY(composer());
        composer()->setProperty("text", text);
        QMetaObject::invokeMethod(composer(), "send", Q_ARG(QVariant, QVariant()));
    }
    static QJsonObject keyboard(qint64 id, const QList<QJsonArray> &keys)
    {
        QJsonArray rows;
        for (const auto &row : keys)
            rows.append(row);
        return {{u"message_id"_s, id}, {u"rows"_s, rows}, {u"one_time"_s, false}, {u"persistent"_s, false}, {u"force_reply"_s, false},
                {u"placeholder"_s, u"One <b>line</b>\nonly"_s}};
    }
    static QJsonObject key(const QString &text, const QString &kind = u"text"_s) { return {{u"text"_s, text}, {u"kind"_s, kind}}; }

public Q_SLOTS:
    void opened(const QUrl &url) { m_opened << url; }

private Q_SLOTS:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler(keepLog);
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(u"org.kde.breeze"_s);
        QCoreApplication::setOrganizationName(u"teleling-test"_s);
        QCoreApplication::setApplicationName(u"tst_bots"_s);
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        QDesktopServices::setUrlHandler(u"https"_s, this, "opened");
        touch = QTest::createTouchDevice();

        session = new DemoSession(DemoSession::Options(), this);
        core = new BotCore(session->core(), this);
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
        QTRY_VERIFY(!thread(Bot).isEmpty());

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
        core->errors.clear();
        core->keyboards.clear();
        m_opened.clear();
    }
    // Whatever a button does stays out of the log.
    void cleanup()
    {
        for (const QString &line : std::as_const(g_log)) {
            for (const char *content : {"Noted.", "three notes", "secret", "TUX-2026", "notes.example.org", "from_notepad"})
                QVERIFY2(!line.contains(QLatin1String(content)), qPrintable(line));
        }
    }

    // Rows as sent, equally wide, large enough for a finger, not wider than a bubble may be.
    void layout()
    {
        chat(thread(Bot));
        showButtons();
        QQuickItem *left = button(u"Short notice"_s);
        QQuickItem *right = button(u"Dialog"_s);
        QVERIFY(left && right);
        QCOMPARE(onScreen(left).top(), onScreen(right).top());
        QVERIFY(qAbs(left->width() - right->width()) <= 1);
        QVERIFY(onScreen(right).left() > onScreen(left).right());
        for (QQuickItem *b : items("botButton"))
            QVERIFY(b->height() >= 44 && onScreen(b).left() >= 0 && onScreen(b).right() <= window->width() * 0.85);
    }

    // The pressed button waits and takes no second tap, others can be pressed; no tap opens the menu of the message.
    void press()
    {
        chat(thread(Bot));
        showButtons();
        core->held = true;
        tap(u"Short notice"_s);
        QTRY_VERIFY(busy(u"Short notice"_s));
        QVERIFY(!busy(u"Dialog"_s));
        tap(u"Short notice"_s);
        QTest::qWait(300);
        QCOMPARE(core->all(u"button_press"_s).size(), 1);
        tap(u"Dialog"_s);
        QTRY_COMPARE(core->all(u"button_press"_s).size(), 2);
        const QJsonObject second = core->all(u"button_press"_s).last();
        QCOMPARE(second.value(u"row"_s).toInt(), 0);
        QCOMPARE(second.value(u"column"_s).toInt(), 1);

        // Between two buttons
        QQuickItem *left = button(u"Short notice"_s);
        QQuickItem *right = button(u"Dialog"_s);
        QVERIFY(left && right);
        tapAt(QPointF((onScreen(left).right() + onScreen(right).left()) / 2, onScreen(left).center().y()).toPoint());
        QTest::qWait(700);
        QVERIFY(!modalShown());
        QVERIFY(core->all(u"message_properties"_s).isEmpty());

        core->answer(u"A secret <b>word</b>"_s, false);
        QTRY_VERIFY(!busy(u"Short notice"_s));
        QVERIFY(notice().contains(u"secret"_s));
        QVERIFY2(!notice().contains(u"<b>"_s), "no markup");
        QVERIFY(busy(u"Dialog"_s));
        core->answer(u"Another secret <b>word</b>"_s, true);
        QTRY_VERIFY(popup("botAnswerDialog"));
        QTRY_COMPARE(text("botAnswer"), u"Another secret <b>word</b>"_s);
        QCOMPARE(item("botAnswer")->property("textFormat").toInt(), int(Qt::PlainText));
        QTest::keyClick(window, Qt::Key_Escape);
        rest();
        QVERIFY(!busy(u"Dialog"_s));
    }

    // The real answers of the demo: a notice, a dialog, a changed message, none at all.
    void answers()
    {
        chat(thread(Bot));
        showButtons();
        tap(u"Short notice"_s);
        QTRY_COMPARE(notice(), u"Noted."_s);
        tap(u"Dialog"_s);
        QTRY_VERIFY(text("botAnswer").startsWith(u"You have three notes."_s));
        QTest::keyClick(window, Qt::Key_Escape);
        rest();
        tap(u"No answer"_s);
        QTRY_COMPARE(notice(), u"The bot does not answer."_s);
        tap(u"Change this message"_s);
        QVERIFY(button(u"Change it back"_s));
        tap(u"Change it back"_s);
        QVERIFY(button(u"Short notice"_s));
        QTRY_VERIFY(!busy(u"Short notice"_s));

        core->errors.insert(u"button_press"_s, u"offline"_s);
        tap(u"Dialog"_s);
        QTRY_VERIFY(notice().contains(u"connection"_s));
    }

    // Nothing to show; an answer that comes after the chat was left.
    void silentAnswers()
    {
        chat(thread(Bot));
        showButtons();
        core->held = true;
        tap(u"Dialog"_s);
        QTRY_VERIFY(busy(u"Dialog"_s));
        QTRY_VERIFY_WITH_TIMEOUT(notice().isEmpty(), 10000);
        core->answer({}, true);
        QTRY_VERIFY(!busy(u"Dialog"_s));
        QVERIFY(notice().isEmpty() && !modalShown());

        tap(u"Dialog"_s);
        QTRY_COMPARE(core->all(u"button_press"_s).size(), 2);
        QMetaObject::invokeMethod(window, "closeThread");
        rest();
        core->answer(u"secret"_s, true, u"https://notes.example.org/late"_s);
        QTest::qWait(500);
        QVERIFY(!modalShown() && notice().isEmpty() && core->all(u"link_resolve"_s).isEmpty());
    }

    // Outside Telegram only after the whole address was shown, also when it comes with an answer.
    void links_data()
    {
        QTest::addColumn<QString>("label");
        QTest::addColumn<QString>("url");
        QTest::newRow("button") << u"Visit website"_s << u"https://notes.example.org/help"_s;
        QTest::newRow("answer") << u"Answer with a link"_s << u"https://notes.example.org/list"_s;
    }
    void links()
    {
        QFETCH(QString, label);
        QFETCH(QString, url);
        chat(thread(Bot));
        showButtons();
        tap(label);
        QTRY_VERIFY(popup("linkQuestion"));
        QCOMPARE(core->all(u"link_resolve"_s).size(), 1);
        QTRY_COMPARE(text("linkAddress"), url);
        QTest::keyClick(window, Qt::Key_Escape);
        rest();
        QVERIFY(m_opened.isEmpty());
        tap(label);
        QTRY_VERIFY(popup("linkQuestion"));
        act(popup("linkQuestion"), "customFooterActions", u"Open"_s);
        QTRY_COMPARE(m_opened, QList<QUrl>{QUrl(url)});
        rest();
    }

    void otherKinds()
    {
        chat(thread(Bot));
        showButtons();
        tap(u"Copy the code"_s);
        QTRY_COMPARE(notice(), u"Copied"_s);
        QCOMPARE(QGuiApplication::clipboard()->text(), u"TUX-2026"_s);
        tap(u"Open web app"_s);
        QTRY_COMPARE(notice(), u"Teleling cannot do this yet."_s);
        QVERIFY(m_opened.isEmpty() && core->all(u"button_press"_s).isEmpty());
        tap(u"Ask Mia"_s);
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        QTRY_VERIFY(layers->property("depth").toInt() > 1);
        rest();
    }

    // The keyboard opens with its message, goes with back before the chat does, and stays away then.
    void keys()
    {
        chat(thread(Bot));
        QVERIFY(!item("keyboardButton"));
        say(u"/start"_s);
        QTRY_VERIFY(keyboardOpen());
        QCOMPARE(placeholder(), u"Write a note"_s);
        QVERIFY(!item("composerField")->hasActiveFocus());
        QVERIFY(button(u"Create a poll"_s));
        QVERIFY(onScreen(item("botKeyboard")).top() >= onScreen(item("composerField")).bottom());

        tap(u"All notes"_s);
        QTRY_COMPARE(core->all(u"keyboard_press"_s).size(), 1);
        QCOMPARE(core->all(u"keyboard_press"_s).first().value(u"column"_s).toInt(), 1);
        tap(u"Create a poll"_s);
        QTRY_COMPARE(notice(), u"Teleling cannot do this yet."_s);

        // The message field takes its place, as the on-screen keyboard would.
        tap(item("composerField"));
        QTRY_VERIFY(!keyboardOpen());
        QVERIFY(item("composerField")->hasActiveFocus());
        tap(button(u"Show the keyboard of the bot"_s, "keyboardButton"));
        QTRY_VERIFY(keyboardOpen());
        QVERIFY(!item("composerField")->hasActiveFocus());

        back();
        QTRY_VERIFY(!keyboardOpen());
        QCOMPARE(api()->activeThread(), thread(Bot));
        QVERIFY(!takesBack());
        core->updated(thread(Bot));
        chat(thread(Bot));
        QTest::qWait(500);
        QVERIFY(!keyboardOpen() && item("keyboardButton"));
        QVERIFY(core->all(u"keyboard_hide"_s).isEmpty());
    }

    // For one press only.
    void oneTime()
    {
        chat(thread(Bot));
        say(u"/confirm"_s);
        QTRY_VERIFY(keyboardOpen() && button(u"Yes"_s));
        tap(u"Yes"_s);
        QTRY_VERIFY(!keyboardOpen() && !item("keyboardButton"));
    }

    void keyChanged()
    {
        core->errors.insert(u"keyboard_press"_s, u"not_found"_s);
        core->keyboards.insert(thread(Bot), keyboard(71, {QJsonArray{key(u"Old key"_s)}}));
        chat(thread(Bot));
        QTRY_VERIFY(keyboardOpen());
        QVERIFY(!placeholder().contains(u'\n') && !placeholder().contains(u"<b>"_s));
        tap(u"Old key"_s);
        QTRY_COMPARE(notice(), u"The bot has changed its keyboard meanwhile."_s);
    }

    // An update of the chat between press and release does not lose the tap.
    void updateWhilePressed()
    {
        core->errors.insert(u"keyboard_press"_s, u"offline"_s);
        core->keyboards.insert(thread(Bot), keyboard(72, {QJsonArray{key(u"Only key"_s)}}));
        chat(thread(Bot));
        QTRY_VERIFY(keyboardOpen());
        QQuickItem *only = button(u"Only key"_s);
        QVERIFY(only);
        const QPoint pt = onScreen(only).center().toPoint();
        QTest::touchEvent(window, touch).press(0, pt, window);
        core->updated(thread(Bot));
        QTest::qWait(60);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTRY_COMPARE(core->all(u"keyboard_press"_s).size(), 1);
    }

    // Phone number and position: asked every time, nothing leaves before.
    void privateKeys()
    {
        core->errors.insert(u"keyboard_press"_s, u"offline"_s);
        core->errors.insert(u"send"_s, u"offline"_s);
        core->keyboards.insert(thread(Group), keyboard(73, {QJsonArray{key(u"My number"_s, u"phone"_s), key(u"My place"_s, u"location"_s)}}));
        chat(thread(Group));
        QTRY_VERIFY(keyboardOpen());
        for (int i = 0; i < 2; ++i) {
            tap(u"My number"_s);
            QTRY_VERIFY(popup("botPhoneDialog"));
            QTest::keyClick(window, Qt::Key_Escape);
            rest();
            QCOMPARE(core->all(u"keyboard_press"_s).size(), i);
            tap(u"My number"_s);
            QTRY_VERIFY(popup("botPhoneDialog"));
            act(popup("botPhoneDialog"), "customFooterActions", u"Send"_s);
            QTRY_COMPARE(core->all(u"keyboard_press"_s).size(), i + 1);
            rest();
        }
        tap(u"My place"_s);
        QTRY_VERIFY(popup("botLocationDialog"));
        QObject *dialog = popup("botLocationDialog");
        QTest::keyClick(window, Qt::Key_Escape);
        rest();
        QVERIFY(core->all(u"send"_s).isEmpty());
        QMetaObject::invokeMethod(dialog, "confirmed", Q_ARG(QVariant, QVariantMap({{u"lat"_s, 51.79911}, {u"lon"_s, 10.61563}})));
        QCOMPARE(core->all(u"send"_s).size(), 1);
        QCOMPARE(core->all(u"send"_s).first().value(u"reply_to"_s).toInt(), 73);
    }

    // Many keys scroll in at most 40 % of the height.
    void manyKeys()
    {
        QList<QJsonArray> rows;
        for (int i = 0; i < 20; ++i)
            rows << QJsonArray{key(u"Key %1"_s.arg(i)), key(u"A key with a text that is much too long for the width it has, number %1"_s.arg(i))};
        core->keyboards.insert(thread(Bot), keyboard(74, rows));
        chat(thread(Bot));
        QTRY_VERIFY(keyboardOpen());
        QQuickItem *view = item("botKeyboard");
        QTRY_VERIFY(view->height() > window->height() * 0.3);
        QVERIFY(view->height() <= window->height() * 0.4 + 1);
        QVERIFY(view->property("contentHeight").toDouble() > view->height());
        QVERIFY(onScreen(view).bottom() <= window->height());
        for (QQuickItem *b : items("botButton"))
            QVERIFY(b->width() <= window->width() / 2.0);
    }

    // The bot asks for an answer: the message field gives it to that message. Cancelling ends it for good, leaving does not.
    void forceReply_data()
    {
        QTest::addColumn<bool>("answered");
        QTest::newRow("cancelled") << false;
        QTest::newRow("answered") << true;
    }
    void forceReply()
    {
        QFETCH(bool, answered);
        chat(thread(Bot));
        say(u"/note"_s);
        QTRY_COMPARE(placeholder(), u"Your note"_s);
        QTRY_VERIFY(takesBack());
        QVERIFY(!item("keyboardButton"));
        const qint64 asked = core->thread(thread(Bot)).value(u"keyboard"_s).toObject().value(u"message_id"_s).toInteger();
        QVERIFY(asked != 0);

        chat(thread(Group));
        QVERIFY(core->all(u"keyboard_hide"_s).isEmpty());
        chat(thread(Bot));
        QVERIFY(core->all(u"keyboard_hide"_s).isEmpty());
        QTRY_VERIFY(takesBack());
        if (answered) {
            say(u"Buy milk"_s);
            QTRY_VERIFY(!core->all(u"send"_s).isEmpty());
            QCOMPARE(core->all(u"send"_s).last().value(u"reply_to"_s).toInteger(), asked);
            QVERIFY(core->all(u"keyboard_hide"_s).isEmpty());
        } else {
            back();
            QTRY_COMPARE(core->all(u"keyboard_hide"_s).size(), 1);
            QCOMPARE(core->all(u"keyboard_hide"_s).first().value(u"message_id"_s).toInteger(), asked);
        }
        QTRY_COMPARE(placeholder(), u"Message"_s);
        QVERIFY(!takesBack());
    }

    // "/" lists the commands, more letters narrow them down, a tap sends one, a long press only writes it.
    void commandList()
    {
        chat(thread(Bot));
        QTRY_VERIFY(!core->all(u"bot_load"_s).isEmpty());
        tap(item("composerField"));
        QTRY_VERIFY(item("composerField")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Slash);
        QTRY_COMPARE(items("botCommand").size(), 4);
        QTest::keyClick(window, Qt::Key_N);
        QTRY_COMPARE(items("botCommand").size(), 1);
        QQuickItem *note = button(u"/note"_s, "botCommand");
        QVERIFY(note);
        const QPoint at = onScreen(note).center().toPoint();
        QTest::touchEvent(window, touch).press(0, at, window);
        QTRY_COMPARE(text("composerField"), u"/note "_s);
        QTest::touchEvent(window, touch).release(0, at, window);
        QVERIFY(items("botCommand").isEmpty());
        QTest::qWait(300);
        QVERIFY(core->all(u"send"_s).isEmpty());

        composer()->setProperty("text", u"/no"_s);
        tap(button(u"/note"_s, "botCommand"));
        QTRY_COMPARE(core->all(u"send"_s).size(), 1);
        QCOMPARE(core->all(u"send"_s).first().value(u"body"_s).toString(), u"/note"_s);
        QCOMPARE(text("composerField"), QString());
        QVERIFY(items("botCommand").isEmpty());

        // Files that wait are not sent along by accident.
        composer()->setProperty("attachments", QStringList{u"/nonexistent/a.pdf"_s});
        composer()->setProperty("text", u"/no"_s);
        tap(button(u"/note"_s, "botCommand"));
        QTRY_COMPARE(text("composerField"), u"/note "_s);
        QCOMPARE(core->all(u"send"_s).size(), 1);
        composer()->setProperty("attachments", QStringList());
        composer()->setProperty("text", QString());

        chat(thread(Group));
        composer()->setProperty("text", u"/"_s);
        QTest::qWait(200);
        QVERIFY(items("botCommand").isEmpty());
        composer()->setProperty("text", QString());
    }

    // A bot without messages: "Start" instead of the message field; with the parameter of the link that led there.
    void start()
    {
        chat(thread(Bot));
        QVERIFY(!item("startButton"));
        showButtons();
        tap(u"Weather bot"_s);
        QTRY_VERIFY(api()->activeThread() != thread(Bot) && item("startButton"));
        QVERIFY(m_opened.isEmpty() && core->all(u"bot_start"_s).isEmpty());
        const QString bot = api()->activeThread();
        QVERIFY(!item("composerField"));
        QTRY_VERIFY(text("botDescription").startsWith(u"Tells you the weather"_s));

        // Left and come back without the link: still not started, but no parameter.
        chat(bot);
        QTRY_VERIFY(item("startButton"));
        core->errors.insert(u"bot_start"_s, u"offline"_s);
        tap(button(u"Start"_s, "startButton"));
        QTRY_COMPARE(core->all(u"bot_start"_s).size(), 1);
        QVERIFY(!core->all(u"bot_start"_s).first().contains(u"parameter"_s));
        QTRY_VERIFY(item("startButton")->isEnabled());

        core->errors.clear();
        QMetaObject::invokeMethod(window, "openTelegramLink", Q_ARG(QVariant, NewBotLink));
        QTRY_COMPARE(page()->property("startParameter").toString(), u"from_notepad"_s);
        tap(button(u"Start"_s, "startButton"));
        QTRY_COMPARE(core->all(u"bot_start"_s).size(), 2);
        QCOMPARE(core->all(u"bot_start"_s).last().value(u"parameter"_s).toString(), u"from_notepad"_s);
        QTRY_VERIFY(item("composerField") && !item("startButton"));

        // Started: the same link offers it again, opening the chat does not.
        chat(bot);
        QTRY_VERIFY(item("composerField"));
        QVERIFY(!item("startButton"));
        QMetaObject::invokeMethod(window, "openTelegramLink", Q_ARG(QVariant, NewBotLink));
        QTRY_VERIFY(item("startButton"));
    }
};

QTEST_MAIN(TestBots)
#include "tst_bots.moc"
