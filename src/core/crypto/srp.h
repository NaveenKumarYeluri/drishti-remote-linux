#pragma once

#include <QByteArray>
#include <QString>

namespace drishti {

/// A stored SRP verifier (salt + v = g^x mod N). No plaintext password is retained.
struct SrpVerifier {
    QByteArray salt;
    QByteArray verifier;

    bool isValid() const { return salt.size() >= 8 && verifier.size() == 256; }
};

/// SRP-6a over the RFC 3526 2048-bit MODP group (group 14) with SHA-256.
/// The protocol is symmetric for direct and relayed connections, so the relay server
/// only ever sees opaque SRP messages and can neither impersonate the host nor
/// perform an offline dictionary attack on the one-time code / password.
class Srp {
public:
    static constexpr int kSaltSize = 16;
    static constexpr int kKeySize = 32;
    static constexpr int kPublicKeySize = 256;
    static const QString kDefaultIdentity;

    /// Creates a verifier for a secret. For unattended access, persist only the returned salt + verifier.
    static SrpVerifier createVerifier(const QString &identity, const QString &secret, const QByteArray &salt = {});

    /// Checks a candidate secret against a stored verifier without keeping SRP state.
    static bool verifySecret(const SrpVerifier &verifier, const QString &identity, const QString &secret);

    /// Derives AES-256 keys for each direction from the SRP session key material.
    static void deriveSessionKeys(const QByteArray &srpKey, QByteArray &controllerToHostKey, QByteArray &hostToControllerKey);
};

/// Controller-side SRP state. One instance per connection attempt.
class SrpClientSession {
public:
    SrpClientSession(const QString &identity, const QString &secret);

    /// A = g^a mod N, padded to 256 bytes.
    const QByteArray &a() const { return m_aPublic; }

    /// Computes M1 and the expected host proof M2 from the host's salt and public key B.
    /// Returns false when the challenge is invalid.
    bool computeProof(const QByteArray &salt, const QByteArray &bBytes);

    /// Verifies the host's M2 proof in constant time.
    bool verifyHostProof(const QByteArray &hostEvidence) const;

    const QByteArray &clientEvidence() const { return m_clientEvidence; }
    const QByteArray &sessionKey() const { return m_sessionKey; }

private:
    QByteArray m_a;
    QByteArray m_aPublic;
    QString m_identity;
    QString m_secret;
    QByteArray m_clientEvidence;
    QByteArray m_expectedHostEvidence;
    QByteArray m_sessionKey;
    bool m_proofComputed = false;
};

/// Host-side SRP state. One instance per connection attempt.
class SrpHostSession {
public:
    explicit SrpHostSession(const SrpVerifier &verifier);

    const QByteArray &salt() const { return m_salt; }

    /// B = (k*v + g^b) mod N, padded to 256 bytes.
    const QByteArray &b() const { return m_bPublic; }

    /// Verifies the controller's evidence M1 and produces the host evidence M2.
    bool verifyClientProof(const QByteArray &aBytes, const QByteArray &clientEvidence);

    const QByteArray &hostEvidence() const { return m_hostEvidence; }
    const QByteArray &sessionKey() const { return m_sessionKey; }

private:
    QByteArray m_b;
    QByteArray m_bPublic;
    QByteArray m_v;
    QByteArray m_salt;
    QByteArray m_hostEvidence;
    QByteArray m_sessionKey;
    bool m_clientVerified = false;
};

} // namespace drishti
