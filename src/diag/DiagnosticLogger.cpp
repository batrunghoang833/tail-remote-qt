#include "diag/DiagnosticLogger.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QSysInfo>

#include <csignal>
#include <cstdio>
#include <cstring>

#if defined(Q_OS_UNIX)
#  include <execinfo.h>
#  include <fcntl.h>
#  include <unistd.h>
#elif defined(Q_OS_WIN)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

namespace {

QtMessageHandler g_previousQtHandler = nullptr;
char g_crashLatestPath[512] = {0};
char g_crashSessionPath[512] = {0};

#if defined(Q_OS_UNIX)
void writeCrashToFd(int fd, const char *sigName) {
    if (fd < 0) return;
    const char *hdr1 = "\n================ CRASH SIGNAL RECEIVED: ";
    const char *hdr2 = " ================\n";
    (void)::write(fd, hdr1, std::strlen(hdr1));
    (void)::write(fd, sigName, std::strlen(sigName));
    (void)::write(fd, hdr2, std::strlen(hdr2));

    void *frames[48];
    const int count = ::backtrace(frames, 48);
    if (count > 0) {
        ::backtrace_symbols_fd(frames, count, fd);
    }
    const char *ftr = "=================================================================\n";
    (void)::write(fd, ftr, std::strlen(ftr));
}

void posixCrashHandler(int sig) {
    const char *sigName = "UNKNOWN";
    switch (sig) {
        case SIGSEGV: sigName = "SIGSEGV (Segmentation Fault)"; break;
        case SIGABRT: sigName = "SIGABRT (Abort)"; break;
        case SIGBUS:  sigName = "SIGBUS (Bus Error)"; break;
        case SIGFPE:  sigName = "SIGFPE (Floating Point Exception)"; break;
    }

    if (g_crashLatestPath[0] != '\0') {
        const int fd = ::open(g_crashLatestPath, O_WRONLY | O_APPEND | O_CREAT, 0600);
        if (fd >= 0) {
            writeCrashToFd(fd, sigName);
            ::close(fd);
        }
    }
    if (g_crashSessionPath[0] != '\0') {
        const int fd = ::open(g_crashSessionPath, O_WRONLY | O_APPEND | O_CREAT, 0600);
        if (fd >= 0) {
            writeCrashToFd(fd, sigName);
            ::close(fd);
        }
    }
    writeCrashToFd(STDERR_FILENO, sigName);

    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
#elif defined(Q_OS_WIN)
void appendWinCrashFile(const char *path, const char *text, DWORD len) {
    if (!path || path[0] == '\0') return;
    HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, text, len, &written, nullptr);
        CloseHandle(h);
    }
}

void writeWinCrashSummary(const char *label, unsigned long code) {
    void *frames[32]{};
    const USHORT count = RtlCaptureStackBackTrace(0, 32, frames, nullptr);
    char buf[2048]{};
    int pos = std::snprintf(buf, sizeof(buf),
                            "\n================ WINDOWS CRASH (%s, code=0x%08lX) ================\n",
                            label, code);
    for (USHORT i = 0; i < count && pos > 0 && pos < static_cast<int>(sizeof(buf)) - 64; ++i) {
        pos += std::snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos),
                             "  #%02u  %p\n", static_cast<unsigned>(i), frames[i]);
    }
    if (pos > 0 && pos < static_cast<int>(sizeof(buf)) - 80) {
        pos += std::snprintf(buf + pos, sizeof(buf) - static_cast<size_t>(pos),
                             "===================================================================\n");
    }
    if (pos > 0) {
        appendWinCrashFile(g_crashLatestPath, buf, static_cast<DWORD>(pos));
        appendWinCrashFile(g_crashSessionPath, buf, static_cast<DWORD>(pos));
    }
}

LONG WINAPI winUnhandledExceptionHandler(EXCEPTION_POINTERS *exInfo) {
    const unsigned long code = (exInfo && exInfo->ExceptionRecord) ? exInfo->ExceptionRecord->ExceptionCode : 0;
    writeWinCrashSummary("SEH Exception", code);
    return EXCEPTION_CONTINUE_SEARCH;
}

void winAbortHandler(int sig) {
    writeWinCrashSummary("Signal Abort", static_cast<unsigned long>(sig));
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}
#endif

