// SPDX-License-Identifier: AGPL-3.0-or-later
// One log stream: identifiers, numbers and paths never reach the log in clear; levels switch the categories; the
// file stays within its size limit.
#include "log/Log.h"
#include "log/LogCategories.h"

#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestLog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        Log::setSalt(QByteArrayLiteral("test-salt"));
    }

    void anonymizesIdentifiers_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("secret");
        QTest::addColumn<QString>("kind");
        QTest::newRow("user") << u"typing in 123456789"_s << u"123456789"_s << u"<id:"_s;
        QTest::newRow("group") << u"notification for \"-987654\""_s << u"987654"_s << u"\"<id:"_s;
        QTest::newRow("channel") << u"author chat:-1001234567890, ok"_s << u"1001234567890"_s << u"chat:<id:"_s;
        QTest::newRow("json") << u"{\"chat_id\":-1001234567890}"_s << u"1234567890"_s << u"\"chat_id\":<id:"_s;
        QTest::newRow("glued") << u"user123456789"_s << u"123456789"_s << u"user<id:"_s;
        QTest::newRow("phone") << u"number +4915112345678 set"_s << u"4915112345678"_s << u"number <tel:"_s;
        QTest::newRow("phone grouped") << u"number +49 151 1234-5678"_s << u"1234"_s << u"number <tel:"_s;
        QTest::newRow("phone without plus") << u"number 4915112345678"_s << u"4915112345678"_s << u"number <id:"_s;
        QTest::newRow("user name") << u"lookup of @some_body: none"_s << u"some_body"_s << u"of <name:"_s;
        QTest::newRow("invitation") << u"open https://t.me/+AbCdEf_123 now"_s << u"AbCdEf"_s << u"open <link:"_s;
        QTest::newRow("bare link") << u"open t.me/somebody"_s << u"somebody"_s << u"open <link:"_s;
        QTest::newRow("deep link") << u"tg://resolve?phone=4915112345678&text=x"_s << u"text=x"_s << u"<link:"_s;
        QTest::newRow("login link") << u"tg://login?token=c2VjcmV0"_s << u"c2VjcmV0"_s << u"<link:"_s;
        QTest::newRow("path") << u"file /home/user/.local/share/teleling/photos/123456_y.jpg"_s << u"/home/user"_s << u"file <path>"_s;
        QTest::newRow("api hash") << u"hash "_s + QString(32, u'a') << QString(32, u'a') << u"hash <key:"_s;
        QTest::newRow("database key") << u"key "_s + QString(64, u'b') << QString(64, u'b') << u"key <key:"_s;
    }
    void anonymizesIdentifiers()
    {
        QFETCH(QString, text);
        QFETCH(QString, secret);
        QFETCH(QString, kind);
        const QString out = Log::anonymize(text);
        QVERIFY2(!out.contains(secret), qPrintable(out));
        QVERIFY2(out.contains(kind), qPrintable(out));
        // Same value, same pseudonym.
        QCOMPARE(Log::anonymize(text), out);
    }

    void pseudonymsTellValuesApart()
    {
        QVERIFY(Log::anonymize(u"123456789"_s) != Log::anonymize(u"123456780"_s));
        QCOMPARE(Log::anonymize(u"+49 151 12345678"_s), Log::anonymize(u"+4915112345678"_s));
        const QString two = Log::anonymize(u"123456789 123456789"_s);
        QCOMPARE(two.section(u' ', 0, 0), two.section(u' ', 1, 1));
    }

    // What diagnosis needs stays readable.
    void keepsOtherText_data()
    {
        QTest::addColumn<QString>("text");
        QTest::newRow("duration") << u"command 17 history_load ok after 123456 ms"_s;
        QTest::newRow("size") << u"downloaded 1234567 bytes"_s;
        QTest::newRow("fraction") << u"ratio 0.1234567"_s;
        QTest::newRow("time") << u"next sync 2026-11-26 12:00:00.000 CET"_s;
        QTest::newRow("url") << u"see https://example.org/a/b"_s;
        QTest::newRow("error code") << u"error 420: FLOOD_WAIT_30"_s;
    }
    void keepsOtherText()
    {
        QFETCH(QString, text);
        QCOMPARE(Log::anonymize(text), text);
    }

    void levelsSwitchCategories()
    {
        Log::setLevel(Log::Level::Quiet);
        QVERIFY(!lcSync().isInfoEnabled());
        QVERIFY(lcSync().isWarningEnabled());
        Log::setLevel(Log::Level::Normal);
        QVERIFY(lcSync().isInfoEnabled());
        QVERIFY(!lcSync().isDebugEnabled());
        QVERIFY(!lcTrace().isDebugEnabled());
        Log::setLevel(Log::Level::Debug);
        QVERIFY(lcSync().isDebugEnabled());
        QVERIFY(!lcTrace().isDebugEnabled());
        Log::setLevel(Log::Level::Trace);
        QVERIFY(lcTrace().isDebugEnabled());
        QCOMPARE(Log::levelFromString(Log::levelName(Log::Level::Debug)), Log::Level::Debug);
        QCOMPARE(Log::levelFromString(u"bogus"_s), Log::Level::Normal);
    }

    void rustHookFollowsLevel()
    {
        QString filter;
        Log::setRustFilterHook([&filter](const QString &f) { filter = f; });
        QCOMPARE(filter, Log::rustFilter(Log::level()));
        Log::setLevel(Log::Level::Quiet);
        QCOMPARE(filter, Log::rustFilter(Log::Level::Quiet));
        Log::setRustFilterHook({});
    }

    void fileIsLimitedAndAnonymized()
    {
        Log::install();
        Log::setLevel(Log::Level::Normal);
        QFile::remove(Log::filePath());
        QFile::remove(Log::filePath() + u".1"_s);
        Log::setFileEnabled(true);
        const QString line = u"number +4915112345678 "_s + QString(200, u'x');
        for (int i = 0; i < 6000; ++i) {
            qCInfo(lcSync) << line;
        }
        Log::writeRust(2, u"teleling_core::receive"_s, u"sender=123456789"_s);
        Log::setFileEnabled(false);
        const qint64 size = QFileInfo(Log::filePath()).size();
        QVERIFY(size > 0);
        QVERIFY(size <= Log::MaxFileBytes);
        QVERIFY(QFileInfo(Log::filePath() + u".1"_s).size() <= Log::MaxFileBytes);

        QTemporaryDir dir;
        const QString exported = dir.filePath(u"export.log"_s);
        QVERIFY(Log::exportTo(exported));
        QFile f(exported);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray all = f.readAll();
        QVERIFY(!all.contains("4915112345678"));
        QVERIFY(!all.contains("123456789"));
        QVERIFY(all.contains(" W rust: teleling_core::receive: sender=<id:"));
        QVERIFY(all.contains(" I teleling.sync: "));
    }
};

QTEST_GUILESS_MAIN(TestLog)
#include "test_log.moc"
