#include "core/services/connection_quality.h"

namespace drishti {

ConnectionQuality ConnectionQualityRules::classify(int roundTripMs)
{
    if (roundTripMs <= 0) {
        return ConnectionQuality::Unknown;
    }
    if (roundTripMs <= kExcellentMaxRttMs) {
        return ConnectionQuality::Excellent;
    }
    if (roundTripMs <= kGoodMaxRttMs) {
        return ConnectionQuality::Good;
    }
    if (roundTripMs <= kFairMaxRttMs) {
        return ConnectionQuality::Fair;
    }
    return ConnectionQuality::Poor;
}

QString ConnectionQualityRules::label(ConnectionQuality quality)
{
    switch (quality) {
    case ConnectionQuality::Excellent:
        return QStringLiteral("Excellent");
    case ConnectionQuality::Good:
        return QStringLiteral("Good");
    case ConnectionQuality::Fair:
        return QStringLiteral("Fair");
    case ConnectionQuality::Poor:
        return QStringLiteral("Poor");
    case ConnectionQuality::Unknown:
        break;
    }
    return QStringLiteral("Unknown");
}

QString ConnectionQualityRules::labelForRoundTrip(int roundTripMs)
{
    return label(classify(roundTripMs));
}

} // namespace drishti
