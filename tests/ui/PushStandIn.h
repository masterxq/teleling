// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QObject>

// Stands in for PushStatus (Teleling.settings.push) in the preview and the tests: the demo mode has no push service,
// and its real object would register one for the user.
class PushStandIn : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(bool available MEMBER available NOTIFY changed)
    Q_PROPERTY(QString state MEMBER state NOTIFY changed)
    Q_PROPERTY(qint64 lastPush MEMBER lastPush NOTIFY changed)
    Q_PROPERTY(qint64 fallbackUntil MEMBER fallbackUntil NOTIFY changed)

public:
    using QObject::QObject;

    QString mode() const { return m_mode; }
    void setMode(const QString &mode)
    {
        m_mode = mode;
        Q_EMIT changed();
    }
    // "none" is active without a push so far, everything else as in PushStatus.
    void show(const QString &what)
    {
        available = what != QLatin1String("unavailable");
        state = what == QLatin1String("none") ? QStringLiteral("active") : what;
        m_mode = what == QLatin1String("off") ? QStringLiteral("connection") : QStringLiteral("auto");
        const QDateTime now = QDateTime::currentDateTime();
        lastPush = what == QLatin1String("active") ? now.addSecs(-1500).toMSecsSinceEpoch() : 0;
        fallbackUntil = what == QLatin1String("fallback") ? now.addSecs(4 * 3600).toMSecsSinceEpoch() : 0;
        Q_EMIT changed();
    }

    bool available = true;
    QString state = QStringLiteral("active");
    qint64 lastPush = 0;
    qint64 fallbackUntil = 0;

Q_SIGNALS:
    void changed();

private:
    QString m_mode = QStringLiteral("auto");
};
