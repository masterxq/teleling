// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QTimer>

#include <memory>

class QDBusServiceWatcher;

namespace KUnifiedPush
{
class Connector;
}

// Push messages over UnifiedPush: the registration with the push service of the session (the "distributor") and the
// messages it hands over. Their content is not looked at, they only say that something waits.
//
// listen() has to be called before the event loop starts: D-Bus starts the program for a push, and the call that
// brings it follows at once.
//
// The endpoint and its keys are secrets: they are only in the signal endpointChanged() and never logged.
// Built without KUnifiedPush nothing is available and nothing happens.
class PushReceiver : public QObject
{
    Q_OBJECT

public:
    explicit PushReceiver(QObject *parent = nullptr);
    ~PushReceiver() override;

    static bool isSupported();

    // Whether the session has a push service, running or one that D-Bus can start.
    bool isAvailable() const { return m_available; }
    // Whether it has a connection to its server. A push service that does not tell counts as connected.
    bool isConnected() const { return m_connected; }

    // Takes messages of an existing registration, but does not register yet.
    void listen();
    // Registers, or takes the registration back.
    void setRegistered(bool registered);
    // Gives up the registration for a new one, with another endpoint.
    void renew();

    // The time until a failed registration is tried anew.
    void setRetryInterval(int ms);
    // How long the push service may take to confirm the end of a registration.
    void setDropTimeout(int ms);

Q_SIGNALS:
    void availableChanged(bool available);
    void connectedChanged(bool connected);
    // An endpoint to pass on, keys in base64url without padding.
    void endpointChanged(const QString &endpoint, const QString &p256dh, const QString &auth);
    // There is none any more.
    void endpointGone();
    void received();

private Q_SLOTS:
    void queryStatus();

private:
    void createConnector();
    void onStateChanged();
    void onEndpoint();
    void drop();
    void dropped();
    void updateServices();
    void setAvailable(bool available);
    void setConnected(bool connected);

    QDBusConnection m_bus;
    QDBusServiceWatcher *m_watcher = nullptr;
    std::unique_ptr<KUnifiedPush::Connector> m_connector;
    QTimer m_retry;
    QTimer m_drop;
    bool m_available = false;
    bool m_connected = false;
    bool m_wanted = false;
    // setRegistered() was called: one left over from the last time is wanted or has gone.
    bool m_decided = false;
    // The old registration is being taken back.
    bool m_dropping = false;
    bool m_hasEndpoint = false;
    bool m_startRequested = false;
    quint64 m_query = 0;
};
