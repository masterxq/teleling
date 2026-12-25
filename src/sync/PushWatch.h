// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "SyncClock.h"

#include <QDateTime>
#include <QObject>

// Decides whether push messages (UnifiedPush) may stand in for a connection of our own while the system sleeps, and
// finds out when they do not come: a later fetch brings a message to notify about for which there was no push. The
// first one renews the registration, the second within a day brings the connection back for some hours.
class PushWatch : public QObject
{
    Q_OBJECT
public:
    enum class State {
        Off, // not wanted, or no account
        Unavailable, // no push service on this system
        Connecting, // not registered yet, or the push service has no connection
        Active,
        Fallback, // pushes did not come
        Rejected, // Telegram does not take the registration
    };
    Q_ENUM(State)

    enum class Registration {
        None,
        Pending,
        Registered,
        Rejected,
    };

    struct Timing {
        // The push service connects anew every 20 min; shorter gaps than this do not count.
        qint64 connectionGraceMs = 90'000;
        // A message younger than this may still get its push.
        qint64 lateMs = 60'000;
        // Between the clocks of the phone and of the server.
        qint64 clockSkewMs = 30'000;
        // Telegram may take the app for connected for a moment after it disconnected.
        qint64 unlinkMs = 10'000;
        // Nothing is expected of a new registration for this long.
        qint64 settleMs = 5 * 60'000;
        qint64 fallbackMs = 6 * 3'600'000;
        // Two misses within this time are one too many.
        qint64 missMemoryMs = 24 * 3'600'000;
        // Until a rejected registration is tried anew.
        qint64 rejectedRetryMs = 6 * 3'600'000;
    };

    // clock is not owned; null uses the system's.
    explicit PushWatch(SyncClock *clock = nullptr, QObject *parent = nullptr);
    ~PushWatch() override;

    void setTiming(const Timing &timing);

    State state() const { return m_state; }
    // Pushes stand in for the connection while the system sleeps.
    bool carries() const { return m_state == State::Active; }
    Registration registration() const { return m_registration; }
    QDateTime lastPush() const { return m_lastPush; }
    // Invalid unless in the fallback.
    QDateTime fallbackUntil() const { return m_fallbackUntil; }

    // Inputs.
    void setWanted(bool wanted);
    void setAvailable(bool available);
    void setConnected(bool connected);
    void setRegistration(Registration registration);
    // Our own connection is open: messages come over it, with or without a push.
    void setLinked(bool linked);
    void received();
    // A message to notify about arrived; at is its time on the server.
    void messageArrived(const QDateTime &at);
    // Looks at the clock again: timers do not run while the process is frozen or the system sleeps.
    void refresh();

Q_SIGNALS:
    void changed();
    void carriesChanged(bool carries);
    // The registration should be made anew, with a new endpoint.
    void renewRequested();

private:
    void judge();
    void update();
    void plan();
    bool usableConnection() const;

    SyncClock *m_clock;
    SyncTimer *m_timer;
    Timing m_timing;
    State m_state = State::Off;
    bool m_wanted = false;
    bool m_available = false;
    bool m_connected = false;
    bool m_linked = false;
    Registration m_registration = Registration::None;
    QDateTime m_registeredAt;
    QDateTime m_rejectedAt;
    QDateTime m_connectionLost;
    // The time without a connection of our own in which only pushes could tell; the last one while linked.
    QDateTime m_reliedFrom;
    QDateTime m_reliedTo;
    QDateTime m_lastPush;
    // A message without a push so far, and when it is judged.
    QDateTime m_suspect;
    QDateTime m_judgeAt;
    QDateTime m_lastMiss;
    QDateTime m_fallbackUntil;
};
