#include "core/crypto/srp.h"

#include <openssl/bn.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <QByteArray>
#include <QString>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace drishti {

// RFC 3526, 2048-bit MODP Group (group 14).
static constexpr const char *kPrimeHex =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD1"
    "29024E088A67CC74020BBEA63B139B22514A08798E3404DD"
    "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245"
    "E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3D"
    "C2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F"
    "83655D23DCA3AD961C62F356208552BB9ED529077096966D"
    "670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
    "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9"
    "DE2BCBF6955817183995497CEA956AE515D2261898FA0510"
    "15728E5A8AACAA68FFFFFFFFFFFFFFFF";

const QString Srp::kDefaultIdentity = QStringLiteral("drishti");

struct BnDeleter {
    void operator()(BIGNUM *b) const { BN_free(b); }
};
using BnPtr = std::unique_ptr<BIGNUM, BnDeleter>;

struct CtxDeleter {
    void operator()(BN_CTX *c) const { BN_CTX_free(c); }
};
using CtxPtr = std::unique_ptr<BN_CTX, CtxDeleter>;

static BnPtr newBn()
{
    BnPtr bn(BN_new());
    if (!bn) {
        throw std::runtime_error("BN_new failed");
    }
    return bn;
}

static CtxPtr newCtx()
{
    CtxPtr ctx(BN_CTX_new());
    if (!ctx) {
        throw std::runtime_error("BN_CTX_new failed");
    }
    return ctx;
}

static BnPtr binaryToBn(const QByteArray &bytes)
{
    BnPtr bn = newBn();
    BN_bin2bn(reinterpret_cast<const unsigned char *>(bytes.constData()), bytes.size(), bn.get());
    return bn;
}

static BnPtr hexToBn(const char *hex)
{
    return binaryToBn(QByteArray::fromHex(hex));
}

static QByteArray bnToBytes(const BIGNUM *bn, int length)
{
    QByteArray result(length, '\0');
    BN_bn2binpad(bn, reinterpret_cast<unsigned char *>(result.data()), result.size());
    return result;
}

static QByteArray sha256(const QByteArray &data)
{
    QByteArray result(32, '\0');
    unsigned int len = 0;
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx) {
        throw std::runtime_error("EVP_MD_CTX_new failed");
    }
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    EVP_DigestUpdate(ctx, data.constData(), data.size());
    EVP_DigestFinal_ex(ctx, reinterpret_cast<unsigned char *>(result.data()), &len);
    EVP_MD_CTX_free(ctx);
    return result;
}

static QByteArray hmacSha256(const QByteArray &key, const QByteArray &data)
{
    QByteArray result(32, '\0');
    unsigned int len = 0;
    HMAC(EVP_sha256(), key.constData(), key.size(), reinterpret_cast<const unsigned char *>(data.constData()),
         data.size(), reinterpret_cast<unsigned char *>(result.data()), &len);
    return result;
}

static QByteArray hkdfSha256(const QByteArray &ikm, const QByteArray &info, int length = 32)
{
    // RFC 5869 HKDF with a zero-length salt (equivalent to HashLen zero bytes).
    const QByteArray salt(32, '\0');
    const QByteArray prk = hmacSha256(salt, ikm);

    QByteArray output;
    QByteArray previous;
    for (quint8 counter = 1; output.size() < length; ++counter) {
        const QByteArray block = hmacSha256(prk, previous + info + QByteArray(1, static_cast<char>(counter)));
        output.append(block);
        previous = block;
    }
    return output.left(length);
}

static const BnPtr &groupN()
{
    static const BnPtr n = hexToBn(kPrimeHex);
    return n;
}

static BnPtr groupG()
{
    BnPtr g = newBn();
    BN_set_word(g.get(), 2);
    return g;
}

static BnPtr groupK()
{
    static const BnPtr k = [] {
        const QByteArray nBytes = QByteArray::fromHex(kPrimeHex);
        QByteArray gPadded(256, '\0');
        gPadded[255] = 0x02;
        return binaryToBn(sha256(nBytes + gPadded));
    }();
    return BnPtr(BN_dup(k.get()));
}

