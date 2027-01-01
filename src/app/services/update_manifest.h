#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace drishti {

/// Minimal semantic-version value (major.minor.patch with optional pre-release/build metadata).
struct SemanticVersion {
    int major = 0;
    int minor = 0;
    int patch = 0;
    QStringList prerelease;
    QString build;
    bool valid = false;

    static SemanticVersion parse(const QString &text);
    int compare(const SemanticVersion &other) const;
    QString toString() const;
    bool operator<(const SemanticVersion &other) const { return compare(other) < 0; }
    bool operator==(const SemanticVersion &other) const { return compare(other) == 0; }
};

/// One eligible GitHub release selected by UpdateManifest::selectLatest.
struct UpdateRelease {
    bool valid = false;
    SemanticVersion version;
    QString tagName;
    QString title;
    QString notes;
    QString htmlUrl;
    QString tarballUrl;
    QString checksumUrl;
    QDateTime publishedAtUtc;
    bool prerelease = false;

    QString versionText() const { return version.toString(); }
};

struct UpdateCheckResult {
    bool ok = false;
    bool updateAvailable = false;
    UpdateRelease release;
    QString errorMessage;
};

/// Parses and filters the public GitHub Releases API response for Linux x64 updates.
class UpdateManifest {
public:
    static constexpr const char *kReleasesApiUrl =
        "https://api.github.com/repos/NaveenKumarYeluri/drishti-remote-linux/releases?per_page=20";
    static constexpr const char *kTarballAssetName = "DrishtiRemote-linux-x64.tar.gz";
    static constexpr const char *kChecksumAssetName = "DrishtiRemote-linux-x64.tar.gz.sha256";

    static bool isAllowedReleaseUrl(const QUrl &url);
    static UpdateCheckResult selectLatest(const QByteArray &json, const QString &currentVersion,
                                          bool includePrereleases);
};

} // namespace drishti
