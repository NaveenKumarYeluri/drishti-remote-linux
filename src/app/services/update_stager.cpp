#include "app/services/update_stager.h"

#include "app/services/update_manifest.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryFile>

namespace drishti {

namespace {

void setError(QString *errorMessage, const QString &message)
{
    if (errorMessage) {
        *errorMessage = message;
    }
}

bool isHexString(const QString &text)
{
    if (text.size() != 64) {
        return false;
    }
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        const bool digit = code >= '0' && code <= '9';
        const bool lower = code >= 'a' && code <= 'f';
        const bool upper = code >= 'A' && code <= 'F';
        if (!digit && !lower && !upper) {
            return false;
        }
    }
    return true;
}

void removeStalePartFiles(const QString &directory)
{
    const QDir dir(directory);
    const QFileInfoList entries =
        dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        if (entry.isSymLink()) {
            if (entry.fileName().endsWith(QStringLiteral(".part"))) {
                QFile::remove(entry.absoluteFilePath());
            }
            continue;
        }
        if (entry.isDir()) {
            removeStalePartFiles(entry.absoluteFilePath());
        } else if (entry.fileName().endsWith(QStringLiteral(".part"))) {
            QFile::remove(entry.absoluteFilePath());
        }
    }
}

bool isInsideRoot(const QString &root, const QString &path)
{
    const QString cleanRoot = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString cleanPath = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    const QString prefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot : cleanRoot + QLatin1Char('/');
    return cleanPath.size() > prefix.size() && cleanPath.startsWith(prefix, Qt::CaseSensitive);
}

} // namespace

QString UpdateStager::parseChecksum(const QByteArray &checksumAsset, QString *errorMessage)
{
    QString text = QString::fromUtf8(checksumAsset);
    if (text.startsWith(QChar(0xFEFF))) {
        text.remove(0, 1);
    }
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty()) {
            continue;
        }
        const QStringList parts = trimmed.split(QRegularExpression(QStringLiteral("\\s+")),
                                                 Qt::SkipEmptyParts);
        const QString candidate = parts.isEmpty() ? QString() : parts.first().toLower();
        if (isHexString(candidate)) {
            return candidate;
        }
        break;
    }
    setError(errorMessage, QStringLiteral("The update checksum file is invalid."));
    return QString();
}

QString UpdateStager::sha256File(const QString &filePath, QString *errorMessage)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(errorMessage, QStringLiteral("Could not read the downloaded update."));
        return QString();
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        setError(errorMessage, QStringLiteral("Could not read the downloaded update."));
        return QString();
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool UpdateStager::verifySha256File(const QString &filePath, const QString &expectedHex,
                                    QString *errorMessage)
{
    const QString expected = expectedHex.trimmed().toLower();
    if (!isHexString(expected)) {
        setError(errorMessage, QStringLiteral("The update checksum file is invalid."));
        return false;
    }
    const QString actual = sha256File(filePath, errorMessage);
    if (actual.isEmpty()) {
        return false;
    }
    if (actual != expected) {
        setError(errorMessage, QStringLiteral("The downloaded update failed SHA-256 verification."));
        return false;
    }
    return true;
}

QString UpdateStager::versionDirectory(const QString &updatesRoot, const QString &versionText)
{
    const SemanticVersion version = SemanticVersion::parse(versionText);
    if (!version.valid) {
        return QString();
    }
    return QDir(updatesRoot).filePath(version.toString());
}

QString UpdateStager::partialArchivePath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part"));
}

QString UpdateStager::finalArchivePath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz"));
}

QString UpdateStager::payloadPath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("payload"));
}

QString UpdateStager::readyMarkerPath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("ready.txt"));
}

QString UpdateStager::applyScriptPath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("apply-update.sh"));
}

QString UpdateStager::applyLogPath(const QString &versionDirectory)
{
    return QDir(versionDirectory).filePath(QStringLiteral("apply-update.log"));
}

bool UpdateStager::writeReadyMarker(const QString &versionDirectory, const QString &versionText,
                                    const QString &sha256Hex, QString *errorMessage)
{
    if (!QDir().mkpath(versionDirectory)) {
        setError(errorMessage, QStringLiteral("Could not create the update staging folder."));
        return false;
    }
    QSaveFile file(readyMarkerPath(versionDirectory));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        setError(errorMessage, QStringLiteral("Could not write the update ready marker."));
        return false;
    }
    const QByteArray contents =
        QStringLiteral("version=%1\nsha256=%2\ncreatedUtc=%3\n")
            .arg(versionText, sha256Hex,
                 QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs))
            .toUtf8();
    if (file.write(contents) != contents.size()) {
        file.cancelWriting();
        setError(errorMessage, QStringLiteral("Could not write the update ready marker."));
        return false;
    }
    if (!file.commit()) {
        setError(errorMessage, QStringLiteral("Could not write the update ready marker."));
        return false;
    }
    return true;
}