static QByteArray computeX(const QString &identity, const QString &secret, const QByteArray &salt,
                           const QString &kdf, int iterations)
{
    const QByteArray inner = sha256(identity.toUtf8() + QByteArray(1, ':') + secret.toUtf8());
    if (kdf == QLatin1String(Srp::kKdfPbkdf2Sha256V1)) {
        // PBKDF2-HMAC-SHA256 over the lowercase hex of the inner digest.
        const QByteArray password = inner.toHex();
        QByteArray derived(Srp::kKeySize, '\0');
        if (PKCS5_PBKDF2_HMAC(password.constData(), password.size(),
                              reinterpret_cast<const unsigned char *>(salt.constData()), salt.size(), iterations,
                              EVP_sha256(), derived.size(),
                              reinterpret_cast<unsigned char *>(derived.data())) != 1) {
            throw std::runtime_error("PKCS5_PBKDF2_HMAC failed");
        }
        return derived;
    }
    return sha256(salt + inner);
}

static QByteArray xorSha256(const QByteArray &a, const QByteArray &b)
{
    QByteArray out(qMin(a.size(), b.size()), '\0');
    for (int i = 0; i < out.size(); ++i) {
        out[i] = static_cast<char>(a[i] ^ b[i]);
    }
    return out;
}

static void randomScalar(BIGNUM *out)
{
    do {
        if (BN_rand_range(out, groupN().get()) != 1) {
            throw std::runtime_error("BN_rand_range failed");
        }
    } while (BN_is_zero(out) || BN_is_one(out));
}

// ---- SrpVerifier ----

bool SrpVerifier::isValid() const
{
    if (salt.size() < 8 || verifier.size() != Srp::kPublicKeySize) {
        return false;
    }
    const QString normalized = Srp::normalizeKdf(kdf);
    if (normalized.isEmpty() || normalized != kdf) {
        return false;
    }
    int resolved = 0;
    if (!Srp::resolveKdfIterations(kdf, kdfIterations, resolved)) {
        return false;
    }
    return kdfIterations == resolved;
}

bool SrpVerifier::isPbkdf2() const
{
    return kdf == QLatin1String(Srp::kKdfPbkdf2Sha256V1);
}

QString Srp::normalizeKdf(const QString &kdf)
{
    if (kdf.isEmpty() || kdf == QLatin1String(kKdfSha256V1)) {
        return QString::fromLatin1(kKdfSha256V1);
    }
    if (kdf == QLatin1String(kKdfPbkdf2Sha256V1)) {
        return QString::fromLatin1(kKdfPbkdf2Sha256V1);
    }
    return {};
}

bool Srp::resolveKdfIterations(const QString &kdf, int requestedIterations, int &resolvedIterations)
{
    const QString normalized = normalizeKdf(kdf);
    if (normalized.isEmpty()) {
        return false;
    }
    if (normalized == QLatin1String(kKdfSha256V1)) {
        resolvedIterations = 0;
        return true;
    }
    const int iterations = requestedIterations == 0 ? kDefaultPbkdf2Iterations : requestedIterations;
    if (iterations < kMinPbkdf2Iterations || iterations > kMaxPbkdf2Iterations) {
        return false;
    }
    resolvedIterations = iterations;
    return true;
}

QStringList Srp::supportedKdfs()
{
    return {QString::fromLatin1(kKdfPbkdf2Sha256V1), QString::fromLatin1(kKdfSha256V1)};
}

SrpVerifier Srp::createVerifier(const QString &identity, const QString &secret, const QByteArray &salt,
                                const QString &kdf, int kdfIterations)
{
    const QString normalizedKdf = normalizeKdf(kdf);
    if (normalizedKdf.isEmpty()) {
        throw std::invalid_argument("Unsupported SRP KDF");
    }
    int resolvedIterations = 0;
    if (!resolveKdfIterations(normalizedKdf, kdfIterations, resolvedIterations)) {
        throw std::invalid_argument("Invalid SRP KDF iteration count");
    }

    QByteArray actualSalt = salt;
    if (actualSalt.isEmpty()) {
        actualSalt.resize(kSaltSize);
        if (RAND_bytes(reinterpret_cast<unsigned char *>(actualSalt.data()), actualSalt.size()) != 1) {
            throw std::runtime_error("RAND_bytes failed");
        }
    }
    if (actualSalt.size() < 8) {
        throw std::invalid_argument("Salt must be at least 8 bytes");
    }

    const QByteArray x = computeX(identity, secret, actualSalt, normalizedKdf, resolvedIterations);
    BnPtr xBn = binaryToBn(x);
    BnPtr g = groupG();
    BnPtr v = newBn();
    CtxPtr ctx = newCtx();
    BN_mod_exp(v.get(), g.get(), xBn.get(), groupN().get(), ctx.get());

    SrpVerifier verifier;
    verifier.salt = actualSalt;
    verifier.verifier = bnToBytes(v.get(), Srp::kPublicKeySize);
    verifier.kdf = normalizedKdf;
    verifier.kdfIterations = resolvedIterations;
    return verifier;
}

