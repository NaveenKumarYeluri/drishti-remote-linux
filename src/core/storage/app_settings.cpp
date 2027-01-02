#include "core/storage/app_settings.h"

#include "core/net/endpoint_parser.h"
#include "core/protocol/guid.h"
#include "core/transport/proxy_rules.h"

#include <QHostInfo>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QSet>
#include <cmath>
#include <QtMath>

namespace drishti {

namespace {

QString truncate(const QString &value, int maxLength)
{
    return value.size() <= maxLength ? value : value.left(maxLength);
}

QString iso(const QDateTime &dt)
{
    return dt.toUTC().toString(Qt::ISODateWithMs);
}

QDateTime parseIso(const QJsonValue &value)
{
    if (!value.isString()) {
        return {};
    }
    return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).toUTC();
}

QDateTime parseDate(const QJsonObject &obj, const char *key)
{
    const QJsonValue v = obj.value(QLatin1String(key));
    if (v.isString()) {
        return QDateTime::fromString(v.toString(), Qt::ISODateWithMs).toUTC();
    }
    return {};
}

bool parseIterationCount(const QString &text, int &out)
{
    if (text.isEmpty()) {
        return false;
    }
    for (const QChar ch : text) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    bool ok = false;
    const int value = text.toInt(&ok);
    if (!ok) {
        return false;
    }
    out = value;
    return true;
}

} // namespace

AppSettings AppSettings::createDefault()
{
    AppSettings settings;
    settings.deviceId = generateDeviceId();
    settings.displayName = QHostInfo::localHostName();
    if (settings.displayName.isEmpty()) {
        settings.displayName = QStringLiteral("Linux PC");
    }
    return settings;
}

QString AppSettings::generateDeviceId()
{
    const quint32 value = QRandomGenerator::system()->bounded(100000000u, 1000000000u);
    return QString::number(value);
}

bool AppSettings::isValidDeviceId(const QString &deviceId)
{
    if (deviceId.size() != 9) {
        return false;
    }
    for (const QChar ch : deviceId) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9')) {
            return false;
        }
    }
    return true;
}

QString AppSettings::effectiveDisplayName() const
{
    const QString trimmed = displayName.trimmed();
    if (!trimmed.isEmpty()) {
        return trimmed;
    }
    const QString host = QHostInfo::localHostName();
    return host.isEmpty() ? QStringLiteral("Linux PC") : host;
}

QString AppSettings::effectiveControllerName() const
{
    const QString trimmed = controllerName.trimmed();
    if (!trimmed.isEmpty()) {
        return trimmed;
    }
    const QString host = QHostInfo::localHostName();
    return host.isEmpty() ? QStringLiteral("Controller") : host;
}

SrpVerifier AppSettings::unattendedVerifierValue() const
{
    const QString saltText = unattendedSalt.trimmed();
    const QString verifierText = unattendedVerifier.trimmed();
    if (saltText.isEmpty() || verifierText.isEmpty()) {
        return {};
    }
    const QByteArray salt = QByteArray::fromBase64(saltText.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);

    // Legacy verifiers are bare Base64 (sha256-v1); new verifiers carry the KDF prefix.
    QString kdf = QString::fromLatin1(Srp::kKdfSha256V1);
    int iterations = 0;
    QString verifierBase64 = verifierText;
    if (verifierText.startsWith(QStringLiteral("pbkdf2-sha256-v1:"))) {
        const QStringList parts = verifierText.split(QLatin1Char(':'));
        if (parts.size() != 3 || !parseIterationCount(parts[1], iterations)) {
            return {};
        }
        kdf = parts[0];
        verifierBase64 = parts[2];
    }
    const QByteArray verifier
        = QByteArray::fromBase64(verifierBase64.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);

    SrpVerifier result;
    result.salt = salt;
    result.verifier = verifier;
    result.kdf = kdf;
    result.kdfIterations = iterations;
    if (!result.isValid()) {
        return {};
    }
    return result;
}