void installCrashHandlers() {
#if defined(Q_OS_UNIX)
    std::signal(SIGSEGV, posixCrashHandler);
    std::signal(SIGABRT, posixCrashHandler);
    std::signal(SIGBUS, posixCrashHandler);
    std::signal(SIGFPE, posixCrashHandler);
#elif defined(Q_OS_WIN)
    SetUnhandledExceptionFilter(winUnhandledExceptionHandler);
    std::signal(SIGABRT, winAbortHandler);
    std::signal(SIGSEGV, winAbortHandler);
#endif
}

void qtMessageInterceptor(QtMsgType type, const QMessageLogContext &ctx, const QString &msg) {
    if (type == QtDebugMsg) {
        if (g_previousQtHandler) {
            g_previousQtHandler(type, ctx, msg);
        }
        return;
    }

    LogSeverity sev = LogSeverity::Info;
    if (type == QtWarningMsg) {
        sev = LogSeverity::Warn;
    } else if (type == QtCriticalMsg || type == QtFatalMsg) {
        sev = LogSeverity::Error;
    }

    const QString cat = (ctx.category && std::strlen(ctx.category) > 0 && std::strcmp(ctx.category, "default") != 0)
                            ? QStringLiteral("QT:%1").arg(QString::fromUtf8(ctx.category))
                            : QStringLiteral("QT");
    DiagnosticLogger::instance().log(sev, cat, msg);

    if (type == QtFatalMsg && g_previousQtHandler) {
        g_previousQtHandler(type, ctx, msg);
    }
}

} // namespace

QString LogEntry::formattedLine() const {
    const char *sevTag = "INFO ";
    if (severity == LogSeverity::Warn)  sevTag = "WARN ";
    if (severity == LogSeverity::Error) sevTag = "ERROR";

    return QStringLiteral("[%1] [%2] [%3] %4")
        .arg(timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
             QString::fromLatin1(sevTag),
             category.leftJustified(8, QLatin1Char(' ')),
             message);
}

DiagnosticLogger &DiagnosticLogger::instance() {
    static DiagnosticLogger s_instance;
    return s_instance;
}

DiagnosticLogger::DiagnosticLogger(QObject *parent)
    : QObject(parent) {
    qRegisterMetaType<LogEntry>("LogEntry");
}

DiagnosticLogger::~DiagnosticLogger() {
    QMutexLocker locker(&m_mutex);
    if (m_sessionFile.isOpen()) {
        m_sessionFile.flush();
        m_sessionFile.close();
    }
    if (m_latestFile.isOpen()) {
        m_latestFile.flush();
        m_latestFile.close();
    }
}

void DiagnosticLogger::initialize() {
    {
        QMutexLocker locker(&m_mutex);
        if (m_initialized) {
            return;
        }
        m_initialized = true;

        QString dataBase = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (dataBase.isEmpty()) {
            dataBase = QDir::homePath() + QStringLiteral("/.local/share/tailremote-qt");
        }
        m_logDir = dataBase + QStringLiteral("/logs");
        QDir().mkpath(m_logDir);
        rotateOldLogs(m_logDir, 10);

        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        m_sessionLogPath = m_logDir + QStringLiteral("/session-%1.log").arg(stamp);
        m_latestLogPath = m_logDir + QStringLiteral("/tailremote-qt-latest.log");

        m_sessionFile.setFileName(m_sessionLogPath);
        if (m_sessionFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            m_sessionFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        }

        m_latestFile.setFileName(m_latestLogPath);
        if (m_latestFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            m_latestFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        }

        const QByteArray latestBytes = m_latestLogPath.toUtf8();
        const QByteArray sessBytes = m_sessionLogPath.toUtf8();
        std::strncpy(g_crashLatestPath, latestBytes.constData(), sizeof(g_crashLatestPath) - 1);
        std::strncpy(g_crashSessionPath, sessBytes.constData(), sizeof(g_crashSessionPath) - 1);
    }

    installCrashHandlers();
    g_previousQtHandler = qInstallMessageHandler(qtMessageInterceptor);
    logSystemSnapshot();
}

void DiagnosticLogger::rotateOldLogs(const QString &dirPath, int keepMax) {
    QDir dir(dirPath);
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("session-*.log")},
                                                  QDir::Files, QDir::Time);
    for (int i = keepMax; i < files.size(); ++i) {
        QFile::remove(files[i].absoluteFilePath());
    }
}

