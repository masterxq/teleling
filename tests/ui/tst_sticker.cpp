// SPDX-License-Identifier: AGPL-3.0-or-later
// Animated stickers: what is played, what is refused (files come from strangers), and when nothing is drawn.
#include "StickerAnimation.h"
#include "StickerFile.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
QByteArray gzip(const QByteArray &data)
{
    quint32 crc = ~0u;
    for (const char c : data) {
        crc ^= quint8(c);
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    }
    crc = ~crc;
    // qCompress: length, zlib header, deflated data, checksum
    const QByteArray deflated = qCompress(data).mid(6).chopped(4);
    QByteArray out = QByteArray::fromHex("1f8b0800000000000003") + deflated;
    for (const quint32 v : {crc, quint32(data.size())}) {
        for (int i = 0; i < 4; ++i)
            out.append(char(v >> (8 * i)));
    }
    return out;
}

// A disc that moves across in half a second. As text: rlottie wants "ty" first, QJsonObject sorts.
const QByteArray Disc = R"({"v":"5.5.2","fr":60,"ip":0,"op":30,"w":512,"h":512,"assets":[],"layers":[{"ty":4,"ind":1,"ip":0,"op":30,"st":0,"sr":1,
"ks":{"p":{"a":1,"k":[{"t":0,"s":[100,256],"i":{"x":[0.5],"y":[0.5]},"o":{"x":[0.5],"y":[0.5]}},{"t":30,"s":[400,256]}]},
"a":{"a":0,"k":[0,0]},"s":{"a":0,"k":[100,100]},"r":{"a":0,"k":0},"o":{"a":0,"k":100}},
"shapes":[{"ty":"gr","it":[{"ty":"el","p":{"a":0,"k":[0,0]},"s":{"a":0,"k":[150,150]}},{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}},
{"ty":"tr","p":{"a":0,"k":[0,0]},"a":{"a":0,"k":[0,0]},"s":{"a":0,"k":[100,100]},"r":{"a":0,"k":0},"o":{"a":0,"k":100}}]}]}]})";

QJsonObject animation()
{
    return QJsonDocument::fromJson(Disc).object();
}

QByteArray text(const QJsonObject &o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}
}

class TestSticker : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString file(const QString &name, const QByteArray &data)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write(data);
        return path;
    }

