// SPDX-License-Identifier: GPL-3.0-or-later
#include "DemoPhoneBook.h"

#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRandomGenerator>
#include <QStandardItemModel>

using namespace Qt::StringLiterals;

namespace
{
// A head-and-shoulders silhouette on a gradient from a to b; seed varies skin, hair and shirt.
QImage portrait(const QColor &a, const QColor &b, int seed)
{
    const int s = 256;
    QImage img(s, s, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QRandomGenerator rng(seed);
    QLinearGradient bg(0, 0, s, s);
    bg.setColorAt(0, a);
    bg.setColorAt(1, b);
    p.fillRect(img.rect(), bg);
    QRadialGradient glow(s * 0.7, s * 0.25, s * 0.6);
    glow.setColorAt(0, QColor(255, 255, 255, 90));
    glow.setColorAt(1, QColor(255, 255, 255, 0));
    p.fillRect(img.rect(), glow);
    const QColor skin = QColor::fromHsv(20 + rng.bounded(15), 70 + rng.bounded(60), 150 + rng.bounded(80));
    const QColor hair = QColor::fromHsv(20 + rng.bounded(20), 120 + rng.bounded(100), 40 + rng.bounded(90));
    const QColor shirt = QColor::fromHsv(rng.bounded(360), 90 + rng.bounded(100), 90 + rng.bounded(120));
    QPainterPath body;
    body.moveTo(s * 0.12, s);
    body.cubicTo(s * 0.14, s * 0.72, s * 0.32, s * 0.66, s * 0.5, s * 0.66);
    body.cubicTo(s * 0.68, s * 0.66, s * 0.86, s * 0.72, s * 0.88, s);
    body.closeSubpath();
    p.fillPath(body, shirt);
    p.fillRect(QRectF(s * 0.43, s * 0.52, s * 0.14, s * 0.16), skin.darker(110));
    p.setPen(Qt::NoPen);
    p.setBrush(hair);
    p.drawEllipse(QPointF(s * 0.5, s * 0.38), s * 0.2, s * 0.21);
    p.setBrush(skin);
    p.drawEllipse(QPointF(s * 0.5, s * 0.42), s * 0.155, s * 0.18);
    p.setBrush(hair);
    QPainterPath fringe;
    fringe.moveTo(s * 0.33, s * 0.38);
    fringe.cubicTo(s * 0.36, s * 0.2, s * 0.64, s * 0.18, s * 0.67, s * 0.38);
    fringe.cubicTo(s * 0.6, s * 0.29, s * 0.42, s * 0.28, s * 0.33, s * 0.38);
    p.drawPath(fringe);
    return img;
}
}

namespace DemoPhoneBook
{
QAbstractItemModel *create(QObject *parent)
{
    auto *model = new QStandardItemModel(parent);
    int seed = 100;
    auto add = [&](const QString &name, const QStringList &numbers, bool photo = false, QColor a = {}, QColor b = {}) {
        auto *item = new QStandardItem(name);
        item->setData(numbers, Qt::UserRole + 4);
        item->setData(QString(u"vcard:/demo/"_s + QString::number(seed)), Qt::UserRole);
        if (photo) {
            item->setData(portrait(a, b, seed), Qt::DecorationRole);
        }
        ++seed;
        model->appendRow(item);
    };
    // Contacts on Telegram: a different name, a photo for contacts without profile picture, a name for one without.
    add(u"Mum"_s, {u"+49 151 00000109"_s});
    add(u"Ben Schulz"_s, {u"0151 00000104"_s}, true, QColor(0xb5, 0xc9, 0xe8), QColor(0x4a, 0x5f, 0x8a));
    add(u"Paul Neumann"_s, {u"+4915100000112"_s}, true, QColor(0xe8, 0xc9, 0xa5), QColor(0x8a, 0x5f, 0x3a));
    add(u"Kai Richter"_s, {u"+4915100000114"_s});
    // Not (yet) known to be on Telegram.
    add(u"Grandma Gerda"_s, {u"030 1234567"_s});
    add(u"Dr. Krüger Dental Practice"_s, {u"040 5550101"_s});
    add(u"Spoke Bike Workshop"_s, {u"0511 404404"_s});
    add(u"Greta Lindqvist"_s, {u"+46 70 1234567"_s}, true, QColor(0xf0, 0xd8, 0xa0), QColor(0xb0, 0x60, 0x50));
    add(u"Nora Albrecht"_s, {u"0176 22233344"_s, u"030 9876543"_s});
    add(u"Yusuf Demir"_s, {u"0172 5556667"_s}, true, QColor(0xa0, 0xd0, 0xc8), QColor(0x30, 0x70, 0x80));
    add(u"Without a number"_s, {});
    // For measurements with a large phone book: so many further people, one in three with a photo.
    const int more = qEnvironmentVariableIntValue("TELELING_DEMO_PHONEBOOK");
    static constexpr QLatin1StringView first[] = {"Anna"_L1, "Bernd"_L1, "Clara"_L1, "Dirk"_L1, "Elif"_L1, "Frank"_L1, "Gesa"_L1, "Hans"_L1, "Ines"_L1, "Jan"_L1, "Katja"_L1, "Lars"_L1, "Marta"_L1, "Nils"_L1, "Olga"_L1, "Pavel"_L1};
    static constexpr QLatin1StringView last[] = {"Arndt"_L1, "Becker"_L1, "Conrad"_L1, "Diaz"_L1, "Engel"_L1, "Fuchs"_L1, "Graf"_L1, "Huber"_L1, "Ivanov"_L1, "Jung"_L1, "Keller"_L1, "Lorenz"_L1, "Maurer"_L1};
    const QImage photo = more > 0 ? portrait(QColor(0xa0, 0xd0, 0xc8), QColor(0x30, 0x70, 0x80), 7) : QImage();
    for (int i = 0; i < more; ++i) {
        auto *item = new QStandardItem(first[i % std::size(first)] + u' ' + last[(i / 16) % std::size(last)] + u' ' + QString::number(i));
        item->setData(QStringList{u"+4917"_s + QString::number(100000000 + i)}, Qt::UserRole + 4);
        item->setData(QString(u"vcard:/demo/more"_s + QString::number(i)), Qt::UserRole);
        if (i % 3 == 0) {
            item->setData(photo.copy(), Qt::DecorationRole);
        }
        model->appendRow(item);
    }
    return model;
}
}
