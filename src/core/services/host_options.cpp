#include "core/services/host_options.h"

#include <QDir>
#include <QStandardPaths>

namespace drishti {

QString ActiveHostSession::transportLabel() const
{
    return transportKindName(transportKind);
}

QString ActiveHostSession::authLabel() const
{
    return isUnattended() ? QStringLiteral("Unattended password") : QStringLiteral("One-time code");
}

QString ActiveHostSession::subtitle() const
{
    QString text = QStringLiteral("%1 · %2").arg(transportLabel(), authLabel());
    if (viewOnly) {
        text += QStringLiteral(" · View only");
    }
    return text;
}

QString defaultReceivedFilesDirectory()
{
    QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (downloads.isEmpty()) {
        const QString home = qEnvironmentVariable("HOME");
        downloads = QDir(home).filePath(QStringLiteral("Downloads"));
    }
    return QDir(downloads).filePath(QStringLiteral("DrishtiRemote"));
}

// ---- ConsentPrompt ----

ConsentPrompt::ConsentPrompt(const AuthContext &context, const QDateTime &expiresAtUtc, QObject *parent)
    : QObject(parent)
    , m_controllerName(context.controllerName)
    , m_authMode(context.authMode)
    , m_transportKind(context.transportKind)
    , m_viewOnly(context.viewOnly)
    , m_expiresAtUtc(expiresAtUtc)
{
}

void ConsentPrompt::allow()
{
    complete(true, false);
}

void ConsentPrompt::deny()
{
    complete(false, false);
}

void ConsentPrompt::expire()
{
    complete(false, true);
}

void ConsentPrompt::complete(bool allowed, bool timedOut)
{
    if (m_completed) {
        return;
    }
    m_completed = true;
    if (timedOut) {
        emit expired();
    }
    emit decided(allowed);
}

// ---- HostFileOfferPrompt ----

HostFileOfferPrompt::HostFileOfferPrompt(const QString &controllerName, const QString &transferId,
                                         const QString &fileName, qint64 fileSize,
                                         qint64 resumeOffset, const QDateTime &expiresAtUtc,
                                         QObject *parent)
    : QObject(parent)
    , m_controllerName(controllerName)
    , m_transferId(transferId)
    , m_fileName(fileName)
    , m_fileSize(fileSize)
    , m_resumeOffset(resumeOffset)
    , m_expiresAtUtc(expiresAtUtc)
{
}

void HostFileOfferPrompt::accept(bool autoAcceptForSession)
{
    if (m_completed) {
        return;
    }
    m_autoAcceptForSession = autoAcceptForSession;
    complete(true, false);
}

void HostFileOfferPrompt::decline()
{
    complete(false, false);
}

void HostFileOfferPrompt::expire()
{
    complete(false, true);
}

void HostFileOfferPrompt::cancel()
{
    complete(false, false);
}

void HostFileOfferPrompt::complete(bool accepted, bool timedOut)
{
    if (m_completed) {
        return;
    }
    m_completed = true;
    m_timedOut = timedOut;
    emit decided(accepted);
}

} // namespace drishti
