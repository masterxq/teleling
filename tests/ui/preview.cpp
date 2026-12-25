// SPDX-License-Identifier: GPL-3.0-or-later
// Preview and screenshot tool for the Teleling UI in the demo mode (DemoSession).
//
//   teleling-ui-preview --out DIR [--sizes 415x920,920x415] [--states chatlist,chat:<thread>,menu] [--dark] [--lang de]
//   teleling-ui-preview --unregistered --states welcome,login:phone,login:code,login:password,login:qr --out DIR
//   teleling-ui-preview --states sessionended --out DIR   (another device logs this one out)
//   teleling-ui-preview --check          load all pages offscreen, exit 1 on QML warnings
//   teleling-ui-preview --states chatlist,chat:Mia --count --delay 1500
//                                     object counts per state; with QT_LOGGING_RULES=teleling.perf.debug=true also the
//                                     time until each navigation step is on screen
//   teleling-ui-preview                  interactive window with live simulation
#include "PerfDiagnostics.h"
#include "PushStandIn.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"
#include "platform/Settings.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QCommandLineParser>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QLinearGradient>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QProcess>
#include <QSet>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>

Q_IMPORT_QML_PLUGIN(org_teleling_uiPlugin)

namespace
{
QStringList g_warnings;
QtMessageHandler g_previous = nullptr;

// Two pictures (across and upright) and a document in the temporary folder, for the "attach" state.
QStringList sampleAttachments()
{
    const QString dir = QDir::tempPath() + QStringLiteral("/teleling-preview-attach");
    QDir().mkpath(dir);
    QStringList out;
    const QList<QPair<QSize, QColor>> pictures{{{1600, 1000}, QColor(0x3b, 0x7d, 0xd8)}, {{900, 1400}, QColor(0xd8, 0x8a, 0x3b)}};
    int n = 0;
    for (const auto &[size, color] : pictures) {
        QImage image(size, QImage::Format_RGB32);
        QPainter p(&image);
        QLinearGradient g(0, 0, size.width(), size.height());
        g.setColorAt(0, color.lighter(140));
        g.setColorAt(1, color.darker(160));
        p.fillRect(image.rect(), g);
        p.setBrush(QColor(255, 255, 255, 200));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPoint(size.width() / 2, size.height() / 2), size.width() / 6, size.width() / 6);
        p.end();
        const QString file = dir + QStringLiteral("/photo-%1.jpg").arg(++n);
        image.save(file);
        out << file;
    }
    const QString doc = dir + QStringLiteral("/Hiking route.pdf");
    QFile f(doc);
    if (f.open(QIODevice::WriteOnly))
        f.write("%PDF-1.4\n");
    out << doc;
    return out;
}

void messageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (type == QtWarningMsg || type == QtCriticalMsg) {
        // Only our own QML counts; style internals may warn on offscreen.
        // Kirigami creates pushed pages before parenting them; that warning is harmless.
        if (msg.contains(QLatin1String("org/teleling/ui")) && !msg.contains(QLatin1String("not placed in the graphics scene")))
            g_warnings << msg;
    }
    if (g_previous)
        g_previous(type, ctx, msg);
}

// Lists visible, enabled buttons that are too small to hit with a finger: icon-sized ones below minSize logical
// pixels, wide ones (labels, rows) below 3/4 of it in height. Buttons inside a larger button are skipped.
void reportSmallTargets(QQuickItem *item, const QString &state, int minSize, bool insideButton = false)
{
    if (!item || !item->isVisible() || item->opacity() <= 0.01)
        return;
    const bool button = item->inherits("QQuickAbstractButton") && item->isEnabled();
    if (button && !insideButton && item->width() > 0 && item->height() > 0) {
        const bool wide = item->width() >= 2 * minSize;
        const bool small = wide ? item->height() < minSize * 3 / 4 : (item->width() < minSize || item->height() < minSize);
        const QPointF pos = item->mapToScene(QPointF(0, 0));
        const bool onScreen = item->window() && pos.x() < item->window()->width() && pos.y() < item->window()->height()
            && pos.x() + item->width() > 0 && pos.y() + item->height() > 0;
        if (small && onScreen)
            qInfo("touch %s: %s \"%s\" %.0fx%.0f at %.0f,%.0f", qPrintable(state), item->metaObject()->className(),
                  qPrintable(item->property("text").toString()), item->width(), item->height(), pos.x(), pos.y());
    }
    for (QQuickItem *child : item->childItems())
        reportSmallTargets(child, state, minSize, insideButton || button);
}