void AppSettings::setUnattendedPassword(const QString &password)
{
    const SrpVerifier verifier = Srp::createVerifier(Srp::kDefaultIdentity, password, {},
                                                     QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1),
                                                     Srp::kDefaultPbkdf2Iterations);
    unattendedSalt = QString::fromLatin1(verifier.salt.toBase64());
    unattendedVerifier = QStringLiteral("%1:%2:%3")
                             .arg(verifier.kdf)
                             .arg(verifier.kdfIterations)
                             .arg(QString::fromLatin1(verifier.verifier.toBase64()));
    unattendedEnabled = true;
}

void AppSettings::clearUnattendedPassword()
{
    unattendedEnabled = false;
    unattendedSalt.clear();
    unattendedVerifier.clear();
}

void AppSettings::addHistory(const SessionHistoryEntry &entry)
{
    history.prepend(entry);
    while (history.size() > kMaxHistoryEntries) {
        history.removeLast();
    }
}

void AppSettings::normalize()
{
    if (!isValidDeviceId(deviceId)) {
        deviceId = generateDeviceId();
    }
    const QString host = QHostInfo::localHostName();
    displayName = displayName.trimmed().isEmpty() ? (host.isEmpty() ? QStringLiteral("Linux PC") : host)
                                                  : truncate(displayName.trimmed(), 64);
    controllerName = truncate(controllerName.trimmed(), 64);
    relayUrl = truncate(relayUrl.trimmed(), 512);
    if (relayUrl.isEmpty()) {
        relayUrl = QString::fromLatin1(kDefaultRelayUrl);
    }
    QString normalizedProxy;
    proxyUrl = normalizeProxyUrl(proxyUrl, &normalizedProxy) ? normalizedProxy : QString();
    if (directPort < 1024 || directPort > 65535) {
        directPort = kDefaultDirectPort;
    }
    defaultJpegQuality = qBound(30, defaultJpegQuality, 95);
    defaultMaxFps = qBound(5, defaultMaxFps, 30);
    defaultScale = std::isfinite(defaultScale) ? qBound(0.25, defaultScale, 1.0) : 1.0;
    if (theme != QStringLiteral("Dark") && theme != QStringLiteral("Light")
        && theme != QStringLiteral("System")) {
        theme = QStringLiteral("Dark");
    }
    if (updateFrequency != QLatin1String(kUpdateFrequencyDaily)
        && updateFrequency != QLatin1String(kUpdateFrequencyWeekly)
        && updateFrequency != QLatin1String(kUpdateFrequencyMonthly)
        && updateFrequency != QLatin1String(kUpdateFrequencyCustomDays)) {
        updateFrequency = QString::fromLatin1(kUpdateFrequencyWeekly);
    }
    if (updateCustomDays < 1 || updateCustomDays > 365) {
        updateCustomDays = kDefaultUpdateCustomDays;
    }
    recordingListLimit = qBound(kMinRecordingListLimit, recordingListLimit, kMaxRecordingListLimit);
    if (!lastUpdateCheckUtc.isValid()) {
        lastUpdateCheckUtc = QDateTime();
    } else {
        lastUpdateCheckUtc = lastUpdateCheckUtc.toUTC();
    }
    skippedUpdateVersion = skippedUpdateVersion.trimmed();
    if (skippedUpdateVersion.isEmpty() || skippedUpdateVersion.size() > 64) {
        skippedUpdateVersion.clear();
    }
    // Remove malformed history entries and enforce the cap.
    QList<SessionHistoryEntry> cleanHistory;
    for (SessionHistoryEntry &entry : history) {
        if (cleanHistory.size() >= kMaxHistoryEntries) {
            break;
        }
        if (entry.id.trimmed().isEmpty()) {
            entry.id = guidKey(newGuid());
        }
        if (!entry.timestampUtc.isValid()) {
            entry.timestampUtc = QDateTime::currentDateTimeUtc();
        }
        entry.timestampUtc = entry.timestampUtc.toUTC();
        entry.durationSeconds = qMax(0, entry.durationSeconds);
        cleanHistory.append(entry);
    }
    history = cleanHistory;

    // Normalize saved devices: dedupe on mode+target, sanitize lengths, cap at the limit.
    QList<SavedDevice> normalized;
    QSet<QString> seen;
    for (SavedDevice device : savedDevices) {
        if (normalized.size() >= kMaxSavedDevices) {
            break;
        }
        const bool isDirect = device.mode.compare(QStringLiteral("direct"), Qt::CaseInsensitive) == 0;
        const QString target = (isDirect ? device.directAddress : device.deviceId).trimmed();
        if (target.isEmpty() || (!isDirect && !isValidDeviceId(target))) {
            continue;
        }
        const QString key = (isDirect ? QStringLiteral("direct\n") : QStringLiteral("relay\n")) + target;
        if (seen.contains(key)) {
            continue;
        }
        seen.insert(key);
        device.mode = isDirect ? QStringLiteral("direct") : QStringLiteral("relay");
        if (isDirect) {
            device.directAddress = target;
            device.relayUrl.clear();
        } else {
            device.deviceId = target;
        }
        device.name = truncate(device.name.trimmed(), kMaxSavedDeviceNameLength);
        device.group = truncate(device.group.trimmed(), kMaxSavedDeviceGroupLength);
        const QString relay = device.relayUrl.trimmed();
        device.relayUrl = (relay.isEmpty() || relay.size() > 512) ? QString() : relay;
        normalized.append(device);
    }
    savedDevices = normalized;

    if (unattendedEnabled && !unattendedVerifierValue().isValid()) {
        clearUnattendedPassword();
    }
}