bool UpdateStager::isStagedReady(const QString &versionDirectory, QString *versionText,
                                 QString *payloadRoot)
{
    QFile marker(readyMarkerPath(versionDirectory));
    if (!marker.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    QString version;
    const QStringList lines = QString::fromUtf8(marker.readAll()).split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        if (line.startsWith(QStringLiteral("version="))) {
            version = line.mid(QStringLiteral("version=").size()).trimmed();
        }
    }
    if (!SemanticVersion::parse(version).valid) {
        return false;
    }
    const QString root = findPayloadRoot(payloadPath(versionDirectory));
    if (root.isEmpty()) {
        return false;
    }
    if (versionText) {
        *versionText = version;
    }
    if (payloadRoot) {
        *payloadRoot = root;
    }
    return true;
}

QString UpdateStager::findPayloadRoot(const QString &payloadDirectory)
{
    if (payloadDirectory.trimmed().isEmpty()) {
        return QString();
    }
    const QDir payload(payloadDirectory);
    const QStringList candidates = {
        payload.filePath(QStringLiteral("DrishtiRemote-linux-x64")),
        payload.absolutePath(),
    };
    for (const QString &candidate : candidates) {
        const QFileInfo binary(QDir(candidate).filePath(QStringLiteral("bin/DrishtiRemote")));
        if (binary.exists() && binary.isFile() && !binary.isSymLink() && binary.isExecutable()) {
            const QFileInfo dirInfo(candidate);
            if (dirInfo.isDir() && !dirInfo.isSymLink()) {
                return QDir::cleanPath(dirInfo.absoluteFilePath());
            }
        }
    }
    return QString();
}

bool UpdateStager::writeApplyScript(const QString &versionDirectory, QString *errorMessage)
{
    if (!QDir().mkpath(versionDirectory)) {
        setError(errorMessage, QStringLiteral("Could not create the update staging folder."));
        return false;
    }
    static const QByteArray script = QByteArrayLiteral(
        "#!/bin/sh\n"
        "set -eu\n"
        "\n"
        "PID=\"$1\"\n"
        "PAYLOAD=\"$2\"\n"
        "APP_DIR=\"$3\"\n"
        "LOG=\"$4\"\n"
        "\n"
        "exec >>\"$LOG\" 2>&1\n"
        "echo \"[$(date -u '+%Y-%m-%dT%H:%M:%SZ')] Drishti Remote update helper starting\"\n"
        "\n"
        "attempt=0\n"
        "while kill -0 \"$PID\" 2>/dev/null && [ \"$attempt\" -lt 240 ]; do\n"
        "    sleep 0.25\n"
        "    attempt=$((attempt + 1))\n"
        "done\n"
        "if kill -0 \"$PID\" 2>/dev/null; then\n"
        "    echo \"The app did not exit in time; update aborted.\"\n"
        "    exit 1\n"
        "fi\n"
        "\n"
        "SRC=\"$PAYLOAD\"\n"
        "if [ -d \"$PAYLOAD/DrishtiRemote-linux-x64\" ]; then\n"
        "    SRC=\"$PAYLOAD/DrishtiRemote-linux-x64\"\n"
        "fi\n"
        "if [ ! -f \"$SRC/bin/DrishtiRemote\" ]; then\n"
        "    echo \"The staged payload is incomplete.\"\n"
        "    exit 1\n"
        "fi\n"
        "if [ ! -d \"$APP_DIR\" ] || [ ! -w \"$APP_DIR\" ]; then\n"
        "    echo \"The app folder is not writable.\"\n"
        "    exit 1\n"
        "fi\n"
        "\n"
        "attempt=0\n"
        "copied=0\n"
        "while [ \"$attempt\" -lt 10 ]; do\n"
        "    if cp -a \"$SRC\"/. \"$APP_DIR\"/; then\n"
        "        copied=1\n"
        "        break\n"
        "    fi\n"
        "    attempt=$((attempt + 1))\n"
        "    echo \"Copy failed (attempt $attempt); retrying.\"\n"
        "    sleep 1\n"
        "done\n"
        "if [ \"$copied\" -ne 1 ]; then\n"
        "    echo \"The update files could not be copied.\"\n"
        "    exit 1\n"
        "fi\n"
        "\n"
        "DEST_BIN=\"$APP_DIR/bin/DrishtiRemote\"\n"
        "if [ ! -x \"$DEST_BIN\" ] && [ -x \"$APP_DIR/DrishtiRemote\" ]; then\n"
        "    DEST_BIN=\"$APP_DIR/DrishtiRemote\"\n"
        "fi\n"
        "if [ ! -x \"$DEST_BIN\" ]; then\n"
        "    echo \"The updated DrishtiRemote executable was not found.\"\n"
        "    exit 1\n"
        "fi\n"
        "echo \"Update installed; restarting DrishtiRemote.\"\n"
        "nohup \"$DEST_BIN\" >/dev/null 2>&1 &\n"
        "echo \"Restarted DrishtiRemote (PID $!).\"\n"
        "exit 0\n");

    QSaveFile file(applyScriptPath(versionDirectory));
    if (!file.open(QIODevice::WriteOnly)) {
        setError(errorMessage, QStringLiteral("Could not write the update helper script."));
        return false;
    }
    if (file.write(script) != script.size()) {
        file.cancelWriting();
        setError(errorMessage, QStringLiteral("Could not write the update helper script."));
        return false;
    }
    if (!file.commit()) {
        setError(errorMessage, QStringLiteral("Could not write the update helper script."));
        return false;
    }
    QFile::setPermissions(applyScriptPath(versionDirectory),
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                              | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther
                              | QFileDevice::ExeOther);
    return true;
}

