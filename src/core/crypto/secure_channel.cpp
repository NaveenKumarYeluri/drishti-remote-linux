#include "core/crypto/secure_channel.h"

#include <openssl/evp.h>

#include <cstring>
#include <stdexcept>

namespace drishti {

namespace {

bool aesGcmEncrypt(const QByteArray &key, const unsigned char nonce[SecureChannel::kNonceSize], const QByteArray &plaintext,
                   QByteArray &out)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) {
        return false;
    }

    bool ok = false;
    int len = 0, totalLen = 0;
    out.resize(plaintext.size() + SecureChannel::kTagSize);

    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, SecureChannel::kNonceSize, nullptr) == 1 &&
        EVP_EncryptInit_ex(ctx, nullptr, nullptr, reinterpret_cast<const unsigned char *>(key.constData()), nonce) == 1 &&
        EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char *>(out.data()), &len,
                          reinterpret_cast<const unsigned char *>(plaintext.constData()), plaintext.size()) == 1) {
        totalLen = len;
        if (EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char *>(out.data()) + totalLen, &len) == 1) {
            totalLen += len;
            if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, SecureChannel::kTagSize,
                                    reinterpret_cast<unsigned char *>(out.data()) + totalLen) == 1) {
                ok = true;
                out.resize(totalLen + SecureChannel::kTagSize);
            }
        }
    }

    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

bool aesGcmDecrypt(const QByteArray &key, const unsigned char nonce[SecureChannel::kNonceSize], const QByteArray &sealed,
                   QByteArray &out)
{
    if (sealed.size() < SecureChannel::kTagSize) {
        return false;
    }

    const int cipherLength = sealed.size() - SecureChannel::kTagSize;
    out.resize(cipherLength);
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) {
        return false;
    }

    bool ok = false;
    int len = 0;
    const unsigned char *tag = reinterpret_cast<const unsigned char *>(sealed.constData()) + cipherLength;
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, SecureChannel::kNonceSize, nullptr) == 1 &&
        EVP_DecryptInit_ex(ctx, nullptr, nullptr, reinterpret_cast<const unsigned char *>(key.constData()), nonce) == 1 &&
        EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char *>(out.data()), &len,
                          reinterpret_cast<const unsigned char *>(sealed.constData()), cipherLength) == 1 &&
        len == cipherLength &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, SecureChannel::kTagSize, const_cast<unsigned char *>(tag)) == 1 &&
        EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char *>(out.data()) + len, &len) == 1) {
        ok = true;
    }

    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

} // namespace

SecureChannel::SecureChannel(QByteArray sendKey, QByteArray receiveKey)
    : m_sendKey(std::move(sendKey))
    , m_receiveKey(std::move(receiveKey))
{
    if (m_sendKey.size() != kKeySize || m_receiveKey.size() != kKeySize) {
        throw std::invalid_argument("SecureChannel keys must be 32 bytes");
    }
}

SecureChannel SecureChannel::controllerChannel(const QByteArray &controllerToHostKey, const QByteArray &hostToControllerKey)
{
    return SecureChannel(controllerToHostKey, hostToControllerKey);
}

SecureChannel SecureChannel::hostChannel(const QByteArray &controllerToHostKey, const QByteArray &hostToControllerKey)
{
    return SecureChannel(hostToControllerKey, controllerToHostKey);
}

void SecureChannel::buildNonce(quint64 counter, unsigned char nonce[kNonceSize])
{
    std::memset(nonce, 0, kNonceSize);
    for (int i = 0; i < 8; ++i) {
        nonce[kNonceSize - 1 - i] = static_cast<unsigned char>((counter >> (i * 8)) & 0xFF);
    }
}

bool SecureChannel::seal(const QByteArray &plaintext, QByteArray &out) const
{
    if (m_sendExhausted) {
        return false;
    }

    if (m_sendCounter == UINT64_MAX) {
        m_sendExhausted = true;
        return false;
    }

    const quint64 counter = m_sendCounter;
    unsigned char nonce[kNonceSize];
    buildNonce(counter, nonce);

    const bool ok = aesGcmEncrypt(m_sendKey, nonce, plaintext, out);
    if (ok) {
        m_sendCounter = counter + 1;
    }

    return ok;
}

bool SecureChannel::open(const QByteArray &sealedData, QByteArray &out) const
{
    if (m_receiveExhausted) {
        return false;
    }

    if (sealedData.size() < kTagSize) {
        return false;
    }

    if (m_receiveCounter == UINT64_MAX) {
        m_receiveExhausted = true;
        return false;
    }

    const quint64 counter = m_receiveCounter;
    unsigned char nonce[kNonceSize];
    buildNonce(counter, nonce);

    const bool ok = aesGcmDecrypt(m_receiveKey, nonce, sealedData, out);
    if (ok) {
        m_receiveCounter = counter + 1;
    }

    return ok;
}

} // namespace drishti
