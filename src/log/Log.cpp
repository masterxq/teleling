// SPDX-License-Identifier: GPL-3.0-or-later
#include "Log.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMutex>
#include <QRegularExpression>
#include <QStandardPaths>

#include <cstdio>

using namespace Qt::StringLiterals;

namespace
{
struct State {
    QMutex mutex;
    Log::Level level = Log::Level::Normal;
    QByteArray salt;
    bool fileEnabled = false;
    QFile file;
    std::function<void(const QString &)> rustHook;
    bool installed = false;
};

State &state()
{
    static State s;
    return s;
}

char typeLetter(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return 'D';
    case QtInfoMsg:
        return 'I';
    case QtWarningMsg:
        return 'W';
    case QtCriticalMsg:
        return 'E';
    case QtFatalMsg:
        return 'F';
    }
    return '?';
}

QString pseudonym(const QByteArray &salt, const char *kind, const QString &value)
{
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(salt);
    h.addData(value.toLower().toUtf8());
    return u"<"_s + QLatin1StringView(kind) + u':' + QString::fromLatin1(h.result().left(3).toHex()) + u'>';
}

QString logDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + u"/teleling"_s;
}

// Caller holds the mutex.
void writeToFile(State &s, const QByteArray &line)
{
    if (!s.fileEnabled) {
        return;
    }
    if (!s.file.isOpen()) {
        QDir().mkpath(logDir());
        s.file.setFileName(Log::filePath());
        if (!s.file.open(QIODevice::Append | QIODevice::WriteOnly)) {
            return;
        }
        s.file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    if (s.file.size() + line.size() > Log::MaxFileBytes) {
        const QString path = s.file.fileName();
        s.file.close();
        QFile::remove(path + u".1"_s);
        QFile::rename(path, path + u".1"_s);
        if (!s.file.open(QIODevice::Append | QIODevice::WriteOnly)) {
            return;
        }
        s.file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    }
    s.file.write(line);
    s.file.flush();
}

void emitLine(QtMsgType type, const QString &category, const QString &message)
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    const QString text = Log::anonymize(message);
    const QByteArray line = (QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + u' ' + QLatin1Char(typeLetter(type))
                             + u' ' + category + u": "_s + text + u'\n')
                                .toUtf8();
    std::fwrite(line.constData(), 1, size_t(line.size()), stderr);
    std::fflush(stderr);
    writeToFile(s, line);
}

void handler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    // KUnifiedPush writes the endpoint and the token of the registration into its debug output, both secrets.
    if ((type == QtDebugMsg || type == QtInfoMsg) && qstrncmp(context.category, "org.kde.kunifiedpush", 20) == 0) {
        return;
    }
    emitLine(type, QString::fromLatin1(context.category ? context.category : "default"), message);
    if (type == QtFatalMsg) {
        std::abort();
    }
}

QString qtRules(Log::Level level)
{
    switch (level) {
    case Log::Level::Quiet:
        return u"teleling.*.debug=false\nteleling.*.info=false"_s;
    case Log::Level::Normal:
        return u"teleling.*.debug=false\nteleling.*.info=true\nteleling.trace.info=false"_s;
    case Log::Level::Debug:
        return u"teleling.*.debug=true\nteleling.*.info=true\nteleling.trace.debug=false\nteleling.trace.info=false"_s;
    case Log::Level::Trace:
        return u"teleling.*.debug=true\nteleling.*.info=true"_s;
    }
    return {};
}
}

namespace Log
{
Level levelFromString(const QString &name)
{
    if (name == "quiet"_L1) {
        return Level::Quiet;
    }
    if (name == "debug"_L1) {
        return Level::Debug;
    }
    if (name == "trace"_L1) {
        return Level::Trace;
    }
    return Level::Normal;
}

QString levelName(Level level)
{
    switch (level) {
    case Level::Quiet:
        return u"quiet"_s;
    case Level::Normal:
        break;
    case Level::Debug:
        return u"debug"_s;
    case Level::Trace:
        return u"trace"_s;
    }
    return u"normal"_s;
}

void install()
{
    State &s = state();
    {
        QMutexLocker lock(&s.mutex);
        if (s.installed) {
            return;
        }
        s.installed = true;
    }
    qInstallMessageHandler(handler);
}

QString rustFilter(Level level)
{
    switch (level) {
    case Level::Quiet:
        return u"warn"_s;
    case Level::Normal:
        break;
    case Level::Debug:
        return u"info,teleling_core=debug,teleling_ffi=debug"_s;
    case Level::Trace:
        return u"debug,teleling_core=trace,teleling_ffi=trace"_s;
    }
    return u"warn,teleling_core=info"_s;
}

void setLevel(Level level)
{
    State &s = state();
    std::function<void(const QString &)> hook;
    {
        QMutexLocker lock(&s.mutex);
        s.level = level;
        hook = s.rustHook;
    }
    QLoggingCategory::setFilterRules(qtRules(level));
    if (hook) {
        hook(rustFilter(level));
    }
}

Level level()
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    return s.level;
}