private Q_SLOTS:
    void unpacks()
    {
        const QByteArray data = QByteArray("abc").repeated(20000);
        QCOMPARE(Lottie::unpack(gzip(data), 100000), data);
        QVERIFY(Lottie::unpack(gzip(data), 59999).isEmpty());
        QVERIFY(Lottie::unpack(gzip(data).chopped(20), 100000).isEmpty());
        QVERIFY(Lottie::unpack("no gzip", 100000).isEmpty());
        QVERIFY(Lottie::unpack({}, 100000).isEmpty());
        // A few KiB that unpack to a lot
        QVERIFY(Lottie::unpack(gzip(QByteArray(50 * 1024 * 1024, ' ')), 4 * 1024 * 1024).isEmpty());
    }

    void refuses()
    {
        QVERIFY(Lottie::acceptable(text(animation())));
        const auto with = [](const QString &key, const QJsonValue &value) {
            QJsonObject o = animation();
            o.insert(key, value);
            return text(o);
        };
        QVERIFY(!Lottie::acceptable("{}"));
        QVERIFY(!Lottie::acceptable(text(animation()).chopped(10)));
        QVERIFY(!Lottie::acceptable(with(u"op"_s, 100000)));
        QVERIFY(!Lottie::acceptable(with(u"fr"_s, 0)));
        QVERIFY(!Lottie::acceptable(with(u"w"_s, 1000000)));
        // Pictures outside the file
        QVERIFY(!Lottie::acceptable(with(u"assets"_s, QJsonArray{QJsonObject{{u"id"_s, u"a"_s}, {u"u"_s, u"/etc/"_s}, {u"p"_s, u"passwd"_s}}})));
        // A composition that contains itself, and few that are many together
        const QJsonObject inner{{u"ty"_s, 0}, {u"refId"_s, u"a"_s}};
        QJsonObject loop = animation();
        loop.insert(u"assets"_s, QJsonArray{QJsonObject{{u"id"_s, u"a"_s}, {u"layers"_s, QJsonArray{inner}}}});
        loop.insert(u"layers"_s, QJsonArray{inner});
        QVERIFY(!Lottie::acceptable(text(loop)));
        QJsonArray assets;
        for (int i = 0; i < 8; ++i) {
            QJsonArray layers;
            for (int k = 0; k < 10; ++k)
                layers << QJsonObject{{u"ty"_s, 0}, {u"refId"_s, QString::number(i + 1)}};
            assets << QJsonObject{{u"id"_s, QString::number(i)}, {u"layers"_s, layers}};
        }
        loop.insert(u"assets"_s, assets);
        loop.insert(u"layers"_s, QJsonArray{QJsonObject{{u"ty"_s, 0}, {u"refId"_s, u"0"_s}}});
        QVERIFY(!Lottie::acceptable(text(loop)));
    }

    void draws()
    {
        const auto sticker = StickerFile::open(file(u"gut.tgs"_s, gzip(Disc)), u"tgs"_s);
        QVERIFY(sticker);
        QCOMPARE(sticker->duration(), 500);
        qint64 last = -1;
        const QImage first = sticker->picture(0, 128, last);
        QCOMPARE(first.size(), QSize(128, 128));
        QCOMPARE(first.pixelColor(25, 64), QColor(Qt::red));
        QCOMPARE(first.pixelColor(120, 5).alpha(), 0);
        QCOMPARE(last, 0);
        QVERIFY(sticker->picture(3, 128, last).isNull()); // still the same one
        QCOMPARE(last, 0);
        const QImage later = sticker->picture(480, 128, last);
        QCOMPARE(later.pixelColor(25, 64).alpha(), 0);
        QVERIFY(later.pixelColor(97, 64).alpha() > 200);
    }

    void drawsVideo()
    {
        const auto sticker = StickerFile::open(QStringLiteral(TELELING_WEBM), u"webm"_s);
        QVERIFY(sticker);
        QVERIFY(sticker->duration() > 1000 && sticker->duration() < 3000);
        qint64 last = -1;
        const QImage first = sticker->picture(0, 128, last);
        QCOMPARE(first.size(), QSize(128, 128));
        QCOMPARE(last, 0);
        // Transparent around the disc in the middle
        QCOMPARE(first.pixelColor(2, 2).alpha(), 0);
        QVERIFY(first.pixelColor(64, 64).alpha() > 200);
        QVERIFY(!sticker->picture(700, 128, last).isNull());
        QVERIFY(last > 500);
        // Again from the start
        const QImage again = sticker->picture(0, 128, last);
        QCOMPARE(last, 0);
        QCOMPARE(again, first);
    }

    void broken_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QString>("format");
        const QByteArray good = gzip(Disc);
        QTest::newRow("tgs empty") << QByteArray() << u"tgs"_s;
        QTest::newRow("tgs cut") << good.first(good.size() / 2) << u"tgs"_s;
        QTest::newRow("tgs not packed") << Disc << u"tgs"_s;
        QTest::newRow("tgs noise") << QByteArray::fromHex("1f8b0800000000000003ffffffff00112233") << u"tgs"_s;
        QFile f(QStringLiteral(TELELING_WEBM));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray video = f.readAll();
        QTest::newRow("webm empty") << QByteArray() << u"webm"_s;
        QTest::newRow("webm head only") << video.first(300) << u"webm"_s;
        QTest::newRow("webm cut") << video.first(video.size() / 2) << u"webm"_s;
        QByteArray noise = video;
        for (qsizetype i = 400; i < noise.size(); i += 7)
            noise[i] = char(i * 31);
        QTest::newRow("webm noise") << noise << u"webm"_s;
        // Nothing but WebM is opened by this name.
        QFile other(QStringLiteral(TELELING_WEBM).replace(u"sticker.webm"_s, u"gif.mp4"_s));
        QVERIFY(other.open(QIODevice::ReadOnly));
        QTest::newRow("webm other kind") << other.readAll() << u"webm"_s;
        QTest::newRow("webm too large") << video + QByteArray(2 * 1024 * 1024, '\0') << u"webm"_s;
        QTest::newRow("unknown") << good << u"mp4"_s;
    }
    // The still picture stays, and nothing more is tried.
    void broken()
    {
        QFETCH(QByteArray, data);
        QFETCH(QString, format);
        QQuickWindow window;
        StickerAnimation item(window.contentItem());
        item.setSize(QSizeF(100, 100));
        QSignalSpy failed(&item, &StickerAnimation::failedChanged);
        item.setProperty("format", format);
        item.setFile(file(u"kaputt"_s, data));
        item.setRunning(true);
        QTRY_VERIFY_WITH_TIMEOUT(item.failed(), 8000);
        QTest::qWait(200);
        QCOMPARE(failed.size(), 1);
        QVERIFY(!item.drawn());
    }

    void plays_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("format");
        QTest::newRow("tgs") << file(u"spielt.tgs"_s, gzip(Disc)) << u"tgs"_s;
        QTest::newRow("webm") << QStringLiteral(TELELING_WEBM) << u"webm"_s;
    }
    void plays()
    {
        QFETCH(QString, path);
        QFETCH(QString, format);
        QQuickWindow window;
        window.resize(200, 200);
        window.show();
        StickerAnimation item(window.contentItem());
        item.setSize(QSizeF(100, 100));
        item.setProperty("loops", 2);
        item.setProperty("format", format);
        item.setFile(path);
        QTest::qWait(200);
        QCOMPARE(item.pictures(), 0); // not on screen
        item.setRunning(true);
        QTRY_VERIFY(item.pictures() > 4);
        QVERIFY(item.drawn());
        // Off screen: nothing is drawn, then it goes on.
        item.setRunning(false);
        QTest::qWait(100);
        const int paused = item.pictures();
        QTest::qWait(400);
        QCOMPARE(item.pictures(), paused);
        QVERIFY(!item.finished());
        item.setRunning(true);
        QTRY_VERIFY_WITH_TIMEOUT(item.finished(), 8000);
        QVERIFY(item.drawn());
        const int end = item.pictures();
        QTest::qWait(300);
        QCOMPARE(item.pictures(), end);
        item.play();
        QTRY_VERIFY(item.pictures() > end + 4);
        // Gone in the middle of a picture
        item.setFile({});
        QVERIFY(!item.drawn());
    }
};

QTEST_MAIN(TestSticker)
#include "tst_sticker.moc"
