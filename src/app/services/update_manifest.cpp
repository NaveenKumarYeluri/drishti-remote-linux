#include "app/services/update_manifest.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>

namespace drishti {

namespace {

constexpr int kMaxVersionComponent = 1000000;

bool parseComponent(const QString &text, int *value)
{
    if (text.isEmpty() || text.size() > 9) {
        return false;
    }
    for (const QChar ch : text) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    bool ok = false;
    const int parsed = text.toInt(&ok, 10);
    if (!ok || parsed < 0 || parsed > kMaxVersionComponent) {
        return false;
    }
    if (value) {
        *value = parsed;
    }
    return true;
}

bool isNumericIdentifier(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }
    for (const QChar ch : text) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    return true;
}

bool isValidIdentifier(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        const bool alnum = (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')
                           || (code >= 'a' && code <= 'z');
        if (!alnum && ch != QLatin1Char('-')) {
            return false;
        }
    }
    return true;
}

QDateTime parsePublished(const QJsonValue &value)
{
    if (!value.isString()) {
        return {};
    }
    const QDateTime parsed = QDateTime::fromString(value.toString(), Qt::ISODate);
    return parsed.isValid() ? parsed.toUTC() : QDateTime();
}

bool parseReleaseObject(const QJsonObject &object, bool includePrereleases, UpdateRelease *out)
{
    if (object.value(QStringLiteral("draft")).toBool(false)) {
        return false;
    }
    const bool flaggedPrerelease = object.value(QStringLiteral("prerelease")).toBool(false);
    SemanticVersion version = SemanticVersion::parse(object.value(QStringLiteral("tag_name")).toString());
    if (!version.valid) {
        return false;
    }
    const bool semverPrerelease = !version.prerelease.isEmpty();
    if ((flaggedPrerelease || semverPrerelease) && !includePrereleases) {
        return false;
    }

    const QJsonArray assets = object.value(QStringLiteral("assets")).toArray();
    QString tarballUrl;
    QString checksumUrl;
    for (const QJsonValue &assetValue : assets) {
        if (!assetValue.isObject()) {
            continue;
        }
        const QJsonObject asset = assetValue.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
        if (name != QLatin1String(UpdateManifest::kTarballAssetName)
            && name != QLatin1String(UpdateManifest::kChecksumAssetName)) {
            continue;
        }
        const QUrl url(asset.value(QStringLiteral("browser_download_url")).toString());
        if (!UpdateManifest::isAllowedReleaseUrl(url)) {
            continue;
        }
        if (name == QLatin1String(UpdateManifest::kTarballAssetName)) {
            tarballUrl = url.toString();
        } else {
            checksumUrl = url.toString();
        }
    }
    if (tarballUrl.isEmpty() || checksumUrl.isEmpty()) {
        return false;
    }

    UpdateRelease release;
    release.valid = true;
    release.version = version;
    release.tagName = object.value(QStringLiteral("tag_name")).toString().trimmed();
    release.title = object.value(QStringLiteral("name")).toString().trimmed();
    release.notes = object.value(QStringLiteral("body")).toString();
    release.publishedAtUtc = parsePublished(object.value(QStringLiteral("published_at")));
    release.prerelease = flaggedPrerelease || semverPrerelease;
    release.tarballUrl = tarballUrl;
    release.checksumUrl = checksumUrl;
    const QUrl htmlUrl(object.value(QStringLiteral("html_url")).toString());
    if (htmlUrl.isValid() && htmlUrl.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0
        && htmlUrl.host().compare(QStringLiteral("github.com"), Qt::CaseInsensitive) == 0
        && htmlUrl.userInfo().isEmpty() && (htmlUrl.port() <= 0 || htmlUrl.port() == 443)) {
        release.htmlUrl = htmlUrl.toString();
    }
    *out = release;
    return true;
}

} // namespace