QJsonObject AppSettings::toJson() const
{
    QJsonObject obj;
    obj[QStringLiteral("schemaVersion")] = schemaVersion;
    obj[QStringLiteral("deviceId")] = deviceId;
    obj[QStringLiteral("displayName")] = displayName;
    obj[QStringLiteral("controllerName")] = controllerName;
    obj[QStringLiteral("relayUrl")] = relayUrl;
    obj[QStringLiteral("proxyUrl")] = proxyUrl;
    obj[QStringLiteral("allowIncoming")] = allowIncoming;
    obj[QStringLiteral("allowAttended")] = allowAttended;
    obj[QStringLiteral("enableRelay")] = enableRelay;
    obj[QStringLiteral("enableDirectListener")] = enableDirectListener;
    obj[QStringLiteral("enableLanDiscovery")] = enableLanDiscovery;
    obj[QStringLiteral("enableP2P")] = enableP2P;
    obj[QStringLiteral("shareAudio")] = shareAudio;
    obj[QStringLiteral("autoAcceptFiles")] = autoAcceptFiles;
    obj[QStringLiteral("directPort")] = directPort;
    obj[QStringLiteral("unattendedEnabled")] = unattendedEnabled;
    if (!unattendedSalt.isEmpty()) {
        obj[QStringLiteral("unattendedSalt")] = unattendedSalt;
    }
    if (!unattendedVerifier.isEmpty()) {
        obj[QStringLiteral("unattendedVerifier")] = unattendedVerifier;
    }
    obj[QStringLiteral("theme")] = theme;
    obj[QStringLiteral("defaultJpegQuality")] = defaultJpegQuality;
    obj[QStringLiteral("defaultMaxFps")] = defaultMaxFps;
    obj[QStringLiteral("defaultScale")] = defaultScale;
    obj[QStringLiteral("startWithWindows")] = startWithWindows;
    obj[QStringLiteral("autoCheckUpdates")] = autoCheckUpdates;
    obj[QStringLiteral("updateFrequency")] = updateFrequency;
    obj[QStringLiteral("updateCustomDays")] = updateCustomDays;
    obj[QStringLiteral("updateIncludePrereleases")] = updateIncludePrereleases;
    obj[QStringLiteral("autoDownloadUpdates")] = autoDownloadUpdates;
    obj[QStringLiteral("recordingListLimit")] = recordingListLimit;
    if (lastUpdateCheckUtc.isValid()) {
        obj[QStringLiteral("lastUpdateCheckUtc")] = iso(lastUpdateCheckUtc);
    }
    if (!skippedUpdateVersion.isEmpty()) {
        obj[QStringLiteral("skippedUpdateVersion")] = skippedUpdateVersion;
    }

    QJsonArray historyArray;
    for (const SessionHistoryEntry &entry : history) {
        QJsonObject h;
        h[QStringLiteral("id")] = entry.id;
        h[QStringLiteral("timestampUtc")] = iso(entry.timestampUtc);
        h[QStringLiteral("direction")] = entry.direction;
        h[QStringLiteral("peerName")] = entry.peerName;
        h[QStringLiteral("mode")] = entry.mode;
        h[QStringLiteral("authMode")] = entry.authMode;
        h[QStringLiteral("outcome")] = entry.outcome;
        h[QStringLiteral("durationSeconds")] = entry.durationSeconds;
        historyArray.append(h);
    }
    obj[QStringLiteral("history")] = historyArray;

    QJsonArray devicesArray;
    for (const SavedDevice &device : savedDevices) {
        QJsonObject d;
        d[QStringLiteral("deviceId")] = device.deviceId;
        d[QStringLiteral("name")] = device.name;
        d[QStringLiteral("mode")] = device.mode;
        if (!device.directAddress.isEmpty()) {
            d[QStringLiteral("directAddress")] = device.directAddress;
        }
        if (!device.relayUrl.isEmpty()) {
            d[QStringLiteral("relayUrl")] = device.relayUrl;
        }
        d[QStringLiteral("group")] = device.group;
        d[QStringLiteral("isFavorite")] = device.isFavorite;
        d[QStringLiteral("lastConnectedUtc")] = iso(device.lastConnectedUtc.isValid()
                                                       ? device.lastConnectedUtc
                                                       : QDateTime::currentDateTimeUtc());
        devicesArray.append(d);
    }
    obj[QStringLiteral("savedDevices")] = devicesArray;
    return obj;
}

