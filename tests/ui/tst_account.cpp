// SPDX-License-Identifier: GPL-3.0-or-later
// The account pages, the notices of Telegram and the login on the real QML in the demo mode. A code is linked through
// the whole chain: pictures of a QR code from a file instead of the camera, the reader, the question, the command.
#include "PushStandIn.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "bridge/CoreBackend.h"
#include "demo/DemoSession.h"

#include <KLocalizedQmlContext>
#include <KLocalizedString>

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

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

class TestAccount : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    DemoSession *session = nullptr;
    QQmlApplicationEngine *engine = nullptr;
    QQuickWindow *window = nullptr;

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
    // Visible items with an object name, on the pages and in dialogs.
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
    QObject *dialog(const char *name) const
    {
        for (QObject *o : window->findChildren<QObject *>(QString::fromLatin1(name))) {
            if (o->property("opened").toBool())
                return o;
        }
        return nullptr;
    }
    void click(QQuickItem *target)
    {
        QTest::mouseClick(window, Qt::LeftButton, {}, target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
    }
    // Presses the button of a dialog whose action has this position among its own actions.
    void act(QObject *dialogObject, int index)
    {
        QQmlListReference actions(dialogObject, "customFooterActions");
        QVERIFY(index < actions.count());
        QMetaObject::invokeMethod(actions.at(index), "trigger");
    }
    void type(const char *name, const QString &text)
    {
        QQuickItem *field = item(name);
        QVERIFY2(field, name);
        field->forceActiveFocus();
        QMetaObject::invokeMethod(field, "clear");
        for (const QChar c : text)
            QTest::keyClick(window, c.toLatin1());
        QCOMPARE(field->property("text").toString(), text);
    }
    QQuickItem *open(const QString &file)
    {
        QVariant page;
        QMetaObject::invokeMethod(window, "openLayer", Q_RETURN_ARG(QVariant, page), Q_ARG(QVariant, u"pages/%1.qml"_s.arg(file)), Q_ARG(QVariant, QVariant()));
        QTest::qWait(400);
        return page.value<QQuickItem *>();
    }
    void closeLayers()
    {
        auto *layers = window->property("pageStack").value<QObject *>()->property("layers").value<QObject *>();
        QMetaObject::invokeMethod(layers, "clear");
        QTest::qWait(300);
    }
    // The answer to an account command.
    QVariantMap ask(const QString &cmd, const QVariantMap &fields = {})
    {
        QSignalSpy done(api(), &TelelingApi::commandFinished);
        const qint64 id = api()->account(cmd, fields);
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

    // Four seconds of camera pictures that show a QR code with this text.
    void showCode(const QString &text)
    {
        QQuickView view;
        QQmlComponent c(view.engine());
        c.setData("import QtQuick\nimport org.kde.prison as Prison\n"
                  "Rectangle { property alias content: code.content; width: 320; height: 320; color: 'white'\n"
                  "Prison.Barcode { id: code; anchors.fill: parent; anchors.margins: 32; barcodeType: Prison.Barcode.QRCode } }", {});
        QObject *root = c.createWithInitialProperties({{u"content"_s, text}});
        QVERIFY2(root, qPrintable(c.errorString()));
        view.setContent({}, &c, root);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTest::qWait(200);
        const QImage code = view.grabWindow().convertToFormat(QImage::Format_Grayscale8);
        QImage picture(640, 480, QImage::Format_Grayscale8);
        picture.fill(200);
        QPainter p(&picture);
        p.drawImage(QRect(160, 80, 320, 320), code);
        p.end();
        QByteArray frame;
        for (int y = 0; y < 480; ++y)
            frame.append(reinterpret_cast<const char *>(picture.constScanLine(y)), 640);
        frame.append(QByteArray(640 * 480 / 2, char(128)));
        QFile f(m_dir.filePath(u"camera.i420"_s));
        QVERIFY(f.open(QIODevice::WriteOnly));
        for (int i = 0; i < 60; ++i)
            f.write(frame);
        f.close();
        view.close();
        window->requestActivate();
        QTRY_VERIFY(api()->windowActive());
    }

private Q_SLOTS:
    void initTestCase()
    {
        g_previous = qInstallMessageHandler(keepLog);
        if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
            QQuickStyle::setStyle(u"org.kde.breeze"_s);
        qputenv("TELELING_CAMERA_SOURCE", QByteArray("file:" + m_dir.filePath(u"camera.i420"_s).toUtf8()));
        QCoreApplication::setOrganizationName(u"teleling-test"_s);
        QCoreApplication::setApplicationName(u"tst_account"_s);
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("teleling");
        session = new DemoSession(DemoSession::Options(), this);
        session->setUpModels();
        QTRY_VERIFY(api()->registered());
        QTRY_COMPARE(api()->connectionState(), u"online"_s);
        // Asked for before there is a window (openedFromOutside).
        api()->openDevices();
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

    // The devices are asked for from outside (a notification): before there is a window, and while they are shown.
    void openedFromOutside()
    {
        const auto pages = [this] {
            int n = 0;
            for (QQuickItem *i : window->findChildren<QQuickItem *>())
                n += i->property("isDevicesPage").toBool();
            return n;
        };
        QTRY_VERIFY(!items("otherSession").isEmpty());
        QCOMPARE(pages(), 1);
        QVERIFY(!api()->takeDevicesRequest());
        QTest::qWait(400);
        QSignalSpy done(api(), &TelelingApi::commandFinished);
        api()->openDevices();
        QTRY_COMPARE(done.size(), 1); // read again
        QTest::qWait(400);
        QCOMPARE(pages(), 1);
        QVERIFY(!api()->takeDevicesRequest());
        closeLayers();
        QTRY_COMPARE(pages(), 0);
        api()->openDevices();
        QTRY_COMPARE(pages(), 1);
        closeLayers();
    }

    // Login links are taken from the camera only, and only real ones.
    void loginLinks()
    {
        QVERIFY(api()->isLoginLink(u"tg://login?token=abc"_s));
        QVERIFY(!api()->isLoginLink(u"tg://login"_s));
        QVERIFY(!api()->isLoginLink(u"tg://resolve?domain=login&token=abc"_s));
        QVERIFY(!api()->isLoginLink(u"https://t.me/login?token=abc"_s));
        QCOMPARE(api()->linkDevice(u"https://t.me/login/12345"_s), -1);
        QCOMPARE(api()->account(u"device_link"_s, {{u"url"_s, u"tg://login?token=demo"_s}}), -1);
        QCOMPARE(api()->account(u"logout"_s), -1);
    }

    // Such a link from outside only says why it is not opened.
    void loginLinkFromOutside()
    {
        const auto before = ask(u"sessions_load"_s).value(u"sessions"_s).toList().size();
        QMetaObject::invokeMethod(window, "openTelegramLink", Q_ARG(QVariant, u"tg://login?token=demo"_s));
        QTRY_VERIFY(dialog("loginLinkDialog"));
        QMetaObject::invokeMethod(dialog("loginLinkDialog"), "close");
        QTRY_VERIFY(!dialog("loginLinkDialog"));
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before);
    }

    void linkDeviceByCamera()
    {
        const auto before = ask(u"sessions_load"_s).value(u"sessions"_s).toList().size();
        showCode(u"tg://login?token=demo"_s);
        QSignalSpy busy(api(), &TelelingApi::commandFinished);
        QQuickItem *page = open(u"LinkDevicePage"_s);
        QVERIFY(page);
        QTRY_VERIFY_WITH_TIMEOUT(dialog("linkDialog"), 8000);
        // Asked once, the camera is off meanwhile, and nothing was sent yet.
        QTest::qWait(1500);
        int dialogs = 0;
        for (QObject *o : window->findChildren<QObject *>(u"linkDialog"_s))
            dialogs += o->property("opened").toBool();
        QCOMPARE(dialogs, 1);
        QVERIFY(!page->property("scanning").toBool());
        QCOMPARE(busy.size(), 0);
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before);
        // No: nothing happens, and it is not asked again by itself.
        QMetaObject::invokeMethod(dialog("linkDialog"), "close");
        QTest::qWait(1500);
        QVERIFY(!dialog("linkDialog"));
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before);
        // Once more, yes.
        QTRY_VERIFY(item("scanAgain"));
        click(item("scanAgain"));
        QTRY_VERIFY_WITH_TIMEOUT(dialog("linkDialog"), 8000);
        act(dialog("linkDialog"), 0);
        QTRY_VERIFY_WITH_TIMEOUT(item("linkedMessage"), 5000);
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before + 1);
        QVERIFY(!page->property("scanning").toBool());
        for (const auto &line : std::as_const(g_log))
            QVERIFY2(!line.contains(u"token="), qPrintable(line));
        closeLayers();
    }

    void otherCodesAreRefused_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("asks");
        QTest::newRow("web page") << u"https://example.org/login?token=demo"_s << false;
        QTest::newRow("expired") << u"tg://login?token=expired"_s << true;
    }
    void otherCodesAreRefused()
    {
        QFETCH(QString, text);
        QFETCH(bool, asks);
        const auto before = ask(u"sessions_load"_s).value(u"sessions"_s).toList().size();
        showCode(text);
        QQuickItem *page = open(u"LinkDevicePage"_s);
        if (asks) {
            QTRY_VERIFY_WITH_TIMEOUT(dialog("linkDialog"), 8000);
            act(dialog("linkDialog"), 0);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!page->property("problem").toString().isEmpty(), 8000);
        QVERIFY(!dialog("linkDialog"));
        QTRY_VERIFY(item("cameraText") && !item("cameraText")->property("text").toString().isEmpty());
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before);
        closeLayers();
    }

    // Without a camera there is a text; the camera runs only while the page is on top of a window in front.
    void cameraOnlyWhileVisible()
    {
        const QByteArray source = qgetenv("TELELING_CAMERA_SOURCE");
        qputenv("TELELING_CAMERA_SOURCE", "none");
        QQuickItem *page = open(u"LinkDevicePage"_s);
        QTRY_VERIFY(item("cameraText"));
        QVERIFY(!item("cameraText")->property("text").toString().isEmpty());
        QVERIFY(item("scanAgain"));
        QVERIFY(page->property("scanning").toBool());
        api()->setWindowActive(false);
        QVERIFY(!page->property("scanning").toBool());
        api()->setWindowActive(true);
        QVERIFY(page->property("scanning").toBool());
        open(u"UsernamePage"_s);
        QVERIFY(!page->property("scanning").toBool());
        closeLayers();
        qputenv("TELELING_CAMERA_SOURCE", source);
    }

    void devices()
    {
        open(u"DevicesPage"_s);
        QTRY_VERIFY(!items("otherSession").isEmpty());
        const auto count = items("otherSession").size();
        click(items("otherSession").constFirst());
        QTRY_VERIFY(dialog("sessionDialog"));
        act(dialog("sessionDialog"), 1);
        QTRY_COMPARE(items("otherSession").size(), count - 1);
        // All others only after a question.
        click(item("endOthers"));
        QTRY_VERIFY(dialog("endOthersDialog"));
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), count);
        act(dialog("endOthersDialog"), 0);
        QTRY_VERIFY(items("otherSession").isEmpty());
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), 1);
        closeLayers();
    }

    void newLogin_data()
    {
        QTest::addColumn<bool>("mine");
        QTest::newRow("mine") << true;
        QTest::newRow("not mine") << false;
    }
    void newLogin()
    {
        QFETCH(bool, mine);
        const auto before = ask(u"sessions_load"_s).value(u"sessions"_s).toList().size();
        session->notice(u"new_session"_s);
        QTRY_VERIFY(item("newSessionYes"));
        QVERIFY(!item("newSessionText")->property("text").toString().isEmpty());
        QTest::qWait(300);
        click(item(mine ? "newSessionYes" : "newSessionNo"));
        QTRY_VERIFY(!item("newSessionYes"));
        QCOMPARE(ask(u"sessions_load"_s).value(u"sessions"_s).toList().size(), before + (mine ? 1 : 0));
        if (!mine) {
            QTRY_VERIFY(dialog("sessionEndedDialog"));
            QMetaObject::invokeMethod(dialog("sessionEndedDialog"), "close");
            QTRY_VERIFY(!dialog("sessionEndedDialog"));
        }
    }

    void notices()
    {
        session->notice(u"service_notice"_s);
        QTRY_VERIFY(dialog("noticeDialog"));
        QMetaObject::invokeMethod(dialog("noticeDialog"), "close");
        QTRY_VERIFY(api()->serviceNotice().isEmpty());
        // Later: the terms go away without an answer.
        session->notice(u"terms"_s);
        QTRY_VERIFY(dialog("termsDialog"));
        QSignalSpy done(api(), &TelelingApi::commandFinished);
        act(dialog("termsDialog"), 0);
        QTRY_VERIFY(api()->terms().isEmpty());
        QCOMPARE(done.size(), 0);
        // Agreeing needs the age.
        session->notice(u"terms"_s);
        QTRY_VERIFY(dialog("termsDialog"));
        QQmlListReference actions(dialog("termsDialog"), "customFooterActions");
        QVERIFY(!actions.at(1)->property("enabled").toBool());
        QTRY_VERIFY(item("termsAge"));
        item("termsAge")->setProperty("checked", true);
        QVERIFY(actions.at(1)->property("enabled").toBool());
        act(dialog("termsDialog"), 1);
        QTRY_VERIFY(api()->terms().isEmpty());
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(done.at(0).at(1).toBool());
        QTRY_VERIFY(!dialog("termsDialog"));
    }

    void password()
    {
        open(u"PasswordPage"_s);
        QTRY_VERIFY(item("setPassword"));
        QVERIFY(!item("removePassword"));
        click(item("setPassword"));
        QTRY_VERIFY(item("newPassword"));
        QTest::qWait(400);
        QCOMPARE(item("newPassword")->property("echoMode").toInt(), 2); // TextInput.Password
        type("newPassword", u"hushhush"_s);
        type("repeatPassword", u"hushhushx"_s);
        QVERIFY(!item("formSubmit")->isEnabled());
        type("repeatPassword", u"hushhush"_s);
        // The hint must not give the password away.
        type("passwordHint", u"hushhush"_s);
        QVERIFY(!item("formSubmit")->isEnabled());
        type("passwordHint", u"tomcat"_s);
        type("emailField", u"alex@example.org"_s);
        QQuickItem *field = item("newPassword");
        QQuickItem *repeat = item("repeatPassword");
        click(item("formSubmit"));
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(repeat->property("text").toString().isEmpty());
        // Active once the address is confirmed.
        QTRY_VERIFY(item("pendingEmail"));
        QVERIFY(!ask(u"password_load"_s).value(u"password"_s).toMap().value(u"set"_s).toBool());
        QTest::qWait(400);
        QQuickItem *code = item("loginCode");
        QVERIFY(code);
        type("loginCode", u"12345"_s.first(4));
        QTest::keyClick(window, '5');
        if (!code->property("text").toString().isEmpty())
            click(item("codeContinue"));
        QTRY_VERIFY(item("removePassword"));
        QVERIFY(ask(u"password_load"_s).value(u"password"_s).toMap().value(u"set"_s).toBool());

        // Removing with a wrong password says so and stays there, with an empty field.
        click(item("removePassword"));
        QTRY_VERIFY(item("oldPassword"));
        QTest::qWait(400);
        type("oldPassword", u"wrongpw"_s);
        click(item("formSubmit"));
        QTRY_VERIFY(item("formProblem"));
        QVERIFY(item("oldPassword")->property("text").toString().isEmpty());
        type("oldPassword", u"hushhush"_s);
        click(item("formSubmit"));
        QTRY_VERIFY(item("setPassword"));
        QTRY_VERIFY(!item("removePassword"));
        QVERIFY(!ask(u"password_load"_s).value(u"password"_s).toMap().value(u"set"_s).toBool());
        for (const auto &line : std::as_const(g_log))
            QVERIFY2(!line.contains(u"hushhush"), qPrintable(line));
        closeLayers();
    }

    void privacy()
    {
        QQuickItem *page = open(u"PrivacyPage"_s);
        QTRY_VERIFY(item("privacy_last_seen"));
        click(item("privacy_last_seen"));
        QTRY_VERIFY(item("value_nobody"));
        QTest::qWait(400);
        click(item("value_nobody"));
        QTRY_VERIFY(item("value_nobody")->property("checked").toBool());
        QVERIFY(!item("value_all")->property("checked").toBool());
        QTRY_VERIFY(!item("denyRow"));
        QVERIFY(item("allowRow"));
        QTRY_VERIFY(item("allowRow")->isEnabled());
        click(item("allowRow"));
        QTRY_VERIFY(!items("pickerRow").isEmpty());
        QTest::qWait(400);
        QQuickItem *person = nullptr;
        for (QQuickItem *row : items("pickerRow")) {
            const qreal y = row->mapToScene(QPointF(0, 0)).y();
            if (y > 100 && y < 400)
                person = row;
        }
        QVERIFY(person);
        click(person);
        QTRY_VERIFY(person->property("highlighted").toBool());
        click(item("pickerDone"));
        const auto rule = [this] {
            const auto rules = ask(u"privacy_load"_s).value(u"rules"_s).toList();
            for (const auto &r : rules) {
                if (r.toMap().value(u"key"_s) == u"last_seen"_s)
                    return r.toMap();
            }
            return QVariantMap();
        };
        QTRY_COMPARE(rule().value(u"allow"_s).toList().size(), 1);
        QCOMPARE(rule().value(u"value"_s).toString(), u"nobody"_s);
        QVERIFY(page);
        closeLayers();
        // Being found by the number knows neither "nobody" nor exceptions.
        open(u"PrivacyPage"_s);
        QTRY_VERIFY(item("privacy_phone_lookup"));
        click(item("privacy_phone_lookup"));
        QTRY_VERIFY(item("value_contacts"));
        QVERIFY(!item("value_nobody"));
        QVERIFY(!item("allowRow"));
        closeLayers();
    }

    void blocked()
    {
        const QString mia = api()->thread(session->threadByTitle(u"Mia"_s)).value(u"user"_s).toString();
        QVERIFY(!mia.isEmpty());
        api()->setBlocked(mia, true);
        QTest::qWait(500);
        open(u"BlockedPage"_s);
        QTRY_COMPARE(items("blockedRow").size(), 1);
        click(item("blockedRow"));
        QTRY_VERIFY(dialog("unblockDialog"));
        act(dialog("unblockDialog"), 0);
        QTRY_VERIFY(items("blockedRow").isEmpty());
        QCOMPARE(ask(u"blocked_load"_s, {{u"offset"_s, 0}, {u"limit"_s, 50}}).value(u"total"_s).toInt(), 0);
        closeLayers();
    }

    void username()
    {
        open(u"UsernamePage"_s);
        QSignalSpy done(api(), &TelelingApi::commandFinished);
        type("usernameField", u"abc"_s);
        QTest::qWait(1000);
        QCOMPARE(done.size(), 0); // too short to ask for
        type("usernameField", u"taken"_s);
        QTRY_VERIFY(done.size() > 0);
        QTest::qWait(100);
        QCOMPARE(done.size(), 1); // one question for all the letters
        QVERIFY(!item("formSubmit")->isEnabled());
        type("usernameField", u"alex_neu"_s);
        QTRY_VERIFY(item("formSubmit")->isEnabled());
        click(item("formSubmit"));
        QTRY_COMPARE(api()->profile().value(u"username"_s).toString(), u"alex_neu"_s);
        closeLayers();
    }

    void phoneNumber()
    {
        open(u"PhoneChangePage"_s);
        type("loginNumber", u"015123456788"_s);
        click(item("formSubmit"));
        QTRY_VERIFY(item("formProblem")); // taken
        type("loginNumber", u"015123456781"_s);
        click(item("formSubmit"));
        QTRY_VERIFY(item("loginCode"));
        QTest::qWait(200);
        if (item("loginResend"))
            QVERIFY(!item("loginResend")->isEnabled()); // only after the waiting time
        type("loginCode", u"0000"_s);
        QTest::keyClick(window, '0');
        QTRY_VERIFY(item("formProblem"));
        QVERIFY(item("loginCode")->property("text").toString().isEmpty());
        type("loginCode", u"1234"_s);
        QTest::keyClick(window, '5');
        QTRY_VERIFY(api()->phoneNumber().endsWith(u"23456781"));
        closeLayers();
    }

    // Last, as the account is gone afterwards: the word has to be typed in, after a first question.
    void deleteAccount()
    {
        open(u"DeleteAccountPage"_s);
        QTRY_VERIFY(item("deleteAccount") && item("deleteAccount")->isEnabled());
        QTest::qWait(300);
        QTRY_VERIFY(item("deleteAccount")->isEnabled());
        click(item("deleteAccount"));
        QTRY_VERIFY(dialog("deleteAccountDialog"));
        QObject *d = dialog("deleteAccountDialog");
        QVERIFY(!item("deleteWord"));
        QVERIFY(!d->property("complete").toBool());
        act(d, 0);
        QTRY_VERIFY(item("deleteWord"));
        type("deleteWord", u"DELET"_s);
        QVERIFY(!d->property("complete").toBool());
        QMetaObject::invokeMethod(d, "run");
        QTest::qWait(500);
        QVERIFY(api()->registered());
        type("deleteWord", u"DELETE"_s);
        QVERIFY(d->property("complete").toBool());
        QMetaObject::invokeMethod(d, "run");
        QTRY_VERIFY_WITH_TIMEOUT(!api()->registered(), 8000);
        QTRY_COMPARE(api()->accountReason(), u"deleted"_s);
        QTRY_VERIFY(item("sessionEnded"));
    }

    // The way chosen on the first page counts, whatever step an earlier attempt left behind: the phone number is asked for
    // also while the core still leaves the QR code, and a code already sent is not lost.
    // How messages arrive while the phone sleeps: the choice, and what applies now, without words of the trade.
    void pushSetting()
    {
        PushStandIn push;
        open(u"SettingsPage"_s);
        QTRY_VERIFY(item("pushSetting"));
        QQuickItem *setting = item("pushSetting");
        const auto text = [setting] { return setting->property("description").toString(); };
        // The demo mode has no push service.
        QVERIFY(!setting->isEnabled());
        const auto note = [this] { return item("pushNote") ? item("pushNote")->property("text").toString() : QString(); };
        QVERIFY(text().isEmpty());
        QVERIFY(note().contains(u"no push service"_s));

        QVERIFY(setting->setProperty("push", QVariant::fromValue<QObject *>(&push)));
        QStringList seen;
        const QString own = u"itself"_s;
        for (const auto &[state, words, looks] : {std::tuple{u"active"_s, u"last on"_s, false}, {u"none"_s, u"not had to"_s, false}, {u"connecting"_s, u"not ready"_s, true},
                                                  {u"fallback"_s, u"paused until"_s, true}, {u"rejected"_s, u"Telegram does not accept"_s, true}, {u"off"_s, u"wakes the phone"_s, true}}) {
            push.show(state);
            QTRY_VERIFY2(text().contains(words), qPrintable(state + u": "_s + text()));
            QCOMPARE(text().contains(own), looks);
            QVERIFY(setting->isEnabled());
            QVERIFY(note().contains(u"Mozilla"_s));
            for (const char *word : {"istributor", "ndpoint", "utopush", "UnifiedPush"})
                QVERIFY(!text().contains(QLatin1String(word)));
            seen << text();
        }
        QCOMPARE(seen.removeDuplicates(), 0);
        push.show(u"unavailable"_s);
        QTRY_VERIFY(!setting->isEnabled());
        QVERIFY(note().contains(u"no push service"_s));

        // The choice follows the setting and changes it.
        push.show(u"active"_s);
        QTRY_COMPARE(setting->property("currentIndex").toInt(), 0);
        push.setMode(u"connection"_s);
        QTRY_COMPARE(setting->property("currentIndex").toInt(), 2);
        // A state that is still active for a moment is not told any more.
        QVERIFY(!text().contains(u"push service"_s));
        setting->setProperty("currentIndex", 1);
        QVERIFY(QMetaObject::invokeMethod(setting, "activated", Q_ARG(int, 1)));
        QCOMPARE(push.mode(), u"push"_s);

        // Without a constant connection the interval is known.
        QObject *settings = api()->settings();
        const QVariant mode = settings->property("syncMode");
        const QVariant interval = settings->property("wakeupInterval");
        push.show(u"off"_s);
        settings->setProperty("syncMode", u"economical"_s);
        settings->setProperty("wakeupInterval", 15);
        QTRY_VERIFY2(text().contains(u"15 minutes"_s), qPrintable(text()));
        settings->setProperty("wakeupInterval", 0);
        QTRY_VERIFY2(text().contains(u"when you use the phone"_s), qPrintable(text()));
        settings->setProperty("wakeupInterval", interval);
        settings->setProperty("syncMode", mode);
        closeLayers();
    }

    void loginWays()
    {
        const auto step = [this] { return api()->property("authStep").toString(); };
        const auto back = [this] {
            auto *stack = window->property("pageStack").value<QObject *>();
            // A page still sliding in takes the index back.
            QTRY_VERIFY(!stack->property("columnView").value<QObject *>()->property("moving").toBool());
            QVERIFY(QMetaObject::invokeMethod(stack, "goBack", Q_ARG(QVariant, QVariant())));
            QTRY_COMPARE(stack->property("currentIndex").toInt(), 0);
            QTRY_VERIFY(item("loginPhone"));
            QTest::qWait(400);
        };
        QTRY_VERIFY(item("loginPhone"));
        QTest::qWait(400);
        click(item("loginQr"));
        QTRY_COMPARE(step(), u"qr"_s);
        QTRY_VERIFY(item("loginQrCode"));
        QTest::qWait(400);
        back();
        QCOMPARE(step(), u"qr"_s);
        click(item("loginPhone"));
        bool flashed = false;
        const auto watch = connect(window, &QQuickWindow::afterAnimating, this, [&] { flashed = flashed || item("loginQrCode"); });
        QTRY_VERIFY(item("loginNumber"));
        item("loginNumber")->setProperty("text", u"0151234"_s);
        QTRY_COMPARE(step(), u"phone"_s);
        QTest::qWait(500);
        disconnect(watch);
        QVERIFY(!flashed);
        QCOMPARE(item("loginNumber")->property("text").toString(), u"0151234"_s);
        QVERIFY(!item("loginProblem"));
        QTRY_VERIFY(item("loginContinue")->isEnabled());

        // Straight from the code page of the QR code, too.
        back();
        click(item("loginQr"));
        QTRY_COMPARE(step(), u"qr"_s);
        QTRY_VERIFY(item("loginUsePhone"));
        QTest::qWait(400);
        QVERIFY(item("loginUsePhone")->mapToScene(QPointF(0, item("loginUsePhone")->height())).y() <= window->height());
        click(item("loginUsePhone"));
        QTRY_VERIFY(item("loginNumber"));
        QTRY_COMPARE(step(), u"phone"_s);

        // A code that was sent is waited for again; the QR code takes over from it.
        QTRY_VERIFY(item("loginContinue"));
        type("loginNumber", u"015123456781"_s);
        QTRY_VERIFY(item("loginContinue")->isEnabled());
        click(item("loginContinue"));
        QTRY_VERIFY(item("loginCode"));
        QTest::qWait(400);
        back();
        click(item("loginPhone"));
        QTRY_VERIFY(item("loginCode"));
        QTest::qWait(400);
        back();
        click(item("loginQr"));
        QTRY_VERIFY(item("loginQrCode"));
        QTRY_COMPARE(step(), u"qr"_s);
        QTest::qWait(400);

        // Changing one's mind while the core still leaves the QR code.
        back();
        click(item("loginPhone"));
        QTRY_VERIFY(item("loginNumber"));
        QTest::qWait(300);
        back();
        click(item("loginQr"));
        QTRY_VERIFY(item("loginQrCode"));
        QTest::qWait(1500);
        QTRY_COMPARE(step(), u"qr"_s);
        QVERIFY(item("loginQrCode"));

        // Built anew, the window goes on where the login was.
        QMetaObject::invokeMethod(window, "resetStack");
        QTRY_VERIFY(item("loginQrCode"));
        QTest::qWait(500);
        QCOMPARE(step(), u"qr"_s);
        back();
        click(item("loginPhone"));
        QTRY_VERIFY(item("loginNumber"));
        QTRY_COMPARE(step(), u"phone"_s);
        QTest::qWait(400);
        back();
    }

    // The code goes only to a Telegram app the user may not have: said, with the ways out and without asking again.
    void loginAppOnly()
    {
        QTRY_VERIFY(item("loginPhone"));
        QTest::qWait(300);
        click(item("loginPhone"));
        QTRY_VERIFY(item("loginNumber"));
        QTest::qWait(500);
        type("loginNumber", u"015123456781"_s);
        click(item("loginContinue"));
        QTRY_VERIFY(item("loginCode"));
        QVERIFY(!item("loginAppOnly"));
        QVERIFY(!item("loginCodeQr"));
        QVERIFY(item("loginResend"));
        QTest::qWait(300);
        click(item("loginOtherNumber"));
        QTRY_VERIFY(item("loginNumber"));
        QTest::qWait(300);
        type("loginNumber", u"015123456787"_s);
        click(item("loginContinue"));
        QTRY_VERIFY(item("loginAppOnly"));
        QVERIFY(!item("loginResend"));
        QTest::qWait(300);
        click(item("loginCodeQr"));
        QTRY_COMPARE(api()->property("authStep").toString(), u"qr"_s);
        api()->authStart();
        QTRY_COMPARE(api()->property("authStep").toString(), u"phone"_s);
        QMetaObject::invokeMethod(window->property("pageStack").value<QObject *>(), "goBack", Q_ARG(QVariant, QVariant()));
        QTest::qWait(300);
    }

    // Logging in with a forgotten password, by the code sent to the e-mail address.
    void loginForgotten()
    {
        login(u"015123456782"_s);
        QTRY_VERIFY(item("loginPassword"));
        QTest::qWait(300);
        type("loginPassword", u"wrongpw"_s);
        click(item("loginSubmitPassword"));
        QVERIFY(item("loginPassword")->property("text").toString().isEmpty());
        QTRY_VERIFY(item("loginProblem"));
        click(item("loginForgot"));
        QTRY_VERIFY(item("loginRecover"));
        // Deleting asks here as well.
        click(item("loginDeleteAccount"));
        QTRY_VERIFY(dialog("deleteAccountDialog"));
        QMetaObject::invokeMethod(dialog("deleteAccountDialog"), "close");
        QTRY_VERIFY(!dialog("deleteAccountDialog"));
        QTest::qWait(300);
        click(item("loginRecover"));
        QTRY_VERIFY(item("recoverCode"));
        type("recoverCode", u"12345"_s);
        type("newPassword", u"newone1"_s);
        type("repeatPassword", u"newone1"_s);
        click(item("recoverSubmit"));
        QTRY_VERIFY_WITH_TIMEOUT(api()->registered(), 8000);
        for (const auto &line : std::as_const(g_log))
            QVERIFY2(!line.contains(u"newone1") && !line.contains(u"wrongpw"), qPrintable(line));
    }

    // A new account: name and age are needed.
    void registerAccount()
    {
        QTest::qWait(500);
        api()->logout();
        QTRY_VERIFY_WITH_TIMEOUT(api()->accountState() == u"unregistered"_s, 8000);
        login(u"015123456783"_s);
        QTRY_VERIFY(item("loginFirstName"));
        QTRY_VERIFY(item("loginTerms"));
        QVERIFY(item("loginSilent"));
        QVERIFY(!item("loginRegister")->isEnabled());
        type("loginFirstName", u"Alex"_s);
        QCOMPARE(item("loginRegister")->isEnabled(), item("loginAge") == nullptr);
        if (item("loginAge"))
            item("loginAge")->setProperty("checked", true);
        QVERIFY(item("loginRegister")->isEnabled());
        click(item("loginRegister"));
        QTRY_VERIFY_WITH_TIMEOUT(api()->registered(), 8000);
    }

private:
    void login(const QString &number)
    {
        QTRY_VERIFY(item("loginPhone"));
        QTest::qWait(300);
        click(item("loginPhone"));
        QTRY_VERIFY(item("loginNumber"));
        QTest::qWait(500);
        type("loginNumber", number);
        click(item("loginContinue"));
        QTRY_VERIFY(item("loginCode"));
        QTest::qWait(300);
        type("loginCode", u"1234"_s);
        QTest::keyClick(window, '5');
    }
};

QTEST_MAIN(TestAccount)
#include "tst_account.moc"
