#include "core/crypto/one_time_code.h"
#include "core/crypto/secure_channel.h"
#include "core/crypto/srp.h"
#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/guid.h"
#include "core/protocol/packets.h"
#include "core/protocol/rules.h"
#include "core/protocol/signaling.h"

#include <QTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <stdexcept>

using namespace drishti;

class CryptoProtocolTest : public QObject {
    Q_OBJECT

private slots:
    void oneTimeCodeHelpers()
    {
        const QString code = OneTimeCode::generate();
        QCOMPARE(code.size(), 9);
        QCOMPARE(code.at(4), QLatin1Char('-'));
        const QString normalized = OneTimeCode::normalize(code);
        QCOMPARE(normalized.size(), 8);
        QCOMPARE(OneTimeCode::format(normalized), code);
        QCOMPARE(OneTimeCode::normalize(QStringLiteral(" abcd-2345 ")), QStringLiteral("ABCD2345"));
        QCOMPARE(OneTimeCode::formatInput(QStringLiteral("abcd2345")), QStringLiteral("ABCD-2345"));
        QCOMPARE(OneTimeCode::formatInput(QStringLiteral("ab")), QStringLiteral("AB"));
    }

    void srpRoundTrip()
    {
        const QByteArray salt(16, '\x11');
        const SrpVerifier verifier = Srp::createVerifier(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"), salt);
        QVERIFY(verifier.isValid());
        QVERIFY(Srp::verifySecret(verifier, QStringLiteral("drishti"), QStringLiteral("ABCD-2345")));
        QVERIFY(!Srp::verifySecret(verifier, QStringLiteral("drishti"), QStringLiteral("WRONG-CODE")));

        SrpClientSession client(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"));
        SrpHostSession host(verifier);

        QVERIFY(client.computeProof(host.salt(), host.b()));
        QVERIFY(host.verifyClientProof(client.a(), client.clientEvidence()));
        QCOMPARE(host.sessionKey(), client.sessionKey());
        QVERIFY(client.verifyHostProof(host.hostEvidence()));

        // A second proof attempt on the same session must be rejected.
        QVERIFY(!client.computeProof(host.salt(), host.b()));
    }

    void srpWrongSecretFails()
    {
        const SrpVerifier verifier = Srp::createVerifier(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"));
        SrpClientSession client(QStringLiteral("drishti"), QStringLiteral("WRONG234"));
        SrpHostSession host(verifier);
        QVERIFY(client.computeProof(host.salt(), host.b()));
        QVERIFY(!host.verifyClientProof(client.a(), client.clientEvidence()));
    }

    void srpPbkdf2RoundTrip()
    {
        // Deterministic vector at the lower bound of the PBKDF2 iteration range.
        const QByteArray salt(16, '\x22');
        const SrpVerifier verifier = Srp::createVerifier(
            QStringLiteral("drishti"), QStringLiteral("ABCD-2345"), salt,
            QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1), 10000);
        QVERIFY(verifier.isValid());
        QVERIFY(verifier.isPbkdf2());
        QCOMPARE(verifier.kdf, QStringLiteral("pbkdf2-sha256-v1"));
        QCOMPARE(verifier.kdfIterations, 10000);
        QCOMPARE(verifier.verifier.toHex(),
                 QByteArray("00782ec4762d53a7598e660d18e78d1e6bf269d23558977a5b484a43a7444eb2"
                            "1d58aa8b585c3cb90dbc49822a0b6babbd8d9b370bc0d56c8b4347d70be985b5c9"
                            "6c772a3bd0f571dd891f5121de9bda391d5bfb5c8290bcad011ceb758477a976ca"
                            "57227d8f4bbda6fc50fae8db77157ea679feccd55ac8e7aead20c44c0cde1bd9"
                            "9f20ea885ee0170e6b003a4fd81a85c6917eb4563ba94856a892f7a5c5c53390a2"
                            "5d34e2434b414c2a8dc6d535a0dc5f04fd3872ec35ccea55cf038f413c34b3f4c"
                            "04896e04397ed6895b58294d48df7a3cf18b16539c492fe6db82c222a11d86683"
                            "71c84e2f973b8308bb46f5233eb21424c39ab1dd8b79f0c26e9be53a"));
        QVERIFY(Srp::verifySecret(verifier, QStringLiteral("drishti"), QStringLiteral("ABCD-2345")));
        QVERIFY(!Srp::verifySecret(verifier, QStringLiteral("drishti"), QStringLiteral("WRONG-CODE")));

        SrpClientSession client(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"));
        SrpHostSession host(verifier);
        QVERIFY(client.computeProof(host.salt(), host.b(), verifier.kdf, verifier.kdfIterations));
        QVERIFY(host.verifyClientProof(client.a(), client.clientEvidence()));
        QCOMPARE(host.sessionKey(), client.sessionKey());
        QVERIFY(client.verifyHostProof(host.hostEvidence()));

        // A legacy controller that ignores the challenge KDF must not authenticate.
        SrpClientSession legacyClient(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"));
        SrpHostSession legacyHost(verifier);
        QVERIFY(legacyClient.computeProof(legacyHost.salt(), legacyHost.b()));
        QVERIFY(!legacyHost.verifyClientProof(legacyClient.a(), legacyClient.clientEvidence()));

        // A zero iteration count selects the default when encoding a new verifier.
        const SrpVerifier defaults = Srp::createVerifier(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"),
                                                         salt, QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1));
        QCOMPARE(defaults.kdfIterations, Srp::kDefaultPbkdf2Iterations);
        QVERIFY(defaults.isValid());

        // Unsupported KDFs and out-of-range iteration counts are rejected.
        bool threw = false;
        try {
            Srp::createVerifier(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"), salt,
                                QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1), 999);
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        QVERIFY(threw);
        threw = false;
        try {
            Srp::createVerifier(QStringLiteral("drishti"), QStringLiteral("ABCD-2345"), salt,
                                QStringLiteral("scrypt-v1"));
        } catch (const std::invalid_argument &) {
            threw = true;
        }
        QVERIFY(threw);

        SrpVerifier invalid;
        invalid.salt = salt;
        invalid.verifier = verifier.verifier;
        invalid.kdf = QStringLiteral("scrypt-v1");
        QVERIFY(!invalid.isValid());
        invalid.kdf = QStringLiteral("pbkdf2-sha256-v1");
        invalid.kdfIterations = 5000;
        QVERIFY(!invalid.isValid());
        invalid.kdf = QStringLiteral("sha256-v1");
        invalid.kdfIterations = 10000;
        QVERIFY(!invalid.isValid());
    }

    void secureChannelRoundTrip()
    {
        const QByteArray c2h = QByteArray::fromHex("000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F");
        const QByteArray h2c = QByteArray::fromHex("1F1E1D1C1B1A191817161514131211100F0E0D0C0B0A09080706050403020100");
        auto controller = SecureChannel::controllerChannel(c2h, h2c);
        auto host = SecureChannel::hostChannel(c2h, h2c);

        QByteArray sealed;
        QVERIFY(controller.seal(QByteArrayLiteral("hello"), sealed));
        QByteArray opened;
        QVERIFY(host.open(sealed, opened));
        QCOMPARE(opened, QByteArrayLiteral("hello"));

        QVERIFY(host.seal(QByteArrayLiteral("world"), sealed));
        QVERIFY(controller.open(sealed, opened));
        QCOMPARE(opened, QByteArrayLiteral("world"));

        // A replay must fail because the counter has advanced.
        QVERIFY(!host.open(sealed, opened));
    }

    void secureChannelTamperFails()
    {
        const QByteArray key(32, '\x42');
        auto a = SecureChannel::controllerChannel(key, key);
        auto b = SecureChannel::hostChannel(key, key);
        QByteArray sealed;
        QVERIFY(a.seal(QByteArrayLiteral("payload"), sealed));
        sealed[0] = static_cast<char>(sealed[0] ^ 1);
        QByteArray opened;
        QVERIFY(!b.open(sealed, opened));
    }

    void guidWireLayout()
    {
        const QString guid = QStringLiteral("00112233-4455-6677-8899-aabbccddeeff");
        const QByteArray wire = guidToWireBytes(guid);
        QCOMPARE(wire.toHex(), QByteArrayLiteral("33221100554477668899aabbccddeeff"));
        QCOMPARE(guidFromWireBytes(wire), guid);
        QCOMPARE(guidKey(guid), QStringLiteral("00112233445566778899aabbccddeeff"));
    }

    void controlMessageRoundTrip()
    {
        ControlMessage msg;
        msg.type = ControlTypes::kSessionInfo;
        msg.hostName = QStringLiteral("Meera-PC");
        msg.platform = QStringLiteral("linux");
        msg.version = QStringLiteral("0.1.0");
        msg.viewOnly = true;
        msg.supportsClipboard = true;
        msg.supportsAudio = true;
        msg.audioCodec = QStringLiteral("adpcm");
        msg.protocolVersion = 1;
        DisplayInfo display;
        display.index = 0;
        display.name = QStringLiteral("DP-1");
        display.width = 1920;
        display.height = 1080;
        display.primary = true;
        msg.displays.append(display);

        const QByteArray json = msg.serialize();
        const QJsonObject obj = QJsonDocument::fromJson(json).object();
        QCOMPARE(obj.value(QStringLiteral("hostName")).toString(), QStringLiteral("Meera-PC"));
        QCOMPARE(obj.value(QStringLiteral("viewOnly")).toBool(), true);
        QCOMPARE(obj.value(QStringLiteral("displays")).toArray().size(), 1);
        QCOMPARE(obj.value(QStringLiteral("audioCodec")).toString(), QStringLiteral("adpcm"));

        const ControlMessage decoded = ControlMessage::deserialize(json);
        QCOMPARE(decoded.type, msg.type);
        QCOMPARE(decoded.hostName, msg.hostName);
        QCOMPARE(decoded.viewOnly, true);
        QCOMPARE(decoded.displays.size(), 1);
        QCOMPARE(decoded.displays.first().width, 1920);
        QCOMPARE(decoded.audioCodec, QStringLiteral("adpcm"));

        // A legacy session_info without audioCodec leaves the field empty.
        const ControlMessage legacy = ControlMessage::deserialize(QByteArrayLiteral(
            R"({"type":"session_info","hostName":"Old PC","supportsAudio":true})"));
        QVERIFY(legacy.supportsAudio);
        QVERIFY(legacy.audioCodec.isEmpty());
    }

    void videoPacketRoundTrip()
    {
        VideoFramePacket frame;
        frame.width = 1280;
        frame.height = 720;
        frame.x = 10;
        frame.y = 20;
        frame.frameId = 42;
        frame.timestampMs = 123456789;
        frame.data = QByteArrayLiteral("\xff\xd8\xff\xd9");

        const QByteArray plaintext = SessionPacketCodec::encode(frame);
        const SessionPacket packet = SessionPacket::decode(plaintext);
        QCOMPARE(packet.type, SessionPacket::Type::Video);
        QCOMPARE(packet.videoFrame.width, 1280);
        QCOMPARE(packet.videoFrame.height, 720);
        QCOMPARE(packet.videoFrame.frameId, 42);
        QCOMPARE(packet.videoFrame.data, frame.data);
    }

    void clipboardAndAudioPackets()
    {
        const auto textPacket = SessionPacket::decode(SessionPacketCodec::encodeClipboard(QStringLiteral("नमस्ते")));
        QCOMPARE(textPacket.type, SessionPacket::Type::ClipboardText);
        QCOMPARE(textPacket.clipboardText, QStringLiteral("नमस्ते"));

        const QByteArray png = QByteArray::fromHex("89504e470d0a1a0a0000");
        const auto imagePacket = SessionPacket::decode(SessionPacketCodec::encodeClipboardImage(png));
        QCOMPARE(imagePacket.type, SessionPacket::Type::ClipboardImage);
        QCOMPARE(imagePacket.clipboardImage, png);

        const QByteArray pcm(AudioRules::kChunkBytes, '\x01');
        const auto audioPacket = SessionPacket::decode(SessionPacketCodec::encodeAudio(pcm));
        QCOMPARE(audioPacket.type, SessionPacket::Type::Audio);
        QCOMPARE(audioPacket.audioData.size(), AudioRules::kChunkBytes);

        // Invalid audio chunks are rejected by both encode and decode.
        QVERIFY(SessionPacketCodec::encodeAudio(QByteArray(3, '\0')).isEmpty());
        QVERIFY(SessionPacketCodec::encodeAudio(QByteArray()).isEmpty());
        const QByteArray malformed = QByteArray(1, static_cast<char>(PacketKind::Audio)) + QByteArray(3, '\0');
        QCOMPARE(SessionPacket::decode(malformed).type, SessionPacket::Type::Invalid);
        const QByteArray oversized =
            QByteArray(1, static_cast<char>(PacketKind::Audio)) + QByteArray(AudioRules::kMaxChunkBytes + 4, '\0');
        QCOMPARE(SessionPacket::decode(oversized).type, SessionPacket::Type::Invalid);
    }

    void audioAdpcmCodecKnownVector()
    {
        const QByteArray pcm = QByteArray::fromHex(
            "000018fce8030cfed0070000b80bf401d007e803e803dc050000d00718fcc409");
        const QByteArray expectedAdpcm = QByteArray::fromHex("080000000000000018fc00007777e70e77777707");
        const QByteArray expectedDecoded =
            QByteArray::fromHex("000018fc0b0023fc290041fc680080fcf00008fd15022dfef2ffa40027fcf105");

        const QByteArray encoded = AudioAdpcmCodec::encodeChunk(pcm);
        QCOMPARE(encoded, expectedAdpcm);
        QVERIFY(AudioAdpcmCodec::isValidEncodedChunk(encoded));
        QByteArray decoded;
        QVERIFY(AudioAdpcmCodec::decodeChunk(encoded, decoded));
        QCOMPARE(decoded, expectedDecoded);
    }

    void audioAdpcmRoundTripAndValidation()
    {
        const double pi = std::acos(-1.0);
        QByteArray pcm(AudioRules::kChunkBytes, '\0');
        for (int frame = 0; frame < AudioRules::kChunkBytes / AudioRules::kFrameBytes; ++frame) {
            const auto left = static_cast<qint16>(std::lround(12000.0 * std::sin(2.0 * pi * frame / 50.0)));
            const auto right = static_cast<qint16>(std::lround(9000.0 * std::cos(2.0 * pi * frame / 80.0)));
            const int offset = frame * AudioRules::kFrameBytes;
            pcm[offset] = static_cast<char>(static_cast<quint16>(left) & 0xFF);
            pcm[offset + 1] = static_cast<char>((static_cast<quint16>(left) >> 8) & 0xFF);
            pcm[offset + 2] = static_cast<char>(static_cast<quint16>(right) & 0xFF);
            pcm[offset + 3] = static_cast<char>((static_cast<quint16>(right) >> 8) & 0xFF);
        }

        const QByteArray encoded = AudioAdpcmCodec::encodeChunk(pcm);
        QCOMPARE(encoded.size(), 972);
        const double ratio = double(pcm.size()) / double(encoded.size());
        QVERIFY(ratio >= 3.9 && ratio <= 4.1);
        QVERIFY(AudioAdpcmCodec::isValidEncodedChunk(encoded));

        QByteArray decoded;
        QVERIFY(AudioAdpcmCodec::decodeChunk(encoded, decoded));
        QCOMPARE(decoded.size(), pcm.size());
        long long totalError = 0;
        for (int i = 0; i < pcm.size(); i += 2) {
            const auto original = static_cast<qint16>(
                static_cast<quint8>(pcm.at(i)) | (static_cast<quint8>(pcm.at(i + 1)) << 8));
            const auto restored = static_cast<qint16>(
                static_cast<quint8>(decoded.at(i)) | (static_cast<quint8>(decoded.at(i + 1)) << 8));
            totalError += std::abs(int(original) - int(restored));
        }
        const double meanError = double(totalError) / double(pcm.size() / 2);
        QVERIFY(meanError >= 0.0 && meanError <= 500.0);

        // Packet round-trip via packet kind 7.
        const QByteArray packetBytes = SessionPacketCodec::encodeAudioAdpcm(encoded);
        QCOMPARE(static_cast<quint8>(packetBytes.at(0)), static_cast<quint8>(PacketKind::AudioAdpcm));
        const SessionPacket packet = SessionPacket::decode(packetBytes);
        QCOMPARE(packet.type, SessionPacket::Type::AudioAdpcm);
        QCOMPARE(packet.audioAdpcmData, encoded);

        // Invalid encoder inputs and malformed blocks are rejected.
        QVERIFY(AudioAdpcmCodec::encodeChunk(QByteArray()).isEmpty());
        QVERIFY(AudioAdpcmCodec::encodeChunk(QByteArray(3, '\0')).isEmpty());
        QVERIFY(AudioAdpcmCodec::encodeChunk(QByteArray(AudioRules::kMaxChunkBytes + 4, '\0')).isEmpty());
        QVERIFY(SessionPacketCodec::encodeAudioAdpcm(QByteArrayLiteral("\x01\x02\x03")).isEmpty());
        QVERIFY(!AudioAdpcmCodec::decodeChunk(QByteArray(), decoded));
        QVERIFY(!AudioAdpcmCodec::decodeChunk(QByteArray(AudioAdpcmCodec::kHeaderBytes, '\0'), decoded));
        QByteArray badStep = encoded;
        badStep[6] = 99;
        QVERIFY(!AudioAdpcmCodec::isValidEncodedChunk(badStep));
        QVERIFY(!AudioAdpcmCodec::decodeChunk(badStep, decoded));
        const QByteArray malformed =
            QByteArray(1, static_cast<char>(PacketKind::AudioAdpcm)) + QByteArrayLiteral("\x01\x02\x03");
        QCOMPARE(SessionPacket::decode(malformed).type, SessionPacket::Type::Invalid);
        QCOMPARE(SessionPacket::decode(QByteArray(1, static_cast<char>(PacketKind::AudioAdpcm)) + badStep).type,
                 SessionPacket::Type::Invalid);
    }

    void fileChunkPacketRoundTrip()
    {
        FileChunkPacket chunk;
        chunk.transferId = guidToWireBytes(QStringLiteral("00112233-4455-6677-8899-aabbccddeeff"));
        chunk.offset = 65536;
        chunk.data = QByteArray(1024, 'x');

        const auto packet = SessionPacket::decode(SessionPacketCodec::encode(chunk));
        QCOMPARE(packet.type, SessionPacket::Type::FileChunk);
        QCOMPARE(packet.fileChunk.offset, 65536);
        QCOMPARE(packet.fileChunk.data.size(), 1024);
        QCOMPARE(guidFromWireBytes(packet.fileChunk.transferId), QStringLiteral("00112233-4455-6677-8899-aabbccddeeff"));
    }

    void rules()
    {
        QVERIFY(ClipboardRules::isValidImage(QByteArray::fromHex("89504e470d0a1a0a00")));
        QVERIFY(!ClipboardRules::isValidImage(QByteArrayLiteral("not a png")));
        QVERIFY(AudioRules::isValidChunk(QByteArray(AudioRules::kChunkBytes, '\0')));
        QVERIFY(!AudioRules::isValidChunk(QByteArray(3, '\0')));

        QString message;
        QString error;
        QVERIFY(ChatRules::normalize(QStringLiteral("  hello\r\nworld  "), message, error));
        QCOMPARE(message, QStringLiteral("hello\nworld"));
        QVERIFY(!ChatRules::normalize(QStringLiteral("   "), message, error));
        QVERIFY(!ChatRules::normalize(QString(2001, QLatin1Char('a')), message, error));

        QCOMPARE(FileTransferRules::sanitizeFileName(QStringLiteral("../../etc/passwd")), QStringLiteral("passwd"));
        QCOMPARE(FileTransferRules::sanitizeFileName(QStringLiteral("a<b>.txt")), QStringLiteral("a_b_.txt"));
        QCOMPARE(FileTransferRules::sanitizeFileName(QStringLiteral("..")), QString());
    }

    void signalMessageRoundTrip()
    {
        SignalMessage msg;
        msg.type = SignalTypes::kRegister;
        msg.deviceId = QStringLiteral("123456789");
        msg.name = QStringLiteral("Aarav-Laptop");
        msg.platform = QStringLiteral("linux");
        msg.supportsP2P = true;

        const auto decoded = SignalMessage::deserialize(msg.serialize());
        QCOMPARE(decoded.type, msg.type);
        QCOMPARE(decoded.deviceId, msg.deviceId);
        QCOMPARE(decoded.name, msg.name);
        QCOMPARE(decoded.supportsP2P, true);
    }
};

QTEST_MAIN(CryptoProtocolTest)
#include "tst_crypto_protocol.moc"
