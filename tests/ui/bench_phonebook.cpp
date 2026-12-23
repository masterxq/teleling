// SPDX-License-Identifier: AGPL-3.0-or-later
// How "New chat" and the search of the chat list behave with a large phone book. Not a test; prints milliseconds.
//   TELELING_DEMO_PHONEBOOK=5000 QT_QPA_PLATFORM=offscreen bench_phonebook
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "demo/DemoSession.h"
#include "platform/AddressBook.h"
#include "platform/Settings.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTest>
#include <QTimer>

#include <cstdio>

// The longest time the GUI thread did not come back to its event loop.
class Gap
{
public:
    Gap()
    {
        m_timer.setInterval(0);
        QObject::connect(&m_timer, &QTimer::timeout, [this] {
            m_longest = std::max(m_longest, m_clock.nsecsElapsed());
            m_clock.restart();
        });
        m_clock.start();
        m_timer.start();
    }
    double ms() const { return double(m_longest) / 1e6; }

private:
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_longest = 0;
};

static QQuickItem *findItem(QQuickItem *parent, const QString &name)
{
    if (parent->objectName() == name)
        return parent;
    for (QQuickItem *child : parent->childItems()) {
        if (QQuickItem *found = findItem(child, name))
            return found;
    }
    return nullptr;
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("teleling");
    DemoSession session(DemoSession::Options{}, &app);
    session.setUpModels();
    if (!QTest::qWaitFor([] { return TelelingModels::api()->registered(); }))
        return 1;
    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.teleling.ui", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    window->setProperty("previewHooks", true);
    window->resize(415, 920);
    window->show();
    QTest::qWait(1500);

    {
        QElapsedTimer t;
        t.start();
        const Gap gap;
        session.settings()->setAddressBookEnabled(true);
        const int wanted = qEnvironmentVariableIntValue("TELELING_DEMO_PHONEBOOK");
        if (!QTest::qWaitFor([&] { return session.addressBook()->size() >= std::max(5, wanted); }, 60000))
            return 1;
        const qint64 read = t.elapsed();
        QTest::qWait(500);
        printf("read phone book: %d numbers, %lld ms, longest block %.0f ms\n", session.addressBook()->size(), read, gap.ms());
    }
    const auto step = [&](const char *name, const std::function<void()> &action) {
        QElapsedTimer t;
        t.start();
        const Gap gap;
        bool shown = false;
        const auto c = QObject::connect(window, &QQuickWindow::afterRendering, &app, [&] { shown = true; });
        action();
        const double call = double(t.nsecsElapsed()) / 1e6;
        (void)QTest::qWaitFor([&] { return shown; }, 2000);
        const qint64 frame = t.elapsed();
        QTest::qWait(600);
        QObject::disconnect(c);
        printf("%-28s action %.0f ms, first frame %lld ms, longest block %.0f ms\n", name, call, frame, std::max(call, gap.ms()));
    };
    for (int round = 0; round < 2; ++round) {
        step("open new chat", [&] { QMetaObject::invokeMethod(window, "preview", Q_ARG(QVariant, QStringLiteral("newchat")), Q_ARG(QVariant, QString())); });
        auto *field = findItem(window->contentItem(), QStringLiteral("newChatSearch"));
        auto *list = findItem(window->contentItem(), QStringLiteral("newChatList"));
        if (!field || !list)
            return 1;
        for (const char *text : {"a", "an", "ann", "anna", "ann", "", "17", "170", ""})
            step(qPrintable(QStringLiteral("type \"%1\"").arg(QLatin1String(text))), [&] { field->setProperty("text", QString::fromLatin1(text)); });
        printf("rows: %d\n", list->property("count").toInt());
        double worst = 0;
        double sum = 0;
        for (int i = 0; i < 100; ++i) {
            QElapsedTimer t;
            t.start();
            list->setProperty("contentY", list->property("contentY").toReal() + 150);
            window->grabWindow();
            const double ms = double(t.nsecsElapsed()) / 1e6;
            worst = std::max(worst, ms);
            sum += ms;
        }
        printf("scroll by 150 px: mean %.0f ms, worst %.0f ms (with drawing)\n", sum / 100, worst);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::qWait(1000);
    }
    for (const char *text : {"a", "an", "ann", ""})
        step(qPrintable(QStringLiteral("chat list search \"%1\"").arg(QLatin1String(text))), [&] {
            QMetaObject::invokeMethod(window->property("chatListPage").value<QObject *>(), "previewSearch", Q_ARG(QVariant, QString::fromLatin1(text)));
        });
    return 0;
}
