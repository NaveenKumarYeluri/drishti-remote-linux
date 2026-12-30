#pragma once

#include <QString>

namespace drishti {

/// Coarse connection health derived from viewer round-trip ping time.
enum class ConnectionQuality {
    Unknown = 0,
    Excellent,
    Good,
    Fair,
    Poor,
};

/// Thresholds that map round-trip latency to a user-facing quality label.
class ConnectionQualityRules {
public:
    static constexpr int kExcellentMaxRttMs = 40;
    static constexpr int kGoodMaxRttMs = 100;
    static constexpr int kFairMaxRttMs = 200;

    /// Classifies a measured round-trip time. Non-positive values mean no response yet.
    static ConnectionQuality classify(int roundTripMs);
    static QString label(ConnectionQuality quality);
    static QString labelForRoundTrip(int roundTripMs);
};

} // namespace drishti
