// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QObject>

class AddressBook;
class Application;
class ClockJumpDetector;
class ContactDirectory;
class CoreBackend;
class NetworkMonitor;
class Notifier;
class PowerState;
class PushReceiver;
class PushStatus;
class PushWatch;
class Settings;
class TelelingApi;
class SleepMonitor;
class SyncScheduler;
class TrayIndicator;
class WakeupScheduler;

// Creates the platform services and wires them to the core, the settings, the window life cycle and the QML API.
class Services : public QObject
{
    Q_OBJECT
public:
    // settings is not owned.
    Services(CoreBackend *core, Application *app, Settings *settings, QObject *parent = nullptr);

    Settings *settings() const { return m_settings; }
    SyncScheduler *scheduler() const { return m_scheduler; }
    Notifier *notifier() const { return m_notifier; }
    AddressBook *addressBook() const { return m_addressBook; }
    ContactDirectory *contacts() const { return m_contacts; }
    PushStatus *push() const { return m_push; }

    // Connects the QML API: active chat and window state, sync status, fetch requests, replies from notifications.
    void attachApi(TelelingApi *api);

    // Starts scheduling; call once the first start attempt of the core is over.
    void start();

    // Teleling cannot receive messages (start-up failed): the tray shows the problem, and when no window is visible a
    // notification asks to open Teleling. Cleared once the core runs.
    void reportProblem(const QString &text);
    void clearProblem();

private:
    void applySettings();
    // What the core has to know about this device: network (type, metered, download limit) and whether Teleling is in
    // use (online status). Sent when it changed, or always with force (a core that has just started knows nothing).
    void sendDeviceState(bool force = false);
    void publishSyncStatus();
    void onCoreEvent(const QString &type, const QJsonObject &payload);

    CoreBackend *m_core;
    Application *m_app;
    Settings *m_settings;
    TelelingApi *m_api = nullptr;
    NetworkMonitor *m_network;
    SleepMonitor *m_sleep;
    WakeupScheduler *m_wakeup;
    ClockJumpDetector *m_jump;
    PowerState *m_power;
    SyncScheduler *m_scheduler;
    PushReceiver *m_pushReceiver;
    PushWatch *m_pushWatch;
    PushStatus *m_push;
    AddressBook *m_addressBook;
    ContactDirectory *m_contacts;
    Notifier *m_notifier;
    TrayIndicator *m_tray;
    // Commands "network" and "app_active" as sent last.
    QJsonObject m_sentNetwork;
    QJsonObject m_sentActive;
    // The tray and a notification say that the session was ended from another device.
    bool m_sessionProblem = false;
};
