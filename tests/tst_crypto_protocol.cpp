#include "core/crypto/one_time_code.h"
#include "core/crypto/secure_channel.h"
#include "core/crypto/srp.h"
#include "core/protocol/guid.h"
#include "core/protocol/packets.h"
#include "core/protocol/rules.h"
#include "core/protocol/signaling.h"

#include <QTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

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
        msg.supportsAudio = false;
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

        const ControlMessage decoded = ControlMessage::deserialize(json);
        QCOMPARE(decoded.type, msg.type);
        QCOMPARE(decoded.hostName, msg.hostName);
        QCOMPARE(decoded.viewOnly, true);
        QCOMPARE(decoded.displays.size(), 1);
        QCOMPARE(decoded.displays.first().width, 1920);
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
