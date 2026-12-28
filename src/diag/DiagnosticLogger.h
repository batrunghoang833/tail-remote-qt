#pragma once

#include <QDateTime>
#include <QFile>
#include <QList>
#include <QMutex>
#include <QObject>
#include <QString>

enum class LogSeverity {
    Info,
    Warn,
    Error,
};

struct LogEntry {
    QDateTime timestamp;
    LogSeverity severity = LogSeverity::Info;
    QString category;
    QString message;

    QString formattedLine() const;
};

Q_DECLARE_METATYPE(LogEntry)

class DiagnosticLogger : public QObject {
    Q_OBJECT

public:
    static DiagnosticLogger &instance();

    void initialize();
    void log(LogSeverity severity, const QString &category, const QString &message);

    void info(const QString &category, const QString &message) { log(LogSeverity::Info, category, message); }
    void warn(const QString &category, const QString &message) { log(LogSeverity::Warn, category, message); }
    void error(const QString &category, const QString &message) { log(LogSeverity::Error, category, message); }

    void setSessionContext(const QString &hostUrl, const QString &hostPlatform, const QString &connState);

    QString logDirectoryPath() const { return m_logDir; }
    QString currentSessionLogPath() const { return m_sessionLogPath; }
    QString latestLogPath() const { return m_latestLogPath; }

    QList<LogEntry> entriesSnapshot() const;
    int errorCount() const;
    int warningCount() const;
    void clearMemoryCounters();

    QString buildFeedbackReport(int maxTailLines = 160) const;

    static QString redactSensitive(const QString &input);

signals:
    void entryAdded(const LogEntry &entry);
    void countsChanged(int errorCount, int warningCount);

private:
    explicit DiagnosticLogger(QObject *parent = nullptr);
    ~DiagnosticLogger() override;

    void rotateOldLogs(const QString &dirPath, int keepMax = 10);
    void logSystemSnapshot();

    mutable QMutex m_mutex;
    bool m_initialized = false;
    QString m_logDir;
    QString m_sessionLogPath;
    QString m_latestLogPath;
    QFile m_sessionFile;
    QFile m_latestFile;

    QList<LogEntry> m_entries;
    int m_errorCount = 0;
    int m_warningCount = 0;

    QString m_ctxHostUrl;
    QString m_ctxHostPlatform;
    QString m_ctxConnState;
};

#define TR_LOG_INFO(cat, msg)  DiagnosticLogger::instance().info((cat), (msg))
#define TR_LOG_WARN(cat, msg)  DiagnosticLogger::instance().warn((cat), (msg))
#define TR_LOG_ERROR(cat, msg) DiagnosticLogger::instance().error((cat), (msg))
