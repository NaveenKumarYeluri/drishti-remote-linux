#include "app/services/app_log.h"

#include "app/services/log_writer.h"

#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QDir>

#include <memory>

namespace drishti {

namespace {

QMutex g_logMutex;
std::unique_ptr<RotatingLogWriter> g_writer;
QString g_appVersion;
QtMessageHandler g_previousHandler = nullptr;
bool g_handlerInstalled = false;

const char *levelName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return "DEBUG";
    case QtInfoMsg: return "INFO";
    case QtWarningMsg: return "WARN";
    case QtCriticalMsg: return "ERROR";
    case QtFatalMsg: return "ERROR";
    }
    return "INFO";
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &message)
{
    const QString category = context.category && *context.category
        ? QString::fromUtf8(context.category)
        : QStringLiteral("qt");
    AppLog::write(QString::fromLatin1(levelName(type)), category, message);
    if (g_previousHandler) {
        g_previousHandler(type, context, message);
    }
}

} // namespace

bool AppLog::initialize(const QString &logsDirectory, const QString &appVersion)
{
    QMutexLocker locker(&g_logMutex);
    const QString dir = logsDirectory.trimmed();
    if (dir.isEmpty()) {
        return false;
    }
    g_writer = std::make_unique<RotatingLogWriter>(dir);
    g_appVersion = appVersion;
    if (!g_handlerInstalled) {
        g_previousHandler = qInstallMessageHandler(qtMessageHandler);
        g_handlerInstalled = true;
    }
    return true;
}

void AppLog::shutdown()
{
    QMutexLocker locker(&g_logMutex);
    if (g_handlerInstalled) {
        qInstallMessageHandler(g_previousHandler);
        g_previousHandler = nullptr;
        g_handlerInstalled = false;
    }
    g_writer.reset();
    g_appVersion.clear();
}

bool AppLog::isInitialized()
{
    QMutexLocker locker(&g_logMutex);
    return g_writer != nullptr;
}

QString AppLog::logsDirectory()
{
    QMutexLocker locker(&g_logMutex);
    return g_writer ? g_writer->directoryPath() : QString();
}

QString AppLog::activeLogPath()
{
    QMutexLocker locker(&g_logMutex);
    return g_writer ? g_writer->activeFilePath() : QString();
}

QString AppLog::appVersion()
{
    QMutexLocker locker(&g_logMutex);
    return g_appVersion;
}

void AppLog::debug(const QString &category, const QString &message)
{
    write(QStringLiteral("DEBUG"), category, message);
}

void AppLog::info(const QString &category, const QString &message)
{
    write(QStringLiteral("INFO"), category, message);
}

void AppLog::warn(const QString &category, const QString &message)
{
    write(QStringLiteral("WARN"), category, message);
}

void AppLog::error(const QString &category, const QString &message)
{
    write(QStringLiteral("ERROR"), category, message);
}

void AppLog::write(const QString &level, const QString &category, const QString &message,
                   const QString &exceptionType, const QString &exceptionMessage)
{
    QMutexLocker locker(&g_logMutex);
    if (!g_writer) {
        return;
    }
    LogEntry entry;
    entry.level = level;
    entry.category = category;
    entry.message = message;
    entry.exceptionType = exceptionType;
    entry.exceptionMessage = exceptionMessage;
    // IO/value errors are deliberately swallowed: logging must never break a session or the UI.
    (void)g_writer->append(entry);
}

QString AppLog::buildReport()
{
    QMutexLocker locker(&g_logMutex);
    if (!g_writer) {
        return QString();
    }
    QString report;
    QString error;
    if (!g_writer->buildReport(g_appVersion, &report, &error)) {
        return QString();
    }
    return report;
}

bool AppLog::exportReport(const QString &destinationPath, QString *errorMessage)
{
    QString report;
    QString version;
    {
        QMutexLocker locker(&g_logMutex);
        if (!g_writer) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Logging has not been initialized.");
            }
            return false;
        }
        version = g_appVersion;
        QString error;
        if (!g_writer->buildReport(version, &report, &error)) {
            if (errorMessage) {
                *errorMessage = error;
            }
            return false;
        }
    }
    if (destinationPath.trimmed().isEmpty()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Choose a file to export the logs to.");
        }
        return false;
    }
    const QFileInfo info(destinationPath);
    if (!QDir().mkpath(info.absolutePath())) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not create the export folder.");
        }
        return false;
    }
    QFile file(destinationPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not write the log export file.");
        }
        return false;
    }
    const QByteArray data = report.toUtf8();
    if (file.write(data) != data.size() || !file.flush()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Could not write the log export file.");
        }
        return false;
    }
    return true;
}

} // namespace drishti