void DiagnosticLogger::logSystemSnapshot() {
    info(QStringLiteral("BOOT"),
         QStringLiteral("TailRemote Qt %1 starting | Arch: %2 | Qt %3 | OS: %4 (kernel %5)")
             .arg(QCoreApplication::applicationVersion(),
                  QSysInfo::currentCpuArchitecture(),
                  QString::fromLatin1(qVersion()),
                  QSysInfo::prettyProductName(),
                  QSysInfo::kernelVersion()));

    info(QStringLiteral("BOOT"),
         QStringLiteral("Platform=%1 | XDG_SESSION_TYPE=%2 | DESKTOP=%3 | WAYLAND_DISPLAY=%4 | DISPLAY=%5")
             .arg(QGuiApplication::platformName(),
                  qEnvironmentVariable("XDG_SESSION_TYPE", QStringLiteral("unset")),
                  qEnvironmentVariable("XDG_CURRENT_DESKTOP", QStringLiteral("unset")),
                  qEnvironmentVariable("WAYLAND_DISPLAY", QStringLiteral("unset")),
                  qEnvironmentVariable("DISPLAY", QStringLiteral("unset"))));

    if (const QScreen *scr = QGuiApplication::primaryScreen()) {
        info(QStringLiteral("BOOT"),
             QStringLiteral("Primary screen: %1 (%2x%3 @ %4 Hz, DPR=%5)")
                 .arg(scr->name())
                 .arg(scr->size().width())
                 .arg(scr->size().height())
                 .arg(scr->refreshRate(), 0, 'f', 1)
                 .arg(scr->devicePixelRatio(), 0, 'f', 2));
    }

    info(QStringLiteral("BOOT"), QStringLiteral("Log file: %1").arg(m_latestLogPath));
}

