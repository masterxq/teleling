// SPDX-License-Identifier: GPL-3.0-or-later
#include "Fakes.h"
#include "sync/PushWatch.h"

#include <QSignalSpy>
#include <QTest>

using State = PushWatch::State;
using Registration = PushWatch::Registration;

namespace
{
constexpr qint64 Minute = 60'000;
constexpr qint64 Hour = 60 * Minute;
}

class TestPushWatch : public QObject
{
    Q_OBJECT

    std::unique_ptr<VirtualClock> clock;
    std::unique_ptr<PushWatch> watch;

    // Registered and past the first minutes; the connection of our own is closed for the sleep.
    void settle()
    {
        watch->setAvailable(true);
        watch->setConnected(true);
        watch->setLinked(true);
        watch->setWanted(true);
        watch->setRegistration(Registration::Registered);
        clock->advance(10 * Minute);
        watch->setLinked(false);
        QCOMPARE(watch->state(), State::Active);
    }

    // Sleeps for 15 min and fetches a message that came after the given time; back to sleep a minute later.
    void fetchWithoutPush(qint64 after = 5 * Minute)
    {
        const QDateTime at = clock->now().addMSecs(after);
        clock->sleepFor(15 * Minute);
        watch->refresh();
        watch->setLinked(true);
        watch->messageArrived(at);
        clock->advance(2 * Minute);
        watch->setLinked(false);
    }

private Q_SLOTS:
    void init()
    {
        watch.reset();
        clock = std::make_unique<VirtualClock>();
        watch = std::make_unique<PushWatch>(clock.get());
    }

    void states()
    {
        QSignalSpy carries(watch.get(), &PushWatch::carriesChanged);
        QCOMPARE(watch->state(), State::Off);
        watch->setWanted(true);
        QCOMPARE(watch->state(), State::Unavailable);
        watch->setAvailable(true);
        QCOMPARE(watch->state(), State::Connecting);
        watch->setConnected(true);
        QCOMPARE(watch->state(), State::Connecting);
        watch->setRegistration(Registration::Pending);
        QCOMPARE(watch->state(), State::Connecting);
        QCOMPARE(carries.size(), 0);
        watch->setRegistration(Registration::Registered);
        QCOMPARE(watch->state(), State::Active);
        QCOMPARE(carries.size(), 1);
        // The push service goes away.
        watch->setAvailable(false);
        QCOMPARE(watch->state(), State::Unavailable);
        QCOMPARE(carries.size(), 2);
        QCOMPARE(carries.last().first().toBool(), false);
        // Signed out.
        watch->setAvailable(true);
        QVERIFY(watch->carries());
        watch->setWanted(false);
        QCOMPARE(watch->state(), State::Off);
        QVERIFY(!watch->carries());
    }

