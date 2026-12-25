// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

class CoreBackend;
class PushReceiver;
class PushWatch;
class Settings;
class SyncScheduler;

// Push messages as a whole: takes the endpoint of the push service to the core, tells the scheduler whether pushes
// stand in for the connection, and is the object of the settings page (Teleling.settings.push).
class PushStatus : public QObject
{
    Q_OBJECT
    // "auto", "push" or "connection"
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    // The system has a push service.
    Q_PROPERTY(bool available READ available NOTIFY changed)
    // "off", "unavailable", "connecting", "active", "fallback" (pushes did not come, messages arrive over a connection
    // of our own) or "rejected" (by Telegram)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    // Milliseconds since 1970; 0 = none, and not in the fallback.
    Q_PROPERTY(qint64 lastPush READ lastPush NOTIFY changed)
    Q_PROPERTY(qint64 fallbackUntil READ fallbackUntil NOTIFY changed)

public:
    // None is owned.
    PushStatus(CoreBackend *core, Settings *settings, PushReceiver *receiver, PushWatch *watch, SyncScheduler *scheduler,
               QObject *parent = nullptr);
    // One that is always off.
    explicit PushStatus(Settings *settings, QObject *parent = nullptr);

    QString mode() const;
    void setMode(const QString &mode);
    bool available() const;
    QString state() const;
    qint64 lastPush() const;
    qint64 fallbackUntil() const;

    // Nothing happens before: the demo mode must not use the registration of the account.
    void enable();
    // State of the account as the core tells it. Only without an account the registration is taken back, not while there
    // is no answer yet (a core that has not started).
    void setAccountState(const QString &state);

Q_SIGNALS:
    void changed();

private:
    void setAccountReady(bool ready);
    void apply();
    void clear();
    void onCoreEvent(const QString &type, const QJsonObject &payload);
    void setRegistration(const QJsonObject &payload);

    CoreBackend *m_core = nullptr;
    Settings *m_settings;
    PushReceiver *m_receiver = nullptr;
    PushWatch *m_watch = nullptr;
    bool m_enabled = false;
    bool m_accountKnown = false;
    bool m_accountReady = false;
    // The endpoint of the push service is with the core.
    bool m_set = false;
};