void setRustFilterHook(std::function<void(const QString &)> hook)
{
    State &s = state();
    Level current;
    {
        QMutexLocker lock(&s.mutex);
        s.rustHook = hook;
        current = s.level;
    }
    if (hook) {
        hook(rustFilter(current));
    }
}

void setSalt(const QByteArray &salt)
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    s.salt = salt;
}

void setFileEnabled(bool enabled)
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    s.fileEnabled = enabled;
    if (!enabled && s.file.isOpen()) {
        s.file.close();
    }
}

bool fileEnabled()
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    return s.fileEnabled;
}

QString filePath()
{
    return logDir() + u"/teleling.log"_s;
}

bool exportTo(const QString &path)
{
    State &s = state();
    QMutexLocker lock(&s.mutex);
    QByteArray data;
    for (const QString &part : QStringList{filePath() + u".1"_s, filePath()}) {
        QFile f(part);
        if (f.open(QIODevice::ReadOnly)) {
            data += f.readAll();
        }
    }
    if (data.isEmpty()) {
        return false;
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return out.write(data) == data.size() && out.flush();
}

QString anonymize(const QString &text)
{
    // One pass over the text: a pseudonym is never looked at again. The first alternative that matches wins.
    static const QRegularExpression re(QStringLiteral(
        // Links to people, chats, invitations and log-ins.
        "(?<link>(?:https?://)?(?:www\\.)?\\b(?:t\\.me|telegram\\.(?:me|dog))/[^\\s\"'<>]+|\\btg:[^\\s\"'<>]+)"
        // Absolute paths with at least two components; not URLs ("https://...").
        "|(?<path>(?<![\\w:/.])/(?:[^\\s/\"'<>]+/)+[^\\s\"'<>,;)]*)"
        // Keys and hashes of 16 or 32 bytes.
        "|(?<key>\\b(?:[0-9a-fA-F]{32}){1,2}\\b)"
        // Phone numbers, also grouped for reading.
        "|(?<tel>\\+[0-9](?:[ -]?[0-9]){6,14}(?![0-9]))"
        "|(?<name>(?<![\\w.])@[A-Za-z]\\w{3,31}\\b)"
        // User, chat and message ids are plain numbers (as are phone numbers without "+"): every longer number that
        // is no fraction and carries no unit.
        "|(?<id>(?<![0-9.])-?[0-9]{5,}+(?!\\s?(?:ms|bytes)\\b))"));

    const QByteArray &salt = state().salt;
    QString out;
    qsizetype last = 0;
    for (auto it = re.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        out += QStringView(text).mid(last, m.capturedStart() - last);
        last = m.capturedEnd();
        if (m.hasCaptured(u"path"_s)) {
            out += u"<path>"_s;
            continue;
        }
        for (const char *kind : {"link", "key", "tel", "name", "id"}) {
            if (m.hasCaptured(QString::fromLatin1(kind))) {
                QString value = m.captured();
                if (value.startsWith(u'+')) {
                    value.remove(u' ').remove(u'-');
                }
                out += pseudonym(salt, kind, value);
                break;
            }
        }
    }
    return out + QStringView(text).mid(last);
}

void writeRust(int level, const QString &target, const QString &message)
{
    QtMsgType type = QtDebugMsg;
    if (level <= 1) {
        type = QtCriticalMsg;
    } else if (level == 2) {
        type = QtWarningMsg;
    } else if (level == 3) {
        type = QtInfoMsg;
    }
    // The core filters by level itself; its lines are not subject to the Qt rules.
    const QString text = target.isEmpty() ? message : target + u": "_s + message;
    if (!state().installed) {
        const QByteArray line = (u"rust: "_s + anonymize(text) + u'\n').toUtf8();
        std::fwrite(line.constData(), 1, size_t(line.size()), stderr);
        return;
    }
    emitLine(type, u"rust"_s, text);
}
}