bool Srp::verifySecret(const SrpVerifier &verifier, const QString &identity, const QString &secret)
{
    if (!verifier.isValid() || secret.isEmpty()) {
        return false;
    }

    try {
        const SrpVerifier candidate
            = createVerifier(identity, secret, verifier.salt, verifier.kdf, verifier.kdfIterations);
        return candidate.verifier == verifier.verifier;
    } catch (const std::exception &) {
        return false;
    }
}

void Srp::deriveSessionKeys(const QByteArray &srpKey, QByteArray &controllerToHostKey, QByteArray &hostToControllerKey)
{
    controllerToHostKey = hkdfSha256(srpKey, QByteArrayLiteral("drishti/c2h/v1"), kKeySize);
    hostToControllerKey = hkdfSha256(srpKey, QByteArrayLiteral("drishti/h2c/v1"), kKeySize);
}

// ---- SrpClientSession ----

SrpClientSession::SrpClientSession(const QString &identity, const QString &secret)
    : m_identity(identity)
    , m_secret(secret)
{
    if (identity.isEmpty() || secret.isEmpty()) {
        throw std::invalid_argument("Identity and secret must not be empty");
    }

    CtxPtr ctx = newCtx();
    BnPtr a = newBn();
    randomScalar(a.get());

    BnPtr aPub = newBn();
    BnPtr g = groupG();
    BN_mod_exp(aPub.get(), g.get(), a.get(), groupN().get(), ctx.get());

    m_a = bnToBytes(a.get(), Srp::kPublicKeySize);
    m_aPublic = bnToBytes(aPub.get(), Srp::kPublicKeySize);
}

bool SrpClientSession::computeProof(const QByteArray &salt, const QByteArray &bBytes, const QString &kdf,
                                    int kdfIterations)
{
    if (m_proofComputed || salt.size() < 8 || bBytes.isEmpty() || bBytes.size() > Srp::kPublicKeySize + 8) {
        return false;
    }
    const QString normalizedKdf = Srp::normalizeKdf(kdf);
    if (normalizedKdf.isEmpty()) {
        return false;
    }
    int resolvedIterations = 0;
    if (!Srp::resolveKdfIterations(normalizedKdf, kdfIterations, resolvedIterations)) {
        return false;
    }

    CtxPtr ctx = newCtx();
    BnPtr b = binaryToBn(bBytes);
    BnPtr bMod = newBn();
    BN_nnmod(bMod.get(), b.get(), groupN().get(), ctx.get());
    if (BN_is_zero(bMod.get()) || BN_is_one(bMod.get())) {
        return false;
    }

    const QByteArray x = computeX(m_identity, m_secret, salt, normalizedKdf, resolvedIterations);
    BnPtr xBn = binaryToBn(x);
    BnPtr g = groupG();
    BnPtr v = newBn();
    BN_mod_exp(v.get(), g.get(), xBn.get(), groupN().get(), ctx.get());

    const QByteArray aBytes = m_aPublic;
    const QByteArray bPadded = bnToBytes(bMod.get(), Srp::kPublicKeySize);

    // u = SHA256(PAD(A) | PAD(B))
    BnPtr u = binaryToBn(sha256(aBytes + bPadded));

    // S = (B - k*g^x)^(a + u*x) mod N
    BnPtr k = groupK();
    BnPtr kMulV = newBn();
    BN_mul(kMulV.get(), k.get(), v.get(), ctx.get());

    BnPtr diff = newBn();
    BN_sub(diff.get(), bMod.get(), kMulV.get());
    BN_nnmod(diff.get(), diff.get(), groupN().get(), ctx.get());
    if (BN_is_zero(diff.get())) {
        return false;
    }

    BnPtr a = binaryToBn(m_a);
    BnPtr ux = newBn();
    BN_mul(ux.get(), u.get(), xBn.get(), ctx.get());
    BnPtr exponent = newBn();
    BN_add(exponent.get(), a.get(), ux.get());

    BnPtr s = newBn();
    BN_mod_exp(s.get(), diff.get(), exponent.get(), groupN().get(), ctx.get());

    m_sessionKey = sha256(bnToBytes(s.get(), Srp::kPublicKeySize));

    const QByteArray nBytes = QByteArray::fromHex(kPrimeHex);
    const QByteArray generatorHashXor = xorSha256(sha256(nBytes), sha256(QByteArray(1, '\x02')));
    const QByteArray identityHash = sha256(m_identity.toUtf8());
    const QByteArray m1 = sha256(generatorHashXor + identityHash + salt + aBytes + bPadded + m_sessionKey);
    m_clientEvidence = m1;
    m_expectedHostEvidence = sha256(aBytes + m1 + m_sessionKey);
    m_proofComputed = true;
    return true;
}

