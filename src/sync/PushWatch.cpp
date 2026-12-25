// SPDX-License-Identifier: GPL-3.0-or-later
#include "PushWatch.h"

#include "log/LogCategories.h"

#include <algorithm>

PushWatch::PushWatch(SyncClock *clock, QObject *parent)
    : QObject(parent)
    , m_clock(clock ? clock : SyncClock::system())
    , m_timer(m_clock->createTimer(this))
{
    connect(m_timer, &SyncTimer::timeout, this, &PushWatch::refresh);
}

PushWatch::~PushWatch() = default;

void PushWatch::setTiming(const Timing &timing)
{
    m_timing = timing;
}

void PushWatch::setWanted(bool wanted)
{
    if (wanted == m_wanted) {
        return;
    }
    m_wanted = wanted;
    // Switched on again or another account: nothing of the past counts.
    m_suspect = {};
    m_lastMiss = {};
    m_fallbackUntil = {};
    m_rejectedAt = {};
    update();
}

void PushWatch::setAvailable(bool available)
{
    m_available = available;
    update();
}

void PushWatch::setConnected(bool connected)
{
    if (connected == m_connected) {
        return;
    }
    m_connected = connected;
    m_connectionLost = connected ? QDateTime() : m_clock->now();
    update();
}

void PushWatch::setRegistration(Registration registration)
{
    if (registration == m_registration) {
        return;
    }
    m_registration = registration;
    m_registeredAt = registration == Registration::Registered ? m_clock->now() : QDateTime();
    m_rejectedAt = registration == Registration::Rejected ? m_clock->now() : QDateTime();
    update();
}

void PushWatch::setLinked(bool linked)
{
    if (linked == m_linked) {
        return;
    }
    m_linked = linked;
    if (linked) {
        m_reliedTo = m_clock->now();
    } else {
        m_reliedFrom = carries() ? m_clock->now() : QDateTime();
        m_reliedTo = {};
    }
}

void PushWatch::received()
{
    m_lastPush = m_clock->now();
    m_suspect = {};
    update();
    Q_EMIT changed();
}

void PushWatch::messageArrived(const QDateTime &at)
{
    if (!carries() || !at.isValid() || m_suspect.isValid() || !m_reliedFrom.isValid() || !m_registeredAt.isValid()) {
        return;
    }
    const QDateTime now = m_clock->now();
    const QDateTime until = m_reliedTo.isValid() ? m_reliedTo : now;
    if (at < m_reliedFrom.addMSecs(m_timing.unlinkMs) || at < m_registeredAt.addMSecs(m_timing.settleMs)
        || at > until.addMSecs(-m_timing.lateMs)) {
        return;
    }
    if (m_lastPush.isValid() && m_lastPush >= at.addMSecs(-m_timing.clockSkewMs)) {
        return;
    }
    // After an outage the push service brings what it kept: give it the time to.
    m_suspect = at;
    m_judgeAt = now.addMSecs(m_timing.lateMs);
    plan();
}

void PushWatch::refresh()
{
    const QDateTime now = m_clock->now();
    if (m_suspect.isValid() && now >= m_judgeAt) {
        judge();
    }
    if (m_fallbackUntil.isValid() && now >= m_fallbackUntil) {
        qCInfo(lcSync) << "push: trying again";
        m_fallbackUntil = {};
        // One more miss is enough to go back.
        m_lastMiss = now;
        Q_EMIT renewRequested();
    }
    if (m_rejectedAt.isValid() && now >= m_rejectedAt.addMSecs(m_timing.rejectedRetryMs)) {
        m_rejectedAt = now;
        Q_EMIT renewRequested();
    }
    update();
}

void PushWatch::judge()
{
    m_suspect = {};
    if (!carries() || !m_connected) {
        return;
    }
    const QDateTime now = m_clock->now();
    if (m_lastMiss.isValid() && m_lastMiss.msecsTo(now) < m_timing.missMemoryMs) {
        qCInfo(lcSync) << "push: messages without a push again, back to a connection of our own";
        m_fallbackUntil = now.addMSecs(m_timing.fallbackMs);
        return;
    }
    qCInfo(lcSync) << "push: a message came without a push, registering anew";
    m_lastMiss = now;
    Q_EMIT renewRequested();
}

bool PushWatch::usableConnection() const
{
    return m_connected || (m_connectionLost.isValid() && m_clock->now() < m_connectionLost.addMSecs(m_timing.connectionGraceMs));
}

void PushWatch::update()
{
    State s = State::Connecting;
    if (!m_wanted) {
        s = State::Off;
    } else if (!m_available) {
        s = State::Unavailable;
    } else if (m_registration == Registration::Rejected) {
        s = State::Rejected;
    } else if (m_fallbackUntil.isValid()) {
        s = State::Fallback;
    } else if (m_registration == Registration::Registered && usableConnection()) {
        s = State::Active;
    }
    const bool before = carries();
    const bool differs = s != m_state;
    if (differs) {
        qCInfo(lcSync) << "push:" << m_state << "->" << s;
        m_state = s;
    }
    plan();
    if (!differs) {
        return;
    }
    if (before != carries()) {
        if (!m_linked) {
            // Only from now on can a push be missed, and no longer.
            m_reliedFrom = carries() ? m_clock->now() : QDateTime();
        }
        Q_EMIT carriesChanged(carries());
    }
    Q_EMIT changed();
}

void PushWatch::plan()
{
    QDateTime next;
    const auto consider = [&next](const QDateTime &at) {
        if (at.isValid() && (!next.isValid() || at < next)) {
            next = at;
        }
    };
    if (m_wanted) {
        consider(m_suspect.isValid() ? m_judgeAt : QDateTime());
        consider(m_fallbackUntil);
        consider(m_rejectedAt.isValid() ? m_rejectedAt.addMSecs(m_timing.rejectedRetryMs) : QDateTime());
        if (m_state == State::Active && m_connectionLost.isValid()) {
            consider(m_connectionLost.addMSecs(m_timing.connectionGraceMs));
        }
    }
    if (next.isValid()) {
        m_timer->start(std::max<qint64>(m_clock->now().msecsTo(next), 0) + 1);
    } else {
        m_timer->stop();
    }
}