QString DiagnosticLogger::redactSensitive(const QString &input) {
    if (input.isEmpty()) {
        return input;
    }
    QString out = input;

    static const QRegularExpression kUrlToken(
        QStringLiteral("([?&](?:token|access_token|auth)=)([^&\\s\"'<>]+)"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(kUrlToken, QStringLiteral("\\1<REDACTED>"));

    static const QRegularExpression kJsonSecrets(
        QStringLiteral("(\"(?:token|password|secret|tr_auth)\"\\s*:\\s*\")([^\"]*)(\")"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(kJsonSecrets, QStringLiteral("\\1<REDACTED>\\3"));

    static const QRegularExpression kCookieSecret(
        QStringLiteral("(tr_auth=|X-TailRemote-Local:\\s*)([^;\\s\"']+)"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(kCookieSecret, QStringLiteral("\\1<REDACTED>"));

    return out;
}

void DiagnosticLogger::setSessionContext(const QString &hostUrl, const QString &hostPlatform, const QString &connState) {
    QMutexLocker locker(&m_mutex);
    if (!hostUrl.isEmpty()) {
        m_ctxHostUrl = redactSensitive(hostUrl);
    }
    if (!hostPlatform.isEmpty()) {
        m_ctxHostPlatform = hostPlatform;
    }
    if (!connState.isEmpty()) {
        m_ctxConnState = connState;
    }
}

void DiagnosticLogger::log(LogSeverity severity, const QString &category, const QString &message) {
    LogEntry entry;
    entry.timestamp = QDateTime::currentDateTime();
    entry.severity = severity;
    entry.category = category.trimmed().toUpper();
    entry.message = redactSensitive(message.trimmed());

    int errCnt = 0;
    int warnCnt = 0;
    bool countsUpdated = false;

    {
        QMutexLocker locker(&m_mutex);
        m_entries.append(entry);
        if (m_entries.size() > 2000) {
            m_entries.removeFirst();
        }

        if (severity == LogSeverity::Error) {
            ++m_errorCount;
            countsUpdated = true;
        } else if (severity == LogSeverity::Warn) {
            ++m_warningCount;
            countsUpdated = true;
        }
        errCnt = m_errorCount;
        warnCnt = m_warningCount;

        const QByteArray rawLine = (entry.formattedLine() + QLatin1Char('\n')).toUtf8();
        if (m_sessionFile.isOpen()) {
            m_sessionFile.write(rawLine);
            m_sessionFile.flush();
        }
        if (m_latestFile.isOpen()) {
            m_latestFile.write(rawLine);
            m_latestFile.flush();
        }
    }

    QMetaObject::invokeMethod(this, [this, entry, countsUpdated, errCnt, warnCnt]() {
        emit entryAdded(entry);
        if (countsUpdated) {
            emit countsChanged(errCnt, warnCnt);
        }
    }, Qt::QueuedConnection);
}

QList<LogEntry> DiagnosticLogger::entriesSnapshot() const {
    QMutexLocker locker(&m_mutex);
    return m_entries;
}

int DiagnosticLogger::errorCount() const {
    QMutexLocker locker(&m_mutex);
    return m_errorCount;
}

int DiagnosticLogger::warningCount() const {
    QMutexLocker locker(&m_mutex);
    return m_warningCount;
}

void DiagnosticLogger::clearMemoryCounters() {
    {
        QMutexLocker locker(&m_mutex);
        m_entries.clear();
        m_errorCount = 0;
        m_warningCount = 0;
    }
    emit countsChanged(0, 0);
}

QString DiagnosticLogger::buildFeedbackReport(int maxTailLines) const {
    QList<LogEntry> snap;
    QString hostUrl, hostPlat, connState, logPath;
    int errCnt = 0, warnCnt = 0;
    {
        QMutexLocker locker(&m_mutex);
        snap = m_entries;
        hostUrl = m_ctxHostUrl;
        hostPlat = m_ctxHostPlatform;
        connState = m_ctxConnState;
        logPath = m_latestLogPath;
        errCnt = m_errorCount;
        warnCnt = m_warningCount;
    }

    QStringList out;
    out << QStringLiteral("### TailRemote Qt — Diagnostic Feedback Report");
    out << QStringLiteral("- **Timestamp**: %1").arg(QDateTime::currentDateTime().toString(Qt::ISODate));
    out << QStringLiteral("- **Client OS**: %1 (`%2`, Kernel `%3`, Qt `%4`, Platform `%5`)")
               .arg(QSysInfo::prettyProductName(),
                    QSysInfo::currentCpuArchitecture(),
                    QSysInfo::kernelVersion(),
                    QString::fromLatin1(qVersion()),
                    QGuiApplication::platformName());
    out << QStringLiteral("- **Desktop / Session**: `%1` / `%2`")
               .arg(qEnvironmentVariable("XDG_CURRENT_DESKTOP", QStringLiteral("unknown")),
                    qEnvironmentVariable("XDG_SESSION_TYPE", QStringLiteral("unknown")));
    if (!hostUrl.isEmpty()) {
        out << QStringLiteral("- **Target Host**: `%1` (Platform: `%2`, State: `%3`)")
                   .arg(hostUrl,
                        hostPlat.isEmpty() ? QStringLiteral("unknown") : hostPlat,
                        connState.isEmpty() ? QStringLiteral("unknown") : connState);
    }
    out << QStringLiteral("- **Counters**: `%1` error(s), `%2` warning(s)").arg(errCnt).arg(warnCnt);
    out << QStringLiteral("- **Log File**: `%1`").arg(logPath);
    out << QString();

    QStringList issues;
    for (const LogEntry &e : snap) {
        if (e.severity == LogSeverity::Error || e.severity == LogSeverity::Warn) {
            issues << e.formattedLine();
        }
    }
    if (!issues.isEmpty()) {
        out << QStringLiteral("#### Warnings & Errors (%1)").arg(issues.size());
        out << QStringLiteral("```text");
        const int startErr = qMax(0, issues.size() - 40);
        for (int i = startErr; i < issues.size(); ++i) {
            out << issues[i];
        }
        out << QStringLiteral("```");
        out << QString();
    }

    out << QStringLiteral("#### Recent Session Log (Last %1 entries)").arg(qMin(maxTailLines, snap.size()));
    out << QStringLiteral("```text");
    const int startIdx = qMax(0, snap.size() - maxTailLines);
    for (int i = startIdx; i < snap.size(); ++i) {
        out << snap[i].formattedLine();
    }
    out << QStringLiteral("```");

    return out.join(QLatin1Char('\n'));
}
