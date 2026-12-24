// SPDX-License-Identifier: AGPL-3.0-or-later
// The texts of the C++ parts come from the catalogue "teleling", also in a program that names another one as its own.
#include "MessageText.h"
#include "TelelingApi.h"
#include "TelelingModels.h"
#include "demo/DemoSession.h"

#include <KLocalizedString>
#include <QDateTime>
#include <QStandardPaths>
#include <QTest>

using namespace Qt::StringLiterals;

class TestCatalog : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void german()
    {
        KLocalizedString::setApplicationDomain("another");
        KLocalizedString::addDomainLocaleDir("teleling", QStringLiteral(TELELING_LOCALE_DIR));
        KLocalizedString::setLanguages({u"de"_s});
        QStandardPaths::setTestModeEnabled(true);
        DemoSession session{DemoSession::Options()};
        session.setUpModels();
        QCOMPARE(TelelingModels::api()->formatListTime(QDateTime::currentDateTime().addDays(-1).toMSecsSinceEpoch()), u"Gestern"_s);
        QVERIFY(MessageText::snippet({}, u"voice"_s).contains(u"Sprachnachricht"_s));
    }
};

QTEST_MAIN(TestCatalog)
#include "tst_catalog.moc"
