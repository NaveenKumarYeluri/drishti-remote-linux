#pragma once

#include <QString>

namespace drishti {

/// Generates and normalizes 8-character one-time codes (40 bits of entropy, unambiguous alphabet).
class OneTimeCode {
public:
    static constexpr const char *kAlphabet = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    static constexpr int kLength = 8;

    static QString generate();
    static QString format(const QString &normalized);
    static QString normalize(const QString &code);
    static QString formatInput(const QString &code);
};

} // namespace drishti
