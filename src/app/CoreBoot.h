// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QPointer>

#include <functional>

class DatabaseKey;

// Brings the core up: reads the database key (wallet or key file), opens the databases and starts the core.
// Failures are kept apart: a key that cannot be read (wallet locked, prompt cancelled, no answer) and other start
// errors (storage full, I/O) can be retried without touching any data; only data that does not open with its key
// (wrong key, corrupt database) offers to start over.
class CoreBoot : public QObject
{
    Q_OBJECT
public:
    enum class State {
        Idle,
        LoadingKey,
        Running,
        KeyFailed, // the key could not be read; retry() tries again
        StartFailed, // the core did not start for another reason (storage full, I/O); retry() tries again
        DatabaseFailed, // the databases do not open with the key; resetData() starts over
    };
    Q_ENUM(State)

    struct Core {
        // Opens the databases in dataDir with key and starts the core; returns an error text or "" on success.
        std::function<QString(const QString &dataDir, const QString &key)> start;
        // Stops the core; true when it is stopped (nothing may write into dataDir any more).
        std::function<bool()> shutdown;
    };

    CoreBoot(const QString &dataDir, bool useSecretService, Core core, QObject *parent = nullptr);
    ~CoreBoot() override;

    State state() const;
    QString dataDir() const;

    // First start. Ends with coreStarted() or failed(); each attempt ends with attemptFinished().
    void start();
    // Reads the key and starts again after KeyFailed or StartFailed. No-op in any other state.
    // After KeyFailed this also happens by itself each time the screen is unlocked: that opens the wallet on many
    // systems, for the first time after the phone was switched on.
    void retry();
    // Starts over after databaseFailed(): stops the core, moves the data directory aside (never deletes it, the
    // name is "<dataDir>.backup-<time>[-n]") and starts with an empty one. When the core does not stop or the
    // directory cannot be moved, nothing else happens and failed() tells why.
    void resetData();
    QString error() const;

    // Stops a core and waits for its databases to close: each call of shutdown waits up to 2 s, tried three times.
    // False when the core still runs after that. The process must then not end through exit(): TDLib aborts when its
    // static destructors run while it is open.
    static bool stopAndWait(const std::function<bool()> &shutdown);

    // State for a start error of RustCore::start ("wrong_key: ...", "io: ...").
    static State classify(const QString &startError);

Q_SIGNALS:
    void coreStarted();
    // state is KeyFailed, StartFailed or DatabaseFailed.
    void failed(CoreBoot::State state, const QString &message);
    // An attempt (start, retry, reset) begins / is over, with whatever result.
    void attemptStarted();
    void attemptFinished();

private Q_SLOTS:
    void onScreenLocked(bool locked);

private:
    void loadKey();
    void onKey(const QString &key);
    void onKeyFailed(const QString &message);
    void setState(State state);
    void fail(State state, const QString &message);
    QString backupPath() const;

    QString m_dataDir;
    bool m_useSecretService;
    Core m_core;
    State m_state = State::Idle;
    QString m_error;
    QPointer<DatabaseKey> m_key;
};
