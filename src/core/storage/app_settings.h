#pragma once

#include "core/crypto/srp.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QJsonObject>

namespace drishti {

struct SessionHistoryEntry {
    QString id;
    QDateTime timestampUtc = QDateTime::currentDateTimeUtc();
    QString direction = QStringLiteral("incoming");
    QString peerName = QStringLiteral("Unknown device");
    QString mode = QStringLiteral("relay");
    QString authMode = QStringLiteral("code");
    QString outcome = QStringLiteral("completed");
    int durationSeconds = 0;
};

struct SavedDevice {
    QString deviceId;
    QString name;
    QString mode = QStringLiteral("relay");
    QString directAddress;
    QString relayUrl;
    QString group;
    bool isFavorite = false;
    QDateTime lastConnectedUtc = QDateTime::currentDateTimeUtc();
};

/// Persistent application settings (camelCase JSON schema matching the Windows edition).
struct AppSettings {
    static constexpr int kSchemaVersion = 1;
    static constexpr const char *kDefaultRelayUrl = "ws://127.0.0.1:47800";
    static constexpr int kDefaultDirectPort = 47821;
    static constexpr int kMaxSavedDevices = 50;
    static constexpr int kMaxSavedDeviceNameLength = 64;
    static constexpr int kMaxSavedDeviceGroupLength = 32;
    static constexpr int kMaxHistoryEntries = 100;
    static constexpr const char *kUpdateFrequencyDaily = "Daily";
    static constexpr const char *kUpdateFrequencyWeekly = "Weekly";
    static constexpr const char *kUpdateFrequencyMonthly = "Monthly";
    static constexpr const char *kUpdateFrequencyCustomDays = "Custom days";
    static constexpr int kDefaultUpdateCustomDays = 14;
    static constexpr int kDefaultRecordingListLimit = 10;
    static constexpr int kMinRecordingListLimit = 1;
    static constexpr int kMaxRecordingListLimit = 500;

    int schemaVersion = kSchemaVersion;
    QString deviceId;
    QString displayName;
    QString controllerName;
    QString relayUrl = QString::fromLatin1(kDefaultRelayUrl);
    /// Optional HTTP proxy URL (http:// or https://) for relay WebSocket connections; empty uses a direct connection.
    QString proxyUrl;
    bool allowIncoming = true;
    bool allowAttended = true;
    bool enableRelay = true;
    bool enableDirectListener = true;
    bool enableLanDiscovery = true;
    bool enableP2P = true;
    bool shareAudio = false;
    /// When false (default), regular controller file offers wait for host approval.
    bool autoAcceptFiles = false;
    int directPort = kDefaultDirectPort;
    bool unattendedEnabled = false;
    QString unattendedSalt;
    QString unattendedVerifier;
    QString theme = QStringLiteral("Dark");
    int defaultJpegQuality = 72;
    int defaultMaxFps = 18;
    double defaultScale = 1.0;
    bool startWithWindows = false;
    bool autoCheckUpdates = false;
    QString updateFrequency = QString::fromLatin1(kUpdateFrequencyWeekly);
    int updateCustomDays = kDefaultUpdateCustomDays;
    bool updateIncludePrereleases = false;
    bool autoDownloadUpdates = false;
    int recordingListLimit = kDefaultRecordingListLimit;
    QDateTime lastUpdateCheckUtc;
    QString skippedUpdateVersion;
    QList<SessionHistoryEntry> history;
    QList<SavedDevice> savedDevices;

    static AppSettings createDefault();
    static QString generateDeviceId();
    static bool isValidDeviceId(const QString &deviceId);

    QString effectiveDisplayName() const;
    QString effectiveControllerName() const;

    SrpVerifier unattendedVerifierValue() const;
    void setUnattendedPassword(const QString &password);
    void clearUnattendedPassword();

    void addHistory(const SessionHistoryEntry &entry);
    void normalize();

    QJsonObject toJson() const;
    static AppSettings fromJson(const QJsonObject &obj);
};

} // namespace drishti
