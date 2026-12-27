#pragma once

#include <QByteArray>
#include <cstdint>

namespace drishti {

/// Authenticated encryption for one session direction pair. Uses AES-256-GCM with an
/// implicit nonce (4 zero bytes + 8-byte big-endian counter). The transport is ordered, so
/// both peers must observe frames in exactly the same order; replay/out-of-order frames fail.
class SecureChannel {
public:
    static constexpr int kKeySize = 32;
    static constexpr int kNonceSize = 12;
    static constexpr int kTagSize = 16;

    SecureChannel(QByteArray sendKey, QByteArray receiveKey);

    /// Creates matched channel instances for both ends from the SRP-derived directional keys.
    static SecureChannel controllerChannel(const QByteArray &controllerToHostKey, const QByteArray &hostToControllerKey);
    static SecureChannel hostChannel(const QByteArray &controllerToHostKey, const QByteArray &hostToControllerKey);

    quint64 sendCounter() const { return m_sendCounter; }
    quint64 receiveCounter() const { return m_receiveCounter; }
    int sealedLength(int plaintextLength) const { return plaintextLength + kTagSize; }

    /// Encrypts and appends the 16-byte tag. Throws nothing; returns false on a failed seal.
    bool seal(const QByteArray &plaintext, QByteArray &out) const;
    /// Authenticates and decrypts. Returns false on a failed frame (tamper, replay, out of order).
    bool open(const QByteArray &sealedData, QByteArray &out) const;

private:
    static void buildNonce(quint64 counter, unsigned char nonce[kNonceSize]);

    QByteArray m_sendKey;
    QByteArray m_receiveKey;
    mutable quint64 m_sendCounter = 0;
    mutable quint64 m_receiveCounter = 0;
    mutable bool m_sendExhausted = false;
    mutable bool m_receiveExhausted = false;
};

} // namespace drishti