SemanticVersion SemanticVersion::parse(const QString &text)
{
    SemanticVersion result;
    QString value = text.trimmed();
    if (value.startsWith(QLatin1Char('v')) || value.startsWith(QLatin1Char('V'))) {
        value.remove(0, 1);
    }
    if (value.isEmpty() || value.size() > 128) {
        return result;
    }

    const int plus = value.indexOf(QLatin1Char('+'));
    if (plus >= 0) {
        result.build = value.mid(plus + 1);
        value = value.left(plus);
        if (result.build.isEmpty()) {
            return SemanticVersion();
        }
        const QStringList buildParts = result.build.split(QLatin1Char('.'));
        for (const QString &part : buildParts) {
            if (!isValidIdentifier(part)) {
                return SemanticVersion();
            }
        }
    }

    const int dash = value.indexOf(QLatin1Char('-'));
    QString preText;
    if (dash >= 0) {
        preText = value.mid(dash + 1);
        value = value.left(dash);
        if (preText.isEmpty()) {
            return SemanticVersion();
        }
        const QStringList preParts = preText.split(QLatin1Char('.'));
        for (const QString &part : preParts) {
            if (!isValidIdentifier(part)) {
                return SemanticVersion();
            }
            if (isNumericIdentifier(part) && part.size() > 1 && part.startsWith(QLatin1Char('0'))) {
                return SemanticVersion();
            }
        }
        result.prerelease = preParts;
    }

    const QStringList core = value.split(QLatin1Char('.'));
    if (core.size() != 3) {
        return SemanticVersion();
    }
    if (!parseComponent(core.at(0), &result.major) || !parseComponent(core.at(1), &result.minor)
        || !parseComponent(core.at(2), &result.patch)) {
        return SemanticVersion();
    }
    result.valid = true;
    return result;
}

int SemanticVersion::compare(const SemanticVersion &other) const
{
    if (major != other.major) {
        return major < other.major ? -1 : 1;
    }
    if (minor != other.minor) {
        return minor < other.minor ? -1 : 1;
    }
    if (patch != other.patch) {
        return patch < other.patch ? -1 : 1;
    }
    if (prerelease.isEmpty() && other.prerelease.isEmpty()) {
        return 0;
    }
    if (prerelease.isEmpty()) {
        return 1;
    }
    if (other.prerelease.isEmpty()) {
        return -1;
    }
    const qsizetype count = qMin(prerelease.size(), other.prerelease.size());
    for (qsizetype i = 0; i < count; ++i) {
        const QString &left = prerelease.at(i);
        const QString &right = other.prerelease.at(i);
        if (left == right) {
            continue;
        }
        const bool leftNumeric = isNumericIdentifier(left);
        const bool rightNumeric = isNumericIdentifier(right);
        if (leftNumeric && rightNumeric) {
            const qlonglong l = left.toLongLong();
            const qlonglong r = right.toLongLong();
            if (l != r) {
                return l < r ? -1 : 1;
            }
            if (left.size() != right.size()) {
                return left.size() < right.size() ? -1 : 1;
            }
            continue;
        }
        if (leftNumeric != rightNumeric) {
            return leftNumeric ? -1 : 1;
        }
        return left < right ? -1 : 1;
    }
    if (prerelease.size() != other.prerelease.size()) {
        return prerelease.size() < other.prerelease.size() ? -1 : 1;
    }
    return 0;
}

QString SemanticVersion::toString() const
{
    if (!valid) {
        return QString();
    }
    QString text = QStringLiteral("%1.%2.%3").arg(major).arg(minor).arg(patch);
    if (!prerelease.isEmpty()) {
        text += QLatin1Char('-') + prerelease.join(QLatin1Char('.'));
    }
    return text;
}

bool UpdateManifest::isAllowedReleaseUrl(const QUrl &url)
{
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    if (!url.userInfo().isEmpty() || url.host().isEmpty()) {
        return false;
    }
    if (url.port() > 0 && url.port() != 443) {
        return false;
    }
    static const QSet<QString> allowedHosts = {
        QStringLiteral("github.com"),
        QStringLiteral("objects.githubusercontent.com"),
        QStringLiteral("github-releases.githubusercontent.com"),
        QStringLiteral("release-assets.githubusercontent.com"),
    };
    return allowedHosts.contains(url.host().toLower());
}

UpdateCheckResult UpdateManifest::selectLatest(const QByteArray &json, const QString &currentVersion,
                                               bool includePrereleases)
{
    UpdateCheckResult result;
    const SemanticVersion current = SemanticVersion::parse(currentVersion);
    if (!current.valid) {
        result.errorMessage = QStringLiteral("The current app version could not be parsed.");
        return result;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isArray()) {
        result.errorMessage = QStringLiteral("The update server returned an unexpected response.");
        return result;
    }

    UpdateRelease best;
    const QJsonArray releases = document.array();
    for (const QJsonValue &value : releases) {
        if (!value.isObject()) {
            continue;
        }
        UpdateRelease candidate;
        if (!parseReleaseObject(value.toObject(), includePrereleases, &candidate)) {
            continue;
        }
        if (candidate.version.compare(current) <= 0) {
            continue;
        }
        if (!best.valid || best.version < candidate.version) {
            best = candidate;
        }
    }

    result.ok = true;
    if (best.valid) {
        result.updateAvailable = true;
        result.release = best;
    }
    return result;
}

} // namespace drishti
