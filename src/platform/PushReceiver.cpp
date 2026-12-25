// SPDX-License-Identifier: GPL-3.0-or-later
#include "PushReceiver.h"

#include "log/LogCategories.h"

#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>

#include <algorithm>
#include <utility>

#if TELELING_HAVE_KUNIFIEDPUSH
#include <KLocalizedString>
#include <KUnifiedPush/Connector>
#else
namespace KUnifiedPush
{
class Connector
{
};
}
#endif

using namespace Qt::StringLiterals;

namespace
{
const QString ServiceName = u"org.teleling.Teleling"_s;
constexpr auto DistributorPrefix = "org.unifiedpush.Distributor."_L1;
// The push service of KDE tells about its connection.
const QString KdeService = u"org.unifiedpush.Distributor.kde"_s;
const QString ManagementPath = u"/Management"_s;
const QString ManagementInterface = u"org.kde.kunifiedpush.Management"_s;
constexpr int StatusConnected = 2;
}

PushReceiver::PushReceiver(QObject *parent)
    : QObject(parent)
    , m_bus(QDBusConnection::sessionBus())
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(10 * 60'000);
    m_drop.setSingleShot(true);
    m_drop.setInterval(10'000);
#if TELELING_HAVE_KUNIFIEDPUSH
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (m_wanted && m_connector && !m_dropping) {
            m_connector->registerClient(i18n("Messenger for Telegram"));
        }
    });
    connect(&m_drop, &QTimer::timeout, this, &PushReceiver::dropped);
    if (!m_bus.isConnected() || !m_bus.interface()) {
        return;
    }
    m_watcher = new QDBusServiceWatcher(QString(DistributorPrefix.chopped(1)) + u'*', m_bus,
                                        QDBusServiceWatcher::WatchForRegistration | QDBusServiceWatcher::WatchForUnregistration, this);
    connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, &PushReceiver::updateServices);
    connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
        m_startRequested = false;
        updateServices();
    });
    m_bus.connect(KdeService, ManagementPath, ManagementInterface, u"statusChanged"_s, this, SLOT(queryStatus()));
    updateServices();
#endif
}

PushReceiver::~PushReceiver() = default;

bool PushReceiver::isSupported()
{
    return TELELING_HAVE_KUNIFIEDPUSH;
}

void PushReceiver::setRetryInterval(int ms)
{
    m_retry.setInterval(ms);
}

void PushReceiver::setDropTimeout(int ms)
{
    m_drop.setInterval(ms);
}

void PushReceiver::setAvailable(bool available)
{
    if (available != m_available) {
        m_available = available;
        qCInfo(lcSync) << "push: push service in the session:" << available;
        Q_EMIT availableChanged(available);
    }
}

void PushReceiver::setConnected(bool connected)
{
    if (connected != m_connected) {
        m_connected = connected;
        qCInfo(lcSync) << "push: push service connected:" << connected;
        Q_EMIT connectedChanged(connected);
    }
}

void PushReceiver::updateServices()
{
    const auto isDistributor = [](const QString &name) {
        return name.startsWith(DistributorPrefix);
    };
    const QStringList running = m_bus.interface()->registeredServiceNames().value().filter(DistributorPrefix);
    if (std::ranges::any_of(running, isDistributor)) {
        setAvailable(true);
        if (running.contains(KdeService)) {
            queryStatus();
        } else {
            setConnected(true);
        }
        return;
    }
    ++m_query;
    setConnected(false);
    const QStringList startable = m_bus.interface()->activatableServiceNames().value();
    const auto it = std::ranges::find_if(startable, isDistributor);
    setAvailable(it != startable.end());
    if (it != startable.end() && m_wanted && !std::exchange(m_startRequested, true)) {
        auto msg = QDBusMessage::createMethodCall(u"org.freedesktop.DBus"_s, u"/org/freedesktop/DBus"_s, u"org.freedesktop.DBus"_s,
                                                  u"StartServiceByName"_s);
        msg << *it << 0u;
        m_bus.asyncCall(msg);
    }
}

void PushReceiver::queryStatus()
{
    const quint64 query = ++m_query;
    auto *watcher = new QDBusPendingCallWatcher(
        m_bus.asyncCall(QDBusMessage::createMethodCall(KdeService, ManagementPath, ManagementInterface, u"status"_s)), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, query](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (query != m_query) {
            return;
        }
        const QDBusPendingReply<int> reply = *w;
        // One that does not answer the question has no management; anything else is an outage.
        const bool noAnswer = reply.isError()
            && (reply.error().type() == QDBusError::UnknownObject || reply.error().type() == QDBusError::UnknownInterface
                || reply.error().type() == QDBusError::UnknownMethod);
        setConnected(noAnswer || (!reply.isError() && reply.value() == StatusConnected));
    });
}

