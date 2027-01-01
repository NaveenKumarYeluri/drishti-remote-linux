#pragma once

#include <QString>

namespace drishti {

/// Filesystem helpers for staged in-app updates: checksum verification, safe payload
/// layout checks, the detached apply-update.sh helper, and pruning stale staging folders.
class UpdateStager {
public:
    static constexpr qint64 kMaxDownloadBytes = 512LL * 1024 * 1024;

    static QString parseChecksum(const QByteArray &checksumAsset, QString *errorMessage = nullptr);
    static QString sha256File(const QString &filePath, QString *errorMessage = nullptr);
    static bool verifySha256File(const QString &filePath, const QString &expectedHex,
                                 QString *errorMessage = nullptr);

    static QString versionDirectory(const QString &updatesRoot, const QString &versionText);
    static QString partialArchivePath(const QString &versionDirectory);
    static QString finalArchivePath(const QString &versionDirectory);
    static QString payloadPath(const QString &versionDirectory);
    static QString readyMarkerPath(const QString &versionDirectory);
    static QString applyScriptPath(const QString &versionDirectory);
    static QString applyLogPath(const QString &versionDirectory);

    static bool writeReadyMarker(const QString &versionDirectory, const QString &versionText,
                                 const QString &sha256Hex, QString *errorMessage = nullptr);
    static bool isStagedReady(const QString &versionDirectory, QString *versionText = nullptr,
                              QString *payloadRoot = nullptr);
    /// Returns the folder to copy over the app directory (contains bin/DrishtiRemote), or empty.
    static QString findPayloadRoot(const QString &payloadDirectory);

    static bool writeApplyScript(const QString &versionDirectory, QString *errorMessage = nullptr);
    static bool isAppDirectoryWritable(const QString &appDirectory, QString *errorMessage = nullptr);
    static bool launchApplyScript(const QString &versionDirectory, const QString &appDirectory,
                                  qint64 appPid, QString *errorMessage = nullptr);

    /// Removes staged versions other than keepVersion and all *.part files beneath updatesRoot.
    static void pruneStagedUpdates(const QString &updatesRoot, const QString &keepVersion = QString());
};

} // namespace drishti