AppSettings AppSettings::fromJson(const QJsonObject &obj)
{
    AppSettings s;
    s.schemaVersion = obj.value(QStringLiteral("schemaVersion")).toInt(kSchemaVersion);
    s.deviceId = obj.value(QStringLiteral("deviceId")).toString();
    s.displayName = obj.value(QStringLiteral("displayName")).toString();
    s.controllerName = obj.value(QStringLiteral("controllerName")).toString();
    s.relayUrl = obj.value(QStringLiteral("relayUrl")).toString(QString::fromLatin1(kDefaultRelayUrl));
    s.proxyUrl = obj.value(QStringLiteral("proxyUrl")).toString();
    s.allowIncoming = obj.value(QStringLiteral("allowIncoming")).toBool(true);
    s.allowAttended = obj.value(QStringLiteral("allowAttended")).toBool(true);
    s.enableRelay = obj.value(QStringLiteral("enableRelay")).toBool(true);
    s.enableDirectListener = obj.value(QStringLiteral("enableDirectListener")).toBool(true);
    s.enableLanDiscovery = obj.value(QStringLiteral("enableLanDiscovery")).toBool(true);
    s.enableP2P = obj.value(QStringLiteral("enableP2P")).toBool(true);
    s.shareAudio = obj.value(QStringLiteral("shareAudio")).toBool(false);
    s.autoAcceptFiles = obj.value(QStringLiteral("autoAcceptFiles")).toBool(false);
    s.directPort = obj.value(QStringLiteral("directPort")).toInt(kDefaultDirectPort);
    s.unattendedEnabled = obj.value(QStringLiteral("unattendedEnabled")).toBool(false);
    s.unattendedSalt = obj.value(QStringLiteral("unattendedSalt")).toString();
    s.unattendedVerifier = obj.value(QStringLiteral("unattendedVerifier")).toString();
    s.theme = obj.value(QStringLiteral("theme")).toString(QStringLiteral("Dark"));
    s.defaultJpegQuality = obj.value(QStringLiteral("defaultJpegQuality")).toInt(72);
    s.defaultMaxFps = obj.value(QStringLiteral("defaultMaxFps")).toInt(18);
    s.defaultScale = obj.value(QStringLiteral("defaultScale")).toDouble(1.0);
    s.startWithWindows = obj.value(QStringLiteral("startWithWindows")).toBool(false);
    s.autoCheckUpdates = obj.value(QStringLiteral("autoCheckUpdates")).toBool(false);
    s.updateFrequency = obj.value(QStringLiteral("updateFrequency")).toString(QString::fromLatin1(kUpdateFrequencyWeekly));
    s.updateCustomDays = obj.value(QStringLiteral("updateCustomDays")).toInt(kDefaultUpdateCustomDays);
    s.updateIncludePrereleases = obj.value(QStringLiteral("updateIncludePrereleases")).toBool(false);
    s.autoDownloadUpdates = obj.value(QStringLiteral("autoDownloadUpdates")).toBool(false);
    s.recordingListLimit = obj.value(QStringLiteral("recordingListLimit"))
                               .toInt(kDefaultRecordingListLimit);
    s.lastUpdateCheckUtc = parseDate(obj, "lastUpdateCheckUtc");
    s.skippedUpdateVersion = obj.value(QStringLiteral("skippedUpdateVersion")).toString();

    const QJsonArray historyArray = obj.value(QStringLiteral("history")).toArray();
    for (const QJsonValue &value : historyArray) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject h = value.toObject();
        SessionHistoryEntry entry;
        entry.id = h.value(QStringLiteral("id")).toString();
        entry.timestampUtc = parseDate(h, "timestampUtc");
        entry.direction = h.value(QStringLiteral("direction")).toString(QStringLiteral("incoming"));
        entry.peerName = h.value(QStringLiteral("peerName")).toString(QStringLiteral("Unknown device"));
        entry.mode = h.value(QStringLiteral("mode")).toString(QStringLiteral("relay"));
        entry.authMode = h.value(QStringLiteral("authMode")).toString(QStringLiteral("code"));
        entry.outcome = h.value(QStringLiteral("outcome")).toString(QStringLiteral("completed"));
        entry.durationSeconds = h.value(QStringLiteral("durationSeconds")).toInt();
        s.history.append(entry);
    }

    const QJsonArray devicesArray = obj.value(QStringLiteral("savedDevices")).toArray();
    for (const QJsonValue &value : devicesArray) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject d = value.toObject();
        SavedDevice device;
        device.deviceId = d.value(QStringLiteral("deviceId")).toString();
        device.name = d.value(QStringLiteral("name")).toString();
        device.mode = d.value(QStringLiteral("mode")).toString(QStringLiteral("relay"));
        device.directAddress = d.value(QStringLiteral("directAddress")).toString();
        device.relayUrl = d.value(QStringLiteral("relayUrl")).toString();
        device.group = d.value(QStringLiteral("group")).toString();
        device.isFavorite = d.value(QStringLiteral("isFavorite")).toBool(false);
        device.lastConnectedUtc = parseDate(d, "lastConnectedUtc");
        if (!device.lastConnectedUtc.isValid()) {
            device.lastConnectedUtc = QDateTime::currentDateTimeUtc();
        }
        s.savedDevices.append(device);
    }
    return s;
}

} // namespace drishti