bool UpdateStager::isAppDirectoryWritable(const QString &appDirectory, QString *errorMessage)
{
    const QFileInfo info(appDirectory);
    if (appDirectory.trimmed().isEmpty() || !info.exists() || !info.isDir()) {
        setError(errorMessage, QStringLiteral("The application folder could not be found."));
        return false;
    }
    QTemporaryFile probe(QDir(appDirectory).filePath(QStringLiteral(".drishti-update-probe-XXXXXX")));
    probe.setAutoRemove(true);
    if (!probe.open()) {
        setError(errorMessage, QStringLiteral("The application folder is not writable. Move the app to a writable location or update manually."));
        return false;
    }
    probe.close();
    return true;
}

bool UpdateStager::launchApplyScript(const QString &versionDirectory, const QString &appDirectory,
                                     qint64 appPid, QString *errorMessage)
{
    QString stagedVersion;
    QString payloadRoot;
    if (!isStagedReady(versionDirectory, &stagedVersion, &payloadRoot)) {
        setError(errorMessage, QStringLiteral("The staged update is not ready to install."));
        return false;
    }
    if (appPid <= 0) {
        setError(errorMessage, QStringLiteral("The current application process could not be identified."));
        return false;
    }
    if (!isAppDirectoryWritable(appDirectory, errorMessage)) {
        return false;
    }
    if (!writeApplyScript(versionDirectory, errorMessage)) {
        return false;
    }
    const QString script = applyScriptPath(versionDirectory);
    const QString payload = payloadPath(versionDirectory);
    const QString log = applyLogPath(versionDirectory);
    const QStringList arguments = {
        script,
        QString::number(appPid),
        payload,
        QDir::cleanPath(QFileInfo(appDirectory).absoluteFilePath()),
        log,
    };
    qint64 helperPid = 0;
    if (!QProcess::startDetached(QStringLiteral("/bin/sh"), arguments, versionDirectory, &helperPid)) {
        setError(errorMessage, QStringLiteral("Could not start the update helper."));
        return false;
    }
    return true;
}

void UpdateStager::pruneStagedUpdates(const QString &updatesRoot, const QString &keepVersion)
{
    const QString root = QDir::cleanPath(QFileInfo(updatesRoot).absoluteFilePath());
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return;
    }
    const QDir dir(root);
    const QFileInfoList entries =
        dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);

    QString keep;
    const SemanticVersion requested = SemanticVersion::parse(keepVersion);
    if (requested.valid) {
        keep = requested.toString();
    } else if (keepVersion.trimmed().isEmpty()) {
        // With no explicit version, preserve only the newest complete staged update.
        SemanticVersion newest;
        for (const QFileInfo &entry : entries) {
            if (entry.isSymLink() || !entry.isDir() || !isInsideRoot(root, entry.absoluteFilePath())) {
                continue;
            }
            QString stagedVersion;
            if (!isStagedReady(entry.absoluteFilePath(), &stagedVersion)) {
                continue;
            }
            const SemanticVersion parsed = SemanticVersion::parse(stagedVersion);
            if (!parsed.valid) {
                continue;
            }
            if (!newest.valid || newest < parsed) {
                newest = parsed;
                keep = parsed.toString();
            }
        }
    }

    for (const QFileInfo &entry : entries) {
        const QString path = entry.absoluteFilePath();
        if (!isInsideRoot(root, path)) {
            continue;
        }
        if (!keep.isEmpty() && entry.fileName() == keep && entry.isDir() && !entry.isSymLink()) {
            removeStalePartFiles(path);
            continue;
        }
        if (entry.isSymLink() || entry.isFile()) {
            QFile::remove(path);
        } else if (entry.isDir()) {
            QDir(path).removeRecursively();
        }
    }
}

} // namespace drishti
