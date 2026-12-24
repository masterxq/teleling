// SPDX-License-Identifier: AGPL-3.0-or-later
#include "OwnLocation.h"

#include "RealDevices.h"
#include "log/LogCategories.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRandomGenerator>

#include <utility>

using namespace Qt::StringLiterals;

namespace
{
const QString PortalService = u"org.freedesktop.portal.Desktop"_s;
const QString PortalPath = u"/org/freedesktop/portal/desktop"_s;
const QString LocationInterface = u"org.freedesktop.portal.Location"_s;
const QString RequestInterface = u"org.freedesktop.portal.Request"_s;
const QString SessionInterface = u"org.freedesktop.portal.Session"_s;
constexpr int TimeoutMs = 30000;
// Good enough to stop looking (m).
constexpr double GoodAccuracy = 30;
// "EXACT" of the portal.
constexpr uint Exact = 5;

QString token()
{
    return u"teleling%1"_s.arg(QRandomGenerator::global()->generate());
}
}

OwnLocation::OwnLocation(QObject *parent)
    : QObject(parent)
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(TimeoutMs);
    connect(&m_timeout, &QTimer::timeout, this, [this] { finish(u"timeout"_s); });
}

OwnLocation::~OwnLocation()
{
    closeSession();
}

void OwnLocation::setActive(bool active)
{
    if (active == m_active)
        return;
    m_active = active;
    m_position.clear();
    m_searching = active;
    m_state = active ? u"searching"_s : u"off"_s;
    if (active) {
        m_timeout.start();
        ask();
    } else {
        m_timeout.stop();
        closeSession();
    }
    Q_EMIT changed();
}

void OwnLocation::finish(const QString &state)
{
    if (!m_searching)
        return;
    m_searching = false;
    m_timeout.stop();
    closeSession();
    if (m_position.isEmpty())
        m_state = state;
    Q_EMIT changed();
}

void OwnLocation::take(double lat, double lon, double accuracy)
{
    if (!m_searching || !(lat >= -90 && lat <= 90) || !(lon >= -180 && lon <= 180))
        return;
    if (!(accuracy > 0))
        accuracy = 0;
    const double had = m_position.value(u"accuracy"_s).toDouble();
    if (m_position.isEmpty() || (accuracy > 0 && (had <= 0 || accuracy <= had))) {
        m_position = {{u"lat"_s, lat}, {u"lon"_s, lon}, {u"accuracy"_s, accuracy}};
        m_state = u"found"_s;
        Q_EMIT changed();
    }
    if (accuracy > 0 && accuracy <= GoodAccuracy)
        finish({});
}

void OwnLocation::ask()
{
    QString source = qEnvironmentVariable("TELELING_LOCATION_SOURCE");
    if (source.isEmpty() && !RealDevices::allowed())
        source = u"51.79911,10.61563,25"_s;
    if (!source.isEmpty()) {
        QTimer::singleShot(200, this, [this, source] {
            const auto parts = source.split(u',');
            if (parts.size() == 3)
                take(parts.at(0).toDouble(), parts.at(1).toDouble(), parts.at(2).toDouble());
            else
                finish(source == "denied"_L1 ? u"denied"_s : u"unavailable"_s);
        });
        return;
    }
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.connect(PortalService, PortalPath, LocationInterface, u"LocationUpdated"_s, this, SLOT(onUpdated(QDBusObjectPath, QVariantMap)));
    // The path of the session follows from our name and the token.
    const QString sessionToken = token();
    m_session = u"/org/freedesktop/portal/desktop/session/%1/%2"_s.arg(bus.baseService().mid(1).replace(u'.', u'_'), sessionToken);
    auto msg = QDBusMessage::createMethodCall(PortalService, PortalPath, LocationInterface, u"CreateSession"_s);
    msg << QVariantMap{{u"session_handle_token"_s, sessionToken}, {u"accuracy"_s, Exact}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, session = m_session](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (session != m_session)
            return;
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError()) {
            qCInfo(lcUi) << "no location portal:" << reply.error().name();
            finish(u"unavailable"_s);
            return;
        }
        m_session = reply.value().path();
        startSession();
    });
}

void OwnLocation::startSession()
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    const QString requestToken = token();
    m_request = u"/org/freedesktop/portal/desktop/request/%1/%2"_s.arg(bus.baseService().mid(1).replace(u'.', u'_'), requestToken);
    bus.connect(PortalService, m_request, RequestInterface, u"Response"_s, this, SLOT(onStarted(uint, QVariantMap)));
    auto msg = QDBusMessage::createMethodCall(PortalService, PortalPath, LocationInterface, u"Start"_s);
    msg << QVariant::fromValue(QDBusObjectPath(m_session)) << QString() << QVariantMap{{u"handle_token"_s, requestToken}};
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(msg, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, session = m_session](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (w->isError() && session == m_session) {
            qCInfo(lcUi) << "location portal refused:" << w->error().name();
            finish(u"unavailable"_s);
        }
    });
}

void OwnLocation::onStarted(uint response, const QVariantMap &)
{
    // 1: the user said no; 2: the service behind the portal is missing or failed.
    if (response != 0)
        finish(response == 1 ? u"denied"_s : u"unavailable"_s);
}

void OwnLocation::onUpdated(const QDBusObjectPath &session, const QVariantMap &location)
{
    if (session.path() == m_session)
        take(location.value(u"Latitude"_s, 1000).toDouble(), location.value(u"Longitude"_s, 1000).toDouble(), location.value(u"Accuracy"_s).toDouble());
}

void OwnLocation::closeSession()
{
    if (m_session.isEmpty())
        return;
    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.disconnect(PortalService, PortalPath, LocationInterface, u"LocationUpdated"_s, this, SLOT(onUpdated(QDBusObjectPath, QVariantMap)));
    if (!m_request.isEmpty())
        bus.disconnect(PortalService, std::exchange(m_request, {}), RequestInterface, u"Response"_s, this, SLOT(onStarted(uint, QVariantMap)));
    bus.send(QDBusMessage::createMethodCall(PortalService, std::exchange(m_session, {}), SessionInterface, u"Close"_s));
}
