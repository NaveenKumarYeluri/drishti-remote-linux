#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace drishti {

/// A stored SRP verifier (salt + v = g^x mod N) plus the KDF used to derive x.
/// No plaintext password is retained.
struct SrpVerifier {
    QByteArray salt;
    QByteArray verifier;
    QString kdf = QStringLiteral("sha256-v1");
    int kdfIterations = 0;

    bool isValid() const;
    bool isPbkdf2() const;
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
    static constexpr const char *kKdfSha256V1 = "sha256-v1";
    static constexpr const char *kKdfPbkdf2Sha256V1 = "pbkdf2-sha256-v1";
    static constexpr int kDefaultPbkdf2Iterations = 210000;
    static constexpr int kMinPbkdf2Iterations = 10000;
    static constexpr int kMaxPbkdf2Iterations = 1000000;
    static const QString kDefaultIdentity;

    /// Normalizes a KDF name (null/empty means legacy sha256-v1). Returns an empty string for
    /// unsupported KDF names.
    static QString normalizeKdf(const QString &kdf);
    /// Resolves the effective iteration count for a KDF. PBKDF2 treats 0 as the default count
    /// and rejects values outside the supported range; legacy SHA-256 always resolves to 0.
    static bool resolveKdfIterations(const QString &kdf, int requestedIterations, int &resolvedIterations);
    /// KDF names this client advertises in the SRP hello, preferred first.
    static QStringList supportedKdfs();

    /// Creates a verifier for a secret. For unattended access, persist only the returned
    /// salt + verifier + KDF metadata (PBKDF2-SHA256 is preferred for new passwords).
    static SrpVerifier createVerifier(const QString &identity, const QString &secret, const QByteArray &salt = {},
                                      const QString &kdf = {}, int kdfIterations = 0);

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

    /// Computes M1 and the expected host proof M2 from the host's salt and public key B,
    /// using the challenge's KDF parameters (defaults to legacy sha256-v1). Returns false
    /// when the challenge is invalid or the KDF is unsupported.
    bool computeProof(const QByteArray &salt, const QByteArray &bBytes, const QString &kdf = {},
                      int kdfIterations = 0);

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
