#include "app/services/log_writer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

namespace drishti {

namespace {

QString rotatedPath(const QString &directory, int index)
{
    return QDir(directory).filePath(QStringLiteral("drishti.%1.log").arg(index));
}

} // namespace

RotatingLogWriter::RotatingLogWriter(const QString &directoryPath, qint64 maxFileBytes, int maxFiles)
    : m_directoryPath(directoryPath)
    , m_maxFileBytes(qMax<qint64>(1, maxFileBytes))
    , m_maxFiles(qMax(1, maxFiles))
{
}

QString RotatingLogWriter::activeFilePath() const
{
    return QDir(m_directoryPath).filePath(QStringLiteral("drishti.log"));
}

QStringList RotatingLogWriter::retainedFilePaths() const
{
    QStringList paths;
    const QString active = activeFilePath();
    if (QFileInfo(active).isFile()) {
        paths.append(active);
    }
    for (int i = 1; i < m_maxFiles; ++i) {
        const QString path = rotatedPath(m_directoryPath, i);
        if (QFileInfo(path).isFile()) {
            paths.append(path);
        }
    }
    return paths;
}

QString RotatingLogWriter::sanitizeField(const QString &value, int maxLength)
{
    if (maxLength <= 0) {
        return QString();
    }
    QString clean;
    clean.reserve(qMin(value.size(), maxLength));
    for (int i = 0; i < value.size() && clean.size() < maxLength; ++i) {
        QChar ch = value.at(i);
        const ushort code = ch.unicode();
        if (code < 0x20 || (code >= 0x7f && code <= 0x9f) || code == 0x2028 || code == 0x2029) {
            ch = QLatin1Char(' ');
        }
        clean.append(ch);
    }
    return clean;
}

QString RotatingLogWriter::formatEntry(const LogEntry &entry)
{
    const QDateTime timestamp = entry.timestampUtc.isValid() ? entry.timestampUtc.toUTC()
                                                              : QDateTime::currentDateTimeUtc();
    const QString level = sanitizeField(entry.level.trimmed().toUpper(), 5);
    const QString category = sanitizeField(entry.category.trimmed(), 32);
    const QString message = sanitizeField(entry.message, 2000);
    const QString exceptionType = sanitizeField(entry.exceptionType.trimmed(), 64);
    const QString exceptionMessage = sanitizeField(entry.exceptionMessage, 500);

    QString line = QStringLiteral("[%1] [%2] [%3] %4")
                       .arg(timestamp.toString(Qt::ISODateWithMs), level, category, message);
    if (!exceptionType.isEmpty() || !exceptionMessage.isEmpty()) {
        line += QStringLiteral(" | ");
        if (!exceptionType.isEmpty()) {
            line += exceptionType;
            if (!exceptionMessage.isEmpty()) {
                line += QStringLiteral(": ");
            }
        }
        line += exceptionMessage;
    }
    return line;
}

bool RotatingLogWriter::rotateIfNeeded(qsizetype incomingBytes)
{
    const QString active = activeFilePath();
    const QFileInfo info(active);
    if (!info.exists() || info.size() <= 0) {
        return true;
    }
    if (info.size() + incomingBytes <= m_maxFileBytes) {
        return true;
    }

    if (m_maxFiles <= 1) {
        return QFile::remove(active);
    }

    const QString oldest = rotatedPath(m_directoryPath, m_maxFiles - 1);
    if (QFileInfo::exists(oldest)) {
        QFile::remove(oldest);
    }
    for (int i = m_maxFiles - 2; i >= 1; --i) {
        const QString from = rotatedPath(m_directoryPath, i);
        if (QFileInfo::exists(from)) {
            QFile::rename(from, rotatedPath(m_directoryPath, i + 1));
        }
    }
    return QFile::rename(active, rotatedPath(m_directoryPath, 1));
}

bool RotatingLogWriter::append(const LogEntry &entry)
{
    if (m_directoryPath.trimmed().isEmpty()) {
        return false;
    }
    if (!QDir().mkpath(m_directoryPath)) {
        return false;
    }
    const QByteArray line = (formatEntry(entry) + QLatin1Char('\n')).toUtf8();
    if (!rotateIfNeeded(line.size())) {
        return false;
    }
    QFile file(activeFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
        return false;
    }
    const qint64 written = file.write(line);
    file.flush();
    return written == line.size();
}

bool RotatingLogWriter::append(const QString &level, const QString &category, const QString &message,
                               const QString &exceptionType, const QString &exceptionMessage)
{
    LogEntry entry;
    entry.level = level;
    entry.category = category;
    entry.message = message;
    entry.exceptionType = exceptionType;
    entry.exceptionMessage = exceptionMessage;
    return append(entry);
}

bool RotatingLogWriter::buildReport(const QString &appVersion, QString *report, QString *errorMessage) const
{
    if (!report) {
        return false;
    }
    const QStringList files = retainedFilePaths();
    QString output;
    output += QStringLiteral("Drishti Remote diagnostic log export\n");
    output += QStringLiteral("Exported: %1 UTC\n")
                  .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    output += QStringLiteral("App version: %1\n").arg(appVersion);
    output += QStringLiteral("Files: %1\n").arg(files.size());
    for (const QString &path : files) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            if (errorMessage) {
                *errorMessage = QStringLiteral("Could not read log file %1.").arg(QFileInfo(path).fileName());
            }
            return false;
        }
        const QByteArray contents = file.readAll();
        output += QStringLiteral("\n===== %1 =====\n").arg(QFileInfo(path).fileName());
        output += QString::fromUtf8(contents);
        if (!output.endsWith(QLatin1Char('\n'))) {
            output += QLatin1Char('\n');
        }
    }
    *report = output;
    return true;
}

} // namespace drishti
