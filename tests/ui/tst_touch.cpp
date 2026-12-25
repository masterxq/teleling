// SPDX-License-Identifier: GPL-3.0-or-later
// Touch input on the real QML in the demo mode: a tap opens a chat without any menu, a long press or a right
// click opens the menu; a tap on a person in a group shows that person.
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"

#include <functional>

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QImage>
#include <QJSValue>
#include <QJsonArray>
#include <QPointer>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTest>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

class TestTouch : public QObject
{
    Q_OBJECT

    DemoSession *session = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;
    QPointingDevice *touch = nullptr;

    QObject *find(const char *name) const
    {
        return window->findChild<QObject *>(QString::fromLatin1(name));
    }

    // Visible delegate of a ListView found by object name (below the open chat page when there is one: closed ones
    // may still exist until they are deleted).
    QQuickItem *rowOf(const char *listName, int row) const
    {
        auto *chat = window->property("chatPage").value<QObject *>();
        QObject *list = chat ? chat->findChild<QObject *>(QString::fromLatin1(listName)) : nullptr;
        if (!list)
            list = find(listName);
        if (!list)
            return nullptr;
        QQuickItem *item = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item), Q_ARG(int, row));
        return item;
    }

    // The same once it rests: on a slow machine a page that was just closed still slides out over the list, and the
    // list may still be building its rows anew.
    QQuickItem *restingRow(const char *listName, int row) const
    {
        QPointer<QQuickItem> last;
        QPoint at;
        for (int same = 0, tries = 0; tries < 100; ++tries) {
            QQuickItem *item = rowOf(listName, row);
            const bool rests = item && item == last && centerOf(item) == at && !window->property("chatPage").value<QObject *>();
            same = rests ? same + 1 : 0;
            if (same >= 5)
                return item;
            last = item;
            at = item ? centerOf(item) : QPoint();
            QTest::qWait(100);
        }
        return nullptr;
    }

    // The middle of an item; of a message's bubbleItem the middle of the visible bubble, which can be narrower.
    QPoint centerOf(QQuickItem *item) const
    {
        QQuickItem *row = item;
        while (row && row->property("bubbleItem").value<QQuickItem *>() != item)
            row = row->parentItem();
        QVariant visible;
        if (row && QMetaObject::invokeMethod(row, "focusRect", Q_RETURN_ARG(QVariant, visible)))
            return item->mapToScene(visible.toRectF().center()).toPoint();
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }

    void tap(QQuickItem *item)
    {
        const QPoint pt = centerOf(item);
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTest::qWait(80);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(300);
    }

    void longPress(QQuickItem *item)
    {
        const QPoint pt = centerOf(item);
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTest::qWait(1500);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(300);
    }

    // Page on top of the window's layers (full-window pages such as the person view), or null.
    QQuickItem *topLayer() const
    {
        auto *pageStack = window->property("pageStack").value<QObject *>();
        auto *layers = pageStack ? pageStack->property("layers").value<QObject *>() : nullptr;
        return layers && layers->property("depth").toInt() > 1 ? layers->property("currentItem").value<QQuickItem *>() : nullptr;
    }

    // Visible items with an object name, through the item tree (Repeater rows are not QObject children).
    static void itemsNamed(QQuickItem *item, const QString &name, QList<QQuickItem *> &out)
    {
        if (!item || !item->isVisible())
            return;
        if (item->objectName() == name)
            out << item;
        for (QQuickItem *child : item->childItems())
            itemsNamed(child, name, out);
    }

    // A list property of a QML item (a JS array arrives as QJSValue).
    static QVariantList listOf(QObject *o, const char *name)
    {
        const QVariant v = o->property(name);
        if (v.metaType() == QMetaType::fromType<QJSValue>())
            return v.value<QJSValue>().toVariant().toList();
        return v.toList();
    }

    // Visible items below item that match, through the item tree.
    static void itemsWhere(QQuickItem *item, const std::function<bool(QQuickItem *)> &match, QList<QQuickItem *> &out)
    {
        if (!item || !item->isVisible())
            return;
        if (match(item))
            out << item;
        for (QQuickItem *child : item->childItems())
            itemsWhere(child, match, out);
    }

    QObject *chatPage() const
    {
        return window->property("chatPage").value<QObject *>();
    }

    void openChat(const char *title)
    {
        // From the newest message, as if the chat had just been opened.
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QString::fromLatin1(title))));
        QTest::qWait(800);
        QTRY_VERIFY(!window->property("pageStack").value<QObject *>()->property("columnView").value<QObject *>()->property("moving").toBool());
        QTRY_VERIFY(rowOf("messageList", 0));
        // The chat stays at its newest message for a moment after it opened.
        QTest::qWait(800);
    }

    // The first message row on screen (from the newest) that matches.
    QQuickItem *messageRow(const std::function<bool(QQuickItem *)> &match) const
    {
        auto *list = chatPage() ? chatPage()->findChild<QQuickItem *>(QStringLiteral("messageList")) : nullptr;
        for (int i = 0; list && i < 60; ++i) {
            QQuickItem *row = rowOf("messageList", i);
            if (!row || !match(row))
                continue;
            QQuickItem *bubble = bubbleOf(row);
            const QPointF top = bubble->mapToItem(list, QPointF(0, 0));
            if (top.y() >= 0 && top.y() + bubble->height() <= list->height())
                return row;
        }
        return nullptr;
    }

    static QQuickItem *bubbleOf(QQuickItem *row)
    {
        return row ? row->property("bubbleItem").value<QQuickItem *>() : nullptr;
    }

    QObject *composerOf(QObject *chat) const
    {
        for (auto *o : chat->findChildren<QObject *>()) {
            if (QByteArray(o->metaObject()->className()).startsWith("Composer_QMLTYPE"))
                return o;
        }
        return nullptr;
    }

    // Brings a row of the open chat to the middle of the list.
    void scrollTo(int row)
    {
        auto *list = chatPage()->findChild<QQuickItem *>(QStringLiteral("messageList"));
        list->setProperty("followNewest", false);
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, row), Q_ARG(int, 1 /* ListView.Center */));
        QTest::qWait(300);
    }

    void tapAt(const QPoint &pt)
    {
        QTest::touchEvent(window, touch).press(0, pt, window);
        QTest::qWait(80);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(300);
    }

    QQuickItem *focusPart(const char *name) const
    {
        QList<QQuickItem *> out;
        itemsNamed(window->contentItem(), QString::fromLatin1(name), out);
        return out.value(0);
    }

    // The open message menu: bubble, reactions and card inside the window, none over another.
    void checkMenuPlacement(const QString &what)
    {
        const QRectF win(0, 0, window->width(), window->height());
        QList<QPair<QString, QRectF>> parts;
        for (const char *name : {"focusBubble", "focusReactions", "focusCard"}) {
            QQuickItem *part = focusPart(name);
            if (!part)
                continue;
            const QRectF r = part->mapRectToScene(QRectF(0, 0, part->width(), part->height()));
            QVERIFY2(r.width() > 0 && r.height() > 0, qPrintable(what + QLatin1Char(' ') + QString::fromLatin1(name) + QStringLiteral(" is empty")));
            QVERIFY2(win.adjusted(-0.5, -0.5, 0.5, 0.5).contains(r),
                     qPrintable(QStringLiteral("%1: %2 (%3,%4 %5x%6) leaves the window").arg(what, QString::fromLatin1(name))
                                    .arg(r.x()).arg(r.y()).arg(r.width()).arg(r.height())));
            parts.append({QString::fromLatin1(name), r});
        }
        QVERIFY2(parts.size() >= 2, qPrintable(what + QStringLiteral(": bubble and card")));
        for (int i = 0; i < parts.size(); ++i) {
            for (int j = i + 1; j < parts.size(); ++j) {
                const QRectF overlap = parts[i].second.intersected(parts[j].second);
                QVERIFY2(overlap.width() < 1 || overlap.height() < 1,
                         qPrintable(QStringLiteral("%1: %2 covers %3").arg(what, parts[i].first, parts[j].first)));
            }
        }
        // The card shows at least a few rows (or all of it).
        QQuickItem *card = focusPart("focusCard");
        QVERIFY2(card->height() >= std::min<qreal>(card->implicitHeight(), 100) - 1, qPrintable(what + QStringLiteral(": card too small")));
    }

    bool opened(const char *popup) const
    {
        QObject *o = find(popup);
        return o && o->property("opened").toBool();
    }

    void closePopup(const char *popup)
    {
        if (QObject *o = find(popup))
            QMetaObject::invokeMethod(o, "close");
        QTest::qWait(300);
    }

    // The visible header button of a page action, found through the action it shows.
    // (Kirigami's toolbar builds them outside the QObject tree: walk the items.)
    static QQuickItem *buttonOf(QQuickItem *item, QObject *action)
    {
        if (!item || !item->isVisible())
            return nullptr;
        if (item->width() > 0 && item->property("action").value<QObject *>() == action)
            return item;
        for (QQuickItem *child : item->childItems()) {
            if (QQuickItem *found = buttonOf(child, action))
                return found;
        }
        return nullptr;
    }
    QQuickItem *buttonOf(QObject *action) const
    {
        return buttonOf(window->contentItem(), action);
    }

    // The phone's on-screen keyboard: the window is shorter while a text field has the focus and grows back as soon
    // as the focus leaves it (the compositor resizes the window), so the layout jumps under a resting finger.
    QMetaObject::Connection keyboard;
    void simulateKeyboard(bool on)
    {
        QObject::disconnect(keyboard);
        const auto follow = [this] {
            QQuickItem *focus = window->activeFocusItem();
            const bool open = focus && (focus->flags() & QQuickItem::ItemAcceptsInputMethod);
            window->resize(415, open ? 520 : 920);
        };
        if (on)
            keyboard = connect(window, &QQuickWindow::activeFocusItemChanged, this, follow);
        else
            window->resize(415, 920);
    }