    void shortGapsOfTheConnectionDoNotCount()
    {
        settle();
        QSignalSpy carries(watch.get(), &PushWatch::carriesChanged);
        for (int i = 0; i < 5; ++i) {
            clock->advance(20 * Minute);
            watch->setConnected(false);
            clock->advance(3'000);
            watch->setConnected(true);
        }
        QCOMPARE(carries.size(), 0);
        // A long one does.
        watch->setConnected(false);
        clock->advance(89'000);
        QVERIFY(watch->carries());
        clock->advance(2'000);
        QVERIFY(!watch->carries());
        QCOMPARE(watch->state(), State::Connecting);
        watch->setConnected(true);
        QVERIFY(watch->carries());
        // Also when it passed in the sleep, where timers stand still.
        watch->setConnected(false);
        clock->sleepFor(10 * Minute);
        watch->refresh();
        QVERIFY(!watch->carries());
    }

    void rejectedIsTriedAgain()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        watch->setRegistration(Registration::Rejected);
        QCOMPARE(watch->state(), State::Rejected);
        QVERIFY(!watch->carries());
        clock->advance(6 * Hour - 1'000);
        QCOMPARE(renew.size(), 0);
        clock->advance(2'000);
        QCOMPARE(renew.size(), 1);
        clock->advance(Hour);
        QCOMPARE(renew.size(), 1);
        watch->setRegistration(Registration::Registered);
        QCOMPARE(watch->state(), State::Active);
    }

    void missingPushRenewsThenFallsBack()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        fetchWithoutPush();
        QCOMPARE(renew.size(), 1);
        QCOMPARE(watch->state(), State::Active);

        // The new registration, and its first minutes.
        watch->setLinked(true);
        watch->setRegistration(Registration::Pending);
        watch->setRegistration(Registration::Registered);
        watch->setLinked(false);
        fetchWithoutPush(2 * Minute);
        QCOMPARE(renew.size(), 1);
        QCOMPARE(watch->state(), State::Active);

        fetchWithoutPush();
        QCOMPARE(renew.size(), 1);
        QCOMPARE(watch->state(), State::Fallback);
        QVERIFY(!watch->carries());
        const QDateTime until = watch->fallbackUntil();
        QVERIFY(until > clock->now().addMSecs(6 * Hour - 2 * Minute));

        // Six hours later, most of them asleep.
        clock->sleepFor(5 * Hour);
        watch->refresh();
        QCOMPARE(watch->state(), State::Fallback);
        clock->sleepFor(Hour);
        watch->refresh();
        QCOMPARE(watch->state(), State::Active);
        QVERIFY(!watch->fallbackUntil().isValid());
        QCOMPARE(renew.size(), 2);

        // Still nothing comes: back at the first miss.
        watch->setLinked(true);
        clock->advance(10 * Minute);
        watch->setLinked(false);
        fetchWithoutPush();
        QCOMPARE(renew.size(), 2);
        QCOMPARE(watch->state(), State::Fallback);
    }

    void oldMissIsForgotten()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        fetchWithoutPush();
        QCOMPARE(renew.size(), 1);
        clock->sleepFor(24 * Hour);
        fetchWithoutPush();
        QCOMPARE(renew.size(), 2);
        QCOMPARE(watch->state(), State::Active);
    }

    void whatIsNoMiss_data()
    {
        QTest::addColumn<int>("afterSleepS"); // time of the message after the connection was closed
        QTest::addColumn<int>("pushS"); // time of a push, -1: none
        QTest::addColumn<int>("latePushS"); // the same, after the fetch
        QTest::addColumn<bool>("miss");
        QTest::newRow("no push") << 300 << -1 << -1 << true;
        QTest::newRow("push") << 300 << 308 << -1 << false;
        QTest::newRow("push, clock of the phone slow") << 300 << 280 << -1 << false;
        QTest::newRow("push for an earlier message only") << 300 << 200 << -1 << true;
        QTest::newRow("push after an outage") << 300 << -1 << 30 << false;
        QTest::newRow("sent before the sleep") << -20 << -1 << -1 << false;
        QTest::newRow("sent while disconnecting") << 5 << -1 << -1 << false;
        QTest::newRow("just sent") << 870 << -1 << -1 << false;
        QTest::newRow("without a time") << -1 << -1 << -1 << false;
    }

    void whatIsNoMiss()
    {
        QFETCH(int, afterSleepS);
        QFETCH(int, pushS);
        QFETCH(int, latePushS);
        QFETCH(bool, miss);
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        const QDateTime at = afterSleepS == -1 ? QDateTime() : clock->now().addSecs(afterSleepS);
        if (pushS >= 0) {
            clock->sleepFor(pushS * 1000);
            watch->received();
            // Its fetch failed.
            clock->sleepFor(900'000 - pushS * 1000);
        } else {
            clock->sleepFor(900'000);
        }
        watch->setLinked(true);
        watch->messageArrived(at);
        if (latePushS >= 0) {
            clock->advance(latePushS * 1000);
            watch->received();
        }
        clock->advance(2 * Minute);
        QCOMPARE(renew.size(), miss ? 1 : 0);
        QCOMPARE(watch->lastPush().isValid(), pushS >= 0 || latePushS >= 0);
    }

    void messagesOverOurConnectionNeedNoPush()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        watch->setLinked(true);
        clock->advance(20 * Minute);
        watch->messageArrived(clock->now().addMSecs(-5 * Minute));
        clock->advance(2 * Minute);
        // Pushes were not relied on when the connection was closed.
        watch->setConnected(false);
        clock->advance(2 * Minute);
        watch->setLinked(false);
        clock->sleepFor(10 * Minute);
        watch->setConnected(true);
        watch->setLinked(true);
        watch->messageArrived(clock->now().addMSecs(-5 * Minute));
        clock->advance(2 * Minute);
        QCOMPARE(renew.size(), 0);
    }

    // The push service lost its connection meanwhile: nothing it could have brought.
    void outageOfThePushServiceIsNoMiss()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        const QDateTime at = clock->now().addMSecs(5 * Minute);
        clock->sleepFor(15 * Minute);
        watch->setLinked(true);
        watch->messageArrived(at);
        watch->setConnected(false);
        clock->advance(2 * Minute);
        QCOMPARE(renew.size(), 0);
    }

    void anotherAccountStartsAnew()
    {
        settle();
        QSignalSpy renew(watch.get(), &PushWatch::renewRequested);
        fetchWithoutPush();
        fetchWithoutPush();
        QCOMPARE(watch->state(), State::Fallback);
        watch->setWanted(false);
        watch->setRegistration(Registration::None);
        QVERIFY(!watch->fallbackUntil().isValid());
        watch->setWanted(true);
        QCOMPARE(watch->state(), State::Connecting);
        settle();
        renew.clear();
        fetchWithoutPush();
        QCOMPARE(watch->state(), State::Active);
        QCOMPARE(renew.size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestPushWatch)
#include "test_pushwatch.moc"
