#include "core/crypto/one_time_code.h"

#include <QRandomGenerator>

namespace drishti {

QString OneTimeCode::generate()
{
    static constexpr int kAlphabetLength = sizeof(kAlphabet) - 1;
    QChar chars[kLength];
    for (int i = 0; i < kLength; ++i) {
        const auto index = static_cast<int>(QRandomGenerator::global()->bounded(static_cast<uint>(kAlphabetLength)));
        chars[i] = QChar(kAlphabet[index]);
    }

    return format(QString(chars, kLength));
}

QString OneTimeCode::format(const QString &normalized)
{
    if (normalized.length() != kLength) {
        return normalized;
    }

    return normalized.left(4) + QStringLiteral("-") + normalized.mid(4, 4);
}

QString OneTimeCode::normalize(const QString &code)
{
    if (code.trimmed().isEmpty()) {
        return {};
    }

    QString result;
    result.reserve(code.size());
    for (const QChar ch : code) {
        if (ch.isSpace() || ch == QLatin1Char('-')) {
            continue;
        }

        result.append(ch.toUpper());
    }

    return result;
}

QString OneTimeCode::formatInput(const QString &code)
{
    if (code.isEmpty()) {
        return {};
    }

    QString normalized;
    normalized.reserve(kLength);
    for (const QChar ch : code) {
        if (ch.isSpace() || ch == QLatin1Char('-')) {
            continue;
        }

        const auto value = ch.unicode();
        const bool isDigit = (value >= '0' && value <= '9');
        const bool isLetter = (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
        if (!isDigit && !isLetter) {
            continue;
        }

        if (normalized.size() >= kLength) {
            break;
        }

        normalized.append(ch.toUpper());
    }

    if (normalized.size() <= 4) {
        return normalized;
    }

    return normalized.left(4) + QStringLiteral("-") + normalized.mid(4);
}

} // namespace drishti