private Q_SLOTS:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(QStringLiteral("org.kde.breeze"));
        QCoreApplication::setOrganizationName(QStringLiteral("teleling-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_touch"));
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        // As on the phone (KDE platform theme); the offscreen platform has hover effects off, so a tap would never
        // leave a control hovered.
        QGuiApplication::styleHints()->setUseHoverEffects(true);
        DemoSession::Options options;
        session = new DemoSession(options, this);
        session->setUpModels();
        QTRY_VERIFY(TelelingModels::api()->registered());
        QTRY_COMPARE(TelelingModels::api()->connectionState(), QStringLiteral("online"));
        touch = QTest::createTouchDevice();
        engine = new QQmlApplicationEngine(this);
        KLocalization::setupLocalizedContext(engine);
        engine->loadFromModule("org.teleling.ui", "Main");
        QVERIFY(!engine->rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().constFirst());
        QVERIFY(window);
        window->resize(415, 920);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(300);
    }

    void tapOpensChatWithoutMenu()
    {
        QQuickItem *row = rowOf("threadList", 0);
        QVERIFY(row);
        tap(row);
        QVERIFY(!TelelingModels::api()->activeThread().isEmpty());
        QVERIFY2(!opened("threadSheet"), "a tap must not open the chat menu");
    }

    // A tap while a chat slides in: near the end it does what it is aimed at, earlier it does nothing. It never goes back to
    // the list, which Kirigami does by itself.
    void tapWhileChatSlidesIn_data()
    {
        QTest::addColumn<bool>("mouse");
        QTest::addColumn<double>("missing"); // pixels to the end at most
        QTest::addColumn<bool>("works");
        QTest::newRow("touch early") << false << 250.0 << false;
        QTest::newRow("touch near") << false << 8.0 << true;
        QTest::newRow("touch last") << false << 0.5 << true;
        QTest::newRow("mouse early") << true << 250.0 << false;
        QTest::newRow("mouse near") << true << 8.0 << true;
    }
    void tapWhileChatSlidesIn()
    {
        QFETCH(bool, mouse);
        QFETCH(double, missing);
        QFETCH(bool, works);
        QTest::qWait(500);
        QMetaObject::invokeMethod(window, "closeThread");
        QTRY_VERIFY(!chatPage());
        auto *view = window->property("pageStack").value<QObject *>()->property("columnView").value<QQuickItem *>();
        QVERIFY(view);
        QTRY_VERIFY(!view->property("moving").toBool() && view->property("contentX").toDouble() == 0);
        // Slow enough to be met.
        const QVariant duration = view->property("scrollDuration");
        const auto restore = qScopeGuard([&] { view->setProperty("scrollDuration", duration); });
        view->setProperty("scrollDuration", 3000);
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia Sommer"))));
        QVERIFY(view->property("moving").toBool());
        const auto left = [&] { return window->width() - view->property("contentX").toDouble(); };
        QTRY_VERIFY_WITH_TIMEOUT(left() <= missing, 5000);
        QVERIFY2(view->property("moving").toBool() && left() > 0, qPrintable(QString::number(left())));
        QVERIFY(works == (left() <= 12));
        auto *field = chatPage()->findChild<QQuickItem *>(QStringLiteral("composerField"));
        QVERIFY(field);
        QVERIFY(!field->hasActiveFocus());
        const QPoint at = field->mapToScene(QPointF(field->width() / 2, field->height() / 2)).toPoint();
        if (mouse)
            QTest::mousePress(window, Qt::LeftButton, {}, at);
        else
            QTest::touchEvent(window, touch).press(0, at, window);
        QTest::qWait(60);
        if (mouse)
            QTest::mouseRelease(window, Qt::LeftButton, {}, at);
        else
            QTest::touchEvent(window, touch).release(0, at, window);
        QTRY_VERIFY_WITH_TIMEOUT(!view->property("moving").toBool(), 5000);
        QTest::qWait(600);
        QVERIFY2(chatPage(), "the tap closed the chat");
        QCOMPARE(left(), 0.0);
        QCOMPARE(field->hasActiveFocus(), works);
        // The next touch is an ordinary one.
        tap(field);
        QVERIFY(field->hasActiveFocus());
    }

    // One column: the back button closes the chat (no longer active, page hidden with its back button's tooltip). The
    // page is kept for the next chat, which opens in it.
    void backClosesChat()
    {
        QTest::qWait(500);
        QTRY_VERIFY(!window->property("pageStack").value<QObject *>()->property("columnView").value<QObject *>()->property("moving").toBool());
        QVERIFY(window->property("chatPage").value<QObject *>());
        // Kirigami's back button in the chat header (an inline component "NavButton").
        QQuickItem *back = nullptr;
        for (auto *b : window->findChildren<QQuickItem *>()) {
            if (b->isVisible() && QByteArray(b->metaObject()->className()).startsWith("NavButton")
                && b->mapToScene(QPointF(0, 0)).x() < window->width() / 2)
                back = b;
        }
        QVERIFY(back);
        QPointer<QObject> chat = window->property("chatPage").value<QObject *>();
        tap(back);
        QVERIFY(TelelingModels::api()->activeThread().isEmpty());
        QTRY_VERIFY(!window->property("chatPage").value<QObject *>());
        QVERIFY(chat);
        QVERIFY(!chat->property("visible").toBool());
        for (auto *tip : window->findChildren<QObject *>()) {
            if (tip->inherits("QQuickToolTip"))
                QVERIFY2(!tip->property("visible").toBool(), qPrintable(tip->property("text").toString()));
        }
        // Open again for the next test, in the same page.
        tap(rowOf("threadList", 0));
        QVERIFY(!TelelingModels::api()->activeThread().isEmpty());
        QCOMPARE(window->property("chatPage").value<QObject *>(), chat.data());
        QVERIFY(chat->property("visible").toBool());
    }

    // A tap on a message opens its menu over the dimmed chat; Escape closes it. A tap beside the bubble does nothing.
    void tapOnMessageOpensMenu()
    {
        openChat("Mia");
        QQuickItem *row = messageRow([](QQuickItem *r) {
            return r->property("kind").toString() == QLatin1String("text") && listOf(r, "attachments").isEmpty()
                && !r->property("body").toString().contains(QLatin1String("://")) && !r->property("outgoing").toBool();
        });
        QVERIFY(row);
        tap(bubbleOf(row));
        QTRY_VERIFY2(opened("messageMenu"), "a tap on the message opens its menu");
        QVERIFY(focusPart("focusBubble"));
        QVERIFY(focusPart("focusCard"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);
        QVERIFY(!opened("messageMenu"));
        QVERIFY(focusPart("focusBubble") == nullptr);

        // Beside an incoming bubble, near the right edge of the row.
        auto *bubble = bubbleOf(row);
        const QPointF right = bubble->mapToScene(QPointF(bubble->width(), bubble->height() / 2));
        QVERIFY(right.x() < window->width() - 40);
        tapAt(QPoint(window->width() - 20, int(right.y())));
        QVERIFY2(!opened("messageMenu"), "a tap beside the bubble does nothing");
    }

    // Swiping a message to the left still replies, without the menu.
    void swipeRepliesWithoutMenu()
    {
        QQuickItem *row = messageRow([](QQuickItem *r) {
            return r->property("kind").toString() == QLatin1String("text") && listOf(r, "attachments").isEmpty();
        });
        QVERIFY(row);
        auto *chat = chatPage();
        QObject *composer = composerOf(chat);
        QVERIFY(composer);
        QVERIFY(composer->property("replyTo").isNull() || !composer->property("replyTo").value<QVariantMap>().size());
        QPoint pt = centerOf(bubbleOf(row));
        QTest::touchEvent(window, touch).press(0, pt, window);
        for (int i = 0; i < 12; ++i) {
            QTest::qWait(16);
            pt.rx() -= 9;
            QTest::touchEvent(window, touch).move(0, pt, window);
        }
        QTest::qWait(16);
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(400);
        QVERIFY2(!opened("messageMenu"), "a swipe does not open the menu");
        QVERIFY2(composer->property("replyTo").value<QVariantMap>().size() > 0, "a swipe to the left replies");
        QMetaObject::invokeMethod(composer, "cancel");
        QTest::qWait(100);
    }

    // A tap that stops the scrolling list only stops it.
    void tapStopsScrollingOnly()
    {
        openChat("Hiking");
        auto *list = chatPage()->findChild<QQuickItem *>(QStringLiteral("messageList"));
        QVERIFY(list);
        QPoint pt(window->width() / 2, int(window->height() * 0.3));
        QTest::touchEvent(window, touch).press(0, pt, window);
        for (int i = 0; i < 8; ++i) {
            QTest::qWait(10);
            pt.ry() += 45;
            QTest::touchEvent(window, touch).move(0, pt, window);
        }
        QTest::touchEvent(window, touch).release(0, pt, window);
        QTest::qWait(30);
        QVERIFY2(list->property("moving").toBool(), "the list scrolls on after the flick");
        QQuickItem *row = messageRow([](QQuickItem *r) { return r->property("actionable").toBool(); });
        QVERIFY(row);
        const QPoint at = centerOf(bubbleOf(row));
        QTest::touchEvent(window, touch).press(0, at, window);
        QTest::qWait(60);
        QTest::touchEvent(window, touch).release(0, at, window);
        QTest::qWait(400);
        QVERIFY2(!opened("messageMenu"), "the tap only stopped the list");
    }

    // A picture and a link in a message keep their own tap: the viewer, the person; no menu.
    void picturesAndLinksKeepTheirTap()
    {
        openChat("Hiking");
        QQuickItem *photo = nullptr;
        for (int i = 0; i < 40 && !photo; ++i) {
            QQuickItem *row = rowOf("messageList", i);
            if (!row || listOf(row, "visuals").isEmpty())
                continue;
            scrollTo(i);
            row = rowOf("messageList", i);
            QList<QQuickItem *> images;
            itemsWhere(row, [](QQuickItem *it) { return it->inherits("QQuickImage") && it->width() > 100; }, images);
            photo = images.value(0);
        }
        QVERIFY(photo);
        tap(photo);
        QQuickItem *viewer = topLayer();
        QVERIFY2(viewer && QByteArray(viewer->metaObject()->className()).startsWith("ImageViewerPage"), "a tap on a picture opens the viewer");
        QVERIFY2(!opened("messageMenu"), "a tap on a picture does not open the menu");
        auto *pageStack = window->property("pageStack").value<QObject *>();
        QMetaObject::invokeMethod(pageStack->property("layers").value<QObject *>(), "clear");
        QTest::qWait(500);
        QVERIFY(!topLayer());

        // A shared contact shows the person.
        openChat("Lena");
        QQuickItem *card = nullptr;
        for (int i = 0; i < 20 && !card; ++i) {
            QQuickItem *row = rowOf("messageList", i);
            if (!row || row->property("kind").toString() != QLatin1String("contact"))
                continue;
            QList<QQuickItem *> buttons;
            itemsWhere(row, [](QQuickItem *it) { return it->property("detail").isValid(); }, buttons);
            card = buttons.value(0);
        }
        QVERIFY(card);
        tap(card);
        QQuickItem *person = topLayer();
        QVERIFY2(person && person->property("name").toString() == QLatin1String("Jonas Winter"), "a tap on a contact shows the person");
        QVERIFY2(!opened("messageMenu"), "a tap on a contact does not open the menu");
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // A tap on the reactions shows who reacted; it changes no reaction.
    void reactionsShowWhoReacted()
    {
        openChat("Hiking");
        // The newest message with reactions, from the model (its row may not be built yet).
        auto *list = chatPage()->findChild<QQuickItem *>(QStringLiteral("messageList"));
        auto *model = list->property("model").value<QObject *>();
        int index = -1;
        for (int i = 0; i < 20 && index < 0; ++i) {
            QVariantMap m;
            QMetaObject::invokeMethod(model, "get", Q_RETURN_ARG(QVariantMap, m), Q_ARG(int, i));
            if (!m.value(QStringLiteral("reactions")).toList().isEmpty())
                index = i;
        }
        QVERIFY(index >= 0);
        scrollTo(index);
        QQuickItem *row = rowOf("messageList", index);
        QVERIFY(row);
        const QVariantList before = listOf(row, "reactions");
        int people = 0;
        for (const auto &r : before)
            people += r.toMap().value(QStringLiteral("authors")).toList().size();
        QList<QQuickItem *> pills;
        itemsNamed(row, QStringLiteral("reactionPill"), pills);
        QVERIFY(!pills.isEmpty());
        tap(pills.first());
        QTRY_VERIFY(opened("messageMenu"));
        auto *menu = find("messageMenu")->property("item").value<QObject *>();
        QVERIFY(menu && menu->property("showingReactions").toBool());
        auto *reactors = qobject_cast<QQuickItem *>(focusPart("reactorList"));
        QVERIFY(reactors);
        QCOMPARE(reactors->property("count").toInt(), people);
        QTRY_VERIFY(reactors->height() >= reactors->property("implicitHeight").toReal() - 1 || reactors->height() > 100);
        // A tab per emoji besides "all".
        QList<QQuickItem *> tabs;
        itemsNamed(window->contentItem(), QStringLiteral("reactionTab"), tabs);
        QCOMPARE(tabs.size(), before.size() + 1);
        tap(tabs.last());
        QCOMPARE(reactors->property("count").toInt(), before.last().toMap().value(QStringLiteral("authors")).toList().size());
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(300);
        QCOMPARE(listOf(rowOf("messageList", index), "reactions"), before);
    }

    // A long press selects; taps then select and deselect; back and the X end the selection. Delete offers "for
    // everyone" only while the chat allows it for every selected message.
    void longPressSelects()
    {
        openChat("Family");
        TelelingModels::api()->sendMessage(TelelingModels::api()->activeThread(), QStringLiteral("I'm bringing cake"));
        QTest::qWait(1500);
        auto *chat = chatPage();
        QQuickItem *own = messageRow([](QQuickItem *r) {
            return r->property("actionable").toBool() && r->property("outgoing").toBool();
        });
        QQuickItem *theirs = messageRow([](QQuickItem *r) {
            return r->property("actionable").toBool() && !r->property("outgoing").toBool();
        });
        QVERIFY(own && theirs);
        longPress(bubbleOf(own));
        QVERIFY2(!opened("messageMenu"), "a long press does not open the menu");
        QCOMPARE(chat->property("selection").toList().size(), 1);
        QVERIFY(own->property("checked").toBool());
        auto *count = chat->findChild<QQuickItem *>(QStringLiteral("selectionCount"));
        auto *end = chat->findChild<QQuickItem *>(QStringLiteral("endSelectionButton"));
        QVERIFY(end && end->isVisible() && count && count->isVisible());

        // Own only: for everyone and for me.
        auto *deleteButton = chat->findChild<QQuickItem *>(QStringLiteral("deleteSelectionButton"));
        QVERIFY(deleteButton && deleteButton->isVisible());
        tap(deleteButton);
        QTRY_VERIFY(opened("deleteDialog"));
        auto *dialog = find("deleteDialog")->property("item").value<QObject *>();
        QVERIFY(dialog->property("forEveryone").toBool());
        QVERIFY(buttonOf(find("deleteForEveryone")));
        QVERIFY(buttonOf(find("deleteForMe")));
        closePopup("deleteDialog");

        // With someone else's message: for me only.
        tap(bubbleOf(theirs));
        QCOMPARE(chat->property("selection").toList().size(), 2);
        QVERIFY(!opened("messageMenu"));
        tap(deleteButton);
        QTRY_VERIFY(opened("deleteDialog"));
        QVERIFY(!dialog->property("forEveryone").toBool());
        QVERIFY(!buttonOf(find("deleteForEveryone")));
        QVERIFY(buttonOf(find("deleteForMe")));
        closePopup("deleteDialog");
        QCOMPARE(chat->property("selection").toList().size(), 2);

        // A tap deselects; swiping is off while selecting.
        tap(bubbleOf(theirs));
        QCOMPARE(chat->property("selection").toList().size(), 1);
        QVERIFY(!theirs->property("checked").toBool());

        // The system back ends the selection first.
        auto *chatBack = chat->findChild<QObject *>(QStringLiteral("chatSystemBack"));
        QVERIFY(chatBack->property("active").toBool());
        QMetaObject::invokeMethod(chatBack, "triggered");
        QCOMPARE(chat->property("selection").toList().size(), 0);
        QVERIFY(!end->isVisible());
        QVERIFY(!chatBack->property("active").toBool());

        // The X ends it too.
        longPress(bubbleOf(theirs));
        QCOMPARE(chat->property("selection").toList().size(), 1);
        QVERIFY(end->isVisible());
        tap(end);
        QCOMPARE(chat->property("selection").toList().size(), 0);
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // The menu stays inside the window and its parts do not cover each other: on the newest, a middle and the
    // topmost message on screen, on who reacted, upright, lying and small, and after turning the phone.
    void menuFitsWindow()
    {
        const QList<QSize> sizes{{415, 920}, {920, 415}, {360, 560}};
        for (const QSize &size : sizes) {
            window->resize(size);
            QTest::qWait(400);
            for (const char *title : {"Mia", "Hiking"}) {
                openChat(title);
                auto *chat = chatPage();
                for (const char *which : {"newest", "middle", "oldest"}) {
                    QMetaObject::invokeMethod(chat, "previewMenu", Q_ARG(QVariant, false), Q_ARG(QVariant, QString::fromLatin1(which)));
                    QTRY_VERIFY(opened("messageMenu"));
                    QTest::qWait(300);
                    checkMenuPlacement(QStringLiteral("%1 %2x%3 %4").arg(QString::fromLatin1(title)).arg(size.width()).arg(size.height()).arg(QString::fromLatin1(which)));
                    closePopup("messageMenu");
                }
            }
            QMetaObject::invokeMethod(chatPage(), "previewReactions");
            QTRY_VERIFY(opened("messageMenu"));
            QTest::qWait(300);
            checkMenuPlacement(QStringLiteral("reactions %1x%2").arg(size.width()).arg(size.height()));
            // Turned while open.
            window->resize(size.transposed());
            QTest::qWait(600);
            if (opened("messageMenu"))
                checkMenuPlacement(QStringLiteral("reactions turned to %1x%2").arg(size.height()).arg(size.width()));
            closePopup("messageMenu");
            QMetaObject::invokeMethod(window, "closeThread");
            QTest::qWait(300);
        }
        window->resize(415, 920);
        QTest::qWait(400);
    }

    void tapOnAuthorShowsPerson()
    {
        const QString group = session->threadByTitle(QStringLiteral("Hiking"));
        QVERIFY(!group.isEmpty());
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, group));
        // Until the page has slid in.
        QTest::qWait(800);
        QTRY_VERIFY(rowOf("messageList", 0));
        // A message from someone else with the author's picture next to it.
        QQuickItem *avatar = nullptr;
        QString author;
        for (int i = 0; i < 30 && !avatar; ++i) {
            QQuickItem *row = rowOf("messageList", i);
            auto *a = row ? row->findChild<QQuickItem *>(QStringLiteral("authorAvatar")) : nullptr;
            if (a && a->isVisible() && row->property("showAvatar").toBool()) {
                avatar = a;
                author = row->property("author").toString();
            }
        }
        QVERIFY(avatar);
        tap(avatar);
        QQuickItem *person = topLayer();
        QVERIFY(person);
        QCOMPARE(person->property("user").toString(), author);
        QCOMPARE(person->property("groupId").toString(), group);
        QVERIFY2(!opened("messageMenu"), "a tap on the author must not open the message menu");
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    void tapOnMemberShowsPerson()
    {
        const QString group = session->threadByTitle(QStringLiteral("Hiking"));
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, group));
        const QVariantMap props{{QStringLiteral("threadId"), group}};
        QMetaObject::invokeMethod(window, "openLayer", Q_ARG(QVariant, QStringLiteral("pages/GroupMembersPage.qml")),
                                  Q_ARG(QVariant, props));
        QTest::qWait(500);
        QTRY_VERIFY(rowOf("memberList", 1));
        // Not the user, who cannot be tapped.
        QQuickItem *row = rowOf("memberList", rowOf("memberList", 1)->property("isSelf").toBool() ? 0 : 1);
        QVERIFY(row);
        const QString user = row->property("user").toString();
        tap(row);
        QQuickItem *person = topLayer();
        QVERIFY(person);
        QCOMPARE(person->property("user").toString(), user);
        QCOMPARE(person->property("groupId").toString(), group);
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // New chat: the search field has the focus once the page is open, typing lands there.
    void newChatTypesIntoSearch()
    {
        QMetaObject::invokeMethod(window, "openLayer", Q_ARG(QVariant, QStringLiteral("pages/NewChatPage.qml")), Q_ARG(QVariant, QVariantMap()));
        QTest::qWait(800);
        auto *field = qobject_cast<QQuickItem *>(find("newChatSearch"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : {'L', 'e', 'n', 'a'})
            QTest::keyClick(window, c);
        QCOMPARE(field->property("text").toString(), QStringLiteral("Lena"));
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // A page opened as layer shows its actions in the header on mobile too ("Save" of the profile).
    void layerShowsPageActions()
    {
        QMetaObject::invokeMethod(window, "openLayer", Q_ARG(QVariant, QStringLiteral("pages/ProfilePage.qml")),
                                  Q_ARG(QVariant, QVariantMap()));
        QTest::qWait(500);
        QQuickItem *page = topLayer();
        QVERIFY(page);
        auto *header = page->property("globalToolBarItem").value<QQuickItem *>();
        QVERIFY(header);
        QQuickItem *toolBar = nullptr;
        for (QQuickItem *item : header->findChildren<QQuickItem *>()) {
            if (QByteArray(item->metaObject()->className()).contains("ActionToolBar"))
                toolBar = item;
        }
        QVERIFY(toolBar);
        QVERIFY2(QQmlListReference(toolBar, "actions").count() > 0, "the header of a layer must carry the page actions");
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // Search in the chat list: a message hit opens its chat at that message.
    void messageHitOpensChatAtMessage()
    {
        auto *list = window->property("chatListPage").value<QObject *>();
        QVERIFY(list);
        QMetaObject::invokeMethod(list, "previewSearch", Q_ARG(QVariant, QStringLiteral("pack less")));
        QList<QQuickItem *> hits;
        QTRY_VERIFY((hits.clear(), itemsNamed(window->contentItem(), QStringLiteral("messageHit"), hits), hits.size() >= 2));
        // The oldest hit: the chat has to load older messages and scroll back to it.
        QQuickItem *hit = nullptr;
        for (auto *h : std::as_const(hits)) {
            if (!hit || h->property("messageId").toLongLong() < hit->property("messageId").toLongLong())
                hit = h;
        }
        QVERIFY(hit && hit->isVisible());
        const QVariant id = hit->property("messageId");
        tap(hit);
        QCOMPARE(TelelingModels::api()->activeThread(), session->threadByTitle(QStringLiteral("Hiking")));
        QTest::qWait(4000);
        auto *chat = window->property("chatPage").value<QObject *>();
        auto *messages = chat ? chat->findChild<QQuickItem *>(QStringLiteral("messageList")) : nullptr;
        QVERIFY(messages);
        QQuickItem *row = nullptr;
        for (int i = 0; i < 200 && !row; ++i) {
            QQuickItem *item = rowOf("messageList", i);
            if (item && item->property("messageId") == id)
                row = item;
        }
        QVERIFY(row);
        const QPointF top = row->mapToItem(messages, QPointF(0, 0));
        QVERIFY2(top.y() + row->height() > 0 && top.y() < messages->height(), "the hit is on screen");
        QMetaObject::invokeMethod(list, "previewSearch", Q_ARG(QVariant, QString()));
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    void longPressOpensMenu()
    {
        QQuickItem *row = restingRow("threadList", 0);
        QVERIFY(row);
        longPress(row);
        QTRY_VERIFY(opened("threadSheet"));
        QVERIFY(TelelingModels::api()->activeThread().isEmpty());
        closePopup("threadSheet");
    }

    void rightClickOpensMenu()
    {
        QQuickItem *row = rowOf("threadList", 0);
        QVERIFY(row);
        QTest::mouseClick(window, Qt::RightButton, {}, centerOf(row));
        QTest::qWait(300);
        QTRY_VERIFY(opened("threadSheet"));
        QVERIFY(TelelingModels::api()->activeThread().isEmpty());
        closePopup("threadSheet");
    }

    // Search in the chat list: back empties and closes it.
    void backClosesListSearch()
    {
        auto *button = qobject_cast<QQuickItem *>(find("listSearchButton"));
        QVERIFY(button);
        tap(button);
        auto *field = qobject_cast<QQuickItem *>(find("listSearchField"));
        QVERIFY(field && field->isVisible());
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : {'M', 'i'})
            QTest::keyClick(window, c);
        QCOMPARE(field->property("text").toString(), QStringLiteral("Mi"));
        auto *back = qobject_cast<QQuickItem *>(find("listBackButton"));
        QVERIFY(back && back->isVisible());
        tap(back);
        QVERIFY(!field->isVisible());
        QVERIFY(!back->isVisible());
        QCOMPARE(field->property("text").toString(), QString());
        // Opened again, the search starts empty; the back key closes it too.
        tap(button);
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), QString());
        QTest::keyClick(window, Qt::Key_Back);
        QVERIFY(!field->isVisible());
    }

    // Sending with one tap: the send button does not take the focus from the text field (on the phone that closed
    // the keyboard on press, the layout jumped and the release missed the button). The keyboard stays open.
    void sendKeepsFocusInField()
    {
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia"))));
        QTest::qWait(800);
        auto *chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        auto *field = chat->findChild<QQuickItem *>(QStringLiteral("composerField"));
        auto *send = chat->findChild<QQuickItem *>(QStringLiteral("sendButton"));
        QVERIFY(field && send);
        tap(field);
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char c : {'H', 'i'})
            QTest::keyClick(window, c);
        QCOMPARE(field->property("text").toString(), QStringLiteral("Hi"));
        tap(send);
        QCOMPARE(field->property("text").toString(), QString());
        QVERIFY2(field->hasActiveFocus(), "the text field keeps the focus after sending");
    }

    // Whatever the user publishes (text, forwarded, typed), the list goes to it, also
    // when it was scrolled up or opened at an old message.
    void ownMessageScrollsToNewest()
    {
        auto *api = TelelingModels::api();
        const QString hike = session->threadByTitle(QStringLiteral("Hiking group"));
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, hike));
        QTest::qWait(800);
        auto *chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        auto *list = chat->findChild<QQuickItem *>(QStringLiteral("messageList"));
        QVERIFY(list);
        auto scrollUp = [&] {
            QTest::qWait(1200); // the opened chat settles at the newest message first
            QMetaObject::invokeMethod(list, "positionViewAtEnd");
            QTest::qWait(300);
            QTRY_VERIFY(!list->property("atNewest").toBool());
        };
        auto newestBody = [&] {
            QQuickItem *row = rowOf("messageList", 0);
            return row ? row->property("body").toString() : QString();
        };
        const QString mia = session->threadByTitle(QStringLiteral("Mia"));
        qint64 theirs = 0;
        for (const auto &m : session->core()->query({{QStringLiteral("q"), QStringLiteral("messages")}, {QStringLiteral("thread"), mia}, {QStringLiteral("limit"), 50}}).toArray()) {
            if (m.toObject().value(QLatin1String("body")).toString().startsWith(QLatin1String("Perfect")))
                theirs = m.toObject().value(QLatin1String("id")).toInteger();
        }
        QVERIFY(theirs);
        const std::function<void()> publish[] = {
            [&] { api->sendMessage(hike, QStringLiteral("Text to the top")); },
            [&] { api->forwardMessages(mia, {theirs}, hike); },
        };
        const QStringList bodies{QStringLiteral("Text to the top"), QStringLiteral("Perfect, can't wait!")};
        for (int i = 0; i < 2; ++i) {
            scrollUp();
            publish[i]();
            QTRY_COMPARE(newestBody(), bodies[i]);
            QTRY_VERIFY2(list->property("atNewest").toBool(), qPrintable(bodies[i]));
            // and stays there while the new row settles
            QTest::qWait(1200);
            QVERIFY2(list->property("atNewest").toBool(), qPrintable(bodies[i]));
        }
        // The keyboard opens: the view gets smaller.
        window->resize(415, 560);
        QTest::qWait(600);
        QVERIFY2(list->property("atNewest").toBool(), "the new message stays on screen above the keyboard");
        window->resize(415, 920);
        QTest::qWait(300);

        // Typed and sent with the send button.
        scrollUp();
        auto *field = chat->findChild<QQuickItem *>(QStringLiteral("composerField"));
        QVERIFY(field);
        tap(field);
        for (const char c : {'O', 'k'})
            QTest::keyClick(window, c);
        tap(chat->findChild<QQuickItem *>(QStringLiteral("sendButton")));
        QTRY_COMPARE(newestBody(), QStringLiteral("Ok"));
        // A tap sends; only a long press asks how.
        QVERIFY(!chat->findChild<QObject *>(QStringLiteral("sendMenu"))->property("opened").toBool());
        QTRY_VERIFY(list->property("atNewest").toBool());
        QTest::qWait(1200);
        QVERIFY(list->property("atNewest").toBool());
    }

    // A tap leaves no tooltip behind (touch kept the button "hovered", its tooltip covered the picker) and no focus
    // frame on the button once the picker is closed.
    void tapShowsNoTooltip()
    {
        auto *chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        auto *emojis = chat->findChild<QQuickItem *>(QStringLiteral("emojiButton"));
        QVERIFY(emojis);
        auto *picker = chat->findChild<QObject *>(QStringLiteral("emojiPicker"));
        QVERIFY(picker);
        tap(emojis);
        QVERIFY(picker->property("opened").toBool());
        QVERIFY(!emojis->property("hovered").toBool());
        QTest::qWait(1500);
        for (auto *tip : window->findChildren<QObject *>()) {
            if (tip->inherits("QQuickToolTip"))
                QVERIFY2(!tip->property("visible").toBool(), qPrintable(tip->property("text").toString()));
        }
        QMetaObject::invokeMethod(picker, "close");
        QTest::qWait(300);
        QVERIFY(!emojis->property("visualFocus").toBool());
        QVERIFY(!emojis->hasActiveFocus());
        // A mouse still hovers (tooltips on the desktop).
        QTest::mouseMove(window, centerOf(emojis));
        QTRY_VERIFY(emojis->property("hovered").toBool());
        QTest::mouseMove(window, QPoint(window->width() / 2, 10));
    }

    // Files chosen to send: pictures as small previews (a tap shows one large), other files by name; the X takes a file
    // out again.
    void chosenPicturesArePreviewed()
    {
        openChat("Mia");
        auto *chat = chatPage();
        QObject *composer = composerOf(chat);
        QVERIFY(composer);
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
        QImage image(800, 600, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        const QString picture = dir + QStringLiteral("/tst-touch-photo.png");
        QVERIFY(image.save(picture));
        const QString doc = dir + QStringLiteral("/tst-touch-notes.txt");
        QFile f(doc);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("notes");
        f.close();
        const QVariant chosen = QStringList{picture, doc};
        QMetaObject::invokeMethod(composer, "previewAttachments", Q_ARG(QVariant, chosen));
        QList<QQuickItem *> tiles;
        QTRY_VERIFY((tiles.clear(), itemsNamed(window->contentItem(), QStringLiteral("attachmentTile"), tiles), tiles.size() == 2));
        std::sort(tiles.begin(), tiles.end(), [](QQuickItem *a, QQuickItem *b) { return a->property("index").toInt() < b->property("index").toInt(); });
        QVERIFY(tiles[0]->property("picture").toBool());
        QVERIFY(!tiles[1]->property("picture").toBool());
        // The picture's preview has loaded.
        QList<QQuickItem *> thumbs;
        QTRY_VERIFY((thumbs.clear(), itemsWhere(tiles[0], [](QQuickItem *it) { return it->inherits("QQuickImage") && it->property("status").toInt() == 1; }, thumbs), !thumbs.isEmpty()));

        tap(tiles[0]);
        QQuickItem *viewer = topLayer();
        QVERIFY2(viewer && viewer->property("source").toString() == picture, "a tap on the preview shows the picture large");
        auto *pageStack = window->property("pageStack").value<QObject *>();
        QMetaObject::invokeMethod(pageStack->property("layers").value<QObject *>(), "clear");
        QTest::qWait(500);
        QVERIFY(!topLayer());
        QCOMPARE(composer->property("attachments").toStringList(), (QStringList{picture, doc}));

        // A tap on the document does nothing; its X takes it out.
        tap(tiles[1]);
        QVERIFY(!topLayer());
        QList<QQuickItem *> removes;
        itemsNamed(tiles[1], QStringLiteral("removeAttachment"), removes);
        QCOMPARE(removes.size(), 1);
        tap(removes.first());
        QCOMPARE(composer->property("attachments").toStringList(), QStringList{picture});
        QMetaObject::invokeMethod(composer, "previewAttachments", Q_ARG(QVariant, QStringList()));
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // The system back of the shell (Kirigami.BackNavigation where Kirigami has it; without it SystemBack only does
    // nothing): what it stands for in the chat list and the chat. Its signal is emitted directly.
    void systemBackSteps()
    {
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(800);
        auto *listPage = window->property("chatListPage").value<QObject *>();
        QVERIFY(listPage);
        auto *listBack = listPage->findChild<QObject *>(QStringLiteral("listSystemBack"));
        QVERIFY(listBack);
        QVERIFY(!listBack->property("active").toBool());
        QMetaObject::invokeMethod(listPage, "previewSearch", Q_ARG(QVariant, QStringLiteral("Mi")));
        QVERIFY(listBack->property("active").toBool());
        QMetaObject::invokeMethod(listBack, "triggered");
        QVERIFY(!listPage->property("searching").toBool());
        QVERIFY(!listBack->property("active").toBool());

        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia"))));
        QTest::qWait(800);
        auto *chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        // A chat on top: the list's search does not take the back.
        QMetaObject::invokeMethod(listPage, "previewSearch", Q_ARG(QVariant, QStringLiteral("Mi")));
        QVERIFY(!listBack->property("active").toBool());
        QMetaObject::invokeMethod(listPage, "previewSearch", Q_ARG(QVariant, QString()));
        auto *chatBack = chat->findChild<QObject *>(QStringLiteral("chatSystemBack"));
        auto *composer = chat->findChild<QObject *>(QStringLiteral("composerField"));
        QVERIFY(chatBack && composer);
        QVERIFY(!chatBack->property("active").toBool());
        QMetaObject::invokeMethod(chat, "previewSearch", Q_ARG(QVariant, QStringLiteral("meeting point")));
        QVERIFY(chatBack->property("active").toBool());
        QMetaObject::invokeMethod(chatBack, "triggered");
        QVERIFY(!chat->property("searching").toBool());
        QVERIFY(!chatBack->property("active").toBool());
        // A reply being written: back drops it (as Escape in the field does).
        QObject *composerItem = nullptr;
        for (auto *o : chat->findChildren<QObject *>()) {
            if (QByteArray(o->metaObject()->className()).startsWith("Composer_QMLTYPE"))
                composerItem = o;
        }
        QVERIFY(composerItem);
        const QVariantMap quoted{{QStringLiteral("author"), TelelingModels::api()->property("user")},
                                 {QStringLiteral("author_name"), QStringLiteral("Mia")},
                                 {QStringLiteral("id"), 1},
                                 {QStringLiteral("body"), QStringLiteral("x")}};
        QMetaObject::invokeMethod(composerItem, "startReply", Q_ARG(QVariant, quoted));
        QVERIFY(chatBack->property("active").toBool());
        QMetaObject::invokeMethod(chatBack, "triggered");
        // Inactive again: no reply left (nor a search).
        QVERIFY(!chatBack->property("active").toBool());

        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // "Copied" and the like: gone soon, and not over the message field.
    void confirmationAboveComposer()
    {
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia"))));
        QTest::qWait(800);
        auto *chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        auto *field = chat->findChild<QQuickItem *>(QStringLiteral("composerField"));
        QVERIFY(field);
        QMetaObject::invokeMethod(window, "showConfirmation", Q_ARG(QVariant, QStringLiteral("Copied")));
        QObject *tip = find("confirmation");
        QVERIFY(tip);
        QTRY_VERIFY(tip->property("visible").toBool());
        const qreal bottom = tip->property("y").toReal() + tip->property("height").toReal();
        QVERIFY2(bottom <= field->mapToScene(QPointF(0, 0)).y(), "the confirmation is above the message field");
        QTRY_VERIFY_WITH_TIMEOUT(!tip->property("visible").toBool(), 3000);
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // The page of a chat left with Back stays hidden for the next chat; a wide window (two columns) would show it, so
    // it goes away there.
    void leftChatPageNotShownWide()
    {
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia"))));
        QTest::qWait(800);
        QPointer<QObject> chat = window->property("chatPage").value<QObject *>();
        QVERIFY(chat);
        auto *stack = window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        QMetaObject::invokeMethod(stack, "goBack", Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(!window->property("chatPage").value<QObject *>());
        QCOMPARE(window->property("spareChatPage").value<QObject *>(), chat.data());
        QVERIFY(!chat->property("visible").toBool());
        QCOMPARE(stack->property("depth").toInt(), 2);
        window->resize(1280, 800);
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QVERIFY(!window->property("spareChatPage").value<QObject *>());
        QTRY_VERIFY(!chat);
        window->resize(415, 920);
        QTest::qWait(300);
    }

    // Where nothing can be sent there is no message field: a channel offers muting, a public group joining.
    void noFieldWhereNothingCanBeSent()
    {
        openChat("Tuxling News");
        QVERIFY(!chatPage()->property("canWrite").toBool());
        QVERIFY(!chatPage()->findChild<QQuickItem *>(QStringLiteral("composerField"))->isVisible());
        QVERIFY(chatPage()->findChild<QQuickItem *>(QStringLiteral("channelMuteButton"))->isVisible());
        QVERIFY(!chatPage()->findChild<QQuickItem *>(QStringLiteral("joinButton"))->isVisible());
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);

        auto *list = window->property("chatListPage").value<QObject *>();
        QMetaObject::invokeMethod(list, "previewSearch", Q_ARG(QVariant, QStringLiteral("Community")));
        QList<QQuickItem *> hits;
        QTRY_VERIFY((hits.clear(), itemsNamed(window->contentItem(), QStringLiteral("publicHit"), hits), !hits.isEmpty()));
        tap(hits.first());
        QTRY_VERIFY(chatPage());
        QTest::qWait(800);
        auto *join = chatPage()->findChild<QQuickItem *>(QStringLiteral("joinButton"));
        QVERIFY(join && join->isVisible());
        tap(join);
        QTRY_VERIFY(chatPage()->property("canWrite").toBool());
        QMetaObject::invokeMethod(list, "previewSearch", Q_ARG(QVariant, QString()));
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // The mark behind the messages is drawn once: scrolling, which redraws parts of the window, leaves nothing behind.
    void backgroundStaysClean()
    {
        openChat("Hiking group");
        auto *list = chatPage()->findChild<QQuickItem *>(QStringLiteral("messageList"));
        QVERIFY(list);
        const auto grab = [this, list] {
            const QRectF area = list->mapRectToScene(QRectF(0, 0, list->width() - 30, list->height()));
            return window->screen()->grabWindow(window->winId()).toImage().copy(area.toRect());
        };
        // The view at rest: the scroll bar faded, pictures arrived.
        const auto shot = [&grab] {
            QTest::qWait(1500);
            QImage last = grab();
            for (int same = 0, tries = 0; same < 3 && tries < 40; ++tries) {
                QTest::qWait(250);
                const QImage next = grab();
                same = next == last ? same + 1 : 0;
                last = next;
            }
            return last;
        };
        const qreal start = list->property("contentY").toReal();
        const QImage before = shot();
        QVERIFY(!before.isNull());
        QImage empty = before;
        empty.fill(before.pixelColor(0, 0));
        QVERIFY2(before != empty, "nothing was drawn");
        for (int i = 1; i <= 20; ++i) {
            list->setProperty("contentY", start - (i <= 10 ? i : 20 - i) * 37);
            QTest::qWait(20);
        }
        QCOMPARE(list->property("contentY").toReal(), start);
        const QImage after = shot();
        QCOMPARE(after.size(), before.size());
        // Text drawn anew may differ by one step of a colour, which nobody sees; the mark drawn twice differs by far more.
        const auto differ = [](QRgb a, QRgb b) {
            return qAbs(qRed(a) - qRed(b)) > 2 || qAbs(qGreen(a) - qGreen(b)) > 2 || qAbs(qBlue(a) - qBlue(b)) > 2;
        };
        QRect changed;
        for (int y = 0; y < before.height(); ++y) {
            for (int x = 0; x < before.width(); ++x) {
                if (differ(before.pixel(x, y), after.pixel(x, y)))
                    changed |= QRect(x, y, 1, 1);
            }
        }
        QVERIFY2(changed.isEmpty(), qPrintable(QStringLiteral("changed: %1,%2 %3x%4").arg(changed.x()).arg(changed.y()).arg(changed.width()).arg(changed.height())));
    }

    // The menu of a protected message offers neither copying nor forwarding.
    void protectedContent()
    {
        openChat("View-only");
        QVERIFY(!chatPage()->property("canSave").toBool());
        QMetaObject::invokeMethod(chatPage(), "openMenu", Q_ARG(QVariant, 0), Q_ARG(QVariant, false));
        QTRY_VERIFY(opened("messageMenu"));
        auto *menu = find("messageMenu")->property("item").value<QObject *>();
        QQmlListReference actions(menu, "actions");
        int checked = 0;
        for (int i = 0; i < actions.count(); ++i) {
            const QString text = actions.at(i)->property("text").toString();
            if (text != QLatin1String("Copy text") && text != QLatin1String("Forward"))
                continue;
            ++checked;
            QVERIFY2(!actions.at(i)->property("visible").toBool(), qPrintable(text));
        }
        QCOMPARE(checked, 2);
        closePopup("messageMenu");
        QMetaObject::invokeMethod(window, "closeThread");
        QTest::qWait(300);
    }

    // Last: another device logs this one out. The window goes back to the welcome page and says why.
    void endedSessionShowsWelcome()
    {
        QMetaObject::invokeMethod(window, "openThread", Q_ARG(QVariant, session->threadByTitle(QStringLiteral("Mia"))));
        QTest::qWait(800);
        session->endSession();
        QTRY_COMPARE(window->property("shownRoot").toString(), QStringLiteral("onboarding"));
        QTRY_VERIFY(find("sessionEnded") && find("sessionEnded")->property("visible").toBool());
        QVERIFY(TelelingModels::api()->activeThread().isEmpty());
        // Logging in again: number, code, chats.
        QTest::qWait(500);
        tap(qobject_cast<QQuickItem *>(find("loginPhone")));
        QTest::qWait(500);
        auto *number = qobject_cast<QQuickItem *>(find("loginNumber"));
        QVERIFY(number);
        number->setProperty("text", QStringLiteral("0151 23456780"));
        tap(qobject_cast<QQuickItem *>(find("loginContinue")));
        QTRY_COMPARE(TelelingModels::api()->authStep(), QStringLiteral("code"));
        auto *code = qobject_cast<QQuickItem *>(find("loginCode"));
        QTRY_VERIFY(code->hasActiveFocus());
        for (int i = 0; i < 5; ++i)
            QTest::keyClick(window, '0');
        QTRY_VERIFY(find("loginProblem")->property("visible").toBool());
        QTRY_COMPARE(code->property("text").toString(), QString());
        // The last digit sends the code.
        for (const char c : {'1', '2', '3', '4', '5'})
            QTest::keyClick(window, c);
        QTRY_COMPARE_WITH_TIMEOUT(window->property("shownRoot").toString(), QStringLiteral("chats"), 10000);
        QTRY_VERIFY(rowOf("threadList", 0));
    }
};

QTEST_MAIN(TestTouch)
#include "tst_touch.moc"