// Counts the QObjects below root (object children and visual children, each once) and the QQuickItems among them.
void countObjects(QObject *root, QSet<QObject *> &seen, int &items)
{
    if (!root || seen.contains(root))
        return;
    seen.insert(root);
    if (auto *item = qobject_cast<QQuickItem *>(root)) {
        ++items;
        for (QQuickItem *child : item->childItems())
            countObjects(child, seen, items);
    }
    for (QObject *child : root->children())
        countObjects(child, seen, items);
}

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// Gives the preview its own config (colors, icon theme) so the user's desktop settings do not leak in
// and nothing is written to the real config.
void prepareConfig(bool dark)
{
    const QString base = QDir::tempPath() + (dark ? QStringLiteral("/teleling-preview-dark") : QStringLiteral("/teleling-preview-light"));
    QDir().mkpath(base);
    const QString scheme = dark ? QStringLiteral("/usr/share/color-schemes/BreezeDark.colors") : QStringLiteral("/usr/share/color-schemes/BreezeLight.colors");
    QFile::remove(base + QStringLiteral("/kdeglobals"));
    QFile::copy(scheme, base + QStringLiteral("/kdeglobals"));
    QFile f(base + QStringLiteral("/kdeglobals"));
    if (f.open(QIODevice::Append))
        f.write(dark ? "\n[Icons]\nTheme=breeze-dark\n" : "\n[Icons]\nTheme=breeze\n");
    f.close();
    qputenv("XDG_CONFIG_HOME", base.toUtf8());
}
}