#if TELELING_HAVE_KUNIFIEDPUSH

void PushReceiver::createConnector()
{
    if (m_connector) {
        return;
    }
    m_connector = std::make_unique<KUnifiedPush::Connector>(ServiceName);
    connect(m_connector.get(), &KUnifiedPush::Connector::messageReceived, this, [this] {
        Q_EMIT received();
    });
    connect(m_connector.get(), &KUnifiedPush::Connector::endpointChanged, this, &PushReceiver::onEndpoint);
    connect(m_connector.get(), &KUnifiedPush::Connector::stateChanged, this, &PushReceiver::onStateChanged);
}

void PushReceiver::listen()
{
    if (m_bus.isConnected() && m_bus.interface()) {
        createConnector();
    }
}

void PushReceiver::setRegistered(bool registered)
{
    if ((registered == m_wanted && m_decided) || !m_bus.isConnected() || !m_bus.interface()) {
        return;
    }
    m_decided = true;
    m_wanted = registered;
    if (!registered) {
        drop();
        return;
    }
    updateServices();
    if (m_dropping) {
        // Follows when the old one is gone.
        return;
    }
    createConnector();
    m_connector->registerClient(i18n("Messenger for Telegram"));
    if (!m_connector->endpoint().isEmpty()) {
        // Known from the last time.
        onEndpoint();
    }
}

void PushReceiver::renew()
{
    if (m_wanted && !m_dropping) {
        qCInfo(lcSync) << "push: giving up the registration for a new one";
        drop();
    }
}

void PushReceiver::drop()
{
    m_retry.stop();
    if (m_dropping || !m_connector) {
        return;
    }
    m_dropping = true;
    if (m_connector->endpoint().isEmpty() || m_connector->state() == KUnifiedPush::Connector::NoDistributor) {
        dropped();
        return;
    }
    // The push service does not confirm the end of a registration it does not know.
    m_drop.start();
    m_connector->unregisterClient();
}

void PushReceiver::dropped()
{
    m_drop.stop();
    // Without its state the next one begins with a new token.
    m_connector->removeState();
    m_connector->disconnect(this);
    if (std::exchange(m_hasEndpoint, false)) {
        Q_EMIT endpointGone();
    }
    // Not from inside a signal of the old one, and gone before the next one: both use the same D-Bus object.
    QMetaObject::invokeMethod(this, [this] {
        m_connector.reset();
        m_dropping = false;
        if (m_wanted) {
            createConnector();
            m_connector->registerClient(i18n("Messenger for Telegram"));
        }
    }, Qt::QueuedConnection);
}

void PushReceiver::onStateChanged()
{
    using State = KUnifiedPush::Connector::State;
    const State state = m_connector->state();
    qCInfo(lcSync) << "push: registration with the push service:" << state;
    if (m_dropping) {
        if (state == State::Unregistered || state == State::NoDistributor) {
            dropped();
        }
        return;
    }
    switch (state) {
    case State::Error:
        m_retry.start();
        break;
    case State::Unregistered:
        // Ended by the push service, or it is there again and the connector registers next.
        if (m_wanted) {
            m_retry.start();
        }
        break;
    case State::Registered:
        m_retry.stop();
        break;
    case State::Registering:
    case State::NoDistributor:
        break;
    }
}

void PushReceiver::onEndpoint()
{
    if (m_dropping || !m_wanted) {
        return;
    }
    const QString endpoint = m_connector->endpoint();
    if (endpoint.isEmpty()) {
        if (std::exchange(m_hasEndpoint, false)) {
            Q_EMIT endpointGone();
        }
        return;
    }
    const auto encoded = [](const QByteArray &key) {
        return QString::fromLatin1(key.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };
    m_hasEndpoint = true;
    Q_EMIT endpointChanged(endpoint, encoded(m_connector->contentEncryptionPublicKey()), encoded(m_connector->contentEncryptionAuthSecret()));
}

#else

void PushReceiver::createConnector() { }
void PushReceiver::listen() { }
void PushReceiver::setRegistered(bool) { }
void PushReceiver::renew() { }
void PushReceiver::drop() { }
void PushReceiver::dropped() { }
void PushReceiver::onStateChanged() { }
void PushReceiver::onEndpoint() { }

#endif
