// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QDBusObjectPath>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

// Where the device is, for sending it once: asks the location portal while active, keeps the most accurate answer and
// ends the session as soon as that is good, after half a minute or when switched off. The position is never logged.
//
// TELELING_LOCATION_SOURCE (tests, preview): "<lat>,<lon>,<accuracy>" is found at once, "denied" and "none" fail.
// Without RealDevices::allow() the portal is never asked; a made-up place stands in.
class OwnLocation : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    // "off", "searching" (nothing yet), "found" (position is set; better ones may follow while refining), "denied",
    // "unavailable" (no portal, no service) or "timeout" (nothing came).
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool refining READ refining NOTIFY changed)
    // {lat, lon, accuracy}: degrees, metres (0 = unknown)
    Q_PROPERTY(QVariantMap position READ position NOTIFY changed)

public:
    explicit OwnLocation(QObject *parent = nullptr);
    ~OwnLocation() override;

    bool active() const { return m_active; }
    void setActive(bool active);
    QString state() const { return m_state; }
    bool refining() const { return m_state == QLatin1String("found") && m_searching; }
    QVariantMap position() const { return m_position; }

    // Takes over a position if it is better than the one so far.
    void take(double lat, double lon, double accuracy);

Q_SIGNALS:
    void changed();

private Q_SLOTS:
    void onUpdated(const QDBusObjectPath &session, const QVariantMap &location);
    void onStarted(uint response, const QVariantMap &results);

private:
    void ask();
    void startSession();
    // Ends the search with what there is, or with this state.
    void finish(const QString &state);
    void closeSession();

    bool m_active = false;
    bool m_searching = false;
    QString m_state = QStringLiteral("off");
    QVariantMap m_position;
    QString m_session;
    QString m_request;
    QTimer m_timeout;
};