int main(int argc, char **argv)
{
    bool dark = false;
    for (int i = 1; i < argc; ++i)
        if (qstrcmp(argv[i], "--dark") == 0)
            dark = true;
    prepareConfig(dark);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setStyle(QStringLiteral("org.kde.breeze"));

    QGuiApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("teleling-preview"));
    app.setApplicationName(QStringLiteral("teleling-ui-preview"));
    QIcon::setThemeName(dark ? QStringLiteral("breeze-dark") : QStringLiteral("breeze"));

    QCommandLineParser p;
    p.addHelpOption();
    p.addOption({QStringLiteral("out"), QStringLiteral("Directory for screenshots."), QStringLiteral("dir")});
    p.addOption({QStringLiteral("sizes"), QStringLiteral("Window sizes, e.g. 415x920,920x415."), QStringLiteral("list"),
                 QStringLiteral("415x920")});
    p.addOption({QStringLiteral("states"), QStringLiteral("UI states, name[:arg], comma separated."), QStringLiteral("list"),
                 QStringLiteral("chatlist")});
    p.addOption({QStringLiteral("prefix"), QStringLiteral("File name prefix."), QStringLiteral("text")});
    p.addOption({QStringLiteral("unregistered"), QStringLiteral("Start without account (onboarding).")});
    p.addOption({QStringLiteral("dark"), QStringLiteral("Dark color scheme.")});
    p.addOption({QStringLiteral("lang"), QStringLiteral("UI language, e.g. de."), QStringLiteral("code")});
    p.addOption({QStringLiteral("delay"), QStringLiteral("Settle time per shot in ms."), QStringLiteral("ms"), QStringLiteral("900")});
    p.addOption({QStringLiteral("check"), QStringLiteral("Load all states once and fail on QML warnings.")});
    p.addOption({QStringLiteral("phonebook"), QStringLiteral("Start with the sample phone book turned on.")});
    p.addOption({QStringLiteral("password"), QStringLiteral("The account has a password (two-step verification).")});
    p.addOption({QStringLiteral("touch"), QStringLiteral("Report buttons smaller than this many logical pixels."), QStringLiteral("px")});
    p.addOption({QStringLiteral("count"), QStringLiteral("Print the number of objects in the window after each state.")});
    p.process(PerfDiagnostics::allowQmlProfiler(app.arguments()));

    if (p.isSet(QStringLiteral("lang"))) {
        const QString lang = p.value(QStringLiteral("lang"));
        qputenv("LANGUAGE", lang.toUtf8());
        QLocale::setDefault(QLocale(lang));
        KLocalizedString::setLanguages({lang});
    }
    KLocalizedString::setApplicationDomain("teleling");
    KLocalizedString::addDomainLocaleDir("teleling", QStringLiteral(TELELING_PREVIEW_LOCALE_DIR));

    g_previous = qInstallMessageHandler(messageHandler);

    const bool check = p.isSet(QStringLiteral("check"));
    const bool interactive = !p.isSet(QStringLiteral("out")) && !check;
    DemoSession::Options options;
    options.registered = !p.isSet(QStringLiteral("unregistered"));
    // Screenshots and checks show the QR code of the login, not a completed one.
    options.linkDelayMs = interactive ? 8000 : 60000;
    options.simulate = interactive;
    options.password = p.isSet(QStringLiteral("password"));
    DemoSession session(options);
    session.setUpModels();
    if (p.isSet(QStringLiteral("phonebook")) || check)
        session.settings()->setAddressBookEnabled(true);

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);
    engine.loadFromModule("org.teleling.ui", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (!window)
        return 1;
    window->setProperty("previewHooks", true);

    PushStandIn push;

    // A thread id for "chat:<title>" style arguments; "<group>/<title>" is a topic of a forum.
    auto threadByTitle = [&session](const QString &title) {
        const QString topic = title.section(QLatin1Char('/'), 1);
        const QString chat = title.section(QLatin1Char('/'), 0, 0);
        QString thread = session.threadByTitle(chat);
        // Further down in the list
        for (int i = 0; i < 5 && thread.isEmpty(); ++i) {
            session.core()->command({{QStringLiteral("cmd"), QStringLiteral("threads_load")}, {QStringLiteral("limit"), 50}});
            wait(400);
            thread = session.threadByTitle(chat);
        }
        for (int i = 0; i < 20 && !thread.isEmpty() && !topic.isEmpty(); ++i) {
            if (i == 0)
                session.core()->command({{QStringLiteral("cmd"), QStringLiteral("topics_load")}, {QStringLiteral("thread"), thread}, {QStringLiteral("limit"), 100}});
            wait(100);
            const auto topics = session.core()->query({{QStringLiteral("q"), QStringLiteral("topics")}, {QStringLiteral("thread"), thread}}).toArray();
            for (const auto &t : topics) {
                if (t.toObject().value(QStringLiteral("title")).toString() == topic)
                    return t.toObject().value(QStringLiteral("id")).toString();
            }
        }
        return thread.isEmpty() ? title : thread;
    };

    if (interactive) {
        window->show();
        return app.exec();
    }

    QStringList states = p.value(QStringLiteral("states")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    QStringList sizes = p.value(QStringLiteral("sizes")).split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (check) {
        states = p.isSet(QStringLiteral("unregistered"))
            ? QStringList{QStringLiteral("welcome"), QStringLiteral("login:phone"), QStringLiteral("login:code"), QStringLiteral("login:wrongcode"), QStringLiteral("login:apponly"),
                          QStringLiteral("login:password"), QStringLiteral("login:forgot"), QStringLiteral("login:register"), QStringLiteral("login:email"), QStringLiteral("login:qr")}
            : QStringList{QStringLiteral("chatlist"), QStringLiteral("chat:Mia"), QStringLiteral("menu:Hiking"), QStringLiteral("reactions:Mia"),
                          QStringLiteral("whoreacted:Hiking"), QStringLiteral("select:Hiking"), QStringLiteral("forward:Mia"),
                          QStringLiteral("chat:Robert"), QStringLiteral("chat:Lena"), QStringLiteral("chat:Tuxling"), QStringLiteral("details:Tuxling"),
                          QStringLiteral("details:Hiking"), QStringLiteral("details:Mia"), QStringLiteral("person:Hiking"), QStringLiteral("members:Hiking"),
                          QStringLiteral("profile"), QStringLiteral("settings"), QStringLiteral("push:active"), QStringLiteral("push:none"),
                          QStringLiteral("push:connecting"), QStringLiteral("push:fallback"), QStringLiteral("push:rejected"), QStringLiteral("push:off"),
                          QStringLiteral("push:unavailable"), QStringLiteral("newchat"), QStringLiteral("newchat:end"),
                          QStringLiteral("newchat:@unknown"), QStringLiteral("archive"), QStringLiteral("dberror"), QStringLiteral("keyerror"),
                          QStringLiteral("search:Hiking"), QStringLiteral("listsearch:a"), QStringLiteral("mention:Hiking"), QStringLiteral("join"),
                          QStringLiteral("page:Devices"), QStringLiteral("page:LinkDevice"), QStringLiteral("page:Password"),
                          QStringLiteral("page:PasswordForm-set"), QStringLiteral("page:Privacy"), QStringLiteral("privacy:last_seen"),
                          QStringLiteral("page:PeoplePicker"), QStringLiteral("page:Blocked"), QStringLiteral("page:Username"),
                          QStringLiteral("page:PhoneChange"), QStringLiteral("page:DeleteAccount"), QStringLiteral("loginlink"),
                          QStringLiteral("notice:new_session"), QStringLiteral("notice:service_notice"), QStringLiteral("notice:terms"),
                          QStringLiteral("attach:Mia"), QStringLiteral("attachfile:Mia"), QStringLiteral("stickers:Mia"), QStringLiteral("gifs:Mia"),
                          QStringLiteral("sendmenu:Mia"), QStringLiteral("attachmenu:Hiking"), QStringLiteral("location:Mia"), QStringLiteral("schedule:Mia"),
                          QStringLiteral("scheduled:Mia"), QStringLiteral("newpoll:Hiking"), QStringLiteral("stickerset:tuxling_demo"),
                          QStringLiteral("ad:Tuxling"), QStringLiteral("admenu:Tuxling"), QStringLiteral("ad:Notepad"), QStringLiteral("listsearch:demo"),
                          QStringLiteral("chat:Tuxling Forum"), QStringLiteral("chat:Tuxling Forum/Help"), QStringLiteral("topicmenu:Tuxling Forum"),
                          QStringLiteral("details:Tuxling Forum/Hardware"), QStringLiteral("forwardforum:Tuxling Forum"),
                          // last: another device logs this one out
                          QStringLiteral("sessionended")};
        sizes = {QStringLiteral("415x920"), QStringLiteral("1280x800")};
    }
    const QString outDir = p.value(QStringLiteral("out"));
    if (!outDir.isEmpty())
        QDir().mkpath(outDir);
    const int delay = p.value(QStringLiteral("delay")).toInt();
    const QString prefix = p.value(QStringLiteral("prefix"));

    // Offscreen GL surfaces keep their first size, so every further size runs in a child process.
    if (sizes.size() > 1 && !check) {
        int rc = 0;
        for (const auto &size : std::as_const(sizes)) {
            QStringList args = app.arguments().mid(1);
            const int i = args.indexOf(QStringLiteral("--sizes"));
            if (i >= 0 && i + 1 < args.size())
                args.replace(i + 1, size);
            else
                args << QStringLiteral("--sizes") << size;
            rc |= QProcess::execute(app.applicationFilePath(), args);
        }
        return rc;
    }
    int failures = 0;
    bool shown = false;
    for (const auto &size : sizes) {
        const auto wh = size.split(QLatin1Char('x'));
        if (wh.size() != 2)
            continue;
        window->resize(wh[0].toInt(), wh[1].toInt());
        if (!shown) {
            window->show();
            shown = true;
        }
        wait(300);
        for (const auto &state : states) {
            const QString name = state.section(QLatin1Char(':'), 0, 0);
            // Nothing is left to show afterwards.
            if (check && name == QLatin1String("sessionended") && size != sizes.constLast())
                continue;
            QString arg = state.section(QLatin1Char(':'), 1);
            if (!arg.isEmpty() && name != QLatin1String("login") && name != QLatin1String("page") && name != QLatin1String("privacy")
                && name != QLatin1String("notice") && name != QLatin1String("say") && name != QLatin1String("botbutton") && name != QLatin1String("stickerset")
                && name != QLatin1String("push") && name != QLatin1String("newchat") && name != QLatin1String("listsearch"))
                arg = threadByTitle(arg);
            if (name == QLatin1String("sessionended")) {
                session.endSession();
                for (int i = 0; i < 50 && TelelingModels::api()->accountState() != QLatin1String("unregistered"); ++i)
                    wait(100);
            }
            const QString hookName = name == QLatin1String("sessionended") ? QStringLiteral("welcome") : name;
            // The start page states; every other state runs with a started core.
            if (name == QLatin1String("dberror"))
                TelelingModels::api()->setCoreState(QStringLiteral("databaseFailed"), QStringLiteral("wrong_key: file is not a database"));
            else if (name == QLatin1String("keyerror"))
                TelelingModels::api()->setCoreState(QStringLiteral("keyFailed"), i18n("The wallet did not answer."));
            else if (name == QLatin1String("starting"))
                TelelingModels::api()->setCoreState(QStringLiteral("starting"));
            else if (TelelingModels::api()->coreState() != QLatin1String("running"))
                TelelingModels::api()->setCoreState(QStringLiteral("running"));
            if (name == QLatin1String("typing")) {
                session.typing(arg);
                QMetaObject::invokeMethod(window, "preview", Q_ARG(QVariant, QStringLiteral("chat")), Q_ARG(QVariant, arg));
            } else if (name == QLatin1String("push")) {
                // The settings, scrolled to the choice for messages while asleep, in the state arg (see PushStandIn).
                push.show(arg);
                QMetaObject::invokeMethod(window, "preview", Q_ARG(QVariant, QStringLiteral("settings")), Q_ARG(QVariant, QString()));
                wait(500);
                QQuickItem *setting = nullptr;
                for (auto *o : window->findChildren<QQuickItem *>(QStringLiteral("pushSetting"))) {
                    if (o->isVisible())
                        setting = o;
                }
                QQuickItem *view = setting ? setting->parentItem() : nullptr;
                while (view && !view->inherits("QQuickFlickable"))
                    view = view->parentItem();
                if (view) {
                    setting->setProperty("push", QVariant::fromValue<QObject *>(&push));
                    wait(200);
                    const qreal y = setting->mapToScene(QPointF()).y() - window->height() / 2.0;
                    view->setProperty("contentY", std::max(0.0, view->property("contentY").toReal() + y));
                } else {
                    qWarning("preview state %s failed", qPrintable(state));
                    ++failures;
                }
            } else if (name == QLatin1String("attach") || name == QLatin1String("attachfile")) {
                // Files chosen to send in the chat arg: a picture across, one upright, a document; attachfile: as original files.
                QMetaObject::invokeMethod(window, "preview", Q_ARG(QVariant, QStringLiteral("chat")), Q_ARG(QVariant, arg));
                wait(500);
                const QStringList files = sampleAttachments();
                QObject *composer = nullptr;
                for (auto *o : window->findChildren<QObject *>()) {
                    if (QByteArray(o->metaObject()->className()).startsWith("Composer_QMLTYPE") && o->property("visible").toBool())
                        composer = o;
                }
                if (!composer || !QMetaObject::invokeMethod(composer, "previewAttachments", Q_ARG(QVariant, files))
                    || !composer->setProperty("asFileChosen", name == QLatin1String("attachfile"))) {
                    qWarning("preview state %s failed", qPrintable(state));
                    ++failures;
                }
            } else {
                QVariant ok;
                QMetaObject::invokeMethod(window, "preview", Q_RETURN_ARG(QVariant, ok), Q_ARG(QVariant, hookName), Q_ARG(QVariant, arg));
                if (!ok.toBool()) {
                    qWarning("preview state %s failed", qPrintable(state));
                    ++failures;
                }
            }
            if (name == QLatin1String("notice"))
                session.notice(arg);
            wait(delay);
            // The overlay with popups and dialogs is a child of the content item as well.
            if (p.isSet(QStringLiteral("count"))) {
                QSet<QObject *> seen;
                int items = 0;
                countObjects(window, seen, items);
                qInfo("objects %s: %d items, %lld objects", qPrintable(state), items, static_cast<long long>(seen.size()));
            }
            if (p.isSet(QStringLiteral("touch")))
                reportSmallTargets(window->contentItem(), state, p.value(QStringLiteral("touch")).toInt());
            if (!outDir.isEmpty()) {
                QString file = state;
                file.replace(QLatin1Char(':'), QLatin1Char('-'));
                file.replace(QLatin1Char('/'), QLatin1Char('_'));
                file = QStringLiteral("%1/%2%3-%4%5.png").arg(outDir, prefix, file, size, dark ? QStringLiteral("-dark") : QString());
                window->grabWindow().save(file);
                qInfo("%s", qPrintable(file));
            }
        }
    }
    if (check) {
        for (const auto &w : std::as_const(g_warnings))
            fprintf(stderr, "QML warning: %s\n", qPrintable(w));
        return g_warnings.isEmpty() && failures == 0 ? 0 : 1;
    }
    return 0;
}