bool SrpClientSession::verifyHostProof(const QByteArray &hostEvidence) const
{
    if (!m_proofComputed || m_expectedHostEvidence.size() != 32 || hostEvidence.size() != 32) {
        return false;
    }
    unsigned char diff = 0;
    for (int i = 0; i < 32; ++i) {
        diff |= static_cast<unsigned char>(m_expectedHostEvidence[i] ^ hostEvidence[i]);
    }
    return diff == 0;
}

// ---- SrpHostSession ----

SrpHostSession::SrpHostSession(const SrpVerifier &verifier)
    : m_v(verifier.verifier)
    , m_salt(verifier.salt)
{
    if (!verifier.isValid()) {
        throw std::invalid_argument("Invalid SRP verifier");
    }

    CtxPtr ctx = newCtx();
    BnPtr vBn = binaryToBn(m_v);
    if (BN_is_zero(vBn.get()) || BN_cmp(vBn.get(), groupN().get()) >= 0) {
        throw std::invalid_argument("Invalid SRP verifier value");
    }

    BnPtr b = newBn();
    randomScalar(b.get());

    BnPtr g = groupG();
    BnPtr gb = newBn();
    BN_mod_exp(gb.get(), g.get(), b.get(), groupN().get(), ctx.get());

    BnPtr k = groupK();
    BnPtr kv = newBn();
    BN_mul(kv.get(), k.get(), vBn.get(), ctx.get());

    BnPtr bPub = newBn();
    BN_mod_add(bPub.get(), kv.get(), gb.get(), groupN().get(), ctx.get());

    m_b = bnToBytes(b.get(), Srp::kPublicKeySize);
    m_bPublic = bnToBytes(bPub.get(), Srp::kPublicKeySize);
}

bool SrpHostSession::verifyClientProof(const QByteArray &aBytes, const QByteArray &clientEvidence)
{
    if (m_clientVerified || aBytes.isEmpty() || aBytes.size() > Srp::kPublicKeySize + 8 || clientEvidence.size() != 32) {
        return false;
    }

    CtxPtr ctx = newCtx();
    BnPtr a = binaryToBn(aBytes);
    BN_nnmod(a.get(), a.get(), groupN().get(), ctx.get());
    if (BN_is_zero(a.get()) || BN_is_one(a.get())) {
        return false;
    }

    BnPtr vBn = binaryToBn(m_v);
    BnPtr b = binaryToBn(m_b);

    const QByteArray aPadded = bnToBytes(a.get(), Srp::kPublicKeySize);
    const QByteArray bPadded = m_bPublic;

    // u = SHA256(PAD(A) | PAD(B))
    BnPtr u = binaryToBn(sha256(aPadded + bPadded));

    // S = (A * v^u)^b mod N
    BnPtr vu = newBn();
    BN_mod_exp(vu.get(), vBn.get(), u.get(), groupN().get(), ctx.get());

    BnPtr sBase = newBn();
    BN_mul(sBase.get(), a.get(), vu.get(), ctx.get());
    BN_nnmod(sBase.get(), sBase.get(), groupN().get(), ctx.get());

    BnPtr s = newBn();
    BN_mod_exp(s.get(), sBase.get(), b.get(), groupN().get(), ctx.get());

    m_sessionKey = sha256(bnToBytes(s.get(), Srp::kPublicKeySize));

    const QByteArray nBytes = QByteArray::fromHex(kPrimeHex);
    const QByteArray generatorHashXor = xorSha256(sha256(nBytes), sha256(QByteArray(1, '\x02')));
    const QByteArray identityHash = sha256(Srp::kDefaultIdentity.toUtf8());
    const QByteArray expectedM1 = sha256(generatorHashXor + identityHash + m_salt + aPadded + bPadded + m_sessionKey);

    if (expectedM1.size() != clientEvidence.size()) {
        return false;
    }
    unsigned char diff = 0;
    for (int i = 0; i < expectedM1.size(); ++i) {
        diff |= static_cast<unsigned char>(expectedM1[i] ^ clientEvidence[i]);
    }
    if (diff != 0) {
        return false;
    }

    m_hostEvidence = sha256(aPadded + expectedM1 + m_sessionKey);
    m_clientVerified = true;
    return true;
}

} // namespace drishti
