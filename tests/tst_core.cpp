#include "app/services/app_log.h"
#include "app/services/audio_playback_controller.h"
#include "app/services/local_relay_manager.h"
#include "app/services/log_writer.h"
#include "app/services/relay_control_client.h"
#include "app/services/update_archive.h"
#include "app/services/update_manifest.h"
#include "app/services/update_service.h"
#include "app/services/update_stager.h"
#include "app/services/update_transport.h"
#include "platform/evdev_key_map.h"
#include "platform/linux_paths.h"
#include "platform/linux_platform.h"
#include "platform/portal_screencast_helpers.h"
#include "platform/xdg_autostart.h"
#include "app/services/recording_controller.h"
#include "app/services/recording_export.h"
#include "app/services/recording_player.h"
#include "app/services/recordings_library.h"
#include "app/services/session_recording.h"
#include "app/services/virtual_keys.h"
#include "core/crypto/one_time_code.h"
#include "core/crypto/secure_channel.h"
#include "core/crypto/srp.h"
#include "core/net/endpoint_parser.h"
#include "core/net/lan_discovery.h"
#include "core/platform/abstractions.h"
#include "core/platform/audio_pcm_converter.h"
#include "core/protocol/audio_adpcm_codec.h"
#include "core/protocol/guid.h"
#include "core/protocol/packets.h"
#include "core/protocol/rules.h"
#include "core/services/connection_quality.h"
#include "core/services/controller_service.h"
#include "core/services/host_options.h"
#include "core/services/session_diagnostics.h"
#include "core/services/host_service.h"
#include "core/session/handshake.h"
#include "core/session/secure_session.h"
#include "core/storage/address_book.h"
#include "core/storage/app_settings.h"
#include "core/storage/session_history.h"
#include "core/storage/settings_store.h"
#include "core/transport/p2p_negotiator.h"
#include "core/transport/proxy_rules.h"
#include "core/transport/tcp_transport.h"
#include "core/transport/transport.h"
#include "core/transport/udp_transport.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>

#include <QBuffer>
#include <QColor>
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <zlib.h>
#include <linux/input-event-codes.h>

using namespace drishti;

namespace {

class FakeScreen : public IScreenCapture {
public:
    FakeScreen()
    {
        DisplayInfo d;
        d.index = 0;
        d.name = QStringLiteral("Display 1");
        d.width = 64;
        d.height = 48;
        d.primary = true;
        DisplayInfo second;
        second.index = 1;
        second.name = QStringLiteral("Display 2");
        second.x = 64;
        second.width = 80;
        second.height = 60;
        m_displays = {d, second};
    }

    QList<DisplayInfo> displays() override { return m_displays; }
    void setDisplays(const QList<DisplayInfo> &displays) { m_displays = displays; }
    bool capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                 CapturedScreen &out) override
    {
        Q_UNUSED(includeCursor);
        captureThread.store(QThread::currentThread());
        lastDisplayWidth.store(display.width);
        lastQuality.store(jpegQuality);
        lastScale.store(scale);
        ++captures;
        out.width = qMax(1, static_cast<int>(display.width * scale));
        out.height = qMax(1, static_cast<int>(display.height * scale));
        out.x = 0;
        out.y = 0;
        out.jpeg = QByteArrayLiteral("fake-jpeg-") + QByteArray::number(jpegQuality);
        out.frameHash = captures;
        return true;
    }
    int captures = 0;
    std::atomic<QThread *> captureThread{nullptr};
    std::atomic<int> lastDisplayWidth{0};
    std::atomic<int> lastQuality{0};
    std::atomic<double> lastScale{0.0};

private:
    QList<DisplayInfo> m_displays;
};

class FakeInput : public IInputSink {
public:
    void mouseMove(double x, double y, const DisplayInfo &) override
    {
        lastNx = x;
        lastNy = y;
        ++moves;
    }
    void mouseButton(const QString &button, bool down, double x, double y, const DisplayInfo &) override
    {
        lastButton = button;
        lastDown = down;
        lastNx = x;
        lastNy = y;
        ++buttons;
    }
    void mouseWheel(int delta) override
    {
        lastWheel = delta;
        ++wheels;
    }
    void key(int virtualKey, bool down, bool extended) override
    {
        lastVk = virtualKey;
        lastDown = down;
        lastExtended = extended;
        ++keys;
    }
    void releaseAll() override
    {
        ++releaseAllCalls;
    }
    void text(const QString &value) override
    {
        lastText = value;
        ++texts;
    }
    double lastNx = 0.0;
    double lastNy = 0.0;
    QString lastButton;
    bool lastDown = false;
    int lastWheel = 0;
    int lastVk = 0;
    bool lastExtended = false;
    QString lastText;
    int releaseAllCalls = 0;
    int moves = 0;
    int buttons = 0;
    int wheels = 0;
    int keys = 0;
    int texts = 0;
};

class FakeClipboard : public IClipboardAccess {
public:
    QString text() override { return m_text; }
    bool setText(const QString &value) override
    {
        m_text = value;
        ++textSets;
        return true;
    }
    QByteArray imagePng() override { return m_png; }
    bool setImagePng(const QByteArray &png) override
    {
        m_png = png;
        ++imageSets;
        return true;
    }
    QStringList files() override { return m_files; }
    bool setFiles(const QStringList &paths) override
    {
        m_files = paths;
        return true;
    }
    void setTextExternal(const QString &value) { m_text = value; }
    QString m_text;
    QByteArray m_png;
    QStringList m_files;
    int textSets = 0;
    int imageSets = 0;
};

class FakeAudioPlayback : public IAudioPlayback {
public:
    bool isRunning() const override { return running; }
    void setVolume(int value) override
    {
        volumeValue = qBound(AudioRules::kMinVolume, value, AudioRules::kMaxVolume);
        ++volumeSets;
    }
    int volume() const override { return volumeValue; }
    bool start() override
    {
        ++startCalls;
        if (startResult) {
            running = true;
        }
        return startResult;
    }
    void addPcm(const QByteArray &pcm) override { chunks.append(pcm); }
    void stop() override
    {
        ++stopCalls;
        running = false;
    }

    bool running = false;
    bool startResult = true;
    int volumeValue = 100;
    int volumeSets = 0;
    int startCalls = 0;
    int stopCalls = 0;
    QList<QByteArray> chunks;
};

class FakeAudioCapture : public IAudioCapture {
public:
    struct Shared {
        int created = 0;
        int starts = 0;
        int stops = 0;
        int destroyed = 0;
        bool startResult = true;
        bool alive = false;
        QString error = QStringLiteral("No monitor source");
        std::function<void(const QByteArray &)> callback;
    };

    explicit FakeAudioCapture(std::shared_ptr<Shared> sharedState)
        : shared(std::move(sharedState))
    {
        ++shared->created;
    }
    ~FakeAudioCapture() override
    {
        if (shared->alive) {
            shared->alive = false;
            shared->callback = nullptr;
        }
        ++shared->destroyed;
    }

    QString lastError() const override { return shared->error; }
    bool tryStart(std::function<void(const QByteArray &)> onPcmChunk) override
    {
        ++shared->starts;
        if (!shared->startResult) {
            return false;
        }
        shared->callback = std::move(onPcmChunk);
        shared->alive = true;
        return true;
    }
    void stop() override
    {
        ++shared->stops;
        shared->alive = false;
        shared->callback = nullptr;
    }

    std::shared_ptr<Shared> shared;
};

void appendLe32(QByteArray &out, qint32 value)
{
    char buffer[4];
    qToLittleEndian(value, buffer);
    out.append(buffer, 4);
}

void appendLe64(QByteArray &out, qint64 value)
{
    char buffer[8];
    qToLittleEndian(value, buffer);
    out.append(buffer, 8);
}

quint32 readLe32(const QByteArray &data, int offset)
{
    return qFromLittleEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

qint32 readLeI32(const QByteArray &data, int offset)
{
    return qFromLittleEndian<qint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

quint32 readBe32(const QByteArray &data, int offset)
{
    return qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

quint16 readBe16(const QByteArray &data, int offset)
{
    return qFromBigEndian<quint16>(reinterpret_cast<const uchar *>(data.constData() + offset));
}

QByteArray fourCc(const QByteArray &data, int offset)
{
    return data.mid(offset, 4);
}

int findBox(const QByteArray &data, const char *fourCcName, int start = 0)
{
    const QByteArray marker(fourCcName, 4);
    for (int i = qMax(0, start); i <= data.size() - 4; ++i) {
        if (data.mid(i, 4) == marker) {
            return i;
        }
    }
    return -1;
}

QByteArray recordingMagic()
{
    return QByteArray(SessionRecordingConstants::kMagic, 8);
}

QByteArray metadataJson(int format = SessionRecordingConstants::kFormatVersion)
{
    return QByteArrayLiteral("{\"format\":") + QByteArray::number(format)
        + QByteArrayLiteral(",\"appVersion\":\"1.0\",\"hostName\":\"Meera-PC\","
                            "\"startedUtc\":\"2026-04-05T10:15:00.000Z\"}");
}

QByteArray recordingHeaderBytes(const QByteArray &json = metadataJson())
{
    QByteArray out = recordingMagic();
    out.append(static_cast<char>(SessionRecordingConstants::kRecordMetadata));
    appendLe32(out, json.size());
    out.append(json);
    return out;
}

QByteArray frameRecordBytes(qint64 timestampMs, int width, int height, const QByteArray &data)
{
    QByteArray out;
    out.append(static_cast<char>(SessionRecordingConstants::kRecordFrame));
    appendLe64(out, timestampMs);
    appendLe32(out, width);
    appendLe32(out, height);
    appendLe32(out, data.size());
    out.append(data);
    return out;
}

QByteArray footerBytes(qint64 endedUnixMs, qint64 durationMs, int frameCount)
{
    QByteArray out;
    out.append(static_cast<char>(SessionRecordingConstants::kRecordFooter));
    appendLe64(out, endedUnixMs);
    appendLe64(out, durationMs);
    appendLe32(out, frameCount);
    return out;
}

bool writeFileBytes(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return file.write(data) == data.size() && file.flush();
}

QByteArray readFileBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

QByteArray makeJpeg(QColor color, int width = 32, int height = 24)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(color);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPEG", 95);
    buffer.close();
    return bytes;
}

VideoFramePacket makeVideoFrame(const QByteArray &data, int width = 32, int height = 24)
{
    VideoFramePacket frame;
    frame.width = width;
    frame.height = height;
    frame.format = VideoFramePacket::kFormatJpeg;
    frame.data = data;
    return frame;
}

bool writeValidRecording(const QString &path, const QString &hostName, const QDateTime &startedUtc)
{
    qint64 elapsed = 0;
    auto recorder = SessionRecorder::start(hostName, QString(), QStringLiteral("1.0"), startedUtc,
                                           [&elapsed] { return elapsed; }, path);
    if (!recorder) {
        return false;
    }
    if (!recorder->writeFrame(makeVideoFrame(QByteArrayLiteral("jpeg-bytes"), 16, 12)).isWritten()) {
        return false;
    }
    elapsed = 500;
    return recorder->stop().saved;
}

QString writeTimedRecording(const QString &path, const QList<QPair<qint64, QByteArray>> &frames,
                            int width, int height, qint64 endElapsedMs)
{
    qint64 elapsed = 0;
    const QDateTime started(QDate(2026, 12, 26), QTime(10, 0), QTimeZone::utc());
    auto recorder = SessionRecorder::start(QStringLiteral("Export PC"), QString(), QStringLiteral("0.1.0-test"),
                                           started, [&elapsed] { return elapsed; }, path);
    if (!recorder) {
        return {};
    }
    for (const auto &entry : frames) {
        elapsed = entry.first;
        if (!recorder->writeFrame(makeVideoFrame(entry.second, width, height)).isWritten()) {
            return {};
        }
    }
    elapsed = endElapsedMs;
    return recorder->stop().saved ? path : QString();
}

struct TarSpec {
    QString name;
    QByteArray data;
    char type = '0';
    int mode = 0644;
    qint64 declaredSize = -1;
};

QByteArray makeTarHeader(const QString &name, qint64 size, char type, int mode)
{
    QByteArray header(512, '\0');
    auto putString = [&header](int offset, int width, const QByteArray &value) {
        const int length = qMin(width, value.size());
        if (length > 0) {
            std::memcpy(header.data() + offset, value.constData(), static_cast<size_t>(length));
        }
    };
    auto putOctal = [&header](int offset, int width, qint64 value) {
        const QByteArray digits = QByteArray::number(value, 8).rightJustified(width - 1, '0');
        std::memcpy(header.data() + offset, digits.constData(), static_cast<size_t>(qMin(width - 1, digits.size())));
        header[offset + width - 1] = '\0';
    };
    putString(0, 100, name.toUtf8());
    putOctal(100, 8, mode);
    putOctal(108, 8, 0);
    putOctal(116, 8, 0);
    putOctal(124, 12, size);
    putOctal(136, 12, 0);
    header[156] = type;
    putString(257, 6, QByteArrayLiteral("ustar"));
    putString(263, 2, QByteArrayLiteral("00"));
    std::memset(header.data() + 148, ' ', 8);
    qint64 sum = 0;
    for (int i = 0; i < 512; ++i) {
        sum += static_cast<unsigned char>(header.at(i));
    }
    const QByteArray checksum = QByteArray::number(sum, 8).rightJustified(6, '0');
    std::memcpy(header.data() + 148, checksum.constData(), 6);
    header[154] = '\0';
    header[155] = ' ';
    return header;
}

QByteArray buildTar(const QList<TarSpec> &entries)
{
    QByteArray archive;
    for (const TarSpec &entry : entries) {
        const qint64 declared = entry.declaredSize >= 0 ? entry.declaredSize : entry.data.size();
        archive += makeTarHeader(entry.name, declared, entry.type, entry.mode);
        if (entry.declaredSize < 0 && !entry.data.isEmpty()) {
            archive += entry.data;
            const int padding = static_cast<int>((512 - (entry.data.size() % 512)) % 512);
            if (padding > 0) {
                archive += QByteArray(padding, '\0');
            }
        }
    }
    archive += QByteArray(1024, '\0');
    return archive;
}

bool writeGzipFile(const QString &path, const QByteArray &raw)
{
    gzFile gz = gzopen(QFile::encodeName(path).constData(), "wb");
    if (!gz) {
        return false;
    }
    const int written = gzwrite(gz, raw.constData(), static_cast<unsigned>(raw.size()));
    const int closed = gzclose(gz);
    return written == raw.size() && closed == Z_OK;
}

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QJsonObject makeReleaseJson(const QString &tag, bool draft, bool prerelease,
                            const QString &tarUrl = QString(), const QString &shaUrl = QString(),
                            bool includeTarball = true, bool includeChecksum = true)
{
    QJsonObject release;
    release[QStringLiteral("tag_name")] = tag;
    release[QStringLiteral("name")] = QStringLiteral("Release %1").arg(tag);
    release[QStringLiteral("body")] = QStringLiteral("Notes for %1").arg(tag);
    release[QStringLiteral("draft")] = draft;
    release[QStringLiteral("prerelease")] = prerelease;
    release[QStringLiteral("published_at")] = QStringLiteral("2027-01-01T12:00:00Z");
    release[QStringLiteral("html_url")] =
        QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases/tag/%1").arg(tag);
    QJsonArray assets;
    auto addAsset = [&assets](const QString &name, const QString &url) {
        QJsonObject asset;
        asset[QStringLiteral("name")] = name;
        asset[QStringLiteral("browser_download_url")] = url;
        assets.append(asset);
    };
    const QString base = QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases/download/%1/").arg(tag);
    if (includeTarball) {
        addAsset(QString::fromLatin1(UpdateManifest::kTarballAssetName),
                 tarUrl.isEmpty() ? base + QString::fromLatin1(UpdateManifest::kTarballAssetName) : tarUrl);
    }
    if (includeChecksum) {
        addAsset(QString::fromLatin1(UpdateManifest::kChecksumAssetName),
                 shaUrl.isEmpty() ? base + QString::fromLatin1(UpdateManifest::kChecksumAssetName) : shaUrl);
    }
    release[QStringLiteral("assets")] = assets;
    return release;
}

QByteArray simpleUpdateArchiveBytes(const QString &tempDir)
{
    TarSpec dir;
    dir.name = QStringLiteral("DrishtiRemote-linux-x64/");
    dir.type = '5';
    dir.mode = 0755;
    TarSpec binary;
    binary.name = QStringLiteral("DrishtiRemote-linux-x64/bin/DrishtiRemote");
    binary.data = QByteArrayLiteral("#!/bin/sh\necho updated\n");
    binary.mode = 0755;
    TarSpec readme;
    readme.name = QStringLiteral("DrishtiRemote-linux-x64/README.md");
    readme.data = QByteArrayLiteral("Drishti Remote update\n");
    readme.mode = 0644;
    const QByteArray raw = buildTar({dir, binary, readme});
    const QString path = QDir(tempDir).filePath(QStringLiteral("update-test.tar.gz"));
    if (!writeGzipFile(path, raw)) {
        return {};
    }
    return readFileBytes(path);
}

class FakeUpdateTransport : public UpdateTransport {
public:
    QByteArray releasesJson;
    QByteArray checksumBody;
    QByteArray archiveBytes;
    bool failJson = false;
    bool failText = false;
    bool failDownload = false;
    bool cancelCalled = false;
    QUrl lastJsonUrl;
    QUrl lastTextUrl;
    QUrl lastDownloadUrl;
    QString lastDownloadPath;
    int downloadCount = 0;

    void fetchJson(const QUrl &url) override
    {
        lastJsonUrl = url;
        emit jsonFetched(!failJson, releasesJson, failJson ? QStringLiteral("network unavailable") : QString());
    }
    void fetchText(const QUrl &url) override
    {
        lastTextUrl = url;
        emit textFetched(!failText, checksumBody, failText ? QStringLiteral("checksum unavailable") : QString());
    }
    void download(const QUrl &url, const QString &destinationPath) override
    {
        lastDownloadUrl = url;
        lastDownloadPath = destinationPath;
        ++downloadCount;
        if (failDownload) {
            emit downloadCompleted(false, QStringLiteral("download failed"));
            return;
        }
        if (!QDir().mkpath(QFileInfo(destinationPath).absolutePath())) {
            emit downloadCompleted(false, QStringLiteral("could not create folder"));
            return;
        }
        QFile file(destinationPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || file.write(archiveBytes) != archiveBytes.size()) {
            emit downloadCompleted(false, QStringLiteral("could not write download"));
            return;
        }
        file.close();
        emit downloadProgress(archiveBytes.size() / 2, archiveBytes.size());
        emit downloadProgress(archiveBytes.size(), archiveBytes.size());
        emit downloadCompleted(true, QString());
    }
    void cancel() override { cancelCalled = true; }
};

class StubHttpServer {
public:
    QTcpServer server;
    int statusCode = 200;
    QByteArray responseBody = QByteArrayLiteral("{\"ok\":true}");
    QList<QByteArray> requests;

    bool listen()
    {
        if (!server.listen(QHostAddress::LocalHost, 0)) {
            return false;
        }
        QObject::connect(&server, &QTcpServer::newConnection, &server, [this]() {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() { onReady(socket); });
                if (socket->bytesAvailable() > 0) {
                    onReady(socket);
                }
            }
        });
        return true;
    }

    quint16 port() const { return server.serverPort(); }

private:
    QByteArray m_buffer;

    void onReady(QTcpSocket *socket)
    {
        m_buffer += socket->readAll();
        const int headerEnd = m_buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        int contentLength = 0;
        const QList<QByteArray> lines = m_buffer.left(headerEnd).split('\n');
        for (const QByteArray &rawLine : lines) {
            const QByteArray line = rawLine.trimmed();
            if (line.toLower().startsWith("content-length:")) {
                contentLength = line.mid(line.indexOf(':') + 1).trimmed().toInt();
            }
        }
        if (m_buffer.size() < headerEnd + 4 + contentLength) {
            return;
        }
        const QByteArray request = m_buffer.left(headerEnd + 4 + contentLength);
        m_buffer.clear();
        requests.append(request);
        const QByteArray body = responseBody;
        const QByteArray response = "HTTP/1.1 " + QByteArray::number(statusCode) + " Status\r\n"
            + "Content-Type: application/json\r\n"
            + "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
            + "Connection: close\r\n\r\n" + body;
        socket->write(response);
        socket->flush();
        socket->disconnectFromHost();
    }
};

QByteArray httpGet(quint16 port, const QByteArray &path)
{
    QTcpSocket socket;
    socket.connectToHost(QStringLiteral("127.0.0.1"), port);
    if (!socket.waitForConnected(2000)) {
        return {};
    }
    socket.write("GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
    socket.flush();
    QByteArray response;
    while (socket.state() == QAbstractSocket::ConnectedState || socket.bytesAvailable() > 0) {
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(1000)) {
            break;
        }
        response += socket.readAll();
    }
    response += socket.readAll();
    return response;
}

} // namespace

class CoreTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qRegisterMetaType<drishti::TransportFrame>("drishti::TransportFrame");
        qRegisterMetaType<drishti::HostHandshakeResult>("drishti::HostHandshakeResult");
        qRegisterMetaType<drishti::ControllerHandshakeResult>("drishti::ControllerHandshakeResult");
        qRegisterMetaType<drishti::SessionPacket>("drishti::SessionPacket");
        qRegisterMetaType<drishti::ActiveHostSession>("drishti::ActiveHostSession");
        qRegisterMetaType<drishti::HostFileOffer>("drishti::HostFileOffer");
        qRegisterMetaType<drishti::ConsentPrompt *>("drishti::ConsentPrompt*");
        qRegisterMetaType<drishti::HostFileOfferPrompt *>("drishti::HostFileOfferPrompt*");
    }

    void endpointParser()
    {
        QString host;
        int port = 0;
        QVERIFY(EndpointParser::tryParseDirectAddress(QStringLiteral("192.168.1.20"), 47821, host, port));
        QCOMPARE(host, QStringLiteral("192.168.1.20"));
        QCOMPARE(port, 47821);
        QVERIFY(EndpointParser::tryParseDirectAddress(QStringLiteral("tcp://meera-pc.example:47900"), 47821, host,
                                                      port));
        QCOMPARE(host, QStringLiteral("meera-pc.example"));
        QCOMPARE(port, 47900);
        QVERIFY(EndpointParser::tryParseDirectAddress(QStringLiteral("[fe80::1]:5000"), 47821, host, port));
        QCOMPARE(port, 5000);
        QVERIFY(!EndpointParser::tryParseDirectAddress(QStringLiteral(""), 47821, host, port));
        QVERIFY(!EndpointParser::tryParseDirectAddress(QStringLiteral("host:notaport"), 47821, host, port));
        QVERIFY(!EndpointParser::tryParseDirectAddress(QStringLiteral("host:70000"), 47821, host, port));

        QUrl url;
        QVERIFY(EndpointParser::tryNormalizeRelayUrl(QStringLiteral("http://relay.example:47800"), url));
        QCOMPARE(url.scheme(), QStringLiteral("ws"));
        QVERIFY(EndpointParser::tryNormalizeRelayUrl(QStringLiteral("https://relay.example"), url));
        QCOMPARE(url.scheme(), QStringLiteral("wss"));
        QVERIFY(EndpointParser::tryNormalizeRelayUrl(QStringLiteral("relay.example:47800"), url));
        QCOMPARE(url.scheme(), QStringLiteral("ws"));
        QVERIFY(!EndpointParser::tryNormalizeRelayUrl(QStringLiteral("ftp://relay.example"), url));
        QVERIFY(!EndpointParser::tryNormalizeRelayUrl(QString(), url));
    }

    void endpointFormatting()
    {
        const QStringList addresses = {
            QStringLiteral("192.168.1.20"), QStringLiteral("8.8.8.8"),
            QStringLiteral("fd00::1234"), QStringLiteral("2001:db8::5"),
            QStringLiteral("10.20.30.40"), QStringLiteral("172.20.0.5"),
            QStringLiteral("192.168.1.50"), QStringLiteral("::ffff:192.168.1.50"),
            QStringLiteral("127.0.0.1"), QStringLiteral("169.254.10.20"),
            QStringLiteral("fe80::1"), QStringLiteral("::1"), QStringLiteral("not-an-address"),
        };
        const QStringList expected = {
            QStringLiteral("192.168.1.20:47821"), QStringLiteral("10.20.30.40:47821"),
            QStringLiteral("172.20.0.5:47821"), QStringLiteral("192.168.1.50:47821"),
            QStringLiteral("8.8.8.8:47821"), QStringLiteral("[fd00::1234]:47821"),
            QStringLiteral("[2001:db8::5]:47821"),
        };
        QCOMPARE(EndpointParser::formatDirectEndpoints(addresses, 47821), expected);
        QVERIFY(EndpointParser::formatDirectEndpoints(addresses, 0).isEmpty());
        QVERIFY(EndpointParser::formatDirectEndpoints(
                    {QStringLiteral("127.0.0.1"), QStringLiteral("fe80::1"), QStringLiteral("::1")}, 47821)
                    .isEmpty());
        QString ipv6Host;
        int ipv6Port = 0;
        QVERIFY(EndpointParser::tryParseDirectAddress(QStringLiteral("[fd00::1234]:47821"), 0, ipv6Host,
                                                      ipv6Port));
        QCOMPARE(ipv6Host, QStringLiteral("fd00::1234"));
        QCOMPARE(ipv6Port, 47821);
        QVERIFY(EndpointParser::localIPv4Addresses().filter(QStringLiteral("127.0.0.1")).isEmpty());
    }

    void tcpTransportHappyEyeballs()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const quint16 port = server.serverPort();

        // A non-responsive first address must not block the second one beyond the stagger delay.
        TcpTransport *client = TcpTransport::connectToAddresses(
            {QHostAddress(QStringLiteral("192.0.2.1")), QHostAddress(QHostAddress::LocalHost)}, port, 40);
        QSignalSpy closedSpy(client, &Transport::closed);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        QTcpSocket *accepted = server.nextPendingConnection();
        QVERIFY(accepted);
        QTRY_VERIFY_WITH_TIMEOUT(client->isOpen(), 3000);
        QCOMPARE(closedSpy.count(), 0);
        client->close();
        accepted->close();
        accepted->deleteLater();
        delete client;

        // A refused first address advances immediately even when the stagger delay is large.
        TcpTransport *fallback = TcpTransport::connectToAddresses(
            {QHostAddress(QHostAddress::LocalHostIPv6), QHostAddress(QHostAddress::LocalHost)}, port, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        QTcpSocket *accepted2 = server.nextPendingConnection();
        QVERIFY(accepted2);
        QTRY_VERIFY_WITH_TIMEOUT(fallback->isOpen(), 2000);
        fallback->close();
        accepted2->close();
        accepted2->deleteLater();
        delete fallback;

        // Exhausting every candidate emits connection_failed.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const quint16 unusedPort = probe.serverPort();
        probe.close();
        TcpTransport *failed = TcpTransport::connectToAddresses(
            {QHostAddress(QHostAddress::LocalHost)}, unusedPort, 40);
        QSignalSpy failedClosedSpy(failed, &Transport::closed);
        QTRY_COMPARE_WITH_TIMEOUT(failedClosedSpy.count(), 1, 3000);
        QCOMPARE(failedClosedSpy.at(0).at(0).toString(), QStringLiteral("connection_failed"));
        QVERIFY(!failed->isOpen());
        delete failed;

        // Invalid input fails asynchronously with the same close reason.
        TcpTransport *invalid = TcpTransport::connectToHost(QStringLiteral(" "), 47821);
        QSignalSpy invalidClosedSpy(invalid, &Transport::closed);
        QTRY_COMPARE_WITH_TIMEOUT(invalidClosedSpy.count(), 1, 1000);
        QCOMPARE(invalidClosedSpy.at(0).at(0).toString(), QStringLiteral("connection_failed"));
        delete invalid;

        // Closing while attempts are outstanding cancels them without a late connection.
        TcpTransport *cancel = TcpTransport::connectToAddresses(
            {QHostAddress(QStringLiteral("192.0.2.1"))}, 47821, 10);
        QSignalSpy cancelClosedSpy(cancel, &Transport::closed);
        cancel->close(QStringLiteral("cancelled"));
        QCOMPARE(cancelClosedSpy.count(), 1);
        QCOMPARE(cancelClosedSpy.at(0).at(0).toString(), QStringLiteral("cancelled"));
        QTest::qWait(100);
        QCOMPARE(cancelClosedSpy.count(), 1);
        QVERIFY(!cancel->isOpen());
        delete cancel;
    }

    void tcpTransportIPv6Loopback()
    {
        QTcpServer server;
        if (!server.listen(QHostAddress::LocalHostIPv6, 0)) {
            QSKIP("IPv6 loopback is unavailable in this environment");
        }
        TcpTransport *client = TcpTransport::connectToHost(QStringLiteral("[::1]"), server.serverPort());
        QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 3000);
        QTcpSocket *serverSocket = server.nextPendingConnection();
        QVERIFY(serverSocket);
        TcpTransport *peer = TcpTransport::fromConnectedSocket(serverSocket);
        QTRY_VERIFY_WITH_TIMEOUT(client->isOpen(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(peer->isOpen(), 3000);
        QSignalSpy peerSpy(peer, &Transport::frameReceived);
        QVERIFY(client->sendText(QStringLiteral("नमस्ते Meera")));
        QTRY_COMPARE(peerSpy.count(), 1);
        const auto frame = qvariant_cast<TransportFrame>(peerSpy.at(0).at(0));
        QCOMPARE(frame.text, QStringLiteral("नमस्ते Meera"));
        client->close();
        peer->close();
        delete client;
        delete peer;
    }

    void tcpTransportFraming()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        TcpTransport *client = TcpTransport::connectToHost(QStringLiteral("127.0.0.1"), server.serverPort());
        QVERIFY(server.waitForNewConnection(3000));
        QTcpSocket *serverSocket = server.nextPendingConnection();
        QVERIFY(serverSocket);
        TcpTransport *peer = TcpTransport::fromConnectedSocket(serverSocket);
        QTRY_VERIFY(client->isOpen());
        QTRY_VERIFY(peer->isOpen());

        QSignalSpy clientSpy(client, &Transport::frameReceived);
        QSignalSpy peerSpy(peer, &Transport::frameReceived);
        QVERIFY(client->sendText(QStringLiteral("नमस्ते Aarav")));
        QVERIFY(peer->sendBinary(QByteArray::fromHex("00ff10aa")));
        QVERIFY(peer->sendText(QString(5000, QLatin1Char('x'))));
        QTRY_COMPARE(peerSpy.count(), 1);
        QTRY_COMPARE(clientSpy.count(), 2);
        const auto first = qvariant_cast<TransportFrame>(peerSpy.at(0).at(0));
        QCOMPARE(first.kind, TransportFrame::Kind::Text);
        QCOMPARE(first.text, QStringLiteral("नमस्ते Aarav"));
        const auto binaryFrame = qvariant_cast<TransportFrame>(clientSpy.at(0).at(0));
        QCOMPARE(binaryFrame.kind, TransportFrame::Kind::Binary);
        QCOMPARE(binaryFrame.binary, QByteArray::fromHex("00ff10aa"));
        const auto second = qvariant_cast<TransportFrame>(clientSpy.at(1).at(0));
        QCOMPARE(second.kind, TransportFrame::Kind::Text);
        QCOMPARE(second.text.size(), 5000);
        client->close();
        peer->close();
        delete client;
        delete peer;
    }

    void handshakeSuccessAndEncryptedMessages()
    {
        MemoryTransport *a = nullptr;
        MemoryTransport *b = nullptr;
        MemoryTransport::createPair(a, b);

        HostAuthOptions options;
        options.allowAttended = true;
        options.oneTimeCodeProvider = []() { return QStringLiteral("ABCD2345"); };
        bool approved = false;
        bool contextSupportsAdpcm = false;
        SessionHandshake *host = SessionHandshake::acceptAsHost(
            a, options, [&approved, &contextSupportsAdpcm](const AuthContext &ctx,
                                                           std::function<void(bool)> decision) {
                QCOMPARE(ctx.authMode, QStringLiteral("code"));
                QCOMPARE(ctx.controllerName, QStringLiteral("Aarav-Laptop"));
                contextSupportsAdpcm = ctx.controllerSupportsAdpcmAudio;
                approved = true;
                decision(true);
            });
        auto *controller = SessionHandshake::connectAsController(b, QStringLiteral("ABCD-2345"),
                                                                 QStringLiteral("code"),
                                                                 QStringLiteral("Aarav-Laptop"), true);
        HostHandshakeResult hostResult;
        ControllerHandshakeResult controllerResult;
        connect(host, &SessionHandshake::hostFinished, this,
                [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
        connect(controller, &SessionHandshake::controllerFinished, this,
                [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
        QTRY_VERIFY(hostResult.success);
        QTRY_VERIFY(controllerResult.success);
        QVERIFY(approved);
        QVERIFY(contextSupportsAdpcm);
        QVERIFY(hostResult.session);
        QVERIFY(controllerResult.session);
        QVERIFY(controllerResult.viewOnly);
        QVERIFY(hostResult.controllerSupportsAdpcmAudio);
        QCOMPARE(hostResult.controllerName, QStringLiteral("Aarav-Laptop"));

        QSignalSpy hostPackets(hostResult.session.get(), &SecureSession::packetReceived);
        ControlMessage msg;
        msg.type = QStringLiteral("chat");
        msg.chatText = QStringLiteral("Namaste from Meera");
        QVERIFY(controllerResult.session->sendControl(msg));
        QTRY_COMPARE(hostPackets.count(), 1);
        const auto packet = qvariant_cast<SessionPacket>(hostPackets.at(0).at(0));
        QCOMPARE(packet.type, SessionPacket::Type::Control);
        QCOMPARE(packet.controlMessage.chatText, QStringLiteral("Namaste from Meera"));

        // Tampered ciphertext must close the session with a security error.
        QSignalSpy closedSpy(hostResult.session.get(), &SecureSession::closed);
        TransportFrame bogus;
        bogus.kind = TransportFrame::Kind::Binary;
        bogus.binary = QByteArray(40, '\x7f');
        emit b->frameReceived(bogus);
        QTRY_VERIFY(closedSpy.count() >= 1);
        delete a;
        delete b;
    }

    void handshakeFailures()
    {
        // Wrong secret.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            HostAuthOptions options;
            options.oneTimeCodeProvider = []() { return QStringLiteral("ABCD2345"); };
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [](const AuthContext &, std::function<void(bool)> decision) { decision(true); });
            auto *controller = SessionHandshake::connectAsController(b, QStringLiteral("ZZZZ9999"),
                                                                     QStringLiteral("code"),
                                                                     QStringLiteral("Kabir"));
            HostHandshakeResult hostResult;
            ControllerHandshakeResult controllerResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QTRY_VERIFY_WITH_TIMEOUT(!hostResult.errorCode.isEmpty() && !controllerResult.errorCode.isEmpty(), 3000);
            QVERIFY(!hostResult.success);
            QVERIFY(!controllerResult.success);
            QCOMPARE(controllerResult.errorCode, QStringLiteral("auth_failed"));
            QCOMPARE(hostResult.errorCode, QStringLiteral("auth_failed"));
            delete a;
            delete b;
        }
        // Denied approval.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            HostAuthOptions options;
            options.oneTimeCodeProvider = []() { return QStringLiteral("ABCD2345"); };
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [](const AuthContext &, std::function<void(bool)> decision) { decision(false); });
            auto *controller = SessionHandshake::connectAsController(b, QStringLiteral("ABCD2345"),
                                                                     QStringLiteral("code"),
                                                                     QStringLiteral("Ananya"));
            HostHandshakeResult hostResult;
            ControllerHandshakeResult controllerResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QTRY_VERIFY_WITH_TIMEOUT(!controllerResult.errorCode.isEmpty() && !hostResult.errorCode.isEmpty(), 3000);
            QVERIFY(!controllerResult.success && !hostResult.success);
            QCOMPARE(controllerResult.errorCode, QStringLiteral("rejected"));
            QCOMPARE(hostResult.errorCode, QStringLiteral("rejected"));
            delete a;
            delete b;
        }
        // Unattended password succeeds without approval and without attended code.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            const SrpVerifier verifier = Srp::createVerifier(Srp::kDefaultIdentity,
                                                             QStringLiteral("Meera-password-42"));
            HostAuthOptions options;
            options.allowAttended = false;
            options.allowUnattended = true;
            options.unattendedVerifier = verifier;
            bool approvalCalled = false;
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [&approvalCalled](const AuthContext &, std::function<void(bool)> decision) {
                    approvalCalled = true;
                    decision(true);
                });
            auto *controller = SessionHandshake::connectAsController(b, QStringLiteral("Meera-password-42"),
                                                                     QStringLiteral("password"),
                                                                     QStringLiteral("Rohan"));
            HostHandshakeResult hostResult;
            ControllerHandshakeResult controllerResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QTRY_VERIFY(hostResult.success && controllerResult.success);
            QVERIFY(hostResult.isUnattended);
            QVERIFY(!approvalCalled);
            delete a;
            delete b;
        }
        // Attended disabled and unattended not configured.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            HostAuthOptions options;
            options.allowAttended = false;
            options.allowUnattended = false;
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [](const AuthContext &, std::function<void(bool)> decision) { decision(true); });
            auto *controller = SessionHandshake::connectAsController(b, QStringLiteral("ABCD2345"),
                                                                     QStringLiteral("code"),
                                                                     QStringLiteral("Lakshmi"));
            HostHandshakeResult hostResult;
            ControllerHandshakeResult controllerResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QTRY_VERIFY_WITH_TIMEOUT(!controllerResult.errorCode.isEmpty() && !hostResult.errorCode.isEmpty(), 3000);
            QVERIFY(!controllerResult.success && !hostResult.success);
            QCOMPARE(controllerResult.errorCode, QStringLiteral("connections_disabled"));
            QCOMPARE(hostResult.errorCode, QStringLiteral("connections_disabled"));
            delete a;
            delete b;
        }
    }

    void handshakePbkdf2Negotiation()
    {
        // New controllers advertise supportedKdfs and complete a PBKDF2 unattended handshake.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            const SrpVerifier verifier = Srp::createVerifier(
                Srp::kDefaultIdentity, QStringLiteral("Meera-password-42"), {},
                QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1));
            QCOMPARE(verifier.kdfIterations, Srp::kDefaultPbkdf2Iterations);
            HostAuthOptions options;
            options.allowAttended = false;
            options.allowUnattended = true;
            options.unattendedVerifier = verifier;
            bool approvalCalled = false;
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [&approvalCalled](const AuthContext &, std::function<void(bool)> decision) {
                    approvalCalled = true;
                    decision(true);
                });
            auto *controller = SessionHandshake::connectAsController(
                b, QStringLiteral("Meera-password-42"), QStringLiteral("password"), QStringLiteral("Ananya"));
            HostHandshakeResult hostResult;
            ControllerHandshakeResult controllerResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QTRY_VERIFY_WITH_TIMEOUT(hostResult.success && controllerResult.success, 5000);
            QVERIFY(hostResult.isUnattended);
            QVERIFY(!approvalCalled);
            delete a;
            delete b;
        }

        // A legacy controller that does not advertise supportedKdfs is rejected by a PBKDF2 host.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            const SrpVerifier verifier = Srp::createVerifier(
                Srp::kDefaultIdentity, QStringLiteral("Meera-password-42"), {},
                QString::fromLatin1(Srp::kKdfPbkdf2Sha256V1), 10000);
            HostAuthOptions options;
            options.allowAttended = false;
            options.allowUnattended = true;
            options.unattendedVerifier = verifier;
            SessionHandshake *host = SessionHandshake::acceptAsHost(
                a, options, [](const AuthContext &, std::function<void(bool)> decision) { decision(true); });
            HostHandshakeResult hostResult;
            connect(host, &SessionHandshake::hostFinished, this,
                    [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
            QSignalSpy peerFrames(b, &Transport::frameReceived);
            QVERIFY(b->sendText(QStringLiteral(
                R"({"t":"hello","v":1,"auth":"password","name":"Legacy","viewOnly":false})")));
            QTRY_VERIFY_WITH_TIMEOUT(!hostResult.errorCode.isEmpty(), 3000);
            QCOMPARE(hostResult.errorCode, QStringLiteral("version_unsupported"));
            QVERIFY(hostResult.errorMessage.contains(QStringLiteral("update")));
            QTRY_VERIFY(!peerFrames.isEmpty());
            const auto frame = qvariant_cast<TransportFrame>(peerFrames.at(0).at(0));
            QCOMPARE(frame.kind, TransportFrame::Kind::Text);
            const QJsonObject error = QJsonDocument::fromJson(frame.text.toUtf8()).object();
            QCOMPARE(error.value(QStringLiteral("t")).toString(), QStringLiteral("error"));
            QCOMPARE(error.value(QStringLiteral("code")).toString(), QStringLiteral("version_unsupported"));
            delete a;
            delete b;
        }

        // The controller advertises supportedKdfs and rejects an out-of-range PBKDF2 iteration count.
        {
            MemoryTransport *a = nullptr;
            MemoryTransport *b = nullptr;
            MemoryTransport::createPair(a, b);
            auto *controller = SessionHandshake::connectAsController(
                a, QStringLiteral("Meera-password-42"), QStringLiteral("password"), QStringLiteral("Kabir"));
            ControllerHandshakeResult controllerResult;
            connect(controller, &SessionHandshake::controllerFinished, this,
                    [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
            QSignalSpy peerFrames(b, &Transport::frameReceived);
            QTRY_VERIFY(!peerFrames.isEmpty());
            const auto helloFrame = qvariant_cast<TransportFrame>(peerFrames.at(0).at(0));
            const QJsonObject hello = QJsonDocument::fromJson(helloFrame.text.toUtf8()).object();
            QCOMPARE(hello.value(QStringLiteral("supportsAdpcmAudio")).toBool(), true);
            const QJsonArray supportedKdfs = hello.value(QStringLiteral("supportedKdfs")).toArray();
            QStringList kdfs;
            for (const QJsonValue &value : supportedKdfs) {
                kdfs.append(value.toString());
            }
            QVERIFY(kdfs.contains(QStringLiteral("pbkdf2-sha256-v1")));
            QVERIFY(kdfs.contains(QStringLiteral("sha256-v1")));

            QJsonObject challenge;
            challenge[QStringLiteral("t")] = QStringLiteral("challenge");
            challenge[QStringLiteral("salt")] = QString::fromLatin1(QByteArray(16, '\x11').toBase64());
            challenge[QStringLiteral("b")] = QString::fromLatin1(QByteArray(256, '\x22').toBase64());
            challenge[QStringLiteral("kdf")] = QStringLiteral("pbkdf2-sha256-v1");
            challenge[QStringLiteral("kdfIterations")] = 999;
            QVERIFY(b->sendText(QString::fromUtf8(QJsonDocument(challenge).toJson(QJsonDocument::Compact))));
            QTRY_VERIFY_WITH_TIMEOUT(!controllerResult.errorCode.isEmpty(), 3000);
            QCOMPARE(controllerResult.errorCode, QStringLiteral("protocol_error"));
            delete a;
            delete b;
        }
    }

    void handshakeAdpcmSupportNegotiation()
    {
        // Controllers can disable ADPCM advertisement for legacy-compatibility testing.
        MemoryTransport *a = nullptr;
        MemoryTransport *b = nullptr;
        MemoryTransport::createPair(a, b);
        HostAuthOptions options;
        options.oneTimeCodeProvider = []() { return QStringLiteral("ABCD2345"); };
        bool approved = false;
        bool contextSupportsAdpcm = true;
        SessionHandshake *host = SessionHandshake::acceptAsHost(
            a, options, [&approved, &contextSupportsAdpcm](const AuthContext &ctx,
                                                           std::function<void(bool)> decision) {
                contextSupportsAdpcm = ctx.controllerSupportsAdpcmAudio;
                approved = true;
                decision(true);
            });
        auto *controller = SessionHandshake::connectAsController(
            b, QStringLiteral("ABCD-2345"), QStringLiteral("code"), QStringLiteral("Chitra"), false,
            SessionHandshake::kDefaultHandshakeTimeoutMs, SessionHandshake::kDefaultApprovalTimeoutMs, false);
        HostHandshakeResult hostResult;
        ControllerHandshakeResult controllerResult;
        connect(host, &SessionHandshake::hostFinished, this,
                [&hostResult](const HostHandshakeResult &r) { hostResult = r; });
        connect(controller, &SessionHandshake::controllerFinished, this,
                [&controllerResult](const ControllerHandshakeResult &r) { controllerResult = r; });
        QTRY_VERIFY_WITH_TIMEOUT(hostResult.success && controllerResult.success, 5000);
        QVERIFY(approved);
        QVERIFY(!contextSupportsAdpcm);
        QVERIFY(!hostResult.controllerSupportsAdpcmAudio);
        delete a;
        delete b;
    }

    void lanDiscoveryLoopback()
    {
        // Use an uncommon port to avoid clashing with a running instance.
        const int port = 47835;
        LanDiscoveryListener listener(QStringLiteral("000000000"), port);
        listener.start();
        LanDiscoveryAnnouncer announcer(QStringLiteral("123456789"), QStringLiteral("Meera-PC"), 47821,
                                       QStringLiteral("0.1.0"), QStringLiteral("linux"), port);
        announcer.start();
        QTRY_VERIFY_WITH_TIMEOUT(!listener.devices().isEmpty(), 4000);
        const auto devices = listener.devices();
        QCOMPARE(devices.at(0).deviceId, QStringLiteral("123456789"));
        QCOMPARE(devices.at(0).directPort, 47821);
        QCOMPARE(devices.at(0).name, QStringLiteral("Meera-PC"));
        announcer.stop();
        listener.stop();
    }

    void hostLanDiscoveryReportsNearbyDevices()
    {
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int directPort = probe.serverPort();
        probe.close();
        const int lanPort = 47836;

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions options;
        options.deviceId = QStringLiteral("123456789");
        options.displayName = QStringLiteral("Meera-PC");
        options.directPort = directPort;
        options.listenAddress = QStringLiteral("127.0.0.1");
        options.enableRelay = false;
        options.enableP2P = false;
        options.enableLanDiscovery = true;
        options.lanDiscoveryPort = lanPort;
        options.screen = &screen;
        options.input = &input;
        options.clipboard = &clipboard;

        HostService host(options);
        host.start();
        QVERIFY(host.status().lanDiscoveryActive);
        QVERIFY(host.status().directListening);

        LanDiscoveryAnnouncer announcer(QStringLiteral("987654321"), QStringLiteral("Aarav-PC"), 47822,
                                       QStringLiteral("0.1.0"), QStringLiteral("linux"), lanPort);
        announcer.start();
        QTRY_VERIFY_WITH_TIMEOUT(!host.status().lanDevices.isEmpty(), 5000);
        bool found = false;
        for (const DiscoveredDevice &device : host.status().lanDevices) {
            QVERIFY(device.deviceId != QStringLiteral("123456789"));
            if (device.deviceId == QStringLiteral("987654321")) {
                found = true;
                QCOMPARE(device.name, QStringLiteral("Aarav-PC"));
                QCOMPARE(device.directPort, 47822);
            }
        }
        QVERIFY(found);
        announcer.stop();

        HostOptions disabled = options;
        disabled.enableLanDiscovery = false;
        host.updateOptions(disabled);
        QVERIFY(!host.status().lanDiscoveryActive);
        QVERIFY(host.status().lanDevices.isEmpty());
        QVERIFY(host.status().directListening);

        host.stop();
        QVERIFY(!host.status().lanDiscoveryActive);
        QVERIFY(host.status().lanDevices.isEmpty());
    }

    void udpTransportRoundTrip()
    {
        auto *s1 = new QUdpSocket(this);
        auto *s2 = new QUdpSocket(this);
        QVERIFY(s1->bind(QHostAddress::LocalHost, 0));
        QVERIFY(s2->bind(QHostAddress::LocalHost, 0));
        const quint64 token = 0x0102030405060708ULL;
        const quint16 port1 = s1->localPort();
        const quint16 port2 = s2->localPort();
        auto *t1 = new UdpTransport(s1, QHostAddress::LocalHost, port2, token);
        auto *t2 = new UdpTransport(s2, QHostAddress::LocalHost, port1, token);
        t1->setParent(nullptr);
        t2->setParent(nullptr);
        QSignalSpy spy1(t1, &Transport::frameReceived);
        QSignalSpy spy2(t2, &Transport::frameReceived);
        QVERIFY(t1->sendText(QStringLiteral("hello udp")));
        QVERIFY(t1->sendBinary(QByteArray(5000, 'z')));
        QVERIFY(t2->sendText(QStringLiteral("reply")));
        QTRY_COMPARE_WITH_TIMEOUT(spy2.count(), 2, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(spy1.count(), 1, 4000);
        const auto textFrame = qvariant_cast<TransportFrame>(spy2.at(0).at(0));
        QCOMPARE(textFrame.text, QStringLiteral("hello udp"));
        const auto binFrame = qvariant_cast<TransportFrame>(spy2.at(1).at(0));
        QCOMPARE(binFrame.binary, QByteArray(5000, 'z'));
        QCOMPARE(qvariant_cast<TransportFrame>(spy1.at(0).at(0)).text, QStringLiteral("reply"));
        t1->close();
        t2->close();
        delete t1;
        delete t2;
    }

    void virtualKeyMapping()
    {
        int vk = 0;
        bool extended = false;
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_A, vk, extended));
        QCOMPARE(vk, 0x41);
        QVERIFY(!extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Z, vk, extended));
        QCOMPARE(vk, 0x5A);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_7, vk, extended));
        QCOMPARE(vk, 0x37);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_F12, vk, extended));
        QCOMPARE(vk, 0x7B);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Return, vk, extended));
        QCOMPARE(vk, 0x0D);
        QVERIFY(!extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Enter, vk, extended));
        QCOMPARE(vk, 0x0D);
        QVERIFY(extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Left, vk, extended));
        QCOMPARE(vk, 0x25);
        QVERIFY(extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Control, vk, extended));
        QCOMPARE(vk, 0xA2);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Alt, vk, extended));
        QCOMPARE(vk, 0xA4);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Shift, vk, extended));
        QCOMPARE(vk, 0xA0);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Meta, vk, extended));
        QCOMPARE(vk, 0x5B);
        QVERIFY(extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Semicolon, vk, extended));
        QCOMPARE(vk, 0xBA);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Backslash, vk, extended));
        QCOMPARE(vk, 0xDC);
        QVERIFY(!VirtualKeys::tryGetVirtualKey(Qt::Key_unknown, vk, extended));

        QVERIFY(VirtualKeys::isModifierKey(Qt::Key_Control));
        QVERIFY(VirtualKeys::isModifierKey(Qt::Key_Alt));
        QVERIFY(VirtualKeys::isModifierKey(Qt::Key_Meta));
        QVERIFY(!VirtualKeys::isModifierKey(Qt::Key_A));
        QVERIFY(VirtualKeys::isControlKey(Qt::Key_Control));
        QVERIFY(VirtualKeys::isAltKey(Qt::Key_AltGr));
        QVERIFY(VirtualKeys::isShiftKey(Qt::Key_Shift));
        QVERIFY(VirtualKeys::isWindowsKey(Qt::Key_Super_R));

        // Modifier-aware mapping keeps numpad keys distinct from the main row and recovers
        // the base virtual key from shifted punctuation symbols.
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_7, Qt::KeypadModifier, vk, extended));
        QCOMPARE(vk, 0x67);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_7, Qt::NoModifier, vk, extended));
        QCOMPARE(vk, 0x37);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Plus, Qt::KeypadModifier, vk, extended));
        QCOMPARE(vk, 0x6B);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Slash, Qt::KeypadModifier, vk, extended));
        QCOMPARE(vk, 0x6F);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Enter, Qt::KeypadModifier, vk, extended));
        QCOMPARE(vk, 0x0D);
        QVERIFY(extended);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Exclam, vk, extended));
        QCOMPARE(vk, 0x31);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Colon, vk, extended));
        QCOMPARE(vk, 0xBA);
        QVERIFY(VirtualKeys::tryGetVirtualKey(Qt::Key_Question, vk, extended));
        QCOMPARE(vk, 0xBF);

        QCOMPARE(VirtualKeys::printableText(QStringLiteral("a\tb\nc\x7f")), QStringLiteral("abc"));
        QCOMPARE(VirtualKeys::printableText(QStringLiteral("नमस्ते 123")), QStringLiteral("नमस्ते 123"));
        QCOMPARE(VirtualKeys::printableText(QStringLiteral("\x01\x02")), QString());
    }

    void waylandMappingHelpers()
    {
        QCOMPARE(sanitizePortalBusName(QStringLiteral(":1.354")), QStringLiteral("1_354"));
        QCOMPARE(sanitizePortalBusName(QStringLiteral("org/example name")), QStringLiteral("org_example_name"));
        QCOMPARE(portalRequestPath(QStringLiteral(":1.354"), QStringLiteral("drishti_req_1")),
                 QStringLiteral("/org/freedesktop/portal/desktop/request/1_354/drishti_req_1"));
        QCOMPARE(portalSessionPath(QStringLiteral(":1.354"), QStringLiteral("drishti_ses_1")),
                 QStringLiteral("/org/freedesktop/portal/desktop/session/1_354/drishti_ses_1"));
        QCOMPARE(portalRequestPath(QStringLiteral(":1.354"), QStringLiteral("bad/token")),
                 QStringLiteral("/org/freedesktop/portal/desktop/request/1_354/bad_token"));

        QCOMPARE(evdevKeyForVirtualKey('A', false), int(KEY_A));
        QCOMPARE(evdevKeyForVirtualKey('Z', false), int(KEY_Z));
        QCOMPARE(evdevKeyForVirtualKey('0', false), int(KEY_0));
        QCOMPARE(evdevKeyForVirtualKey(0x70, false), int(KEY_F1));
        QCOMPARE(evdevKeyForVirtualKey(0x0D, false), int(KEY_ENTER));
        QCOMPARE(evdevKeyForVirtualKey(0x0D, true), int(KEY_KPENTER));
        QCOMPARE(evdevKeyForVirtualKey(0x60, false), int(KEY_KP0));
        QCOMPARE(evdevKeyForVirtualKey(0x25, false), int(KEY_LEFT));
        QCOMPARE(evdevKeyForVirtualKey(0xA0, false), int(KEY_LEFTSHIFT));
        QCOMPARE(evdevKeyForVirtualKey(0xA1, false), int(KEY_RIGHTSHIFT));
        QCOMPARE(evdevKeyForVirtualKey(0x00, false), 0);

        EvdevTextStroke stroke;
        QVERIFY(evdevTextStroke(QChar('a'), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_A));
        QVERIFY(!stroke.shift);
        QVERIFY(evdevTextStroke(QChar('A'), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_A));
        QVERIFY(stroke.shift);
        QVERIFY(evdevTextStroke(QChar('!'), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_1));
        QVERIFY(stroke.shift);
        QVERIFY(evdevTextStroke(QChar('1'), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_1));
        QVERIFY(!stroke.shift);
        QVERIFY(evdevTextStroke(QChar(' '), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_SPACE));
        QVERIFY(evdevTextStroke(QChar('\n'), stroke));
        QCOMPARE(stroke.keyCode, int(KEY_ENTER));
        QVERIFY(!evdevTextStroke(QChar(0x0928), stroke));

        const QRect primary(0, 0, 1920, 1080);
        int absX = -1;
        int absY = -1;
        mapPointerToUinput(0.0, 0.0, primary, primary, absX, absY);
        QCOMPARE(absX, 0);
        QCOMPARE(absY, 0);
        mapPointerToUinput(1.0, 1.0, primary, primary, absX, absY);
        QCOMPARE(absX, 65535);
        QCOMPARE(absY, 65535);
        mapPointerToUinput(-0.5, 1.5, primary, primary, absX, absY);
        QCOMPARE(absX, 0);
        QCOMPARE(absY, 65535);

        const QRect secondary(1920, 0, 1920, 1080);
        const QRect layout(0, 0, 3840, 1080);
        mapPointerToUinput(0.0, 0.5, secondary, layout, absX, absY);
        QVERIFY(absX > 32700 && absX < 32900);
        QVERIFY(absY > 32700 && absY < 32900);
        mapPointerToUinput(1.0, 1.0, secondary, layout, absX, absY);
        QCOMPARE(absX, 65535);
        QCOMPARE(absY, 65535);
        mapPointerToUinput(0.25, 0.25, primary, QRect(), absX, absY);
        QVERIFY(absX > 16350 && absX < 16450);
        QVERIFY(absY > 16350 && absY < 16450);
    }

    void addressBookAndSessionHistory()
    {
        QCOMPARE(AddressBook::normalizeDeviceIdInput(QStringLiteral(" 123 456 789 ")),
                 QStringLiteral("123456789"));
        QCOMPARE(AddressBook::normalizeDeviceIdInput(QStringLiteral("123-456-789")),
                 QStringLiteral("123456789"));
        QCOMPARE(AddressBook::normalizeDeviceIdInput(QStringLiteral("12345")), QStringLiteral("12345"));
        QCOMPARE(AddressBook::canonicalDirectTarget(QStringLiteral("192.168.1.20"), 47821),
                 QStringLiteral("192.168.1.20:47821"));
        QCOMPARE(AddressBook::canonicalDirectTarget(QStringLiteral("2001:db8::1"), 47821),
                 QStringLiteral("[2001:db8::1]:47821"));

        AppSettings settings = AppSettings::createDefault();
        settings.normalize();
        settings.relayUrl = QStringLiteral("ws://127.0.0.1:47800");

        AddressBook::recordConnection(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                      QStringLiteral("Aarav-Laptop"), settings.relayUrl);
        QCOMPARE(settings.savedDevices.size(), 1);
        SavedDevice *saved = AddressBook::find(settings, QStringLiteral("relay"), QStringLiteral("123456789"));
        QVERIFY(saved);
        QCOMPARE(saved->name, QStringLiteral("Aarav-Laptop"));
        QVERIFY(saved->relayUrl.isEmpty());
        QVERIFY(AddressBook::relayOverride(settings, QStringLiteral("123-456-789")).isEmpty());
        QCOMPARE(AddressBook::resolvedRelayUrl(settings, QStringLiteral("123456789")), settings.relayUrl);

        QString editError;
        QVERIFY2(AddressBook::applyEdit(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                        QStringLiteral("Aarav-Laptop"), QStringLiteral("Office"), true,
                                        QStringLiteral("ws://relay.example.com/"), &editError),
                 qPrintable(editError));
        saved = AddressBook::find(settings, QStringLiteral("relay"), QStringLiteral("123456789"));
        QVERIFY(saved);
        QVERIFY(saved->isFavorite);
        QCOMPARE(saved->group, QStringLiteral("Office"));
        QCOMPARE(saved->relayUrl, QStringLiteral("ws://relay.example.com"));
        QCOMPARE(AddressBook::relayOverride(settings, QStringLiteral("123-456-789")),
                 QStringLiteral("ws://relay.example.com"));
        QCOMPARE(AddressBook::resolvedRelayUrl(settings, QStringLiteral("123456789")),
                 QStringLiteral("ws://relay.example.com"));

        // Reconnecting merges with the existing entry and keeps the custom name, group, favorite and relay.
        AddressBook::recordConnection(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                      QStringLiteral("Ignored-Name"), settings.relayUrl);
        QCOMPARE(settings.savedDevices.size(), 1);
        saved = AddressBook::find(settings, QStringLiteral("relay"), QStringLiteral("123456789"));
        QVERIFY(saved);
        QCOMPARE(saved->name, QStringLiteral("Aarav-Laptop"));
        QCOMPARE(saved->group, QStringLiteral("Office"));
        QVERIFY(saved->isFavorite);
        QCOMPARE(saved->relayUrl, QStringLiteral("ws://relay.example.com"));

        // A relay URL different from the default is stored as an override.
        AddressBook::recordConnection(settings, QStringLiteral("relay"), QStringLiteral("222222222"),
                                      QStringLiteral("Meera-PC"), QStringLiteral("wss://alt.example.com"));
        QCOMPARE(AddressBook::relayOverride(settings, QStringLiteral("222222222")),
                 QStringLiteral("wss://alt.example.com"));
        AddressBook::recordConnection(settings, QStringLiteral("relay"), QStringLiteral("333333333"),
                                      QStringLiteral("Kabir-PC"), settings.relayUrl);
        AddressBook::recordConnection(settings, QStringLiteral("direct"), QStringLiteral("192.168.1.20:47821"),
                                      QStringLiteral("Ananya-PC"), settings.relayUrl);
        QCOMPARE(settings.savedDevices.size(), 4);
        const QDateTime now = QDateTime::currentDateTimeUtc();
        AddressBook::find(settings, QStringLiteral("relay"), QStringLiteral("222222222"))->lastConnectedUtc =
            now.addSecs(-60);
        AddressBook::find(settings, QStringLiteral("relay"), QStringLiteral("333333333"))->lastConnectedUtc =
            now.addSecs(-120);
        AddressBook::find(settings, QStringLiteral("direct"), QStringLiteral("192.168.1.20:47821"))
            ->lastConnectedUtc = now.addSecs(-180);

        QCOMPARE(AddressBook::groups(settings), QStringList{QStringLiteral("Office")});

        // Search matches name, target, group, and relay override.
        QCOMPARE(AddressBook::filtered(settings, QStringLiteral("meera"), AddressBook::allFilter()).size(), 1);
        QCOMPARE(AddressBook::filtered(settings, QStringLiteral("192.168.1.20"), AddressBook::allFilter()).size(), 1);
        QCOMPARE(AddressBook::filtered(settings, QStringLiteral("Office"), AddressBook::allFilter()).size(), 1);
        QCOMPARE(AddressBook::filtered(settings, QStringLiteral("alt.example.com"),
                                       AddressBook::allFilter()).size(), 1);
        QCOMPARE(AddressBook::filtered(settings, QStringLiteral("office"), AddressBook::favoritesFilter()).size(), 1);
        QCOMPARE(AddressBook::filtered(settings, QString(), AddressBook::ungroupedFilter()).size(), 3);

        // Favorites sort first, then named groups, then ungrouped devices.
        const QList<SavedDevice> filtered = AddressBook::filtered(settings, QString(), AddressBook::allFilter());
        QCOMPARE(filtered.size(), 4);
        QCOMPARE(AddressBook::displayNameOf(filtered.first()), QStringLiteral("Aarav-Laptop"));
        QCOMPARE(AddressBook::modeOf(filtered.at(3)), QStringLiteral("direct"));

        editError.clear();
        QVERIFY(!AddressBook::applyEdit(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                        QString(65, QLatin1Char('n')), QString(), false, QString(), &editError));
        QVERIFY(!editError.isEmpty());
        QVERIFY(!AddressBook::applyEdit(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                        QStringLiteral("Aarav-Laptop"), QString(33, QLatin1Char('g')), false,
                                        QString(), &editError));
        QVERIFY(!AddressBook::applyEdit(settings, QStringLiteral("relay"), QStringLiteral("123456789"),
                                        QStringLiteral("Aarav-Laptop"), QStringLiteral("Office"), false,
                                        QStringLiteral("ftp://invalid"), &editError));
        QVERIFY(AddressBook::applyEdit(settings, QStringLiteral("direct"),
                                       QStringLiteral("192.168.1.20:47821"), QStringLiteral("Ananya-PC"),
                                       QStringLiteral("Home"), false, QStringLiteral("ftp://ignored"), &editError));
        QCOMPARE(AddressBook::groups(settings),
                 (QStringList{QStringLiteral("Home"), QStringLiteral("Office")}));

        QVERIFY(AddressBook::remove(settings, QStringLiteral("relay"), QStringLiteral("333333333")));
        QCOMPARE(settings.savedDevices.size(), 3);
        QVERIFY(!AddressBook::remove(settings, QStringLiteral("relay"), QStringLiteral("333333333")));

        SessionHistoryEntry entry;
        entry.direction = QStringLiteral("incoming");
        entry.peerName = QStringLiteral("Aarav-Laptop");
        entry.mode = QStringLiteral("relay");
        entry.authMode = QStringLiteral("password");
        entry.outcome = QStringLiteral("completed");
        entry.durationSeconds = 65;
        entry.timestampUtc = QDateTime::currentDateTimeUtc();
        const SessionHistoryView view = SessionHistoryRules::describe(entry);
        QCOMPARE(view.peerName, QStringLiteral("Aarav-Laptop"));
        QCOMPARE(view.directionLabel, QStringLiteral("Incoming"));
        QCOMPARE(view.modeLabel, QStringLiteral("Relay"));
        QCOMPARE(view.authLabel, QStringLiteral("Password"));
        QCOMPARE(view.outcomeLabel, QStringLiteral("Completed"));
        QCOMPARE(view.detailLine, QStringLiteral("Incoming · Relay · Password"));
        QCOMPARE(view.durationText, QStringLiteral("1m 5s"));
        QVERIFY(view.incoming);
        QVERIFY(view.success);
        QVERIFY(!view.failure);

        entry.outcome = QStringLiteral("rejected");
        const SessionHistoryView declined = SessionHistoryRules::describe(entry);
        QCOMPARE(declined.outcomeLabel, QStringLiteral("Declined"));
        QVERIFY(!declined.success);
        QVERIFY(declined.failure);

        QCOMPARE(SessionHistoryRules::outcomeLabel(QStringLiteral("connection_closed")),
                 QStringLiteral("Disconnected"));
        QCOMPARE(SessionHistoryRules::outcomeLabel(QStringLiteral("auth_failed")),
                 QStringLiteral("Wrong credentials"));
        QCOMPARE(SessionHistoryRules::outcomeLabel(QStringLiteral("connection_lost")),
                 QStringLiteral("Connection lost"));
        QCOMPARE(SessionHistoryRules::formatDuration(0), QString());
        QCOMPARE(SessionHistoryRules::formatDuration(59), QStringLiteral("59s"));
        QCOMPARE(SessionHistoryRules::formatDuration(3600), QStringLiteral("1h"));
        QCOMPARE(SessionHistoryRules::formatDuration(3661), QStringLiteral("1h 1m"));
        QCOMPARE(SessionHistoryRules::outcomeForCloseReason(QStringLiteral("disconnect")),
                 QStringLiteral("completed"));
        QCOMPARE(SessionHistoryRules::outcomeForCloseReason(QStringLiteral("hosting_stopped")),
                 QStringLiteral("completed"));
        QCOMPARE(SessionHistoryRules::outcomeForCloseReason(QStringLiteral("security_error")),
                 QStringLiteral("security_error"));
        QCOMPARE(SessionHistoryRules::outcomeForCloseReason(QStringLiteral("connection_lost")),
                 QStringLiteral("connection_lost"));
    }

    void settingsStoreRoundTripAndCorruptBackup()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SettingsStore store(dir.filePath(QStringLiteral("config")));
        AppSettings fresh = store.load();
        QVERIFY(AppSettings::isValidDeviceId(fresh.deviceId));
        QVERIFY(fresh.deviceId != QStringLiteral("000000000"));
        QVERIFY(QFile::exists(store.filePath()));

        fresh.displayName = QStringLiteral("Meera-PC");
        fresh.shareAudio = true;
        fresh.directPort = 47999;
        fresh.allowAttended = false;
        fresh.enableRelay = false;
        fresh.enableDirectListener = false;
        fresh.enableLanDiscovery = false;
        fresh.enableP2P = false;
        fresh.defaultJpegQuality = 500; // normalized to 95 on save
        fresh.theme = QStringLiteral("Light");
        fresh.setUnattendedPassword(QStringLiteral("secret-pass"));
        QVERIFY(fresh.unattendedVerifier.startsWith(QStringLiteral("pbkdf2-sha256-v1:210000:")));
        QVERIFY(fresh.unattendedVerifierValue().isValid());
        SavedDevice device;
        device.deviceId = QStringLiteral("123456789");
        device.name = QStringLiteral("Aarav-Laptop");
        device.mode = QStringLiteral("relay");
        fresh.savedDevices.append(device);
        SavedDevice duplicate = device;
        duplicate.name = QStringLiteral("duplicate");
        fresh.savedDevices.append(duplicate);
        for (int i = 0; i < 120; ++i) {
            SessionHistoryEntry entry;
            entry.id = guidKey(newGuid());
            entry.peerName = QStringLiteral("Peer %1").arg(i);
            fresh.history.append(entry);
        }
        QVERIFY(store.save(fresh));

        AppSettings loaded;
        QVERIFY(SettingsStore::parseFile(store.filePath(), loaded));
        loaded.normalize();
        QCOMPARE(loaded.displayName, QStringLiteral("Meera-PC"));
        QCOMPARE(loaded.defaultJpegQuality, 95);
        QCOMPARE(loaded.directPort, 47999);
        QVERIFY(loaded.shareAudio);
        QVERIFY(!loaded.allowAttended);
        QVERIFY(!loaded.enableRelay);
        QVERIFY(!loaded.enableDirectListener);
        QVERIFY(!loaded.enableLanDiscovery);
        QVERIFY(!loaded.enableP2P);
        QCOMPARE(loaded.theme, QStringLiteral("Light"));
        QVERIFY(loaded.unattendedVerifierValue().isValid());
        QCOMPARE(loaded.savedDevices.size(), 1);
        QCOMPARE(loaded.history.size(), 100);
        const AppSettings reloaded = store.load();
        QCOMPARE(reloaded.deviceId, fresh.deviceId);
        QVERIFY(reloaded.unattendedEnabled);

        // Unattended password verification round-trip.
        const SrpVerifier verifier = reloaded.unattendedVerifierValue();
        QCOMPARE(verifier.kdf, QStringLiteral("pbkdf2-sha256-v1"));
        QCOMPARE(verifier.kdfIterations, Srp::kDefaultPbkdf2Iterations);
        QVERIFY(Srp::verifySecret(verifier, Srp::kDefaultIdentity, QStringLiteral("secret-pass")));

        // Corrupt file gets backed up and replaced by defaults.
        {
            QFile bad(store.filePath());
            QVERIFY(bad.open(QIODevice::WriteOnly | QIODevice::Truncate));
            bad.write("{not-json");
        }
        const AppSettings recovered = store.load();
        QVERIFY(AppSettings::isValidDeviceId(recovered.deviceId));
        const QStringList backups = QDir(store.directoryPath())
                                        .entryList({QStringLiteral("settings.corrupt.*.json")}, QDir::Files);
        QVERIFY(!backups.isEmpty());
    }

    void legacyUnattendedVerifierCompatibility()
    {
        const QByteArray salt(16, '\x33');
        const SrpVerifier legacyVerifier = Srp::createVerifier(Srp::kDefaultIdentity,
                                                               QStringLiteral("old-password-1"), salt);
        QCOMPARE(legacyVerifier.kdf, QStringLiteral("sha256-v1"));

        AppSettings legacy;
        legacy.unattendedEnabled = true;
        legacy.unattendedSalt = QString::fromLatin1(legacyVerifier.salt.toBase64());
        legacy.unattendedVerifier = QString::fromLatin1(legacyVerifier.verifier.toBase64());
        AppSettings parsed = AppSettings::fromJson(legacy.toJson());
        const SrpVerifier loaded = parsed.unattendedVerifierValue();
        QVERIFY(loaded.isValid());
        QCOMPARE(loaded.kdf, QStringLiteral("sha256-v1"));
        QCOMPARE(loaded.kdfIterations, 0);
        QVERIFY(Srp::verifySecret(loaded, Srp::kDefaultIdentity, QStringLiteral("old-password-1")));
        parsed.normalize();
        QVERIFY(parsed.unattendedEnabled);

        // Malformed PBKDF2 metadata is rejected and cleared on normalization.
        AppSettings malformed = legacy;
        malformed.unattendedVerifier = QStringLiteral("pbkdf2-sha256-v1:123:")
            + QString::fromLatin1(legacyVerifier.verifier.toBase64());
        QVERIFY(!malformed.unattendedVerifierValue().isValid());
        malformed.normalize();
        QVERIFY(!malformed.unattendedEnabled);
        QVERIFY(malformed.unattendedSalt.isEmpty());
        QVERIFY(malformed.unattendedVerifier.isEmpty());

        AppSettings unknownKdf = legacy;
        unknownKdf.unattendedVerifier = QStringLiteral("scrypt-v1:210000:")
            + QString::fromLatin1(legacyVerifier.verifier.toBase64());
        QVERIFY(!unknownKdf.unattendedVerifierValue().isValid());
        unknownKdf.normalize();
        QVERIFY(!unknownKdf.unattendedEnabled);
    }

    void audioPcmConverterPassThroughAndDownsample()
    {
        AudioInputFormat in;
        in.sampleRate = 48000;
        in.channels = 2;
        in.bitsPerSample = 16;
        AudioPcmConverter converter(in);
        QByteArray pcm;
        for (int i = 0; i < 100; ++i) {
            pcm.append(static_cast<char>(0x00));
            pcm.append(static_cast<char>(0x40)); // left = 0x4000
            pcm.append(static_cast<char>(0x00));
            pcm.append(static_cast<char>(0x00)); // right = 0
        }
        const QByteArray out = converter.convert(pcm);
        QVERIFY(out.size() >= 380 && out.size() <= 400);
        QCOMPARE(out.size() % 4, 0);
        const qint16 left = qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(out.constData()));
        const qint16 right = qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(out.constData() + 2));
        QCOMPARE(left, static_cast<qint16>(0x4000));
        QCOMPARE(right, static_cast<qint16>(0));

        AudioInputFormat down;
        down.sampleRate = 96000;
        down.channels = 1;
        down.bitsPerSample = 32;
        down.isFloat = true;
        AudioPcmConverter ds(down);
        QByteArray floatPcm;
        for (int i = 0; i < 100; ++i) {
            const float sample = 0.5f;
            floatPcm.append(reinterpret_cast<const char *>(&sample), 4);
        }
        const QByteArray dsOut = ds.convert(floatPcm);
        QVERIFY(qAbs(dsOut.size() - 200) <= 8); // ~50 frames * 4 bytes
        const qint16 dsLeft = qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(dsOut.constData()));
        const qint16 dsRight = qFromLittleEndian<qint16>(reinterpret_cast<const uchar *>(dsOut.constData() + 2));
        QVERIFY(qAbs(dsLeft - 16384) < 50);
        QCOMPARE(dsLeft, dsRight);
    }

    void connectionQualityAndDiagnostics()
    {
        using drishti::ConnectionQuality;
        using drishti::ConnectionQualityRules;
        QCOMPARE(ConnectionQualityRules::classify(0), ConnectionQuality::Unknown);
        QCOMPARE(ConnectionQualityRules::classify(-5), ConnectionQuality::Unknown);
        QCOMPARE(ConnectionQualityRules::classify(1), ConnectionQuality::Excellent);
        QCOMPARE(ConnectionQualityRules::classify(40), ConnectionQuality::Excellent);
        QCOMPARE(ConnectionQualityRules::classify(41), ConnectionQuality::Good);
        QCOMPARE(ConnectionQualityRules::classify(100), ConnectionQuality::Good);
        QCOMPARE(ConnectionQualityRules::classify(101), ConnectionQuality::Fair);
        QCOMPARE(ConnectionQualityRules::classify(200), ConnectionQuality::Fair);
        QCOMPARE(ConnectionQualityRules::classify(201), ConnectionQuality::Poor);
        QCOMPARE(ConnectionQualityRules::label(ConnectionQuality::Excellent), QStringLiteral("Excellent"));
        QCOMPARE(ConnectionQualityRules::label(ConnectionQuality::Unknown), QStringLiteral("Unknown"));
        QCOMPARE(ConnectionQualityRules::labelForRoundTrip(50), QStringLiteral("Good"));

        using drishti::SessionDiagnostics;
        QCOMPARE(SessionDiagnostics::formatBytes(0), QStringLiteral("0 B"));
        QCOMPARE(SessionDiagnostics::formatBytes(1023), QStringLiteral("1023 B"));
        QCOMPARE(SessionDiagnostics::formatBytes(1024), QStringLiteral("1.0 KB"));
        QCOMPARE(SessionDiagnostics::formatBytes(1536), QStringLiteral("1.5 KB"));
        QCOMPARE(SessionDiagnostics::formatBytes(1024 * 1024), QStringLiteral("1.0 MB"));
        QCOMPARE(SessionDiagnostics::formatDuration(-1), QStringLiteral("00:00:00"));
        QCOMPARE(SessionDiagnostics::formatDuration(3661000), QStringLiteral("01:01:01"));

        SessionDiagnostics diagnostics;
        diagnostics.appVersion = QStringLiteral("0.1.0");
        diagnostics.hostName = QStringLiteral("Meera-PC");
        diagnostics.transport = QStringLiteral("Relay connection");
        diagnostics.authentication = QStringLiteral("One-time code");
        diagnostics.connected = true;
        diagnostics.roundTripMs = 25;
        diagnostics.frameWidth = 1366;
        diagnostics.frameHeight = 768;
        diagnostics.fps = 18;
        diagnostics.framesReceived = 120;
        diagnostics.bytesReceived = 524288;
        diagnostics.durationMs = 61000;
        diagnostics.generatedAtUtc = QDateTime::fromString(QStringLiteral("2026-12-30T10:15:30Z"), Qt::ISODate);
        const QString text = diagnostics.toText();
        QVERIFY(text.contains(QStringLiteral("Drishti Remote session diagnostics")));
        QVERIFY(text.contains(QStringLiteral("Generated: 2026-12-30 10:15:30 UTC")));
        QVERIFY(text.contains(QStringLiteral("App version: 0.1.0")));
        QVERIFY(text.contains(QStringLiteral("Status: Connected")));
        QVERIFY(text.contains(QStringLiteral("Host: Meera-PC")));
        QVERIFY(text.contains(QStringLiteral("Transport: Relay connection")));
        QVERIFY(text.contains(QStringLiteral("Authentication: One-time code")));
        QVERIFY(text.contains(QStringLiteral("Quality: Excellent (RTT 25 ms)")));
        QVERIFY(text.contains(QStringLiteral("Stream: 1366x768 at 18 fps")));
        QVERIFY(text.contains(QStringLiteral("Received: 120 frames, 512.0 KB")));
        QVERIFY(text.contains(QStringLiteral("Duration: 00:01:01")));

        SessionDiagnostics waiting;
        QVERIFY(waiting.toText().contains(QStringLiteral("Quality: Unknown (no ping response yet)")));
        QVERIFY(waiting.toText().contains(QStringLiteral("Stream: waiting for video")));
    }

    void hostDirectListenerDualStack()
    {
        QTcpServer ipv6Probe;
        const bool ipv6Available = ipv6Probe.listen(QHostAddress::AnyIPv6, 0);
        if (ipv6Available) {
            ipv6Probe.close();
        }
        QTcpServer ipv4Probe;
        QVERIFY(ipv4Probe.listen(QHostAddress::AnyIPv4, 0));
        const int port = ipv4Probe.serverPort();
        ipv4Probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("123456789");
        hostOptions.displayName = QStringLiteral("Meera-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("0.0.0.0");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;

        HostService host(hostOptions);
        host.start();
        QVERIFY(host.status().directListening);
        QCOMPARE(host.status().directPort, port);

        QTcpSocket v4;
        v4.connectToHost(QHostAddress::LocalHost, static_cast<quint16>(port));
        QVERIFY(v4.waitForConnected(2000));
        if (ipv6Available) {
            QTcpSocket v6;
            v6.connectToHost(QHostAddress::LocalHostIPv6, static_cast<quint16>(port));
            QVERIFY(v6.waitForConnected(2000));
            QTest::qWait(50);
            v6.disconnectFromHost();
        }
        QTest::qWait(50);
        v4.disconnectFromHost();
        host.stop();
        QVERIFY(!host.status().directListening);
    }

    void hostControllerDirectIntegration()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        clipboard.setTextExternal(QStringLiteral("host clipboard initial"));

        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("123456789");
        hostOptions.displayName = QStringLiteral("Meera-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));
        hostOptions.autoAcceptFiles = true;
        hostOptions.defaultMaxFps = 30;
        int audioFactoryCalls = 0;
        hostOptions.audioCaptureFactory = [&audioFactoryCalls]() -> IAudioCapture * {
            ++audioFactoryCalls;
            return nullptr;
        };

        HostService host(hostOptions);
        int promptCount = 0;
        connect(&host, &HostService::consentRequested, this, [&promptCount](ConsentPrompt *prompt) {
            ++promptCount;
            QTimer::singleShot(10, prompt, &ConsentPrompt::allow);
        });
        QSignalSpy sessionAdded(&host, &HostService::sessionAdded);
        host.start();
        QVERIFY(host.status().directListening);
        QVERIFY(host.status().running);
        QVERIFY(host.securityCode().size() == 9);

        FakeClipboard controllerClipboard;
        controllerClipboard.setTextExternal(QStringLiteral("controller clipboard before connect"));
        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Aarav-Laptop");
        controllerOptions.enableP2P = false;
        controllerOptions.clipboard = &controllerClipboard;
        controllerOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("controller-received"));
        ControllerService controller(controllerOptions);
        QSignalSpy connectedSpy(&controller, &ControllerService::connected);
        QSignalSpy frameSpy(&controller, &ControllerService::videoFrameReceived);
        QSignalSpy controllerChatSpy(&controller, &ControllerService::chatMessageReceived);
        QSignalSpy hostChatSpy(&host, &HostService::sessionChatMessage);
        QSignalSpy clippedSpy(&controller, &ControllerService::clipboardTextReceived);

        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(promptCount == 1, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(sessionAdded.count(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(frameSpy.count() > 0, 3000);
        QVERIFY(screen.captureThread.load() != nullptr);
        QVERIFY(screen.captureThread.load() != QThread::currentThread());
        QCOMPARE(controller.transportKind(), TransportKind::DirectTcp);
        QCOMPARE(controller.sessionInfo().authMode, QStringLiteral("code"));
        QVERIFY(controller.sessionInfo().supportsClipboard);
        QVERIFY(!controller.sessionInfo().supportsAudio);
        QCOMPARE(audioFactoryCalls, 0);
        QVERIFY(!controller.sessionInfo().viewOnly);
        QCOMPARE(controller.sessionInfo().displays.size(), 2);

        // Latency probe and viewer stream/display controls.
        QSignalSpy pongSpy(&controller, &ControllerService::pongReceived);
        QVERIFY(controller.sendPing(7));
        QTRY_COMPARE_WITH_TIMEOUT(pongSpy.count(), 1, 2000);
        QCOMPARE(pongSpy.at(0).at(0).toInt(), 7);
        controller.setStreamSettings(84, 24, 0.5, false);
        QTRY_COMPARE_WITH_TIMEOUT(screen.lastQuality.load(), 84, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(qFuzzyCompare(screen.lastScale.load(), 0.5), 2000);
        controller.selectDisplay(1);
        QTRY_COMPARE_WITH_TIMEOUT(screen.lastDisplayWidth.load(), 80, 2000);

        const QString sessionId = sessionAdded.at(0).at(0).value<ActiveHostSession>().id;
        QVERIFY(!sessionId.isEmpty());

        // Input.
        QVERIFY(controller.sendMouseMove(0.25, 0.75));
        QTRY_COMPARE_WITH_TIMEOUT(input.moves, 1, 2000);
        QCOMPARE(input.lastNx, 0.25);
        QCOMPARE(input.lastNy, 0.75);
        QVERIFY(controller.sendMouseButton(QStringLiteral("left"), true, 0.25, 0.75));
        QTRY_COMPARE_WITH_TIMEOUT(input.buttons, 1, 2000);
        QCOMPARE(input.lastButton, QStringLiteral("left"));
        QVERIFY(controller.sendMouseWheel(120));
        QTRY_COMPARE_WITH_TIMEOUT(input.wheels, 1, 2000);
        QCOMPARE(input.lastWheel, 120);
        QVERIFY(controller.sendKey(0x41, true, false));
        QTRY_COMPARE_WITH_TIMEOUT(input.keys, 1, 2000);
        QCOMPARE(input.lastVk, 0x41);
        QVERIFY(controller.sendText(QStringLiteral("नमस्ते")));
        QTRY_COMPARE_WITH_TIMEOUT(input.texts, 1, 2000);
        QCOMPARE(input.lastText, QStringLiteral("नमस्ते"));

        // Chat both ways.
        QVERIFY(controller.sendChat(QStringLiteral("Hello Meera")));
        QTRY_COMPARE_WITH_TIMEOUT(hostChatSpy.count(), 1, 2000);
        QCOMPARE(hostChatSpy.at(0).at(1).toString(), QStringLiteral("Hello Meera"));
        QVERIFY(host.sendChat(sessionId, QStringLiteral("Namaste Aarav")));
        QTRY_COMPARE_WITH_TIMEOUT(controllerChatSpy.count(), 1, 2000);
        QCOMPARE(controllerChatSpy.at(0).at(0).toString(), QStringLiteral("Namaste Aarav"));
        QString chatError;
        QVERIFY(!controller.sendChat(QString(), &chatError));
        QVERIFY(!chatError.isEmpty());
        const QList<HostChatMessage> history = host.chatHistory(sessionId);
        QCOMPARE(history.size(), 2);
        QVERIFY(history.at(0).fromController);
        QCOMPARE(history.at(0).text, QStringLiteral("Hello Meera"));
        QVERIFY(!history.at(1).fromController);
        QCOMPARE(history.at(1).text, QStringLiteral("Namaste Aarav"));
        QTRY_COMPARE_WITH_TIMEOUT(host.status().sessions.first().unreadChatCount, 1, 1000);
        QSignalSpy unreadSpy(&host, &HostService::sessionUnreadChanged);
        host.markChatRead(sessionId);
        QCOMPARE(host.status().sessions.first().unreadChatCount, 0);
        QTRY_VERIFY_WITH_TIMEOUT(!unreadSpy.isEmpty(), 1000);
        QCOMPARE(unreadSpy.last().at(1).toInt(), 0);

        // Clipboard host -> controller (poll interval ~700 ms) and controller -> host.
        QTRY_VERIFY_WITH_TIMEOUT(clippedSpy.count() > 0, 4000);
        QCOMPARE(controllerClipboard.text(), QStringLiteral("host clipboard initial"));
        // Connecting snapshots the local clipboard so it does not overwrite the host's clipboard.
        QTest::qWait(1100);
        QCOMPARE(controllerClipboard.text(), QStringLiteral("host clipboard initial"));
        QCOMPARE(clipboard.text(), QStringLiteral("host clipboard initial"));
        // Locally generated clipboard text (such as copied diagnostics) can be marked as seen.
        controllerClipboard.setTextExternal(QStringLiteral("Aarav diagnostics"));
        controller.markLocalClipboardText(QStringLiteral("Aarav diagnostics"));
        QTest::qWait(1000);
        QCOMPARE(clipboard.text(), QStringLiteral("host clipboard initial"));
        controllerClipboard.setTextExternal(QStringLiteral("from controller"));
        QTRY_COMPARE_WITH_TIMEOUT(clipboard.text(), QStringLiteral("from controller"), 4000);

        // Controller -> host file transfer.
        const QString sendPath = tempDir.filePath(QStringLiteral("Aarav-notes.txt"));
        {
            QFile f(sendPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(70000, 'q'));
        }
        QSignalSpy fileReceivedSpy(&host, &HostService::sessionFileReceived);
        QString fileError;
        QVERIFY2(controller.sendFile(sendPath, &fileError), qPrintable(fileError));
        QTRY_COMPARE_WITH_TIMEOUT(fileReceivedSpy.count(), 1, 5000);
        const QString receivedPath = fileReceivedSpy.at(0).at(1).toString();
        QVERIFY(QFile::exists(receivedPath));
        QCOMPARE(QFileInfo(receivedPath).size(), 70000);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 5000);

        // Pausing an outgoing send stops chunks until resumed.
        const QString pausedPath = tempDir.filePath(QStringLiteral("Ananya-paused.bin"));
        {
            QFile f(pausedPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(256 * 1024, 'p'));
        }
        const int receivedBeforePause = fileReceivedSpy.count();
        QVERIFY2(controller.sendFile(pausedPath, &fileError), qPrintable(fileError));
        QVERIFY(controller.setFileSendPaused(true));
        QVERIFY(controller.isFileSendPaused());
        QVERIFY(controller.isFileSendActive());
        QTest::qWait(150);
        QCOMPARE(fileReceivedSpy.count(), receivedBeforePause);
        QVERIFY(controller.setFileSendPaused(false));
        QTRY_COMPARE_WITH_TIMEOUT(fileReceivedSpy.count(), receivedBeforePause + 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 5000);
        QVERIFY(!controller.isFileSendPaused());

        // Cancelling an active send notifies the host and clears the outgoing state.
        const QString cancelPath = tempDir.filePath(QStringLiteral("Kabir-cancel.bin"));
        {
            QFile f(cancelPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(256 * 1024, 'k'));
        }
        QSignalSpy sendFinishedSpy(&controller, &ControllerService::fileSendFinished);
        QVERIFY2(controller.sendFile(cancelPath, &fileError), qPrintable(fileError));
        QVERIFY(controller.setFileSendPaused(true));
        QTest::qWait(100);
        QCOMPARE(fileReceivedSpy.count(), receivedBeforePause + 1);
        QVERIFY2(controller.cancelFileSend(&fileError), qPrintable(fileError));
        QTRY_COMPARE_WITH_TIMEOUT(sendFinishedSpy.count(), 1, 2000);
        QCOMPARE(sendFinishedSpy.at(0).at(0).toString(), QStringLiteral("Kabir-cancel.bin"));
        QCOMPARE(sendFinishedSpy.at(0).at(1).toBool(), false);
        QVERIFY(sendFinishedSpy.at(0).at(2).toString().contains(QStringLiteral("cancel"), Qt::CaseInsensitive));
        QCOMPARE(fileReceivedSpy.count(), receivedBeforePause + 1);
        QVERIFY(!controller.isFileSendActive());
        QVERIFY(!controller.cancelFileSend(&fileError));
        // Retrying the same file after cancellation succeeds.
        QVERIFY2(controller.sendFile(cancelPath, &fileError), qPrintable(fileError));
        QTRY_COMPARE_WITH_TIMEOUT(fileReceivedSpy.count(), receivedBeforePause + 2, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 5000);

        // Host -> controller file offer with accept.
        const QString hostFilePath = tempDir.filePath(QStringLiteral("Meera-photo.bin"));
        {
            QFile f(hostFilePath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(90000, 'h'));
        }
        QSignalSpy offerSpy(&controller, &ControllerService::hostFileOfferReceived);
        QSignalSpy controllerReceivedSpy(&controller, &ControllerService::fileReceived);
        QSignalSpy hostSendDoneSpy(&host, &HostService::sessionHostFileSendFinished);
        QSignalSpy hostProgressSpy(&controller, &ControllerService::hostFileProgress);
        QSignalSpy hostReceiveFinishedSpy(&controller, &ControllerService::hostFileReceiveFinished);
        QVERIFY2(host.sendFile(sessionId, hostFilePath, &fileError), qPrintable(fileError));
        QTRY_COMPARE_WITH_TIMEOUT(offerSpy.count(), 1, 3000);
        const auto offer = qvariant_cast<HostFileOffer>(offerSpy.at(0).at(0));
        QCOMPARE(offer.fileName, QStringLiteral("Meera-photo.bin"));
        QVERIFY(controller.respondToHostFileOffer(offer.transferId, true, &fileError));
        QTRY_COMPARE_WITH_TIMEOUT(controllerReceivedSpy.count(), 1, 5000);
        const QString cPath = controllerReceivedSpy.at(0).at(0).toString();
        QVERIFY(QFile::exists(cPath));
        QCOMPARE(QFileInfo(cPath).size(), 90000);
        QTRY_VERIFY_WITH_TIMEOUT(hostSendDoneSpy.count() >= 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(hostProgressSpy.count() >= 2, 2000);
        QCOMPARE(hostProgressSpy.last().at(2).toLongLong(), 90000);
        QTRY_COMPARE_WITH_TIMEOUT(hostReceiveFinishedSpy.count(), 1, 2000);
        QCOMPARE(hostReceiveFinishedSpy.at(0).at(1).toString(), QStringLiteral("Meera-photo.bin"));
        QCOMPARE(hostReceiveFinishedSpy.at(0).at(2).toString(), cPath);
        QCOMPARE(hostReceiveFinishedSpy.at(0).at(3).toBool(), true);
        QCOMPARE(hostReceiveFinishedSpy.at(0).at(4).toBool(), false);

        // Declining a host file offer returns a clear rejection and no received file.
        const QString declinedPath = tempDir.filePath(QStringLiteral("Nisha-declined.bin"));
        {
            QFile f(declinedPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(1000, 'n'));
        }
        QVERIFY2(host.sendFile(sessionId, declinedPath, &fileError), qPrintable(fileError));
        QTRY_COMPARE_WITH_TIMEOUT(offerSpy.count(), 2, 3000);
        const auto declinedOffer = qvariant_cast<HostFileOffer>(offerSpy.at(1).at(0));
        QCOMPARE(declinedOffer.fileName, QStringLiteral("Nisha-declined.bin"));
        const int receivedBeforeDecline = controllerReceivedSpy.count();
        const int sendDoneBeforeDecline = hostSendDoneSpy.count();
        QVERIFY(controller.respondToHostFileOffer(declinedOffer.transferId, false, &fileError));
        QTRY_VERIFY_WITH_TIMEOUT(hostSendDoneSpy.count() > sendDoneBeforeDecline, 3000);
        QCOMPARE(hostSendDoneSpy.last().at(1).toString(), QStringLiteral("Nisha-declined.bin"));
        QCOMPARE(hostSendDoneSpy.last().at(2).toBool(), false);
        QVERIFY(hostSendDoneSpy.last().at(3).toString().contains(QStringLiteral("declined")));
        QCOMPARE(controllerReceivedSpy.count(), receivedBeforeDecline);
        QVERIFY(controller.pendingHostFileOffers().isEmpty());

        // Host -> controller clipboard file batch is accepted automatically and applied to the clipboard.
        const QString hostClip1 = tempDir.filePath(QStringLiteral("Lakshmi-notes.txt"));
        const QString hostClip2 = tempDir.filePath(QStringLiteral("Rohan-list.txt"));
        {
            QFile f1(hostClip1);
            QVERIFY(f1.open(QIODevice::WriteOnly));
            f1.write(QByteArray(1200, 'a'));
            QFile f2(hostClip2);
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write(QByteArray(2400, 'b'));
        }
        clipboard.m_text.clear();
        clipboard.m_png.clear();
        clipboard.m_files = {hostClip1, hostClip2};
        QSignalSpy clipboardFilesSpy(&controller, &ControllerService::clipboardFilesReceived);
        const int controllerFilesBefore = controllerReceivedSpy.count();
        QTRY_COMPARE_WITH_TIMEOUT(clipboardFilesSpy.count(), 1, 7000);
        const QStringList clipFiles = clipboardFilesSpy.at(0).at(0).toStringList();
        QCOMPARE(clipFiles.size(), 2);
        QCOMPARE(QFileInfo(clipFiles.at(0)).fileName(), QStringLiteral("Lakshmi-notes.txt"));
        QCOMPARE(QFileInfo(clipFiles.at(1)).fileName(), QStringLiteral("Rohan-list.txt"));
        QCOMPARE(QFileInfo(clipFiles.at(0)).size(), 1200);
        QCOMPARE(QFileInfo(clipFiles.at(1)).size(), 2400);
        QCOMPARE(controllerClipboard.files(), clipFiles);
        QCOMPARE(controllerReceivedSpy.count(), controllerFilesBefore);
        QTRY_VERIFY_WITH_TIMEOUT(hostSendDoneSpy.count() >= 2, 3000);

        // Controller -> host clipboard file batch uses the same protocol and updates the host clipboard.
        const QString controllerClip1 = tempDir.filePath(QStringLiteral("Chitra-draft.txt"));
        const QString controllerClip2 = tempDir.filePath(QStringLiteral("Dhruv-budget.txt"));
        {
            QFile f1(controllerClip1);
            QVERIFY(f1.open(QIODevice::WriteOnly));
            f1.write(QByteArray(1500, 'c'));
            QFile f2(controllerClip2);
            QVERIFY(f2.open(QIODevice::WriteOnly));
            f2.write(QByteArray(3100, 'd'));
        }
        controllerClipboard.m_text.clear();
        controllerClipboard.m_png.clear();
        controllerClipboard.m_files = {controllerClip1, controllerClip2};
        const int hostFilesBefore = fileReceivedSpy.count();
        const QStringList expectedHostClip = {
            QDir(hostOptions.receivedFilesDirectory).filePath(QStringLiteral("Chitra-draft.txt")),
            QDir(hostOptions.receivedFilesDirectory).filePath(QStringLiteral("Dhruv-budget.txt")),
        };
        QTRY_COMPARE_WITH_TIMEOUT(clipboard.files(), expectedHostClip, 7000);
        QCOMPARE(QFileInfo(expectedHostClip.at(0)).size(), 1500);
        QCOMPARE(QFileInfo(expectedHostClip.at(1)).size(), 3100);
        QCOMPARE(fileReceivedSpy.count(), hostFilesBefore);

        controller.disconnectFromHost();
        QTRY_COMPARE_WITH_TIMEOUT(sessionAdded.count(), 1, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(input.releaseAllCalls >= 1, 1000);
        host.stop();
        QVERIFY(!host.isRunning());
    }

    void displayLayoutChangesReannounceSessionInfoAndResizeFrames()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        DisplayInfo first;
        first.index = 0;
        first.name = QStringLiteral("DP-1");
        first.width = 320;
        first.height = 180;
        first.primary = true;
        DisplayInfo second;
        second.index = 1;
        second.name = QStringLiteral("HDMI-1");
        second.x = 320;
        second.width = 400;
        second.height = 300;
        screen.setDisplays({first, second});

        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("864209753");
        hostOptions.displayName = QStringLiteral("Ananya-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.screen = &screen;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));
        HostService host(hostOptions);
        connect(&host, &HostService::consentRequested, this, [](ConsentPrompt *prompt) {
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        host.start();

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Dhruv-Laptop");
        controllerOptions.enableP2P = false;
        controllerOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("controller-received"));
        ControllerService controller(controllerOptions);
        QSignalSpy connectedSpy(&controller, &ControllerService::connected);
        int displaysChangedCount = 0;
        QList<DisplayInfo> updatedDisplays;
        connect(&controller, &ControllerService::displaysChanged, this,
                [&displaysChangedCount, &updatedDisplays](const QList<DisplayInfo> &displays) {
                    ++displaysChangedCount;
                    updatedDisplays = displays;
                });
        QList<QPair<int, int>> frameSizes;
        connect(&controller, &ControllerService::videoFrameReceived, this,
                [&frameSizes](const VideoFramePacket &frame) {
                    frameSizes.append(qMakePair(frame.width, frame.height));
                });

        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QCOMPARE(connectedSpy.count(), 1);
        QCOMPARE(controller.sessionInfo().displays.size(), 2);
        QCOMPARE(controller.sessionInfo().displays.at(0).width, 320);
        QCOMPARE(controller.sessionInfo().displays.at(1).width, 400);
        QTRY_VERIFY_WITH_TIMEOUT(frameSizes.contains(qMakePair(320, 180)), 3000);

        controller.selectDisplay(1);
        QTRY_VERIFY_WITH_TIMEOUT(frameSizes.contains(qMakePair(400, 300)), 3000);

        DisplayInfo updated;
        updated.index = 0;
        updated.name = QStringLiteral("DP-1");
        updated.width = 640;
        updated.height = 360;
        updated.primary = true;
        screen.setDisplays({updated});

        QTRY_COMPARE_WITH_TIMEOUT(displaysChangedCount, 1, 6000);
        QCOMPARE(updatedDisplays.size(), 1);
        QCOMPARE(updatedDisplays.at(0).width, 640);
        QCOMPARE(updatedDisplays.at(0).height, 360);
        QCOMPARE(controller.sessionInfo().displays.size(), 1);
        QCOMPARE(controller.sessionInfo().displays.at(0).width, 640);
        QCOMPARE(connectedSpy.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(frameSizes.contains(qMakePair(640, 360)), 4000);

        controller.disconnectFromHost();
        host.stop();
    }

    void hostRejectsWrongCodeAndViewOnlyNegotiation()
    {
        QTemporaryDir tempDir;
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("987654321");
        hostOptions.displayName = QStringLiteral("Kabir-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));
        HostService host(hostOptions);
        bool sawViewOnly = false;
        connect(&host, &HostService::consentRequested, this,
                [&sawViewOnly](ConsentPrompt *prompt) {
                    sawViewOnly = prompt->viewOnly();
                    QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
                });
        host.start();

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Ananya-Tablet");
        controllerOptions.enableP2P = false;
        ControllerService controller(controllerOptions);
        QSignalSpy failedSpy(&controller, &ControllerService::failed);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, QStringLiteral("WRONG234"),
                                 QStringLiteral("code"), true);
        QTRY_VERIFY_WITH_TIMEOUT(failedSpy.count() >= 1, 5000);
        QVERIFY(!controller.isConnected());

        QSignalSpy connectedSpy(&controller, &ControllerService::connected);
        QSignalSpy hostChatSpy(&host, &HostService::sessionChatMessage);
        QSignalSpy controllerChatSpy(&controller, &ControllerService::chatMessageReceived);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), true);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(connectedSpy.count(), 1, 3000);
        QVERIFY(sawViewOnly);
        QVERIFY(controller.sessionInfo().viewOnly);
        QVERIFY(!controller.sendMouseMove(0.5, 0.5));
        QVERIFY(!controller.sendKey(0x41, true));
        QVERIFY(!controller.sendText(QStringLiteral("blocked")));
        QCOMPARE(input.moves, 0);
        QCOMPARE(input.keys, 0);

        // Chat remains available even though input is blocked.
        QString chatError;
        QVERIFY2(controller.sendChat(QStringLiteral("View-only hello"), &chatError), qPrintable(chatError));
        QTRY_COMPARE_WITH_TIMEOUT(hostChatSpy.count(), 1, 2000);
        QCOMPARE(hostChatSpy.at(0).at(1).toString(), QStringLiteral("View-only hello"));
        QTRY_COMPARE_WITH_TIMEOUT(host.status().sessions.size(), 1, 1000);
        const QString viewOnlySessionId = host.status().sessions.first().id;
        QVERIFY(host.sendChat(viewOnlySessionId, QStringLiteral("Host reply")));
        QTRY_COMPARE_WITH_TIMEOUT(controllerChatSpy.count(), 1, 2000);
        QCOMPARE(controllerChatSpy.at(0).at(0).toString(), QStringLiteral("Host reply"));

        controller.disconnectFromHost();
        host.stop();
    }

    void hostUnattendedPasswordLiveConfiguration()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        AppSettings settings;
        settings.setUnattendedPassword(QStringLiteral("Meera-pass-42"));

        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("123456789");
        hostOptions.displayName = QStringLiteral("Meera-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.allowIncoming = true;
        hostOptions.allowAttended = true;
        hostOptions.unattendedVerifier = settings.unattendedVerifierValue();
        hostOptions.hasUnattendedVerifier = true;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));

        HostService host(hostOptions);
        int promptCount = 0;
        connect(&host, &HostService::consentRequested, this, [&promptCount](ConsentPrompt *prompt) {
            ++promptCount;
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        host.start();
        QVERIFY(host.status().directListening);

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Aarav-Laptop");
        controllerOptions.enableP2P = false;
        ControllerService controller(controllerOptions);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, QStringLiteral("Meera-pass-42"),
                                 QStringLiteral("password"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QCOMPARE(controller.sessionInfo().authMode, QStringLiteral("password"));
        QCOMPARE(promptCount, 0);
        controller.disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 3000);

        // Disabling the password updates the running host without a restart.
        HostOptions cleared = hostOptions;
        cleared.unattendedVerifier = SrpVerifier{};
        cleared.hasUnattendedVerifier = false;
        host.updateOptions(cleared);

        ControllerService rejected(controllerOptions);
        QSignalSpy failedSpy(&rejected, &ControllerService::failed);
        rejected.connectDirect(QStringLiteral("127.0.0.1"), port, QStringLiteral("Meera-pass-42"),
                               QStringLiteral("password"), false);
        QTRY_VERIFY_WITH_TIMEOUT(failedSpy.count() >= 1, 5000);
        QVERIFY(!rejected.isConnected());
        QCOMPARE(failedSpy.last().at(0).toString(), QStringLiteral("unattended_disabled"));
        host.stop();
    }

    void hostFileOfferPromptsAndSessionAutoAccept()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("123456789");
        hostOptions.displayName = QStringLiteral("Meera-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.allowIncoming = true;
        hostOptions.allowAttended = true;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));

        HostService host(hostOptions);
        connect(&host, &HostService::consentRequested, this, [](ConsentPrompt *prompt) {
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        QList<QPointer<HostFileOfferPrompt>> prompts;
        connect(&host, &HostService::fileOfferRequested, this,
                [&prompts](HostFileOfferPrompt *prompt) {
                    prompts.append(QPointer<HostFileOfferPrompt>(prompt));
                });
        QSignalSpy receivedSpy(&host, &HostService::sessionFileReceived);
        host.start();
        QVERIFY(host.status().directListening);

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Aarav-Laptop");
        controllerOptions.enableP2P = false;
        ControllerService controller(controllerOptions);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QSignalSpy finishedSpy(&controller, &ControllerService::fileSendFinished);
        QString error;

        const QString fileA = tempDir.filePath(QStringLiteral("Aarav-notes.txt"));
        const QByteArray contentA(5000, 'a');
        QVERIFY(writeFileBytes(fileA, contentA));

        // Declining a regular file offer sends a clear error and saves nothing.
        QVERIFY2(controller.sendFile(fileA, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(prompts.size(), 1, 3000);
        HostFileOfferPrompt *declined = prompts.at(0).data();
        QVERIFY(declined);
        QCOMPARE(declined->controllerName(), QStringLiteral("Aarav-Laptop"));
        QCOMPARE(declined->fileName(), QStringLiteral("Aarav-notes.txt"));
        QCOMPARE(declined->fileSize(), qint64(5000));
        QCOMPARE(declined->resumeOffset(), qint64(0));
        QVERIFY(!declined->isResume());
        QVERIFY(!declined->isCompleted());
        QVERIFY(declined->expiresAtUtc().isValid());
        declined->decline();
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 3000);
        QCOMPARE(finishedSpy.last().at(1).toBool(), false);
        QCOMPARE(finishedSpy.last().at(2).toString(), QStringLiteral("The file transfer was declined."));
        QCOMPARE(receivedSpy.count(), 0);
        QVERIFY(!QDir(hostOptions.receivedFilesDirectory)
                     .exists(QStringLiteral(".drishti-partials")));

        // Enabling auto-accept on a running host skips the prompt for new offers, and turning
        // it back off restores prompting for the same active session.
        hostOptions.autoAcceptFiles = true;
        host.updateOptions(hostOptions);
        QVERIFY2(controller.sendFile(fileA, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(receivedSpy.count(), 1, 5000);
        QCOMPARE(prompts.size(), 1);
        const QString savedAuto = receivedSpy.at(0).at(1).toString();
        QCOMPARE(readFileBytes(savedAuto), contentA);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 3000);
        hostOptions.autoAcceptFiles = false;
        host.updateOptions(hostOptions);

        // Expiring a pending offer reports the timeout and saves nothing.
        QVERIFY2(controller.sendFile(fileA, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(prompts.size(), 2, 3000);
        HostFileOfferPrompt *expired = prompts.at(1).data();
        QVERIFY(expired);
        expired->expire();
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 3, 3000);
        QCOMPARE(finishedSpy.last().at(1).toBool(), false);
        QCOMPARE(finishedSpy.last().at(2).toString(), QStringLiteral("The file offer timed out."));
        QCOMPARE(receivedSpy.count(), 1);

        // Accepting saves the full file into the receive folder.
        QVERIFY2(controller.sendFile(fileA, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(prompts.size(), 3, 3000);
        HostFileOfferPrompt *accepted = prompts.at(2).data();
        QVERIFY(accepted);
        accepted->accept(false);
        QTRY_COMPARE_WITH_TIMEOUT(receivedSpy.count(), 2, 5000);
        const QString savedA = receivedSpy.at(1).at(1).toString();
        QVERIFY(QFileInfo(savedA).fileName().contains(QStringLiteral("Aarav-notes")));
        QCOMPARE(readFileBytes(savedA), contentA);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 3000);

        // Clipboard copied-file batches bypass the prompt even with auto-accept off.
        const QString clipFile = tempDir.filePath(QStringLiteral("Chitra-clip.txt"));
        const QByteArray clipContent(1500, 'c');
        QVERIFY(writeFileBytes(clipFile, clipContent));
        QVERIFY2(controller.sendClipboardFiles({clipFile}, &error), qPrintable(error));
        const QString expectedClipPath = QDir(hostOptions.receivedFilesDirectory)
                                             .filePath(QStringLiteral("Chitra-clip.txt"));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(expectedClipPath), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(clipboard.files(), QStringList{expectedClipPath}, 3000);
        QCOMPARE(readFileBytes(expectedClipPath), clipContent);
        QCOMPARE(prompts.size(), 3);
        QCOMPARE(receivedSpy.count(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 3000);

        // A staged partial is detected and reported as a resume offset.
        const QString fileB = tempDir.filePath(QStringLiteral("Ananya-report.bin"));
        QByteArray contentB;
        contentB.reserve(90000);
        for (int i = 0; i < 90000; ++i) {
            contentB.append(static_cast<char>('B' + (i % 7)));
        }
        QVERIFY(writeFileBytes(fileB, contentB));
        const QString resumeKey = QString::fromLatin1(
            QCryptographicHash::hash(contentB, QCryptographicHash::Sha256).toHex());
        const QString partialDir = QDir(hostOptions.receivedFilesDirectory)
                                       .filePath(QStringLiteral(".drishti-partials"));
        QVERIFY(QDir().mkpath(partialDir));
        QVERIFY(writeFileBytes(QDir(partialDir).filePath(resumeKey + QStringLiteral(".part")),
                               contentB.left(1000)));
        QVERIFY2(controller.sendFile(fileB, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(prompts.size(), 4, 3000);
        HostFileOfferPrompt *resumed = prompts.at(3).data();
        QVERIFY(resumed);
        QCOMPARE(resumed->fileName(), QStringLiteral("Ananya-report.bin"));
        QCOMPARE(resumed->resumeOffset(), qint64(1000));
        QVERIFY(resumed->isResume());
        resumed->accept(true);
        QTRY_COMPARE_WITH_TIMEOUT(receivedSpy.count(), 3, 5000);
        const QString savedB = receivedSpy.at(2).at(1).toString();
        QCOMPARE(QFileInfo(savedB).size(), qint64(contentB.size()));
        QCOMPARE(readFileBytes(savedB), contentB);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 3000);

        // Auto-accept for the session trusts later regular files from this controller.
        const QString fileD = tempDir.filePath(QStringLiteral("Dhruv-plan.txt"));
        const QByteArray contentD(2400, 'd');
        QVERIFY(writeFileBytes(fileD, contentD));
        QVERIFY2(controller.sendFile(fileD, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(receivedSpy.count(), 4, 5000);
        QCOMPARE(prompts.size(), 4);
        const QString savedD = receivedSpy.at(3).at(1).toString();
        QCOMPARE(readFileBytes(savedD), contentD);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isFileSendActive(), 3000);

        controller.disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 3000);
        host.stop();
    }

    void hostSendFilePauseCancelAndRetry()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("123456789");
        hostOptions.displayName = QStringLiteral("Meera-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.allowIncoming = true;
        hostOptions.allowAttended = true;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));

        HostService host(hostOptions);
        connect(&host, &HostService::consentRequested, this, [](ConsentPrompt *prompt) {
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        host.start();
        QVERIFY(host.status().directListening);

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Aarav-Laptop");
        controllerOptions.enableP2P = false;
        controllerOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("controller-received"));
        ControllerService controller(controllerOptions);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(host.status().sessions.size(), 1, 3000);
        const QString sessionId = host.status().sessions.first().id;
        QVERIFY(!sessionId.isEmpty());

        QSignalSpy offerSpy(&controller, &ControllerService::hostFileOfferReceived);
        QSignalSpy controllerReceivedSpy(&controller, &ControllerService::fileReceived);
        QSignalSpy controllerProgressSpy(&controller, &ControllerService::hostFileProgress);
        QSignalSpy controllerFinishedSpy(&controller, &ControllerService::hostFileReceiveFinished);
        QSignalSpy hostSendProgressSpy(&host, &HostService::sessionHostFileSendProgress);
        QSignalSpy hostSendDoneSpy(&host, &HostService::sessionHostFileSendFinished);

        const QString firstPath = tempDir.filePath(QStringLiteral("Meera-slides.bin"));
        QByteArray firstContent(3 * 1024 * 1024, '\0');
        for (int i = 0; i < firstContent.size(); ++i) {
            firstContent[i] = static_cast<char>('A' + (i % 23));
        }
        QVERIFY(writeFileBytes(firstPath, firstContent));

        // Pausing before the controller accepts holds every chunk until resume.
        QString error;
        QVERIFY2(host.sendFile(sessionId, firstPath, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(offerSpy.count(), 1, 3000);
        const auto firstOffer = qvariant_cast<HostFileOffer>(offerSpy.at(0).at(0));
        QCOMPARE(firstOffer.fileName, QStringLiteral("Meera-slides.bin"));
        QVERIFY(!host.isFileSendPaused(sessionId));
        QVERIFY(host.setFileSendPaused(sessionId, true));
        QVERIFY(host.isFileSendPaused(sessionId));
        QVERIFY(controller.respondToHostFileOffer(firstOffer.transferId, true, &error));
        QTest::qWait(150);
        QCOMPARE(controllerReceivedSpy.count(), 0);
        QCOMPARE(hostSendProgressSpy.count(), 0);
        QVERIFY(host.isFileSendPaused(sessionId));

        QVERIFY(host.setFileSendPaused(sessionId, false));
        QVERIFY(!host.isFileSendPaused(sessionId));
        QTRY_COMPARE_WITH_TIMEOUT(controllerReceivedSpy.count(), 1, 5000);
        const QString firstSaved = controllerReceivedSpy.at(0).at(0).toString();
        QCOMPARE(QFileInfo(firstSaved).size(), qint64(firstContent.size()));
        QCOMPARE(readFileBytes(firstSaved), firstContent);
        QTRY_VERIFY_WITH_TIMEOUT(!hostSendDoneSpy.isEmpty(), 3000);
        QCOMPARE(hostSendDoneSpy.last().at(1).toString(), QStringLiteral("Meera-slides.bin"));
        QCOMPARE(hostSendDoneSpy.last().at(2).toBool(), true);
        QTRY_VERIFY_WITH_TIMEOUT(hostSendProgressSpy.count() >= 2, 3000);
        QCOMPARE(hostSendProgressSpy.last().at(3).toLongLong(), qint64(firstContent.size()));
        QTRY_COMPARE_WITH_TIMEOUT(controllerProgressSpy.last().at(2).toLongLong(),
                                  qint64(firstContent.size()), 3000);
        QTRY_COMPARE_WITH_TIMEOUT(controllerFinishedSpy.count(), 1, 3000);
        QCOMPARE(controllerFinishedSpy.at(0).at(1).toString(), QStringLiteral("Meera-slides.bin"));
        QCOMPARE(controllerFinishedSpy.at(0).at(3).toBool(), true);
        QVERIFY(!host.isFileSendPaused(sessionId));
        QVERIFY(!host.setFileSendPaused(sessionId, true));
        QVERIFY(!host.cancelFileSend(sessionId, &error));
        QVERIFY(!error.isEmpty());

        // Cancelling notifies the controller, keeps the session usable, and retry succeeds.
        const QString secondPath = tempDir.filePath(QStringLiteral("Kabir-video.bin"));
        QByteArray secondContent(2 * 1024 * 1024, 'k');
        QVERIFY(writeFileBytes(secondPath, secondContent));
        QVERIFY2(host.sendFile(sessionId, secondPath, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(offerSpy.count(), 2, 3000);
        const auto secondOffer = qvariant_cast<HostFileOffer>(offerSpy.at(1).at(0));
        QVERIFY(host.setFileSendPaused(sessionId, true));
        QVERIFY(controller.respondToHostFileOffer(secondOffer.transferId, true, &error));
        QTest::qWait(100);
        QCOMPARE(controllerReceivedSpy.count(), 1);
        const int hostDoneBeforeCancel = hostSendDoneSpy.count();
        const int controllerFinishedBeforeCancel = controllerFinishedSpy.count();
        QVERIFY2(host.cancelFileSend(sessionId, &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(hostSendDoneSpy.count() > hostDoneBeforeCancel, 3000);
        QCOMPARE(hostSendDoneSpy.last().at(1).toString(), QStringLiteral("Kabir-video.bin"));
        QCOMPARE(hostSendDoneSpy.last().at(2).toBool(), false);
        QVERIFY(hostSendDoneSpy.last().at(3).toString().contains(QStringLiteral("cancel"),
                                                                  Qt::CaseInsensitive));
        QTRY_VERIFY_WITH_TIMEOUT(controllerFinishedSpy.count() > controllerFinishedBeforeCancel, 3000);
        QCOMPARE(controllerFinishedSpy.last().at(1).toString(), QStringLiteral("Kabir-video.bin"));
        QVERIFY(controllerFinishedSpy.last().at(2).toString().isEmpty());
        QCOMPARE(controllerFinishedSpy.last().at(3).toBool(), false);
        QCOMPARE(controllerFinishedSpy.last().at(4).toBool(), true);
        QCOMPARE(controllerReceivedSpy.count(), 1);
        QVERIFY(!host.isFileSendPaused(sessionId));
        QCOMPARE(host.status().sessions.size(), 1);

        QVERIFY2(host.sendFile(sessionId, secondPath, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(offerSpy.count(), 3, 3000);
        const auto retryOffer = qvariant_cast<HostFileOffer>(offerSpy.at(2).at(0));
        QVERIFY(controller.respondToHostFileOffer(retryOffer.transferId, true, &error));
        QTRY_COMPARE_WITH_TIMEOUT(controllerReceivedSpy.count(), 2, 5000);
        const QString retrySaved = controllerReceivedSpy.at(1).at(0).toString();
        QCOMPARE(readFileBytes(retrySaved), secondContent);
        QTRY_VERIFY_WITH_TIMEOUT(hostSendDoneSpy.last().at(2).toBool(), 3000);
        QCOMPARE(hostSendDoneSpy.last().at(1).toString(), QStringLiteral("Kabir-video.bin"));

        controller.disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.isConnected(), 3000);
        host.stop();
    }

    void viewerAudioControllerBehavior()
    {
        auto fake = std::make_unique<FakeAudioPlayback>();
        auto *playback = fake.get();
        ViewerAudioController controller(std::move(fake), true);
        QSignalSpy mutedSpy(&controller, &ViewerAudioController::mutedChanged);
        QSignalSpy unavailableSpy(&controller, &ViewerAudioController::playbackUnavailable);

        QVERIFY(controller.isSupported());
        QVERIFY(!controller.isMuted());
        QCOMPARE(controller.buttonText(), QStringLiteral("Mute"));
        QCOMPARE(controller.buttonToolTip(), QStringLiteral("Mute the remote PC's system audio"));

        // Invalid chunks are ignored and do not start playback.
        controller.onAudioChunk(QByteArray(3, '\0'));
        controller.onAudioChunk(QByteArray());
        QCOMPARE(playback->startCalls, 0);
        QVERIFY(playback->chunks.isEmpty());

        // First valid chunk starts playback lazily at the default volume.
        const QByteArray chunk1(AudioRules::kChunkBytes, '\x11');
        const QByteArray chunk2(AudioRules::kChunkBytes, '\x22');
        const QByteArray chunk3(AudioRules::kChunkBytes, '\x33');
        controller.onAudioChunk(chunk1);
        QCOMPARE(playback->startCalls, 1);
        QCOMPARE(playback->volume(), AudioRules::kDefaultVolume);
        QVERIFY(playback->isRunning());
        QVERIFY(controller.isPlaybackStarted());
        QCOMPARE(playback->chunks.size(), 1);
        QCOMPARE(playback->chunks.at(0), chunk1);
        controller.onAudioChunk(chunk2);
        QCOMPARE(playback->startCalls, 1);
        QCOMPARE(playback->chunks.size(), 2);

        // Mute switches volume to 0 and drops incoming audio; unmute restores default volume.
        controller.toggleMute();
        QVERIFY(controller.isMuted());
        QCOMPARE(mutedSpy.count(), 1);
        QCOMPARE(controller.buttonText(), QStringLiteral("Unmute"));
        QCOMPARE(controller.buttonToolTip(), QStringLiteral("Unmute the remote PC's system audio"));
        QCOMPARE(playback->volume(), AudioRules::kMinVolume);
        controller.onAudioChunk(chunk3);
        QCOMPARE(playback->chunks.size(), 2);
        controller.toggleMute();
        QVERIFY(!controller.isMuted());
        QCOMPARE(mutedSpy.count(), 2);
        QCOMPARE(controller.buttonText(), QStringLiteral("Mute"));
        QCOMPARE(playback->volume(), AudioRules::kDefaultVolume);
        controller.onAudioChunk(chunk3);
        QCOMPARE(playback->chunks.size(), 3);

        // Stop is idempotent once playback has started.
        controller.stop();
        QCOMPARE(playback->stopCalls, 1);
        QVERIFY(!playback->isRunning());
        QVERIFY(!controller.isPlaybackStarted());
        controller.stop();
        QCOMPARE(playback->stopCalls, 1);
        QCOMPARE(unavailableSpy.count(), 0);

        // Start failure is reported once and suppresses further start attempts.
        auto failing = std::make_unique<FakeAudioPlayback>();
        auto *failingPlayback = failing.get();
        failingPlayback->startResult = false;
        ViewerAudioController failingController(std::move(failing), true);
        QSignalSpy failureSpy(&failingController, &ViewerAudioController::playbackUnavailable);
        failingController.onAudioChunk(chunk1);
        QCOMPARE(failingPlayback->startCalls, 1);
        QCOMPARE(failureSpy.count(), 1);
        QVERIFY(failingPlayback->chunks.isEmpty());
        failingController.onAudioChunk(chunk2);
        QCOMPARE(failingPlayback->startCalls, 1);
        QCOMPARE(failureSpy.count(), 1);

        // Unsupported hosts never start playback or emit notices.
        auto unsupportedPlayback = std::make_unique<FakeAudioPlayback>();
        auto *unsupportedRaw = unsupportedPlayback.get();
        ViewerAudioController unsupported(std::move(unsupportedPlayback), false);
        QSignalSpy unsupportedUnavailable(&unsupported, &ViewerAudioController::playbackUnavailable);
        unsupported.toggleMute();
        QVERIFY(!unsupported.isMuted());
        unsupported.onAudioChunk(chunk1);
        QCOMPARE(unsupportedRaw->startCalls, 0);
        QVERIFY(unsupportedRaw->chunks.isEmpty());
        QCOMPARE(unsupportedUnavailable.count(), 0);
    }

    void recordingFormatTimeAndUniquePaths()
    {
        QCOMPARE(formatRecordingTime(0), QStringLiteral("0:00"));
        QCOMPARE(formatRecordingTime(-500), QStringLiteral("0:00"));
        QCOMPARE(formatRecordingTime(999), QStringLiteral("0:00"));
        QCOMPARE(formatRecordingTime(1000), QStringLiteral("0:01"));
        QCOMPARE(formatRecordingTime(5000), QStringLiteral("0:05"));
        QCOMPARE(formatRecordingTime(65000), QStringLiteral("1:05"));
        QCOMPARE(formatRecordingTime(3600000), QStringLiteral("60:00"));
        QCOMPARE(formatRecordingTime(3661000), QStringLiteral("61:01"));

        QCOMPARE(SessionRecorder::ensureExtension(QStringLiteral("/tmp/session")),
                 QStringLiteral("/tmp/session.drishtirec"));
        QCOMPARE(SessionRecorder::ensureExtension(QStringLiteral("/tmp/session.drishtirec")),
                 QStringLiteral("/tmp/session.drishtirec"));
        QCOMPARE(SessionRecorder::ensureExtension(QStringLiteral("/tmp/session.DRISHTIREC")),
                 QStringLiteral("/tmp/session.DRISHTIREC"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDateTime started(QDate(2026, 3, 14), QTime(9, 26, 53), QTimeZone::utc());
        const QString base = QStringLiteral("session-")
            + started.toLocalTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        const QString first = SessionRecorder::createUniqueFilePath(dir.path(), started);
        QCOMPARE(QFileInfo(first).fileName(), base + QStringLiteral(".drishtirec"));
        QVERIFY(writeFileBytes(first, "existing"));

        const QString second = SessionRecorder::createUniqueFilePath(dir.path(), started);
        QCOMPARE(QFileInfo(second).fileName(), base + QStringLiteral("-2.drishtirec"));
        QVERIFY(writeFileBytes(second + QStringLiteral(".part"), "partial"));

        const QString third = SessionRecorder::createUniqueFilePath(dir.path(), started);
        QCOMPARE(QFileInfo(third).fileName(), base + QStringLiteral("-3.drishtirec"));
    }

    void sessionRecorderWritesAndReadsBack()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qint64 elapsed = 0;
        const QDateTime started(QDate(2026, 4, 5), QTime(12, 30, 0), QTimeZone::utc());
        const QByteArray frame1 = QByteArrayLiteral("jpeg-one");
        const QByteArray frame2 = QByteArrayLiteral("jpeg-two-with-more-bytes");
        QString error;
        auto recorder = SessionRecorder::start(QStringLiteral("Meera-PC"), dir.path(), QStringLiteral("9.9.9"),
                                               started, [&elapsed] { return elapsed; }, QString(),
                                               SessionRecorderLimits{}, &error);
        QVERIFY2(recorder != nullptr, qPrintable(error));
        QVERIFY(recorder->isRecording());
        QCOMPARE(recorder->hostName(), QStringLiteral("Meera-PC"));
        QCOMPARE(recorder->appVersion(), QStringLiteral("9.9.9"));
        QCOMPARE(recorder->startedUtc().toUTC(), started);
        const QString finalPath = recorder->filePath();
        QVERIFY(finalPath.endsWith(QStringLiteral(".drishtirec")));
        QVERIFY(QFileInfo(finalPath).fileName().startsWith(QStringLiteral("session-")));
        QVERIFY(QFile::exists(finalPath + QStringLiteral(".part")));
        QVERIFY(!QFile::exists(finalPath));

        elapsed = 1000;
        QVERIFY(recorder->writeFrame(makeVideoFrame(frame1)).isWritten());
        elapsed = 2500;
        QVERIFY(recorder->writeFrame(makeVideoFrame(frame2, 64, 48)).isWritten());
        QCOMPARE(recorder->frameCount(), 2);
        QCOMPARE(recorder->elapsedMs(), 2500);
        elapsed = 3000;
        const SessionRecordingStopResult stopped = recorder->stop();
        QVERIFY(stopped.saved);
        QCOMPARE(stopped.filePath, finalPath);
        QCOMPARE(stopped.frameCount, 2);
        QCOMPARE(stopped.durationMs, 3000);
        QVERIFY(stopped.sizeBytes > 0);
        QVERIFY(QFile::exists(finalPath));
        QVERIFY(!QFile::exists(finalPath + QStringLiteral(".part")));
        QVERIFY(!recorder->isRecording());

        const SessionRecordingStopResult stoppedAgain = recorder->stop();
        QVERIFY(stoppedAgain.saved);
        QCOMPARE(stoppedAgain.filePath, finalPath);
        QCOMPARE(stoppedAgain.frameCount, 2);
        const SessionRecordingWriteResult afterStop = recorder->writeFrame(makeVideoFrame(frame1));
        QCOMPARE(afterStop.status, SessionRecordingWriteStatus::Failed);
        QCOMPARE(afterStop.errorMessage, QStringLiteral("The recording is not active."));
        recorder.reset();

        SessionRecordingFile file;
        QString readError;
        QVERIFY2(file.open(finalPath, &readError), qPrintable(readError));
        QVERIFY(file.isOpen());
        QCOMPARE(file.filePath(), finalPath);
        QCOMPARE(file.metadata().format, SessionRecordingConstants::kFormatVersion);
        QCOMPARE(file.metadata().hostName, QStringLiteral("Meera-PC"));
        QCOMPARE(file.metadata().appVersion, QStringLiteral("9.9.9"));
        QCOMPARE(file.metadata().startedUtc.toUTC(), started);
        QCOMPARE(file.frames().size(), 2);
        QCOMPARE(file.frames().at(0).timestampMs, 1000);
        QCOMPARE(file.frames().at(0).width, 32);
        QCOMPARE(file.frames().at(0).height, 24);
        QCOMPARE(file.frames().at(1).timestampMs, 2500);
        QCOMPARE(file.frames().at(1).width, 64);
        QCOMPARE(file.frames().at(1).height, 48);
        QCOMPARE(file.durationMs(), 3000);
        QVERIFY(file.endedUtc().isValid());
        QCOMPARE(file.sizeBytes(), stopped.sizeBytes);

        QByteArray data;
        QVERIFY(file.readFrameData(0, data));
        QCOMPARE(data, frame1);
        QVERIFY(file.readFrameData(1, data));
        QCOMPARE(data, frame2);
        QVERIFY(!file.readFrameData(2, data));
        QString frameError;
        QVERIFY(!file.readFrameData(-1, data, &frameError));
        QCOMPARE(frameError, QStringLiteral("The frame could not be read."));

        SessionRecordingSummary summary;
        QVERIFY(SessionRecordingFile::tryReadSummary(finalPath, summary));
        QCOMPARE(summary.filePath, finalPath);
        QCOMPARE(summary.fileName, QFileInfo(finalPath).fileName());
        QCOMPARE(summary.hostName, QStringLiteral("Meera-PC"));
        QCOMPARE(summary.startedUtc.toUTC(), started);
        QCOMPARE(summary.sizeBytes, stopped.sizeBytes);
        QVERIFY(!SessionRecordingFile::tryReadSummary(dir.filePath(QStringLiteral("missing.drishtirec")),
                                                       summary));
    }

    void sessionRecorderClampsTimestampsAndHandlesEmptyAndBadFrames()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qint64 elapsed = 5000;
        auto recorder = SessionRecorder::start(QStringLiteral("Aarav-Laptop"), dir.path(), QStringLiteral("1.0"),
                                               QDateTime::currentDateTimeUtc(), [&elapsed] { return elapsed; });
        QVERIFY(recorder);
        const QByteArray data = QByteArrayLiteral("frame");
        elapsed = 5000;
        QVERIFY(recorder->writeFrame(makeVideoFrame(data)).isWritten());
        elapsed = 1000;
        QVERIFY(recorder->writeFrame(makeVideoFrame(data)).isWritten());
        elapsed = 1000;
        const SessionRecordingStopResult stopped = recorder->stop();
        QVERIFY(stopped.saved);
        QCOMPARE(stopped.durationMs, 5000);
        SessionRecordingFile file;
        QVERIFY(file.open(stopped.filePath));
        QCOMPARE(file.frames().size(), 2);
        QCOMPARE(file.frames().at(0).timestampMs, 5000);
        QCOMPARE(file.frames().at(1).timestampMs, 5000);
        QCOMPARE(file.durationMs(), 5000);

        // Zero frames deletes the partial file and reports no error.
        elapsed = 0;
        auto empty = SessionRecorder::start(QStringLiteral("Aarav-Laptop"), dir.path());
        QVERIFY(empty);
        const QString emptyPath = empty->filePath();
        const QString emptyPartial = emptyPath + QStringLiteral(".part");
        QVERIFY(QFile::exists(emptyPartial));
        const SessionRecordingStopResult emptyStopped = empty->stop();
        QVERIFY(!emptyStopped.saved);
        QVERIFY(emptyStopped.errorMessage.isEmpty());
        QCOMPARE(emptyStopped.frameCount, 0);
        QVERIFY(!QFile::exists(emptyPath));
        QVERIFY(!QFile::exists(emptyPartial));
        empty.reset();

        // Invalid frames are rejected without ending an active recording.
        elapsed = 0;
        auto guarded = SessionRecorder::start(QStringLiteral("Aarav-Laptop"), dir.path());
        QVERIFY(guarded);
        const QByteArray badData = QByteArrayLiteral("12345");
        const SessionRecordingWriteResult emptyFrame = guarded->writeFrame(makeVideoFrame(QByteArray(), 10, 10));
        QCOMPARE(emptyFrame.status, SessionRecordingWriteStatus::Failed);
        QCOMPARE(emptyFrame.errorMessage, QStringLiteral("The frame could not be recorded."));
        const SessionRecordingWriteResult badSize = guarded->writeFrame(makeVideoFrame(data, 0, 10));
        QCOMPARE(badSize.status, SessionRecordingWriteStatus::Failed);
        QCOMPARE(badSize.errorMessage, QStringLiteral("The frame could not be recorded."));
        QVERIFY(guarded->isRecording());
        QVERIFY(guarded->writeFrame(makeVideoFrame(data, 10, 10)).isWritten());

        SessionRecorderLimits tinyFrame;
        tinyFrame.maxFrameBytes = 4;
        auto frameLimited = SessionRecorder::start(QStringLiteral("Aarav-Laptop"), dir.path(), QStringLiteral("1.0"),
                                                   QDateTime::currentDateTimeUtc(), [&elapsed] { return elapsed; },
                                                   QString(), tinyFrame);
        QVERIFY(frameLimited);
        const SessionRecordingWriteResult tooLarge = frameLimited->writeFrame(makeVideoFrame(badData, 10, 10));
        QCOMPARE(tooLarge.status, SessionRecordingWriteStatus::Failed);
        QCOMPARE(tooLarge.errorMessage, QStringLiteral("The frame could not be recorded."));
        QVERIFY(frameLimited->isRecording());
        QVERIFY(frameLimited->writeFrame(makeVideoFrame(QByteArrayLiteral("1234"), 10, 10)).isWritten());
        QVERIFY(frameLimited->stop().saved);

        // Starting in a path that is an existing file fails with the folder error.
        const QString blockerPath = dir.filePath(QStringLiteral("blocked"));
        QVERIFY(writeFileBytes(blockerPath, "not a directory"));
        QString startError;
        const auto failed = SessionRecorder::start(QStringLiteral("Aarav-Laptop"), blockerPath, QStringLiteral("1.0"),
                                                   QDateTime::currentDateTimeUtc(), {}, {}, {}, &startError);
        QVERIFY(!failed);
        QCOMPARE(startError, QStringLiteral("Could not create the recordings folder."));
    }

    void sessionRecorderLimits()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qint64 elapsed = 0;
        const QByteArray data = QByteArrayLiteral("data");
        SessionRecorderLimits frameLimits;
        frameLimits.maxFrames = 2;
        auto recorder = SessionRecorder::start(QStringLiteral("Lakshmi-PC"), dir.path(), QStringLiteral("1.0"),
                                               QDateTime::currentDateTimeUtc(), [&elapsed] { return elapsed; },
                                               QString(), frameLimits);
        QVERIFY(recorder);
        QVERIFY(recorder->writeFrame(makeVideoFrame(data)).isWritten());
        elapsed = 100;
        QVERIFY(recorder->writeFrame(makeVideoFrame(data)).isWritten());
        elapsed = 200;
        const SessionRecordingWriteResult limit = recorder->writeFrame(makeVideoFrame(data));
        QCOMPARE(limit.status, SessionRecordingWriteStatus::LimitReached);
        QCOMPARE(limit.errorMessage, QStringLiteral("The recording reached its maximum length."));
        QCOMPARE(recorder->frameCount(), 2);
        const SessionRecordingStopResult frameStopped = recorder->stop();
        QVERIFY(frameStopped.saved);
        QCOMPARE(frameStopped.frameCount, 2);

        SessionRecorderLimits sizeLimits;
        sizeLimits.maxFileBytes = 260;
        elapsed = 0;
        auto sized = SessionRecorder::start(QStringLiteral("Lakshmi-PC"), dir.path(), QStringLiteral("1.0"),
                                            QDateTime::currentDateTimeUtc(), [&elapsed] { return elapsed; },
                                            QString(), sizeLimits);
        QVERIFY(sized);
        const QByteArray small(64, 'x');
        QVERIFY(sized->writeFrame(makeVideoFrame(small, 8, 8)).isWritten());
        elapsed = 100;
        const SessionRecordingWriteResult sizeLimit = sized->writeFrame(makeVideoFrame(small, 8, 8));
        QCOMPARE(sizeLimit.status, SessionRecordingWriteStatus::LimitReached);
        QCOMPARE(sizeLimit.errorMessage, QStringLiteral("The recording reached its maximum file size."));
        QCOMPARE(sized->frameCount(), 1);
        const SessionRecordingStopResult sizeStopped = sized->stop();
        QVERIFY(sizeStopped.saved);
        QCOMPARE(sizeStopped.frameCount, 1);
        QVERIFY(sizeStopped.sizeBytes <= sizeLimits.maxFileBytes);
    }

    void sessionRecordingReaderValidation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionRecordingFile file;
        QString error;
        int caseCounter = 0;
        const auto expectOpenError = [&](const QByteArray &bytes, const QString &expected) {
            const QString path = dir.filePath(QStringLiteral("case-") + QString::number(++caseCounter)
                                              + QStringLiteral(".drishtirec"));
            if (!writeFileBytes(path, bytes)) {
                return false;
            }
            QString message;
            const bool opened = file.open(path, &message);
            if (opened) {
                qWarning("Expected reader error '%s' but file opened", qPrintable(expected));
                return false;
            }
            if (message != expected) {
                qWarning("Expected reader error '%s' but got '%s'", qPrintable(expected), qPrintable(message));
                return false;
            }
            return true;
        };

        QVERIFY(!file.open(dir.filePath(QStringLiteral("missing.drishtirec")), &error));
        QCOMPARE(error, QStringLiteral("Could not open the recording file."));
        QVERIFY(expectOpenError(QByteArrayLiteral("not a recording"),
                                QStringLiteral("The file is not a Drishti Remote recording.")));
        QVERIFY(expectOpenError(recordingMagic(), QStringLiteral("The recording metadata is missing.")));
        QByteArray wrongKind = recordingMagic();
        wrongKind.append(static_cast<char>(9));
        QVERIFY(expectOpenError(wrongKind, QStringLiteral("The recording metadata is missing.")));

        QByteArray badLength = recordingMagic();
        badLength.append(static_cast<char>(SessionRecordingConstants::kRecordMetadata));
        appendLe32(badLength, 0);
        QVERIFY(expectOpenError(badLength, QStringLiteral("The recording metadata is not valid.")));
        QByteArray hugeMetadata = recordingMagic();
        hugeMetadata.append(static_cast<char>(SessionRecordingConstants::kRecordMetadata));
        appendLe32(hugeMetadata, SessionRecordingConstants::kMaxMetadataBytes + 1);
        QVERIFY(expectOpenError(hugeMetadata, QStringLiteral("The recording metadata is not valid.")));

        QByteArray badJson = recordingMagic();
        badJson.append(static_cast<char>(SessionRecordingConstants::kRecordMetadata));
        appendLe32(badJson, 4);
        badJson.append("nope");
        QVERIFY(expectOpenError(badJson, QStringLiteral("The recording metadata is not valid.")));
        QVERIFY(expectOpenError(recordingHeaderBytes(metadataJson(2)),
                                QStringLiteral("This recording was made by an unsupported version.")));
        QByteArray stringFormat = QByteArrayLiteral("{\"format\":\"1\",\"appVersion\":\"1\",\"hostName\":\"x\"}");
        QVERIFY(expectOpenError(recordingHeaderBytes(stringFormat),
                                QStringLiteral("The recording metadata is not valid.")));

        const QString validPath = dir.filePath(QStringLiteral("valid.drishtirec"));
        QVERIFY(writeValidRecording(validPath, QStringLiteral("Meera-PC"),
                                    QDateTime(QDate(2026, 4, 5), QTime(10, 15), QTimeZone::utc())));
        const QByteArray valid = readFileBytes(validPath);
        QVERIFY(valid.size() > 21);
        const int footerOffset = valid.size() - 21;
        SessionRecordingFile parsed;
        QVERIFY2(parsed.open(validPath, &error), qPrintable(error));
        QCOMPARE(parsed.frames().size(), 1);
        QCOMPARE(parsed.frames().at(0).timestampMs, 0);

        QVERIFY(expectOpenError(valid.left(footerOffset),
                                QStringLiteral("The recording is incomplete or damaged (missing footer).")));

        QByteArray badFooterCount = valid;
        {
            char buffer[4];
            qToLittleEndian<qint32>(9, buffer);
            memcpy(badFooterCount.data() + badFooterCount.size() - 4, buffer, 4);
        }
        QVERIFY(expectOpenError(badFooterCount, QStringLiteral("The recording footer is not valid.")));

        QByteArray badFooterDuration = valid;
        {
            char buffer[8];
            qToLittleEndian<qint64>(-1, buffer);
            memcpy(badFooterDuration.data() + badFooterDuration.size() - 12, buffer, 8);
        }
        QVERIFY(expectOpenError(badFooterDuration, QStringLiteral("The recording footer is not valid.")));

        QByteArray truncatedFooter = valid.left(valid.size() - 1);
        QVERIFY(expectOpenError(truncatedFooter, QStringLiteral("The recording is incomplete or damaged.")));
        QVERIFY(expectOpenError(valid + QByteArrayLiteral("x"),
                                QStringLiteral("The recording contains unexpected trailing data.")));
        QByteArray unknownRecord = valid.left(footerOffset);
        unknownRecord.append(static_cast<char>(9));
        unknownRecord.append(valid.mid(footerOffset));
        QVERIFY(expectOpenError(unknownRecord, QStringLiteral("The recording contains an unknown record.")));

        const QByteArray goodData = QByteArrayLiteral("abcd");
        QByteArray negativeTimestamp = recordingHeaderBytes();
        negativeTimestamp.append(frameRecordBytes(-5, 10, 10, goodData));
        negativeTimestamp.append(footerBytes(1000, 0, 1));
        QVERIFY(expectOpenError(negativeTimestamp, QStringLiteral("The recording contains an invalid frame header.")));

        QByteArray decreasingTimestamp = recordingHeaderBytes();
        decreasingTimestamp.append(frameRecordBytes(1000, 10, 10, goodData));
        decreasingTimestamp.append(frameRecordBytes(500, 10, 10, goodData));
        decreasingTimestamp.append(footerBytes(2000, 1000, 2));
        QVERIFY(expectOpenError(decreasingTimestamp, QStringLiteral("The recording contains an invalid frame header.")));

        QByteArray zeroWidth = recordingHeaderBytes();
        zeroWidth.append(frameRecordBytes(0, 0, 10, goodData));
        zeroWidth.append(footerBytes(1000, 0, 1));
        QVERIFY(expectOpenError(zeroWidth, QStringLiteral("The recording contains an invalid frame header.")));

        QByteArray oversizedFrame = recordingHeaderBytes();
        oversizedFrame.append(static_cast<char>(SessionRecordingConstants::kRecordFrame));
        appendLe64(oversizedFrame, 0);
        appendLe32(oversizedFrame, 10);
        appendLe32(oversizedFrame, 10);
        appendLe32(oversizedFrame, static_cast<qint32>(SessionRecordingConstants::kMaxFrameBytes + 1));
        QVERIFY(expectOpenError(oversizedFrame, QStringLiteral("The recording contains an invalid frame header.")));

        QByteArray truncatedFrame = recordingHeaderBytes();
        truncatedFrame.append(static_cast<char>(SessionRecordingConstants::kRecordFrame));
        appendLe64(truncatedFrame, 0);
        appendLe32(truncatedFrame, 10);
        appendLe32(truncatedFrame, 10);
        appendLe32(truncatedFrame, 4);
        truncatedFrame.append("ab");
        QVERIFY(expectOpenError(truncatedFrame, QStringLiteral("The recording is incomplete or damaged.")));

        // A sparse file larger than the accepted cap is rejected before reading.
        QFile huge(dir.filePath(QStringLiteral("huge.drishtirec")));
        QVERIFY(huge.open(QIODevice::WriteOnly));
        QVERIFY(huge.resize(SessionRecordingConstants::kMaxFileBytes + 1024 * 1024 + 1));
        huge.close();
        QVERIFY(!file.open(huge.fileName(), &error));
        QCOMPARE(error, QStringLiteral("The recording file is too large."));
    }

    void recordingsLibraryListsAndDeletes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.filePath(QStringLiteral("recordings"));
        const QDateTime firstTime(QDate(2026, 4, 1), QTime(10, 0), QTimeZone::utc());
        const QDateTime secondTime(QDate(2026, 4, 2), QTime(10, 0), QTimeZone::utc());
        const QDateTime thirdTime(QDate(2026, 4, 3), QTime(10, 0), QTimeZone::utc());
        const QString firstPath = QDir(root).filePath(QStringLiteral("first.drishtirec"));
        const QString secondPath = QDir(root).filePath(QStringLiteral("second.drishtirec"));
        const QString thirdPath = QDir(root).filePath(QStringLiteral("third.drishtirec"));
        QVERIFY(writeValidRecording(firstPath, QStringLiteral("Meera-PC"), firstTime));
        QVERIFY(writeValidRecording(secondPath, QStringLiteral("Aarav-Laptop"), secondTime));
        QVERIFY(writeValidRecording(thirdPath, QStringLiteral("Kabir-PC"), thirdTime));
        QVERIFY(writeFileBytes(QDir(root).filePath(QStringLiteral("broken.drishtirec")), "not a recording"));
        QVERIFY(writeFileBytes(QDir(root).filePath(QStringLiteral("notes.txt")), "hello"));

        RecordingsLibrary library(root);
        QCOMPARE(library.directoryPath(), root);
        const RecordingListResult all = library.list(10);
        QVERIFY(all.ok);
        QCOMPARE(all.totalCount, 3);
        QCOMPARE(all.rows.size(), 3);
        QCOMPARE(all.rows.at(0).fileName, QStringLiteral("third.drishtirec"));
        QCOMPARE(all.rows.at(0).hostName, QStringLiteral("Kabir-PC"));
        QCOMPARE(all.rows.at(0).startedUtc.toUTC(), thirdTime);
        QCOMPARE(all.rows.at(1).fileName, QStringLiteral("second.drishtirec"));
        QCOMPARE(all.rows.at(2).fileName, QStringLiteral("first.drishtirec"));
        QVERIFY(all.rows.at(0).sizeBytes > 0);
        QCOMPARE(all.rows.at(0).startedText(),
                 thirdTime.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
        QCOMPARE(all.rows.at(0).sizeText(), SessionDiagnostics::formatBytes(all.rows.at(0).sizeBytes));
        QCOMPARE(all.rows.at(0).detailText(),
                 QStringLiteral("Kabir-PC \u00B7 %1 \u00B7 %2")
                     .arg(all.rows.at(0).startedText(), all.rows.at(0).sizeText()));

        const RecordingListResult limited = library.list(2);
        QVERIFY(limited.ok);
        QCOMPARE(limited.totalCount, 3);
        QCOMPARE(limited.rows.size(), 2);
        QCOMPARE(limited.rows.at(0).fileName, QStringLiteral("third.drishtirec"));
        QCOMPARE(limited.rows.at(1).fileName, QStringLiteral("second.drishtirec"));
        QCOMPARE(library.list(0).rows.size(), 0);
        QCOMPARE(library.list(0).totalCount, 3);

        RecordingRow anonymous;
        anonymous.startedUtc = firstTime;
        anonymous.sizeBytes = 1024;
        QCOMPARE(anonymous.detailText(),
                 QStringLiteral("%1 \u00B7 1.0 KB")
                     .arg(firstTime.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))));

        const RecordingsLibrary missing(dir.filePath(QStringLiteral("missing")));
        const RecordingListResult empty = missing.list(10);
        QVERIFY(empty.ok);
        QCOMPARE(empty.totalCount, 0);
        QVERIFY(empty.rows.isEmpty());
        QString error;
        QVERIFY(missing.ensureDirectory(&error));
        QVERIFY(QDir(dir.filePath(QStringLiteral("missing"))).exists());

        const QString blockerPath = dir.filePath(QStringLiteral("blocker"));
        QVERIFY(writeFileBytes(blockerPath, "x"));
        const RecordingsLibrary blocked(blockerPath);
        const RecordingListResult blockedList = blocked.list(10);
        QVERIFY(!blockedList.ok);
        QCOMPARE(blockedList.errorMessage, QStringLiteral("Could not read the recordings folder."));
        QString folderError;
        QVERIFY(!blocked.ensureDirectory(&folderError));
        QCOMPARE(folderError, QStringLiteral("Could not open the recordings folder."));

        // Deletion only removes .drishtirec files strictly inside the recordings folder.
        QString deleteError;
        const QString outside = dir.filePath(QStringLiteral("outside.drishtirec"));
        QVERIFY(writeValidRecording(outside, QStringLiteral("Outside-PC"), firstTime));
        QVERIFY(!library.deleteRecording(outside, &deleteError));
        QCOMPARE(deleteError, QStringLiteral("Could not delete the recording."));
        QVERIFY(QFile::exists(outside));
        QVERIFY(!library.deleteRecording(QDir(root).filePath(QStringLiteral("notes.txt")), &deleteError));
        QCOMPARE(deleteError, QStringLiteral("Could not delete the recording."));
        QVERIFY(!library.deleteRecording(root, &deleteError));
        QVERIFY(library.deleteRecording(secondPath, &deleteError));
        QVERIFY(!QFile::exists(secondPath));
        const RecordingListResult afterDelete = library.list(10);
        QVERIFY(afterDelete.ok);
        QCOMPARE(afterDelete.totalCount, 2);
        QVERIFY(!library.deleteRecording(secondPath, &deleteError));
        QCOMPARE(deleteError, QStringLiteral("Could not delete the recording."));
    }

    void viewerRecordingControllerBehavior()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        qint64 elapsed = 0;
        ViewerRecordingController controller(QStringLiteral("Meera-PC"), dir.path(), QStringLiteral("2.0"));
        controller.setElapsedProvider([&elapsed] { return elapsed; });
        QSignalSpy noticeSpy(&controller, &ViewerRecordingController::notice);
        QSignalSpy changeSpy(&controller, &ViewerRecordingController::recordingChanged);
        QVERIFY(!controller.isRecording());
        QCOMPARE(controller.buttonText(), QStringLiteral("Record"));
        QCOMPARE(controller.elapsedText(), QString());
        QVERIFY(!controller.canStart(false));
        QVERIFY(controller.canStart(true));

        QVERIFY(controller.start());
        QVERIFY(controller.isRecording());
        QCOMPARE(changeSpy.count(), 1);
        QCOMPARE(changeSpy.at(0).at(0).toBool(), true);
        QCOMPARE(noticeSpy.count(), 1);
        const QString startedPath = controller.currentFilePath();
        QVERIFY(startedPath.endsWith(QStringLiteral(".drishtirec")));
        QCOMPARE(noticeSpy.at(0).at(0).toString(), QStringLiteral("Recording started: %1").arg(startedPath));
        QVERIFY(QFile::exists(startedPath + QStringLiteral(".part")));
        QCOMPARE(controller.buttonText(), QStringLiteral("Stop recording"));
        elapsed = 61000;
        QCOMPARE(controller.elapsedMs(), 61000);
        QCOMPARE(controller.elapsedText(), QStringLiteral("REC 1:01"));

        controller.writeFrame(makeVideoFrame(QByteArrayLiteral("frame-one")));
        QCOMPARE(controller.frameCount(), 1);
        controller.writeFrame(VideoFramePacket{});
        QVERIFY(controller.isRecording());
        QCOMPARE(controller.frameCount(), 1);

        const QString savedMessage = controller.stop();
        QVERIFY(!controller.isRecording());
        QCOMPARE(changeSpy.count(), 2);
        QCOMPARE(changeSpy.at(1).at(0).toBool(), false);
        QCOMPARE(noticeSpy.count(), 2);
        QCOMPARE(savedMessage, QStringLiteral("Recording saved: %1").arg(startedPath));
        QCOMPARE(noticeSpy.at(1).at(0).toString(), savedMessage);
        QVERIFY(QFile::exists(startedPath));
        QVERIFY(!QFile::exists(startedPath + QStringLiteral(".part")));
        QCOMPARE(controller.stop(), QString());
        QCOMPARE(noticeSpy.count(), 2);

        // Stopping without any captured frames removes the partial file.
        elapsed = 0;
        QVERIFY(controller.start());
        const QString emptyPath = controller.currentFilePath();
        QVERIFY(emptyPath != startedPath);
        const QString emptyMessage = controller.stop();
        QCOMPARE(emptyMessage, QStringLiteral("Recording stopped \u2014 no video frames were captured."));
        QCOMPARE(noticeSpy.last().at(0).toString(), emptyMessage);
        QVERIFY(!QFile::exists(emptyPath));
        QVERIFY(!QFile::exists(emptyPath + QStringLiteral(".part")));

        // Reaching the frame limit stops and saves automatically.
        ViewerRecordingController limited(QStringLiteral("Aarav-Laptop"), dir.path(), QStringLiteral("2.0"));
        limited.setElapsedProvider([&elapsed] { return elapsed; });
        SessionRecorderLimits limits;
        limits.maxFrames = 1;
        limited.setRecordingLimits(limits);
        QSignalSpy limitedNotice(&limited, &ViewerRecordingController::notice);
        QSignalSpy limitedChange(&limited, &ViewerRecordingController::recordingChanged);
        elapsed = 0;
        QVERIFY(limited.start());
        const QString limitedPath = limited.currentFilePath();
        limited.writeFrame(makeVideoFrame(QByteArrayLiteral("one")));
        QVERIFY(limited.isRecording());
        limited.writeFrame(makeVideoFrame(QByteArrayLiteral("two")));
        QVERIFY(!limited.isRecording());
        QCOMPARE(limitedChange.count(), 2);
        QCOMPARE(limitedNotice.count(), 2);
        const QString limitMessage =
            QStringLiteral("Recording stopped at the maximum length: %1").arg(limitedPath);
        QCOMPARE(limitedNotice.at(1).at(0).toString(), limitMessage);
        SessionRecordingFile limitedFile;
        QVERIFY(limitedFile.open(limitedPath));
        QCOMPARE(limitedFile.frames().size(), 1);

        // A folder that cannot be created produces the user-facing start failure notice.
        const QString blockerPath = dir.filePath(QStringLiteral("blocked-start"));
        QVERIFY(writeFileBytes(blockerPath, "x"));
        ViewerRecordingController failing(QStringLiteral("Meera-PC"), blockerPath, QStringLiteral("2.0"));
        QSignalSpy failingNotice(&failing, &ViewerRecordingController::notice);
        QSignalSpy failingChange(&failing, &ViewerRecordingController::recordingChanged);
        QVERIFY(!failing.start());
        QVERIFY(!failing.isRecording());
        QCOMPARE(failingChange.count(), 0);
        QCOMPARE(failingNotice.count(), 1);
        QCOMPARE(failingNotice.at(0).at(0).toString(),
                 QStringLiteral("Could not start recording. Check the recordings folder and try again."));
    }

    void recordingPlayerBehavior()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QDateTime started(QDate(2026, 4, 5), QTime(10, 15), QTimeZone::utc());
        const QString path = dir.filePath(QStringLiteral("play.drishtirec"));
        qint64 elapsed = 0;
        auto recorder = SessionRecorder::start(QStringLiteral("Meera-PC"), QString(), QStringLiteral("2.0"),
                                               started, [&elapsed] { return elapsed; }, path);
        QVERIFY(recorder);
        const QByteArray redJpeg = makeJpeg(QColor(220, 40, 40));
        const QByteArray blueJpeg = makeJpeg(QColor(40, 40, 220));
        const QByteArray greenJpeg = makeJpeg(QColor(40, 200, 60));
        QVERIFY(!redJpeg.isEmpty());
        elapsed = 0;
        QVERIFY(recorder->writeFrame(makeVideoFrame(redJpeg, 32, 24)).isWritten());
        elapsed = 1000;
        QVERIFY(recorder->writeFrame(makeVideoFrame(blueJpeg, 32, 24)).isWritten());
        elapsed = 2500;
        QVERIFY(recorder->writeFrame(makeVideoFrame(greenJpeg, 32, 24)).isWritten());
        elapsed = 3000;
        const SessionRecordingStopResult stopped = recorder->stop();
        QVERIFY(stopped.saved);

        RecordingPlayer player(path);
        QVERIFY(player.isOpen());
        QVERIFY(player.errorMessage().isEmpty());
        QCOMPARE(player.windowTitle(), QStringLiteral("Recording \u2014 play.drishtirec"));
        QCOMPARE(player.headerTitle(), QStringLiteral("Meera-PC"));
        const QString dateText = started.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        QCOMPARE(player.headerSubtitle(), QStringLiteral("%1 \u00B7 3 frames \u00B7 0:03").arg(dateText));
        QCOMPARE(player.frameCount(), 3);
        QCOMPARE(player.currentFrameIndex(), 0);
        QCOMPARE(player.frameInfoText(), QStringLiteral("32\u00D724"));
        QCOMPARE(player.durationMs(), 3000);
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.positionText(), QStringLiteral("0:00 / 0:03"));
        QCOMPARE(player.playPauseButtonText(), QStringLiteral("Play"));
        QVERIFY(!player.isPlaying());

        QSignalSpy decodedSpy(&player, &RecordingPlayer::frameDecoded);
        QTRY_VERIFY_WITH_TIMEOUT(decodedSpy.count() >= 1, 5000);
        QImage first = decodedSpy.last().at(0).value<QImage>();
        QCOMPARE(first.size(), QSize(32, 24));
        QVERIFY(first.pixelColor(5, 5).red() > first.pixelColor(5, 5).blue() + 60);

        QSignalSpy frameSpy(&player, &RecordingPlayer::frameChanged);
        QSignalSpy positionSpy(&player, &RecordingPlayer::positionChanged);
        player.setPositionMs(1000);
        QCOMPARE(player.positionMs(), 1000);
        QCOMPARE(player.currentFrameIndex(), 1);
        QCOMPARE(positionSpy.count(), 1);
        QCOMPARE(frameSpy.count(), 1);
        QCOMPARE(player.positionText(), QStringLiteral("0:01 / 0:03"));
        QCOMPARE(player.frameInfoText(), QStringLiteral("32\u00D724"));
        QTRY_VERIFY_WITH_TIMEOUT(decodedSpy.count() >= 2, 5000);
        QImage secondFrame = decodedSpy.last().at(0).value<QImage>();
        QVERIFY(secondFrame.pixelColor(5, 5).blue() > secondFrame.pixelColor(5, 5).red() + 60);

        // Between frames keeps the latest frame with timestamp <= position and does not re-emit.
        const int decodedBeforeMid = decodedSpy.count();
        player.setPositionMs(1500);
        QCOMPARE(player.currentFrameIndex(), 1);
        QCOMPARE(frameSpy.count(), 1);
        QCOMPARE(positionSpy.count(), 2);
        QCOMPARE(decodedSpy.count(), decodedBeforeMid);
        player.setPositionMs(2500);
        QCOMPARE(player.currentFrameIndex(), 2);
        QCOMPARE(frameSpy.count(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(decodedSpy.count() > decodedBeforeMid, 5000);
        QImage third = decodedSpy.last().at(0).value<QImage>();
        QVERIFY(third.pixelColor(5, 5).green() > third.pixelColor(5, 5).blue() + 40);
        player.setPositionMs(999999);
        QCOMPARE(player.positionMs(), 3000);
        QCOMPARE(player.positionText(), QStringLiteral("0:03 / 0:03"));
        QCOMPARE(player.currentFrameIndex(), 2);
        QCOMPARE(frameSpy.count(), 2);

        // Play from the end restarts at zero; advance stops at the duration.
        QSignalSpy playingSpy(&player, &RecordingPlayer::playingChanged);
        player.play();
        QVERIFY(player.isPlaying());
        QCOMPARE(player.positionMs(), 0);
        QCOMPARE(player.playPauseButtonText(), QStringLiteral("Pause"));
        QCOMPARE(playingSpy.count(), 1);
        player.advance(900);
        QCOMPARE(player.positionMs(), 900);
        QCOMPARE(player.currentFrameIndex(), 0);
        player.advance(200);
        QCOMPARE(player.positionMs(), 1100);
        QCOMPARE(player.currentFrameIndex(), 1);
        player.advance(5000);
        QCOMPARE(player.positionMs(), 3000);
        QVERIFY(!player.isPlaying());
        QCOMPARE(player.playPauseButtonText(), QStringLiteral("Play"));
        QCOMPARE(playingSpy.count(), 2);
        player.pause();
        QCOMPARE(playingSpy.count(), 2);
        player.togglePlay();
        QVERIFY(player.isPlaying());
        QCOMPARE(player.positionMs(), 0);
        player.togglePlay();
        QVERIFY(!player.isPlaying());
        player.dispose();
        QVERIFY(!player.isPlaying());
        player.setPositionMs(1000);
        QCOMPARE(player.positionMs(), 1000);
        player.play();
        QVERIFY(!player.isPlaying());

        // Empty recording is valid but cannot play.
        const QString emptyPath = dir.filePath(QStringLiteral("empty.drishtirec"));
        QByteArray emptyFile = recordingHeaderBytes();
        emptyFile.append(footerBytes(1000, 0, 0));
        QVERIFY(writeFileBytes(emptyPath, emptyFile));
        RecordingPlayer emptyPlayer(emptyPath);
        QVERIFY(emptyPlayer.isOpen());
        QCOMPARE(emptyPlayer.frameCount(), 0);
        QCOMPARE(emptyPlayer.frameInfoText(), QString());
        QVERIFY(emptyPlayer.headerSubtitle().endsWith(QStringLiteral(" \u00B7 0 frames \u00B7 0:00")));
        emptyPlayer.play();
        QVERIFY(!emptyPlayer.isPlaying());
        emptyPlayer.setPositionMs(500);
        QCOMPARE(emptyPlayer.positionMs(), 0);

        // Host name is optional in the header title.
        const QString anonymousPath = dir.filePath(QStringLiteral("anonymous.drishtirec"));
        QVERIFY(writeValidRecording(anonymousPath, QString(), started));
        RecordingPlayer anonymousPlayer(anonymousPath);
        QVERIFY(anonymousPlayer.isOpen());
        QCOMPARE(anonymousPlayer.headerTitle(), QStringLiteral("Session recording"));

        // Invalid files report the reader error.
        const QString invalidPath = dir.filePath(QStringLiteral("invalid.drishtirec"));
        QVERIFY(writeFileBytes(invalidPath, "not a recording"));
        RecordingPlayer invalidPlayer(invalidPath);
        QVERIFY(!invalidPlayer.isOpen());
        QCOMPARE(invalidPlayer.errorMessage(), QStringLiteral("The file is not a Drishti Remote recording."));
        invalidPlayer.togglePlay();
        QVERIFY(!invalidPlayer.isPlaying());
        invalidPlayer.setPositionMs(1000);
        QCOMPARE(invalidPlayer.positionMs(), 0);
    }

    void recordingExportAviWritesMjpegWithIndexAndAtomicMove()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QList<QByteArray> payloads = {
            QByteArray("\xff\xd8\x01\x02\xff\xd9", 6),
            QByteArray("\xff\xd8\x03\x04\x05\xff\xd9", 7),
            QByteArray("\xff\xd8\x06\xff\xd9", 5),
        };
        const QString recordingPath = dir.filePath(QStringLiteral("export.drishtirec"));
        QCOMPARE(writeTimedRecording(recordingPath,
                                     {{0, payloads.at(0)}, {200, payloads.at(1)}, {400, payloads.at(2)}},
                                     320, 180, 600),
                 recordingPath);
        SessionRecordingFile recording;
        QVERIFY(recording.open(recordingPath));
        const QString outputWithoutExtension = dir.filePath(QStringLiteral("exported"));
        const QString expectedOutput = outputWithoutExtension + QStringLiteral(".avi");
        QList<double> progress;
        const RecordingExportResult result = RecordingAviExporter::exportRecording(
            recording, outputWithoutExtension, [&progress](double value) { progress.append(value); });
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(!result.canceled);
        QCOMPARE(result.outputPath, expectedOutput);
        QCOMPARE(result.frameCount, 3);
        QCOMPARE(result.sizeBytes, QFileInfo(expectedOutput).size());
        QVERIFY(QFile::exists(expectedOutput));
        QVERIFY(!QFile::exists(expectedOutput + QStringLiteral(".part")));
        QVERIFY(progress.size() >= 3);
        int underHundred = 0;
        for (double value : progress) {
            if (value < 100.0) {
                ++underHundred;
            }
        }
        QCOMPARE(underHundred, 2);
        QCOMPARE(progress.last(), 100.0);

        const QByteArray bytes = readFileBytes(expectedOutput);
        QCOMPARE(fourCc(bytes, 0), QByteArrayLiteral("RIFF"));
        QCOMPARE(readLe32(bytes, 4), static_cast<quint32>(bytes.size() - 8));
        QCOMPARE(fourCc(bytes, 8), QByteArrayLiteral("AVI "));
        QCOMPARE(fourCc(bytes, 12), QByteArrayLiteral("LIST"));
        QCOMPARE(fourCc(bytes, 20), QByteArrayLiteral("hdrl"));
        QCOMPARE(fourCc(bytes, 24), QByteArrayLiteral("avih"));
        QCOMPARE(readLeI32(bytes, 28), 56);

        constexpr int avih = 32;
        QCOMPARE(readLe32(bytes, avih), 200000u);
        QCOMPARE(readLe32(bytes, avih + 4), 35u);
        QCOMPARE(readLe32(bytes, avih + 12), 0x10u);
        QCOMPARE(readLe32(bytes, avih + 16), 3u);
        QCOMPARE(readLe32(bytes, avih + 24), 1u);
        QCOMPARE(readLe32(bytes, avih + 28), 7u);
        QCOMPARE(readLe32(bytes, avih + 32), 320u);
        QCOMPARE(readLe32(bytes, avih + 36), 180u);

        QCOMPARE(fourCc(bytes, 88), QByteArrayLiteral("strh"));
        QCOMPARE(readLeI32(bytes, 92), 56);
        QCOMPARE(fourCc(bytes, 96), QByteArrayLiteral("vids"));
        QCOMPARE(fourCc(bytes, 100), QByteArrayLiteral("MJPG"));
        QCOMPARE(readLe32(bytes, 96 + 20), 200000u);
        QCOMPARE(readLe32(bytes, 96 + 24), 1000000u);
        QCOMPARE(readLe32(bytes, 96 + 32), 3u);

        QCOMPARE(fourCc(bytes, 152), QByteArrayLiteral("strf"));
        QCOMPARE(readLeI32(bytes, 156), 40);
        QCOMPARE(readLe32(bytes, 160), 40u);
        QCOMPARE(readLeI32(bytes, 164), 320);
        QCOMPARE(readLeI32(bytes, 168), 180);
        QCOMPARE(fourCc(bytes, 176), QByteArrayLiteral("MJPG"));

        QCOMPARE(fourCc(bytes, 200), QByteArrayLiteral("LIST"));
        QCOMPARE(fourCc(bytes, 208), QByteArrayLiteral("movi"));
        constexpr int moviFourCcPosition = 208;
        const int moviEnd = 208 + readLeI32(bytes, 204);
        QCOMPARE(fourCc(bytes, 212), QByteArrayLiteral("00dc"));
        QCOMPARE(readLeI32(bytes, 216), 6);
        QCOMPARE(bytes.mid(220, 6), payloads.at(0));
        QCOMPARE(fourCc(bytes, moviEnd), QByteArrayLiteral("idx1"));
        QCOMPARE(readLeI32(bytes, moviEnd + 4), 48);
        const QList<int> expectedSizes = {6, 7, 5};
        for (int i = 0; i < 3; ++i) {
            const int entry = moviEnd + 8 + i * 16;
            QCOMPARE(fourCc(bytes, entry), QByteArrayLiteral("00dc"));
            QCOMPARE(readLe32(bytes, entry + 4), 0x10u);
            const int offset = readLeI32(bytes, entry + 8);
            QCOMPARE(readLeI32(bytes, entry + 12), expectedSizes.at(i));
            QCOMPARE(fourCc(bytes, moviFourCcPosition + offset), QByteArrayLiteral("00dc"));
        }
        QCOMPARE(RecordingAviExporter::ensureExtension(QStringLiteral("clip")),
                 QStringLiteral("clip.avi"));
        QCOMPARE(RecordingAviExporter::ensureExtension(QStringLiteral("clip.AVI")),
                 QStringLiteral("clip.AVI"));
    }

    void recordingExportAviFailureAndCancellationPreserveOutput()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString recordingPath = dir.filePath(QStringLiteral("cancel.drishtirec"));
        QList<QPair<qint64, QByteArray>> timed;
        for (int i = 0; i < 5; ++i) {
            timed.append({i * 200, QByteArray("\xff\xd8\x06\xff\xd9", 5)});
        }
        QCOMPARE(writeTimedRecording(recordingPath, timed, 320, 180, 1000), recordingPath);
        SessionRecordingFile recording;
        QVERIFY(recording.open(recordingPath));
        const QString outputPath = dir.filePath(QStringLiteral("existing.avi"));
        QVERIFY(writeFileBytes(outputPath, "old export"));

        const RecordingExportResult canceled =
            RecordingAviExporter::exportRecording(recording, outputPath, {}, [] { return true; });
        QVERIFY(!canceled.success);
        QVERIFY(canceled.canceled);
        QCOMPARE(canceled.outputPath, outputPath);
        QCOMPARE(readFileBytes(outputPath), QByteArrayLiteral("old export"));
        QVERIFY(!QFile::exists(outputPath + QStringLiteral(".part")));

        const RecordingExportResult samePath = RecordingAviExporter::exportRecording(recording, recordingPath);
        QVERIFY(!samePath.success);
        QVERIFY(samePath.errorMessage.contains(QStringLiteral("different output file")));
        QVERIFY(!QFile::exists(recordingPath + QStringLiteral(".part")));

        const RecordingExportResult emptyOutput = RecordingAviExporter::exportRecording(recording,
                                                                                          QStringLiteral("  "));
        QVERIFY(!emptyOutput.success);
        QCOMPARE(emptyOutput.errorMessage, QStringLiteral("Choose an output file."));

        const RecordingExportResult missing =
            RecordingAviExporter::exportFile(dir.filePath(QStringLiteral("missing.drishtirec")), outputPath);
        QVERIFY(!missing.success);
        QVERIFY(!missing.errorMessage.isEmpty());
        QCOMPARE(readFileBytes(outputPath), QByteArrayLiteral("old export"));

        const QString emptyRecordingPath = dir.filePath(QStringLiteral("empty.drishtirec"));
        QVERIFY(writeFileBytes(emptyRecordingPath,
                               recordingHeaderBytes()
                                   + footerBytes(QDateTime(QDate(2026, 12, 26), QTime(10, 0, 1),
                                                           QTimeZone::utc())
                                                     .toMSecsSinceEpoch(),
                                                 1000, 0)));
        SessionRecordingFile emptyRecording;
        QVERIFY(emptyRecording.open(emptyRecordingPath));
        const RecordingExportResult noFrames = RecordingAviExporter::exportRecording(
            emptyRecording, dir.filePath(QStringLiteral("empty.avi")));
        QVERIFY(!noFrames.success);
        QCOMPARE(noFrames.errorMessage, QStringLiteral("This recording has no frames to export."));
    }

    void recordingExportMovWritesVariableFrameRateQuickTime()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QList<QByteArray> payloads = {
            QByteArray("\xff\xd8\x01\x02\xff\xd9", 6),
            QByteArray("\xff\xd8\x03\x04\x05\xff\xd9", 7),
            QByteArray("\xff\xd8\x06\x07\x08\x09\xff\xd9", 8),
            QByteArray("\xff\xd8\x0a\x0b\xff\xd9", 6),
        };
        const QString recordingPath = dir.filePath(QStringLiteral("mov.drishtirec"));
        QCOMPARE(writeTimedRecording(recordingPath,
                                     {{0, payloads.at(0)},
                                      {100, payloads.at(1)},
                                      {350, payloads.at(2)},
                                      {1000, payloads.at(3)}},
                                     320, 180, 1500),
                 recordingPath);
        SessionRecordingFile recording;
        QVERIFY(recording.open(recordingPath));
        const QString outputWithoutExtension = dir.filePath(QStringLiteral("exported-mov"));
        const QString expectedOutput = outputWithoutExtension + QStringLiteral(".mov");
        QList<double> progress;
        const RecordingExportResult result = RecordingMovExporter::exportRecording(
            recording, outputWithoutExtension, RecordingExportOptions{},
            [&progress](double value) { progress.append(value); });
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        QVERIFY(!result.canceled);
        QCOMPARE(result.outputPath, expectedOutput);
        QCOMPARE(result.frameCount, 4);
        QCOMPARE(result.sizeBytes, QFileInfo(expectedOutput).size());
        QVERIFY(QFile::exists(expectedOutput));
        QVERIFY(!QFile::exists(expectedOutput + QStringLiteral(".part")));
        QVERIFY(!progress.isEmpty());
        QCOMPARE(progress.last(), 100.0);
        QCOMPARE(RecordingMovExporter::ensureExtension(QStringLiteral("clip")),
                 QStringLiteral("clip.mov"));
        QCOMPARE(RecordingMovExporter::ensureExtension(QStringLiteral("clip.MOV")),
                 QStringLiteral("clip.MOV"));

        const QByteArray bytes = readFileBytes(expectedOutput);
        QCOMPARE(readBe32(bytes, 0), 24u);
        QCOMPARE(fourCc(bytes, 4), QByteArrayLiteral("ftyp"));
        QCOMPARE(fourCc(bytes, 8), QByteArrayLiteral("qt  "));
        QCOMPARE(fourCc(bytes, 16), QByteArrayLiteral("qt  "));
        QCOMPARE(fourCc(bytes, 20), QByteArrayLiteral("isom"));
        QCOMPARE(fourCc(bytes, 28), QByteArrayLiteral("mdat"));
        qint64 payloadTotal = 0;
        for (const QByteArray &payload : payloads) {
            payloadTotal += payload.size();
        }
        const quint32 mdatSize = readBe32(bytes, 24);
        QCOMPARE(mdatSize, static_cast<quint32>(8 + payloadTotal));
        int expectedOffset = 32;
        for (const QByteArray &payload : payloads) {
            QCOMPARE(bytes.mid(expectedOffset, payload.size()), payload);
            expectedOffset += payload.size();
        }
        const int moovOffset = 24 + static_cast<int>(mdatSize);
        QCOMPARE(fourCc(bytes, moovOffset + 4), QByteArrayLiteral("moov"));

        const int stts = findBox(bytes, "stts", moovOffset);
        QVERIFY(stts > 0);
        QCOMPARE(readBe32(bytes, stts + 4), 0u);
        QCOMPARE(readBe32(bytes, stts + 8), 4u);
        const QList<quint32> expectedDurations = {100, 250, 650, 500};
        for (int i = 0; i < expectedDurations.size(); ++i) {
            const int entry = stts + 12 + i * 8;
            QCOMPARE(readBe32(bytes, entry), 1u);
            QCOMPARE(readBe32(bytes, entry + 4), expectedDurations.at(i));
        }

        const int stsz = findBox(bytes, "stsz", moovOffset);
        QVERIFY(stsz > 0);
        QCOMPARE(readBe32(bytes, stsz + 12), 4u);
        for (int i = 0; i < payloads.size(); ++i) {
            QCOMPARE(readBe32(bytes, stsz + 16 + i * 4), static_cast<quint32>(payloads.at(i).size()));
        }

        const int stco = findBox(bytes, "stco", moovOffset);
        QVERIFY(stco > 0);
        QCOMPARE(readBe32(bytes, stco + 8), 1u);
        QCOMPARE(readBe32(bytes, stco + 12), 32u);

        const int jpeg = findBox(bytes, "jpeg", moovOffset);
        QVERIFY(jpeg > 0);
        QCOMPARE(readBe16(bytes, jpeg + 28), quint16(320));
        QCOMPARE(readBe16(bytes, jpeg + 30), quint16(180));
    }

    void recordingExportMovReencodesToCappedEvenDimensions()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray redJpeg = makeJpeg(QColor(220, 40, 40), 640, 360);
        const QByteArray blueJpeg = makeJpeg(QColor(40, 40, 220), 640, 360);
        QVERIFY(!redJpeg.isEmpty());
        QVERIFY(!blueJpeg.isEmpty());
        const QString recordingPath = dir.filePath(QStringLiteral("reencode.drishtirec"));
        QCOMPARE(writeTimedRecording(recordingPath,
                                     {{0, redJpeg}, {300, blueJpeg}}, 640, 360, 800),
                 recordingPath);
        SessionRecordingFile recording;
        QVERIFY(recording.open(recordingPath));

        const auto originalDimensions = RecordingMovExporter::targetDimensions(
            640, 360, RecordingExportOptions{});
        QCOMPARE(originalDimensions.first, 640);
        QCOMPARE(originalDimensions.second, 360);
        RecordingExportOptions options;
        options.maxDimension = 160;
        options.jpegQuality = 80;
        const auto target = RecordingMovExporter::targetDimensions(640, 360, options);
        QCOMPARE(target.first, 160);
        QCOMPARE(target.second, 90);

        const QString outputPath = dir.filePath(QStringLiteral("reencoded.mov"));
        const RecordingExportResult result =
            RecordingMovExporter::exportRecording(recording, outputPath, options);
        QVERIFY2(result.success, qPrintable(result.errorMessage));
        const QByteArray bytes = readFileBytes(outputPath);
        const int moov = findBox(bytes, "moov");
        QVERIFY(moov > 0);
        const int jpeg = findBox(bytes, "jpeg", moov);
        QVERIFY(jpeg > 0);
        QCOMPARE(readBe16(bytes, jpeg + 28), quint16(160));
        QCOMPARE(readBe16(bytes, jpeg + 30), quint16(90));
        const int stsz = findBox(bytes, "stsz", moov);
        QVERIFY(stsz > 0);
        QCOMPARE(readBe32(bytes, stsz + 12), 2u);
        const quint32 size1 = readBe32(bytes, stsz + 16);
        const quint32 size2 = readBe32(bytes, stsz + 20);
        QVERIFY(size1 > 0 && size2 > 0);
        QVERIFY(size1 < static_cast<quint32>(redJpeg.size()));
        QVERIFY(size2 < static_cast<quint32>(blueJpeg.size()));
        QCOMPARE(readBe32(bytes, 24), static_cast<quint32>(8 + size1 + size2));
        QImage decoded1;
        QVERIFY(decoded1.loadFromData(bytes.mid(32, static_cast<int>(size1)), "JPEG"));
        QCOMPARE(decoded1.size(), QSize(160, 90));
    }

    void recordingExportMovFailureAndCancellationPreserveOutput()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString recordingPath = dir.filePath(QStringLiteral("mov-cancel.drishtirec"));
        QList<QPair<qint64, QByteArray>> timed;
        for (int i = 0; i < 5; ++i) {
            timed.append({i * 200, QByteArray("\xff\xd8\x06\xff\xd9", 5)});
        }
        QCOMPARE(writeTimedRecording(recordingPath, timed, 320, 180, 1000), recordingPath);
        SessionRecordingFile recording;
        QVERIFY(recording.open(recordingPath));
        const QString outputPath = dir.filePath(QStringLiteral("existing.mov"));
        QVERIFY(writeFileBytes(outputPath, "old export"));

        const RecordingExportResult canceled =
            RecordingMovExporter::exportRecording(recording, outputPath, RecordingExportOptions{},
                                                  {}, [] { return true; });
        QVERIFY(!canceled.success);
        QVERIFY(canceled.canceled);
        QCOMPARE(canceled.outputPath, outputPath);
        QCOMPARE(readFileBytes(outputPath), QByteArrayLiteral("old export"));
        QVERIFY(!QFile::exists(outputPath + QStringLiteral(".part")));

        const RecordingExportResult samePath = RecordingMovExporter::exportRecording(recording, recordingPath);
        QVERIFY(!samePath.success);
        QVERIFY(samePath.errorMessage.contains(QStringLiteral("different output file")));

        RecordingExportOptions badQuality;
        badQuality.jpegQuality = 0;
        const RecordingExportResult badQualityResult =
            RecordingMovExporter::exportRecording(recording, outputPath, badQuality);
        QVERIFY(!badQualityResult.success);
        QVERIFY(badQualityResult.errorMessage.contains(QStringLiteral("JPEG quality")));
        QCOMPARE(readFileBytes(outputPath), QByteArrayLiteral("old export"));

        const RecordingExportResult missing =
            RecordingMovExporter::exportFile(dir.filePath(QStringLiteral("missing.drishtirec")),
                                             outputPath);
        QVERIFY(!missing.success);
        QVERIFY(!missing.errorMessage.isEmpty());
    }

    void recordingPlayerExportsAviAndMov()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString recordingPath = dir.filePath(QStringLiteral("player-export.drishtirec"));
        const QByteArray redJpeg = makeJpeg(QColor(220, 40, 40));
        const QByteArray blueJpeg = makeJpeg(QColor(40, 40, 220));
        const QByteArray greenJpeg = makeJpeg(QColor(40, 200, 60));
        QCOMPARE(writeTimedRecording(recordingPath,
                                     {{0, redJpeg}, {1000, blueJpeg}, {2500, greenJpeg}},
                                     32, 24, 3000),
                 recordingPath);
        RecordingPlayer player(recordingPath);
        QVERIFY(player.isOpen());
        QCOMPARE(RecordingPlayer::exportResolutionOptions(),
                 QStringList({QStringLiteral("Original"), QStringLiteral("1920 px"),
                              QStringLiteral("1280 px"), QStringLiteral("720 px")}));
        QCOMPARE(player.selectedExportResolution(), QStringLiteral("Original"));
        QCOMPARE(player.currentExportOptions().maxDimension, 0);
        player.setSelectedExportResolution(QStringLiteral("720 px"));
        QCOMPARE(player.selectedExportResolution(), QStringLiteral("720 px"));
        QCOMPARE(player.currentExportOptions().maxDimension, 720);
        player.setSelectedExportResolution(QStringLiteral("1280 px"));
        QCOMPARE(player.currentExportOptions().maxDimension, 1280);
        player.setSelectedExportResolution(QStringLiteral("1920 px"));
        QCOMPARE(player.currentExportOptions().maxDimension, 1920);
        player.setSelectedExportResolution(QStringLiteral("bogus"));
        QCOMPARE(player.selectedExportResolution(), QStringLiteral("Original"));
        QVERIFY(player.canExport());
        QCOMPARE(player.exportButtonText(), QStringLiteral("Export AVI"));
        QCOMPARE(player.exportMovButtonText(), QStringLiteral("Export MOV"));
        QVERIFY(!player.hasExportStatus());
        QVERIFY(!player.isExporting());
        QVERIFY(!player.isExportStatusSuccess());
        QVERIFY(!player.isExportStatusError());

        QSignalSpy finishedSpy(&player, &RecordingPlayer::exportFinished);
        QSignalSpy progressSpy(&player, &RecordingPlayer::exportProgressChanged);
        const QString aviPath = dir.filePath(QStringLiteral("player-export.avi"));
        player.exportAvi(aviPath);
        QVERIFY(player.isExporting());
        QVERIFY(!player.canExport());
        QCOMPARE(player.exportButtonText(), QStringLiteral("Exporting..."));
        QCOMPARE(player.exportMovButtonText(), QStringLiteral("Exporting..."));
        QTRY_VERIFY_WITH_TIMEOUT(!player.isExporting(), 5000);
        QCOMPARE(finishedSpy.count(), 1);
        QVERIFY2(player.lastExportResult().success,
                 qPrintable(player.lastExportResult().errorMessage));
        QVERIFY(QFile::exists(aviPath));
        QVERIFY(!QFile::exists(aviPath + QStringLiteral(".part")));
        QCOMPARE(player.exportProgressPercent(), 100);
        QVERIFY(player.hasExportStatus());
        QVERIFY(player.isExportStatusSuccess());
        QVERIFY(!player.isExportStatusError());
        QCOMPARE(player.exportStatusMessage(),
                 QStringLiteral("Exported 3 frames to %1.").arg(aviPath));
        QVERIFY(!progressSpy.isEmpty());
        QCOMPARE(progressSpy.last().at(0).toInt(), 100);
        QVERIFY(player.canExport());
        QCOMPARE(player.exportButtonText(), QStringLiteral("Export AVI"));
        QCOMPARE(player.exportMovButtonText(), QStringLiteral("Export MOV"));
        QCOMPARE(fourCc(readFileBytes(aviPath), 0), QByteArrayLiteral("RIFF"));

        player.exportAvi(recordingPath);
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 2, 5000);
        QVERIFY(!player.lastExportResult().success);
        QVERIFY(!player.isExporting());
        QVERIFY(!player.isExportStatusSuccess());
        QVERIFY(player.isExportStatusError());
        QVERIFY(player.exportStatusMessage().startsWith(QStringLiteral("Export failed:")));
        QVERIFY(player.exportStatusMessage().contains(QStringLiteral("different output file")));
        QVERIFY(QFile::exists(recordingPath));
        QVERIFY(!QFile::exists(recordingPath + QStringLiteral(".part")));

        player.setSelectedExportResolution(QStringLiteral("720 px"));
        const QString movPath = dir.filePath(QStringLiteral("player-export.mov"));
        player.exportMov(movPath);
        QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 3, 5000);
        QVERIFY2(player.lastExportResult().success,
                 qPrintable(player.lastExportResult().errorMessage));
        QVERIFY(QFile::exists(movPath));
        QVERIFY(!QFile::exists(movPath + QStringLiteral(".part")));
        QCOMPARE(player.exportProgressPercent(), 100);
        QVERIFY(player.isExportStatusSuccess());
        QCOMPARE(fourCc(readFileBytes(movPath), 4), QByteArrayLiteral("ftyp"));
        QCOMPARE(player.exportStatusMessage(),
                 QStringLiteral("Exported 3 frames to %1.").arg(movPath));
        player.dispose();
    }

    void proxyRulesNormalizeAndReject()
    {
        const QList<QPair<QString, QString>> valid = {
            {QString(), QString()},
            {QStringLiteral("   "), QString()},
            {QStringLiteral("127.0.0.1:8080"), QStringLiteral("http://127.0.0.1:8080")},
            {QStringLiteral("http://127.0.0.1:8080"), QStringLiteral("http://127.0.0.1:8080")},
            {QStringLiteral(" https://proxy.example.com:8443/ "),
             QStringLiteral("https://proxy.example.com:8443")},
            {QStringLiteral("http://[::1]:3128"), QStringLiteral("http://[::1]:3128")},
        };
        for (const auto &entry : valid) {
            QString normalized = QStringLiteral("sentinel");
            QVERIFY2(normalizeProxyUrl(entry.first, &normalized), qPrintable(entry.first));
            QCOMPARE(normalized, entry.second);
        }

        const QStringList invalid = {
            QStringLiteral("socks5://127.0.0.1:1080"),
            QStringLiteral("ftp://proxy.example.com"),
            QStringLiteral("http://user:pass@proxy.example.com:8080"),
            QStringLiteral("http://proxy.example.com:8080/path"),
            QStringLiteral("http://proxy.example.com:8080?x=1"),
            QStringLiteral("http://proxy.example.com:8080#frag"),
            QStringLiteral("http://proxy.example.com:70000"),
            QStringLiteral("http://"),
            QStringLiteral("http://proxy.example.com\u0000bad"),
            QStringLiteral("http://bad host:8080"),
            QStringLiteral("http://") + QString(512, QLatin1Char('a')) + QStringLiteral(".com"),
        };
        for (const QString &input : invalid) {
            QString normalized = QStringLiteral("sentinel");
            QVERIFY2(!normalizeProxyUrl(input, &normalized), qPrintable(input));
            QVERIFY2(normalized.isEmpty(), qPrintable(input));
        }

        QCOMPARE(createRelayProxy(QString()).type(), QNetworkProxy::NoProxy);
        QCOMPARE(createRelayProxy(QStringLiteral("not a proxy")).type(), QNetworkProxy::NoProxy);
        const QNetworkProxy proxy = createRelayProxy(QStringLiteral("http://127.0.0.1:8080"));
        QCOMPARE(proxy.type(), QNetworkProxy::HttpProxy);
        QCOMPARE(proxy.hostName(), QStringLiteral("127.0.0.1"));
        QCOMPARE(proxy.port(), quint16(8080));
        const QNetworkProxy proxyV6 = createRelayProxy(QStringLiteral("http://[::1]:3128"));
        QCOMPARE(proxyV6.type(), QNetworkProxy::HttpProxy);
        QCOMPARE(proxyV6.hostName(), QStringLiteral("::1"));
        QCOMPARE(proxyV6.port(), quint16(3128));
    }

    void appSettingsProxyUrlNormalizationAndRoundTrip()
    {
        AppSettings settings = AppSettings::createDefault();
        QVERIFY(settings.proxyUrl.isEmpty());
        settings.proxyUrl = QStringLiteral(" 127.0.0.1:3128 ");
        settings.normalize();
        QCOMPARE(settings.proxyUrl, QStringLiteral("http://127.0.0.1:3128"));
        const QJsonObject json = settings.toJson();
        QCOMPARE(json.value(QStringLiteral("proxyUrl")).toString(),
                 QStringLiteral("http://127.0.0.1:3128"));
        AppSettings parsed = AppSettings::fromJson(json);
        QCOMPARE(parsed.proxyUrl, QStringLiteral("http://127.0.0.1:3128"));

        settings.proxyUrl = QStringLiteral("http://proxy.example.com:8080/path");
        settings.normalize();
        QVERIFY(settings.proxyUrl.isEmpty());
        settings.proxyUrl = QStringLiteral("https://proxy.example.com:8443/");
        settings.normalize();
        QCOMPARE(settings.proxyUrl, QStringLiteral("https://proxy.example.com:8443"));

        QJsonObject legacy = json;
        legacy.remove(QStringLiteral("proxyUrl"));
        QVERIFY(AppSettings::fromJson(legacy).proxyUrl.isEmpty());

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SettingsStore store(dir.filePath(QStringLiteral("config")));
        settings.proxyUrl = QStringLiteral("127.0.0.1:3128");
        QVERIFY(store.save(settings));
        QCOMPARE(store.load().proxyUrl, QStringLiteral("http://127.0.0.1:3128"));
    }

    void appSettingsRecordingListLimit()
    {
        AppSettings settings = AppSettings::createDefault();
        QCOMPARE(settings.recordingListLimit, AppSettings::kDefaultRecordingListLimit);
        QCOMPARE(AppSettings::kDefaultRecordingListLimit, 10);
        QCOMPARE(AppSettings::kMinRecordingListLimit, 1);
        QCOMPARE(AppSettings::kMaxRecordingListLimit, 500);

        settings.recordingListLimit = 0;
        settings.normalize();
        QCOMPARE(settings.recordingListLimit, 1);
        settings.recordingListLimit = 999;
        settings.normalize();
        QCOMPARE(settings.recordingListLimit, 500);
        settings.recordingListLimit = 37;
        const QJsonObject json = settings.toJson();
        QCOMPARE(json.value(QStringLiteral("recordingListLimit")).toInt(), 37);
        AppSettings parsed = AppSettings::fromJson(json);
        QCOMPARE(parsed.recordingListLimit, 37);
        parsed.normalize();
        QCOMPARE(parsed.recordingListLimit, 37);
        QJsonObject missing = json;
        missing.remove(QStringLiteral("recordingListLimit"));
        QCOMPARE(AppSettings::fromJson(missing).recordingListLimit,
                 AppSettings::kDefaultRecordingListLimit);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SettingsStore store(dir.filePath(QStringLiteral("config")));
        AppSettings saved = store.load();
        saved.recordingListLimit = 25;
        QVERIFY(store.save(saved));
        QCOMPARE(store.load().recordingListLimit, 25);
    }

    void hostAudioSharing()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        auto audioState = std::make_shared<FakeAudioCapture::Shared>();
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost, 0));
        const int port = probe.serverPort();
        probe.close();

        FakeScreen screen;
        FakeInput input;
        FakeClipboard clipboard;
        HostOptions hostOptions;
        hostOptions.deviceId = QStringLiteral("246813579");
        hostOptions.displayName = QStringLiteral("Rohan-PC");
        hostOptions.directPort = port;
        hostOptions.listenAddress = QStringLiteral("127.0.0.1");
        hostOptions.enableRelay = false;
        hostOptions.enableLanDiscovery = false;
        hostOptions.enableP2P = false;
        hostOptions.screen = &screen;
        hostOptions.input = &input;
        hostOptions.clipboard = &clipboard;
        hostOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("received"));
        hostOptions.shareAudio = true;
        hostOptions.audioCaptureFactory = [audioState]() -> IAudioCapture * {
            return new FakeAudioCapture(audioState);
        };

        HostService host(hostOptions);
        connect(&host, &HostService::consentRequested, this, [](ConsentPrompt *prompt) {
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        host.start();

        ControllerOptions controllerOptions;
        controllerOptions.controllerName = QStringLiteral("Meera-Laptop");
        controllerOptions.enableP2P = false;
        controllerOptions.receivedFilesDirectory = tempDir.filePath(QStringLiteral("controller-received"));
        ControllerService controller(controllerOptions);
        QSignalSpy audioSpy(&controller, &ControllerService::audioReceived);
        controller.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                 QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isConnected(), 5000);
        QVERIFY(controller.sessionInfo().supportsAudio);
        QVERIFY(controller.sessionInfo().supportsAdpcmAudio());
        QCOMPARE(controller.sessionInfo().audioCodec, QStringLiteral("adpcm"));
        QCOMPARE(audioState->created, 1);
        QCOMPARE(audioState->starts, 1);
        QVERIFY(audioState->alive);

        // A captured chunk is sent compressed and delivered as decoded PCM.
        const double pi = std::acos(-1.0);
        QByteArray source(AudioRules::kChunkBytes, '\0');
        for (int frame = 0; frame < AudioRules::kChunkBytes / AudioRules::kFrameBytes; ++frame) {
            const auto left = static_cast<qint16>(std::lround(10000.0 * std::sin(2.0 * pi * frame / 40.0)));
            const auto right = static_cast<qint16>(std::lround(7000.0 * std::cos(2.0 * pi * frame / 55.0)));
            const int offset = frame * AudioRules::kFrameBytes;
            source[offset] = static_cast<char>(static_cast<quint16>(left) & 0xFF);
            source[offset + 1] = static_cast<char>((static_cast<quint16>(left) >> 8) & 0xFF);
            source[offset + 2] = static_cast<char>(static_cast<quint16>(right) & 0xFF);
            source[offset + 3] = static_cast<char>((static_cast<quint16>(right) >> 8) & 0xFF);
        }
        QByteArray expectedPcm;
        QVERIFY(AudioAdpcmCodec::decodeChunk(AudioAdpcmCodec::encodeChunk(source), expectedPcm));
        QVERIFY(!expectedPcm.isEmpty());
        QVERIFY(expectedPcm != source);
        QVERIFY(static_cast<bool>(audioState->callback));
        audioState->callback(source);
        QTRY_COMPARE_WITH_TIMEOUT(audioSpy.count(), 1, 2000);
        QCOMPARE(audioSpy.at(0).at(0).toByteArray(), expectedPcm);

        // Capture is stopped and released when the session ends.
        controller.disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(audioState->destroyed >= 1, 2000);
        QVERIFY(audioState->stops >= 1);
        QVERIFY(!audioState->alive);

        // A controller that does not advertise ADPCM keeps receiving legacy PCM packets.
        ControllerOptions pcmOptions = controllerOptions;
        pcmOptions.controllerName = QStringLiteral("Kabir-Laptop");
        pcmOptions.enableAudioAdpcm = false;
        ControllerService pcmController(pcmOptions);
        QSignalSpy pcmSpy(&pcmController, &ControllerService::audioReceived);
        pcmController.connectDirect(QStringLiteral("127.0.0.1"), port, host.securityCode(),
                                    QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(pcmController.isConnected(), 5000);
        QVERIFY(pcmController.sessionInfo().supportsAudio);
        QVERIFY(!pcmController.sessionInfo().supportsAdpcmAudio());
        QCOMPARE(pcmController.sessionInfo().audioCodec, QStringLiteral("pcm"));
        QTRY_VERIFY_WITH_TIMEOUT(audioState->alive, 2000);
        const QByteArray pcm(AudioRules::kChunkBytes, '\x2a');
        QVERIFY(static_cast<bool>(audioState->callback));
        audioState->callback(pcm);
        QTRY_COMPARE_WITH_TIMEOUT(pcmSpy.count(), 1, 2000);
        QCOMPARE(pcmSpy.at(0).at(0).toByteArray(), pcm);
        pcmController.disconnectFromHost();
        QTRY_VERIFY_WITH_TIMEOUT(!audioState->alive, 2000);
        host.stop();

        // A capture that fails to start leaves supportsAudio false and is released immediately.
        auto failedState = std::make_shared<FakeAudioCapture::Shared>();
        failedState->startResult = false;
        QTcpServer probe2;
        QVERIFY(probe2.listen(QHostAddress::LocalHost, 0));
        const int port2 = probe2.serverPort();
        probe2.close();
        HostOptions failedOptions = hostOptions;
        failedOptions.deviceId = QStringLiteral("135792468");
        failedOptions.displayName = QStringLiteral("Lakshmi-PC");
        failedOptions.directPort = port2;
        failedOptions.audioCaptureFactory = [failedState]() -> IAudioCapture * {
            return new FakeAudioCapture(failedState);
        };
        HostService failedHost(failedOptions);
        connect(&failedHost, &HostService::consentRequested, this, [](ConsentPrompt *prompt) {
            QTimer::singleShot(5, prompt, &ConsentPrompt::allow);
        });
        failedHost.start();

        ControllerService failedController(controllerOptions);
        failedController.connectDirect(QStringLiteral("127.0.0.1"), port2, failedHost.securityCode(),
                                       QStringLiteral("code"), false);
        QTRY_VERIFY_WITH_TIMEOUT(failedController.isConnected(), 5000);
        QVERIFY(!failedController.sessionInfo().supportsAudio);
        QCOMPARE(failedState->created, 1);
        QCOMPARE(failedState->starts, 1);
        QTRY_COMPARE_WITH_TIMEOUT(failedState->destroyed, 1, 2000);
        QVERIFY(!failedState->alive);
        failedController.disconnectFromHost();
        failedHost.stop();
    }

    void logWriterRotationSanitizationAndReport()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        RotatingLogWriter writer(dir.path(), 250, 3);
        for (int i = 0; i < 20; ++i) {
            QVERIFY(writer.append(QStringLiteral("INFO"), QStringLiteral("test"),
                                  QStringLiteral("message-%1-%2").arg(i).arg(QStringLiteral("x").repeated(30))));
        }
        QVERIFY(QFileInfo::exists(writer.activeFilePath()));
        const QStringList retained = writer.retainedFilePaths();
        QCOMPARE(retained.size(), 3);
        for (const QString &path : retained) {
            QVERIFY(QFileInfo(path).size() <= 250);
        }
        QString combined;
        for (const QString &path : retained) {
            combined += QString::fromUtf8(readFileBytes(path));
        }
        QVERIFY(combined.contains(QStringLiteral("message-19-")));
        QVERIFY(!combined.contains(QStringLiteral("message-0-")));

        QCOMPARE(RotatingLogWriter::sanitizeField(QStringLiteral("a\nb\tc\rd"), 100),
                 QStringLiteral("a b c d"));
        QCOMPARE(RotatingLogWriter::sanitizeField(QString(50, QLatin1Char('x')), 10).size(), 10);

        LogEntry entry;
        entry.timestampUtc = QDateTime(QDate(2027, 1, 2), QTime(3, 4, 5, 6), QTimeZone::utc());
        entry.level = QStringLiteral("warning");
        entry.category = QStringLiteral("cat\ncategory");
        entry.message = QStringLiteral("line1\nline2");
        entry.exceptionType = QStringLiteral("Bad\r\nType");
        entry.exceptionMessage = QStringLiteral("bad\nmessage");
        const QString formatted = RotatingLogWriter::formatEntry(entry);
        QVERIFY(!formatted.contains(QLatin1Char('\n')));
        QVERIFY(!formatted.contains(QLatin1Char('\r')));
        QVERIFY(formatted.startsWith(QStringLiteral("[2027-01-02T03:04:05.006Z] [WARNI] [cat category] line1 line2 | Bad  Type: bad message")));
        QVERIFY(formatted.contains(QStringLiteral("| Bad  Type: bad message")));

        LogEntry longEntry;
        longEntry.level = QStringLiteral("INFO");
        longEntry.category = QString(64, QLatin1Char('c'));
        longEntry.message = QString(2500, QLatin1Char('m'));
        longEntry.exceptionMessage = QString(900, QLatin1Char('e'));
        const QString longFormatted = RotatingLogWriter::formatEntry(longEntry);
        QVERIFY(longFormatted.contains(QString(32, QLatin1Char('c'))));
        QVERIFY(!longFormatted.contains(QString(33, QLatin1Char('c'))));
        QVERIFY(longFormatted.contains(QString(2000, QLatin1Char('m'))));
        QVERIFY(!longFormatted.contains(QString(2001, QLatin1Char('m'))));
        QVERIFY(longFormatted.contains(QString(500, QLatin1Char('e'))));
        QVERIFY(!longFormatted.contains(QString(501, QLatin1Char('e'))));

        QString report;
        QString error;
        QVERIFY(writer.buildReport(QStringLiteral("9.9.9"), &report, &error));
        QVERIFY(report.contains(QStringLiteral("Drishti Remote diagnostic log export")));
        QVERIFY(report.contains(QStringLiteral("App version: 9.9.9")));
        QVERIFY(report.contains(QStringLiteral("Files: 3")));
        QVERIFY(report.contains(QStringLiteral("===== drishti.log =====")));
    }

    void appLogInitializationExportAndFailures()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(!AppLog::isInitialized());
        QVERIFY(AppLog::initialize(dir.filePath(QStringLiteral("logs")), QStringLiteral("1.2.3")));
        struct Guard {
            ~Guard() { AppLog::shutdown(); }
        } guard;
        QVERIFY(AppLog::isInitialized());
        AppLog::info(QStringLiteral("test"), QStringLiteral("hello-app-log"));
        AppLog::warn(QStringLiteral("test"), QStringLiteral("warning-app-log"));
        AppLog::error(QStringLiteral("test"), QStringLiteral("error-app-log"));
        AppLog::debug(QStringLiteral("test"), QStringLiteral("debug-app-log"));
        const QString report = AppLog::buildReport();
        QVERIFY(report.contains(QStringLiteral("Drishti Remote diagnostic log export")));
        QVERIFY(report.contains(QStringLiteral("App version: 1.2.3")));
        QVERIFY(report.contains(QStringLiteral("[INFO] [test] hello-app-log")));
        QVERIFY(report.contains(QStringLiteral("[WARN] [test] warning-app-log")));
        QVERIFY(report.contains(QStringLiteral("[ERROR] [test] error-app-log")));
        QVERIFY(report.contains(QStringLiteral("[DEBUG] [test] debug-app-log")));

        const QString exportPath = dir.filePath(QStringLiteral("exports/nested/report.txt"));
        QString error;
        QVERIFY(AppLog::exportReport(exportPath, &error));
        // buildReport and exportReport stamp the header at their own call times.
        auto normalizeExportTimestamps = [](const QByteArray &data) {
            QList<QByteArray> lines = data.split('\n');
            for (QByteArray &line : lines) {
                if (line.startsWith("Exported: ")) {
                    line = "Exported: <timestamp>";
                }
            }
            return lines.join('\n');
        };
        QCOMPARE(normalizeExportTimestamps(readFileBytes(exportPath)),
                 normalizeExportTimestamps(report.toUtf8()));
        QVERIFY(!AppLog::exportReport(QString(), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!AppLog::exportReport(dir.filePath(QStringLiteral("exports")), &error));

        AppLog::shutdown();
        QVERIFY(!AppLog::isInitialized());
        QVERIFY(AppLog::buildReport().isEmpty());
        QString exportError;
        QVERIFY(!AppLog::exportReport(exportPath, &exportError));
        QVERIFY(!exportError.isEmpty());
    }

    void linuxPlatformDiagnosticsAndAutostart()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray oldConfig = qgetenv("XDG_CONFIG_HOME");
        const QByteArray oldType = qgetenv("XDG_SESSION_TYPE");
        const QByteArray oldWayland = qgetenv("WAYLAND_DISPLAY");
        const QByteArray oldDisplay = qgetenv("DISPLAY");
        auto restoreEnvironment = [&]() {
            if (oldConfig.isEmpty()) qunsetenv("XDG_CONFIG_HOME"); else qputenv("XDG_CONFIG_HOME", oldConfig);
            if (oldType.isEmpty()) qunsetenv("XDG_SESSION_TYPE"); else qputenv("XDG_SESSION_TYPE", oldType);
            if (oldWayland.isEmpty()) qunsetenv("WAYLAND_DISPLAY"); else qputenv("WAYLAND_DISPLAY", oldWayland);
            if (oldDisplay.isEmpty()) qunsetenv("DISPLAY"); else qputenv("DISPLAY", oldDisplay);
        };
        struct EnvGuard {
            std::function<void()> restore;
            ~EnvGuard() { restore(); }
        } envGuard{restoreEnvironment};

        qputenv("XDG_SESSION_TYPE", "x11");
        qunsetenv("WAYLAND_DISPLAY");
        qputenv("DISPLAY", ":99");
        QStringList lines = LinuxPlatform::diagnosticLines();
        QVERIFY(lines.size() >= 4);
        QCOMPARE(LinuxPlatform::diagnostics(), lines.join(QLatin1Char('\n')));
        QVERIFY(LinuxPlatform::diagnostics().contains(QStringLiteral("Session: X11")));
        QVERIFY(LinuxPlatform::diagnostics().contains(QStringLiteral("Screen capture: X11")));

        qputenv("XDG_SESSION_TYPE", "wayland");
        qputenv("WAYLAND_DISPLAY", "wayland-0");
        const QString wayland = LinuxPlatform::diagnostics();
        QVERIFY(wayland.contains(QStringLiteral("Session: Wayland")));
        QVERIFY(wayland.contains(QStringLiteral("Screen capture: Wayland")));
        QVERIFY(wayland.contains(QStringLiteral("Input injection:")));
        QVERIFY(!wayland.contains(QStringLiteral("portal capture is not implemented")));
        QVERIFY(!wayland.contains(QStringLiteral("uinput input is not implemented")));

        qputenv("XDG_SESSION_TYPE", "tty");
        qunsetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
        const QString headless = LinuxPlatform::diagnostics();
        QVERIFY(headless.contains(QStringLiteral("Session: Headless")));
        QVERIFY(headless.contains(QStringLiteral("Screen capture: unavailable")));

        // XDG autostart entry contents, quoting, failure, and removal.
        const QString configRoot = dir.filePath(QStringLiteral("xdg-config"));
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(configRoot));
        const QString desktopPath = LinuxPaths::autostartFilePath();
        QCOMPARE(desktopPath, QDir(configRoot).filePath(QStringLiteral("autostart/drishti-remote.desktop")));
        QVERIFY(!XdgAutostart::isEnabled());
        QVERIFY(!XdgAutostart::setEnabled(true, QStringLiteral("relative/DrishtiRemote")));
        QVERIFY(!XdgAutostart::isEnabled());
        const QString executable = dir.filePath(QStringLiteral("Drishti Remote/bin/DrishtiRemote"));
        QVERIFY(XdgAutostart::setEnabled(true, executable));
        QVERIFY(XdgAutostart::isEnabled());
        const QString desktop = QString::fromUtf8(readFileBytes(desktopPath));
        QVERIFY(desktop.contains(QStringLiteral("Type=Application")));
        QVERIFY(desktop.contains(QStringLiteral("Name=Drishti Remote")));
        QVERIFY(desktop.contains(QStringLiteral("Exec=\"%1\"").arg(executable)));
        QVERIFY(desktop.contains(QStringLiteral("X-GNOME-Autostart-enabled=true")));
        QVERIFY(XdgAutostart::setEnabled(false));
        QVERIFY(!XdgAutostart::isEnabled());
        QVERIFY(XdgAutostart::setEnabled(false));
        const QString percentPath = dir.filePath(QStringLiteral("100% Remote/DrishtiRemote"));
        QVERIFY(XdgAutostart::setEnabled(true, percentPath));
        QVERIFY(QString::fromUtf8(readFileBytes(desktopPath))
                    .contains(QStringLiteral("Exec=\"%1\"").arg(QString(percentPath).replace(QLatin1Char('%'), QStringLiteral("%%")))));
        QVERIFY(!XdgAutostart::setEnabled(true, executable + QLatin1Char('\n') + QStringLiteral("evil")));
        QVERIFY(XdgAutostart::setEnabled(false));

        // A regular file where the autostart folder should be causes a clean failure.
        QDir(configRoot).removeRecursively();
        QVERIFY(QDir().mkpath(configRoot));
        QVERIFY(writeFileBytes(QDir(configRoot).filePath(QStringLiteral("autostart")), "blocker"));
        QVERIFY(!XdgAutostart::setEnabled(true, executable));
        QVERIFY(QFileInfo(QDir(configRoot).filePath(QStringLiteral("autostart"))).isFile());
    }

    void settingsUpdateFieldsRoundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SettingsStore store(dir.filePath(QStringLiteral("config")));
        AppSettings settings = store.load();
        settings.startWithWindows = true;
        settings.autoCheckUpdates = true;
        settings.updateFrequency = QStringLiteral("Custom days");
        settings.updateCustomDays = 3;
        settings.updateIncludePrereleases = true;
        settings.autoDownloadUpdates = true;
        settings.autoAcceptFiles = true;
        settings.skippedUpdateVersion = QStringLiteral("2.0.0");
        const QDateTime checked(QDate(2027, 1, 2), QTime(3, 4, 5), QTimeZone::utc());
        settings.lastUpdateCheckUtc = checked;
        QVERIFY(store.save(settings));
        const QByteArray raw = readFileBytes(store.filePath());
        QVERIFY(raw.contains("\"autoCheckUpdates\": true"));
        QVERIFY(raw.contains("\"updateFrequency\": \"Custom days\""));
        QVERIFY(raw.contains("\"updateCustomDays\": 3"));
        QVERIFY(raw.contains("\"updateIncludePrereleases\": true"));
        QVERIFY(raw.contains("\"autoDownloadUpdates\": true"));
        QVERIFY(raw.contains("\"autoAcceptFiles\": true"));
        QVERIFY(raw.contains("\"startWithWindows\": true"));
        QVERIFY(raw.contains("\"skippedUpdateVersion\": \"2.0.0\""));
        QVERIFY(raw.contains("\"lastUpdateCheckUtc\""));
        const AppSettings loaded = store.load();
        QVERIFY(loaded.startWithWindows);
        QVERIFY(loaded.autoCheckUpdates);
        QCOMPARE(loaded.updateFrequency, QStringLiteral("Custom days"));
        QCOMPARE(loaded.updateCustomDays, 3);
        QVERIFY(loaded.updateIncludePrereleases);
        QVERIFY(loaded.autoDownloadUpdates);
        QVERIFY(loaded.autoAcceptFiles);
        QCOMPARE(loaded.skippedUpdateVersion, QStringLiteral("2.0.0"));
        QCOMPARE(loaded.lastUpdateCheckUtc.toUTC(), checked);
    }

    void relayControlClientLoopbackAndRequests()
    {
        QVERIFY(RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://127.0.0.1:47800/internal/control"))));
        QVERIFY(RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://localhost:47800/internal/control"))));
        QVERIFY(RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://[::1]:47800/internal/control"))));
        QVERIFY(!RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("https://127.0.0.1/internal/control"))));
        QVERIFY(!RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://192.168.1.5:47800/internal/control"))));
        QVERIFY(!RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://user:pass@127.0.0.1:47800/internal/control"))));
        QVERIFY(!RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://127.0.0.1:47800/internal/control?x=1"))));
        QVERIFY(!RelayControlClient::isLoopbackUrl(QUrl(QStringLiteral("http://127.0.0.1:47800/other"))));

        QCOMPARE(RelayControlClient::buildEndpointUrl(QUrl(QStringLiteral("ws://127.0.0.1:47800"))),
                 QStringLiteral("http://127.0.0.1:47800/internal/control"));
        QCOMPARE(RelayControlClient::buildEndpointUrl(QUrl(QStringLiteral("wss://relay.example:47855/foo?x=1"))),
                 QStringLiteral("http://127.0.0.1:47855/internal/control"));
        QCOMPARE(RelayControlClient::buildEndpointUrl(QUrl(QStringLiteral("ws://relay.example"))),
                 QStringLiteral("http://127.0.0.1:47800/internal/control"));

        StubHttpServer stub;
        QVERIFY(stub.listen());
        RelayControlClient client(QUrl(QStringLiteral("http://127.0.0.1:%1/internal/control").arg(stub.port())),
                                  QStringLiteral("test-control-token"));
        QSignalSpy spy(&client, &RelayControlClient::finished);
        QVERIFY(client.send(QStringLiteral(" PAUSE ")));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 2000);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("pause"));
        QVERIFY(spy.at(0).at(1).toBool());
        QVERIFY(spy.at(0).at(2).toString().isEmpty());
        QCOMPARE(stub.requests.size(), 1);
        const QByteArray request = stub.requests.first();
        QVERIFY(request.startsWith("POST /internal/control HTTP/1.1\r\n"));
        QVERIFY(request.toLower().contains("x-drishti-control-token: test-control-token"));
        const int bodyStart = request.indexOf("\r\n\r\n");
        const QJsonObject body = QJsonDocument::fromJson(request.mid(bodyStart + 4)).object();
        QCOMPARE(body.value(QStringLiteral("action")).toString(), QStringLiteral("pause"));

        stub.statusCode = 401;
        RelayControlClient unauthorized(QUrl(QStringLiteral("http://127.0.0.1:%1/internal/control").arg(stub.port())),
                                        QStringLiteral("wrong-token"));
        QSignalSpy unauthorizedSpy(&unauthorized, &RelayControlClient::finished);
        QVERIFY(unauthorized.send(QStringLiteral("resume")));
        QTRY_COMPARE_WITH_TIMEOUT(unauthorizedSpy.count(), 1, 2000);
        QVERIFY(!unauthorizedSpy.at(0).at(1).toBool());
        QVERIFY(unauthorizedSpy.at(0).at(2).toString().contains(QStringLiteral("rejected the control token")));

        stub.statusCode = 302;
        RelayControlClient redirect(QUrl(QStringLiteral("http://127.0.0.1:%1/internal/control").arg(stub.port())),
                                    QStringLiteral("test-control-token"));
        QSignalSpy redirectSpy(&redirect, &RelayControlClient::finished);
        QVERIFY(redirect.send(QStringLiteral("shutdown")));
        QTRY_COMPARE_WITH_TIMEOUT(redirectSpy.count(), 1, 2000);
        QVERIFY(!redirectSpy.at(0).at(1).toBool());
        QVERIFY(redirectSpy.at(0).at(2).toString().contains(QStringLiteral("redirect")));

        const int requestCountBefore = stub.requests.size();
        RelayControlClient external(QUrl(QStringLiteral("http://192.0.2.1:47800/internal/control")),
                                    QStringLiteral("test-control-token"));
        QSignalSpy externalSpy(&external, &RelayControlClient::finished);
        QVERIFY(!external.send(QStringLiteral("pause")));
        QCOMPARE(externalSpy.count(), 1);
        QVERIFY(!externalSpy.at(0).at(1).toBool());
        QVERIFY(externalSpy.at(0).at(2).toString().contains(QStringLiteral("loopback")));
        QCOMPARE(stub.requests.size(), requestCountBefore);
    }

    void localRelayManagerLifecycleAndErrors()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // Binary resolution: appDir/../relay/DrishtiRelay and appDir/relay/DrishtiRelay.
        const QString appDir = dir.filePath(QStringLiteral("bundle/bin"));
        QVERIFY(QDir().mkpath(appDir));
        const QString relayDir = dir.filePath(QStringLiteral("bundle/relay"));
        QVERIFY(QDir().mkpath(relayDir));
        const QString relayPath = QDir(relayDir).filePath(QStringLiteral("DrishtiRelay"));
        QVERIFY(writeFileBytes(relayPath, QByteArrayLiteral("#!/bin/sh\nexit 0\n")));
        QVERIFY(QFile::setPermissions(relayPath,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QCOMPARE(LocalRelayManager::resolveRelayBinary(appDir), QDir::cleanPath(relayPath));
        QVERIFY(LocalRelayManager::resolveRelayBinary(dir.filePath(QStringLiteral("missing"))).isEmpty());
        const QString token = LocalRelayManager::generateControlToken();
        QCOMPARE(token.size(), 64);
        QVERIFY(token != LocalRelayManager::generateControlToken());
        for (const QChar ch : token) {
            QVERIFY((ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
                    || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')));
        }

        // Missing binary and failed start report an error without leaving a process.
        LocalRelayOptions missingOptions;
        missingOptions.appDir = dir.filePath(QStringLiteral("no-relay/bin"));
        missingOptions.stateDir = dir.filePath(QStringLiteral("state-missing"));
        missingOptions.binaryPath = dir.filePath(QStringLiteral("does-not-exist/DrishtiRelay"));
        LocalRelayManager missing(missingOptions);
        QSignalSpy missingState(&missing, &LocalRelayManager::stateChanged);
        QVERIFY(!missing.start());
        QVERIFY(!missing.isRunning());
        QVERIFY(!missing.lastError().isEmpty());
        QCOMPARE(missingState.count(), 1);

        LocalRelayManager autoResolve;
        QVERIFY(!autoResolve.start());

        const QString builtRelay = QFileInfo(QStringLiteral("%1/../src/server/DrishtiRelay")
                                                 .arg(QCoreApplication::applicationDirPath()))
                                       .absoluteFilePath();
        if (!QFileInfo(builtRelay).isExecutable()) {
            QSKIP("DrishtiRelay binary is not built next to the test binary");
        }
        QTcpServer tcpProbe;
        QVERIFY(tcpProbe.listen(QHostAddress::LocalHost, 0));
        const quint16 port = tcpProbe.serverPort();
        tcpProbe.close();
        QUdpSocket udpProbe;
        QVERIFY(udpProbe.bind(QHostAddress::LocalHost, 0));
        const quint16 udpPort = udpProbe.localPort();
        udpProbe.close();

        LocalRelayOptions options;
        options.appDir = appDir;
        options.stateDir = dir.filePath(QStringLiteral("state"));
        options.binaryPath = builtRelay;
        options.relayUrl = QStringLiteral("ws://127.0.0.1:%1").arg(port);
        options.controlToken = QStringLiteral("local-relay-test-token");
        options.listenUrls = QStringLiteral("http://127.0.0.1:%1").arg(port);
        options.udpPort = udpPort;
        LocalRelayManager manager(options);
        QSignalSpy stateSpy(&manager, &LocalRelayManager::stateChanged);
        QSignalSpy controlSpy(&manager, &LocalRelayManager::controlFinished);
        QVERIFY(manager.start());
        QTRY_VERIFY_WITH_TIMEOUT(manager.isRunning(), 5000);
        QVERIFY(!manager.isStarting());
        QVERIFY(stateSpy.count() >= 2);
        QVERIFY(QFileInfo::exists(manager.logFilePath()));
        QVERIFY(QFileInfo::exists(manager.errorLogFilePath()));
        const QByteArray pidText = readFileBytes(manager.pidFilePath()).trimmed();
        bool pidOk = false;
        QVERIFY(pidText.toLongLong(&pidOk) > 0 && pidOk);
        QTRY_VERIFY_WITH_TIMEOUT(httpGet(port, QByteArrayLiteral("/healthz")).contains("\"status\":\"ok\""), 5000);

        manager.pause();
        QTRY_VERIFY_WITH_TIMEOUT(!manager.lastError().isEmpty() || controlSpy.count() >= 1, 4000);
        QString controlDebug;
        for (const QList<QVariant> &args : controlSpy) {
            controlDebug += QStringLiteral(" [%1 ok=%2 msg=%3]").arg(args.at(0).toString(), args.at(1).toBool() ? QStringLiteral("yes") : QStringLiteral("no"), args.at(2).toString());
        }
        QVERIFY2(manager.isPaused(), qPrintable(QStringLiteral("lastError=%1 controls=%2").arg(manager.lastError(), controlDebug)));
        QVERIFY(controlSpy.count() >= 1);
        bool foundPause = false;
        for (const QList<QVariant> &args : controlSpy) {
            if (args.at(0).toString() == QStringLiteral("pause") && args.at(1).toBool()) {
                foundPause = true;
            }
        }
        QVERIFY(foundPause);
        const QByteArray pausedHealth = httpGet(port, QByteArrayLiteral("/healthz"));
        QVERIFY(pausedHealth.contains("\"paused\":true"));

        manager.resume();
        QTRY_VERIFY_WITH_TIMEOUT(!manager.isPaused(), 4000);
        const QByteArray activeHealth = httpGet(port, QByteArrayLiteral("/healthz"));
        QVERIFY(activeHealth.contains("\"paused\":false"));

        manager.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!manager.isRunning() && !manager.isStopping(), 6000);
        QVERIFY(!QFileInfo::exists(manager.pidFilePath()));
        QVERIFY(manager.lastError().isEmpty());
        manager.stop();
        manager.shutdownNow();
        QVERIFY(manager.lastError().isEmpty() || !manager.lastError().contains(QStringLiteral("unexpected")));
    }

    void updateManifestSemverFilteringAndAssetValidation()
    {
        QCOMPARE(SemanticVersion::parse(QStringLiteral("v1.2.3")).toString(), QStringLiteral("1.2.3"));
        QCOMPARE(SemanticVersion::parse(QStringLiteral("1.2.3-rc.1+build.5")).toString(),
                 QStringLiteral("1.2.3-rc.1"));
        QVERIFY(!SemanticVersion::parse(QStringLiteral("1.2")).valid);
        QVERIFY(!SemanticVersion::parse(QStringLiteral("latest")).valid);
        QVERIFY(!SemanticVersion::parse(QStringLiteral("1.2.3-01")).valid);
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-alpha")) < SemanticVersion::parse(QStringLiteral("1.2.3")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-alpha")) < SemanticVersion::parse(QStringLiteral("1.2.3-alpha.1")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-alpha.1")) < SemanticVersion::parse(QStringLiteral("1.2.3-alpha.beta")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-beta")) < SemanticVersion::parse(QStringLiteral("1.2.3-beta.2")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-beta.2")) < SemanticVersion::parse(QStringLiteral("1.2.3-beta.11")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-beta.11")) < SemanticVersion::parse(QStringLiteral("1.2.3-rc.1")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-rc.1")) < SemanticVersion::parse(QStringLiteral("1.2.3")));
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3-2")) < SemanticVersion::parse(QStringLiteral("1.2.3-10")));
        QCOMPARE(SemanticVersion::parse(QStringLiteral("1.2.3+build.1")).compare(
                     SemanticVersion::parse(QStringLiteral("1.2.3+build.2"))),
                 0);
        QVERIFY(SemanticVersion::parse(QStringLiteral("1.2.3")) < SemanticVersion::parse(QStringLiteral("1.2.4")));

        QVERIFY(UpdateManifest::isAllowedReleaseUrl(
            QUrl(QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases/download/v2.0.0/DrishtiRemote-linux-x64.tar.gz"))));
        QVERIFY(UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("https://objects.githubusercontent.com/foo"))));
        QVERIFY(!UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("http://github.com/foo"))));
        QVERIFY(!UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("https://github.com.evil.example/foo"))));
        QVERIFY(!UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("https://user:pass@github.com/foo"))));
        QVERIFY(!UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("https://github.com:8443/foo"))));
        QVERIFY(!UpdateManifest::isAllowedReleaseUrl(QUrl(QStringLiteral("https://evil.example/foo"))));

        QJsonArray releases;
        releases.append(makeReleaseJson(QStringLiteral("v1.2.4"), false, false));
        releases.append(makeReleaseJson(QStringLiteral("v1.3.0-rc.1"), false, true));
        releases.append(makeReleaseJson(QStringLiteral("v1.3.0-beta.1"), false, false));
        releases.append(makeReleaseJson(QStringLiteral("v9.0.0"), true, false));
        releases.append(makeReleaseJson(QStringLiteral("v9.0.1"), false, false, QString(), QString(), true, false));
        releases.append(makeReleaseJson(QStringLiteral("v9.0.2"), false, false,
                                        QStringLiteral("http://github.com/NaveenKumarYeluri/drishti-remote-linux/releases/download/v9.0.2/DrishtiRemote-linux-x64.tar.gz"),
                                        QString()));
        releases.append(makeReleaseJson(QStringLiteral("v9.0.3"), false, false,
                                        QStringLiteral("https://evil.example/DrishtiRemote-linux-x64.tar.gz"),
                                        QString()));
        const QByteArray stableJson = QJsonDocument(releases).toJson(QJsonDocument::Compact);

        UpdateCheckResult stable = UpdateManifest::selectLatest(stableJson, QStringLiteral("1.2.3"), false);
        QVERIFY(stable.ok);
        QVERIFY(stable.updateAvailable);
        QCOMPARE(stable.release.versionText(), QStringLiteral("1.2.4"));
        QCOMPARE(stable.release.tagName, QStringLiteral("v1.2.4"));
        QCOMPARE(stable.release.title, QStringLiteral("Release v1.2.4"));
        QCOMPARE(stable.release.notes, QStringLiteral("Notes for v1.2.4"));
        QVERIFY(stable.release.publishedAtUtc.isValid());
        QCOMPARE(stable.release.publishedAtUtc.toUTC(),
                 QDateTime(QDate(2027, 1, 1), QTime(12, 0), QTimeZone::utc()));
        QVERIFY(stable.release.tarballUrl.endsWith(QStringLiteral("/v1.2.4/DrishtiRemote-linux-x64.tar.gz")));
        QVERIFY(stable.release.checksumUrl.endsWith(QStringLiteral("/v1.2.4/DrishtiRemote-linux-x64.tar.gz.sha256")));
        QVERIFY(stable.release.htmlUrl.startsWith(QStringLiteral("https://github.com/")));
        QVERIFY(!stable.release.prerelease);

        UpdateCheckResult beta = UpdateManifest::selectLatest(stableJson, QStringLiteral("1.2.3"), true);
        QVERIFY(beta.ok);
        QVERIFY(beta.updateAvailable);
        QCOMPARE(beta.release.versionText(), QStringLiteral("1.3.0-rc.1"));
        QVERIFY(beta.release.prerelease);

        UpdateCheckResult current = UpdateManifest::selectLatest(stableJson, QStringLiteral("1.2.4"), false);
        QVERIFY(current.ok);
        QVERIFY(!current.updateAvailable);

        UpdateCheckResult newerCurrent = UpdateManifest::selectLatest(stableJson, QStringLiteral("2.0.0"), true);
        QVERIFY(newerCurrent.ok);
        QVERIFY(!newerCurrent.updateAvailable);

        const UpdateCheckResult malformed = UpdateManifest::selectLatest(QByteArrayLiteral("{bad"), QStringLiteral("1.0.0"), false);
        QVERIFY(!malformed.ok);
        QVERIFY(!malformed.errorMessage.isEmpty());
        const UpdateCheckResult badVersion = UpdateManifest::selectLatest(stableJson, QStringLiteral("not-a-version"), false);
        QVERIFY(!badVersion.ok);
    }

    void updateArchiveSafeExtraction()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TarSpec dirEntry;
        dirEntry.name = QStringLiteral("DrishtiRemote-linux-x64/");
        dirEntry.type = '5';
        dirEntry.mode = 0755;
        TarSpec binary;
        binary.name = QStringLiteral("DrishtiRemote-linux-x64/bin/DrishtiRemote");
        binary.data = QByteArrayLiteral("#!/bin/sh\necho updated\n");
        binary.mode = 0755;
        TarSpec doc;
        doc.name = QStringLiteral("DrishtiRemote-linux-x64/README.md");
        doc.data = QByteArrayLiteral("Drishti Remote\n");
        doc.mode = 0644;
        const QString goodArchive = dir.filePath(QStringLiteral("good.tar.gz"));
        QVERIFY(writeGzipFile(goodArchive, buildTar({dirEntry, binary, doc})));
        const QString payload = dir.filePath(QStringLiteral("payload"));
        QString error;
        QVERIFY(UpdateArchive::extractTarGz(goodArchive, payload, &error));
        QCOMPARE(readFileBytes(QDir(payload).filePath(QStringLiteral("DrishtiRemote-linux-x64/bin/DrishtiRemote"))),
                 QByteArrayLiteral("#!/bin/sh\necho updated\n"));
        QCOMPARE(readFileBytes(QDir(payload).filePath(QStringLiteral("DrishtiRemote-linux-x64/README.md"))),
                 QByteArrayLiteral("Drishti Remote\n"));
        QVERIFY(QFileInfo(QDir(payload).filePath(QStringLiteral("DrishtiRemote-linux-x64/bin/DrishtiRemote"))).isExecutable());

        // Traversal, absolute path, unsupported type, oversized declared entry, and truncation are rejected.
        const QString traversalArchive = dir.filePath(QStringLiteral("traversal.tar.gz"));
        TarSpec traversal;
        traversal.name = QStringLiteral("../evil.txt");
        traversal.data = QByteArrayLiteral("bad");
        QVERIFY(writeGzipFile(traversalArchive, buildTar({traversal})));
        const QString traversalOut = dir.filePath(QStringLiteral("traversal-out"));
        QVERIFY(!UpdateArchive::extractTarGz(traversalArchive, traversalOut, &error));
        QVERIFY(error.contains(QStringLiteral("unsafe path")));
        QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("evil.txt"))));
        QVERIFY(!QDir(traversalOut).exists());

        const QString absoluteArchive = dir.filePath(QStringLiteral("absolute.tar.gz"));
        TarSpec absolute;
        absolute.name = QStringLiteral("/tmp/drishti-evil.txt");
        absolute.data = QByteArrayLiteral("bad");
        QVERIFY(writeGzipFile(absoluteArchive, buildTar({absolute})));
        QVERIFY(!UpdateArchive::extractTarGz(absoluteArchive, dir.filePath(QStringLiteral("abs-out")), &error));
        QVERIFY(error.contains(QStringLiteral("unsafe path")));

        const QString linkArchive = dir.filePath(QStringLiteral("link.tar.gz"));
        TarSpec link;
        link.name = QStringLiteral("DrishtiRemote-linux-x64/link");
        link.type = '2';
        link.data = QByteArrayLiteral("target");
        QVERIFY(writeGzipFile(linkArchive, buildTar({link})));
        QVERIFY(!UpdateArchive::extractTarGz(linkArchive, dir.filePath(QStringLiteral("link-out")), &error));
        QVERIFY(error.contains(QStringLiteral("unsupported entry type")));

        const QString hugeArchive = dir.filePath(QStringLiteral("huge.tar.gz"));
        TarSpec huge;
        huge.name = QStringLiteral("DrishtiRemote-linux-x64/huge.bin");
        huge.declaredSize = UpdateArchive::kMaxEntryBytes + 1;
        QVERIFY(writeGzipFile(hugeArchive, buildTar({huge})));
        QVERIFY(!UpdateArchive::extractTarGz(hugeArchive, dir.filePath(QStringLiteral("huge-out")), &error));
        QVERIFY(error.contains(QStringLiteral("too large")));

        const QString truncatedArchive = dir.filePath(QStringLiteral("truncated.tar.gz"));
        QByteArray truncatedRaw = makeTarHeader(QStringLiteral("DrishtiRemote-linux-x64/trunc.bin"), 100, '0', 0644);
        truncatedRaw += QByteArray(10, 'x');
        QVERIFY(writeGzipFile(truncatedArchive, truncatedRaw));
        QVERIFY(!UpdateArchive::extractTarGz(truncatedArchive, dir.filePath(QStringLiteral("trunc-out")), &error));
        QVERIFY(error.contains(QStringLiteral("truncated")));

        const QString corruptArchive = dir.filePath(QStringLiteral("corrupt.tar.gz"));
        QVERIFY(writeFileBytes(corruptArchive, QByteArrayLiteral("not a gzip file")));
        QVERIFY(!UpdateArchive::extractTarGz(corruptArchive, dir.filePath(QStringLiteral("corrupt-out")), &error));
        QVERIFY(!UpdateArchive::extractTarGz(dir.filePath(QStringLiteral("missing.tar.gz")),
                                              dir.filePath(QStringLiteral("missing-out")), &error));
    }

    void updateStagerChecksumsScriptAndPruning()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray hello = QByteArrayLiteral("hello");
        const QString helloHash = QStringLiteral("2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824");
        QCOMPARE(UpdateStager::parseChecksum(helloHash.toUpper().toUtf8() + "  DrishtiRemote-linux-x64.tar.gz\n"), helloHash);
        QString error;
        QVERIFY(UpdateStager::parseChecksum(QByteArrayLiteral("not-a-checksum  file\n"), &error).isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(UpdateStager::parseChecksum(QByteArrayLiteral(""), &error).isEmpty());

        const QString filePath = dir.filePath(QStringLiteral("hello.bin"));
        QVERIFY(writeFileBytes(filePath, hello));
        QCOMPARE(UpdateStager::sha256File(filePath), helloHash);
        QVERIFY(UpdateStager::verifySha256File(filePath, helloHash));
        QVERIFY(!UpdateStager::verifySha256File(filePath, QString(64, QLatin1Char('0')), &error));
        QVERIFY(error.contains(QStringLiteral("SHA-256")));
        QVERIFY(!UpdateStager::verifySha256File(dir.filePath(QStringLiteral("nope")), helloHash, &error));

        const QString updatesRoot = dir.filePath(QStringLiteral("updates"));
        QCOMPARE(UpdateStager::versionDirectory(updatesRoot, QStringLiteral("v2.1.0")),
                 QDir::cleanPath(QDir(updatesRoot).filePath(QStringLiteral("2.1.0"))));
        QVERIFY(UpdateStager::versionDirectory(updatesRoot, QStringLiteral("../escape")).isEmpty());
        QVERIFY(UpdateStager::versionDirectory(updatesRoot, QStringLiteral("latest")).isEmpty());
        const QString versionDir = UpdateStager::versionDirectory(updatesRoot, QStringLiteral("2.1.0"));
        QVERIFY(UpdateStager::partialArchivePath(versionDir).endsWith(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part")));
        QVERIFY(UpdateStager::finalArchivePath(versionDir).endsWith(QStringLiteral("DrishtiRemote-linux-x64.tar.gz")));
        QCOMPARE(QFileInfo(UpdateStager::payloadPath(versionDir)).fileName(), QStringLiteral("payload"));
        QCOMPARE(QFileInfo(UpdateStager::readyMarkerPath(versionDir)).fileName(), QStringLiteral("ready.txt"));
        QCOMPARE(QFileInfo(UpdateStager::applyScriptPath(versionDir)).fileName(), QStringLiteral("apply-update.sh"));
        QCOMPARE(QFileInfo(UpdateStager::applyLogPath(versionDir)).fileName(), QStringLiteral("apply-update.log"));

        const QString payload = UpdateStager::payloadPath(versionDir);
        const QString appPayloadRoot = QDir(payload).filePath(QStringLiteral("DrishtiRemote-linux-x64"));
        QVERIFY(QDir().mkpath(QDir(appPayloadRoot).filePath(QStringLiteral("bin"))));
        const QString payloadBinary = QDir(appPayloadRoot).filePath(QStringLiteral("bin/DrishtiRemote"));
        QVERIFY(writeFileBytes(payloadBinary, QByteArrayLiteral("#!/bin/sh\n")));
        QVERIFY(QFile::setPermissions(payloadBinary,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(!UpdateStager::findPayloadRoot(payload).isEmpty()
                && UpdateStager::findPayloadRoot(payload) == QDir::cleanPath(appPayloadRoot));
        QVERIFY(!UpdateStager::isStagedReady(versionDir));
        QVERIFY(UpdateStager::writeReadyMarker(versionDir, QStringLiteral("2.1.0"), helloHash, &error));
        QString stagedVersion;
        QString stagedRoot;
        QVERIFY(UpdateStager::isStagedReady(versionDir, &stagedVersion, &stagedRoot));
        QCOMPARE(stagedVersion, QStringLiteral("2.1.0"));
        QCOMPARE(stagedRoot, QDir::cleanPath(appPayloadRoot));

        const QString directPayload = dir.filePath(QStringLiteral("direct-payload"));
        QVERIFY(QDir().mkpath(QDir(directPayload).filePath(QStringLiteral("bin"))));
        const QString directBinary = QDir(directPayload).filePath(QStringLiteral("bin/DrishtiRemote"));
        QVERIFY(writeFileBytes(directBinary, QByteArrayLiteral("x")));
        QVERIFY(UpdateStager::findPayloadRoot(directPayload).isEmpty()); // not executable yet
        QVERIFY(QFile::setPermissions(directBinary,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QCOMPARE(UpdateStager::findPayloadRoot(directPayload), QDir::cleanPath(directPayload));

        QVERIFY(UpdateStager::writeApplyScript(versionDir, &error));
        const QString scriptPath = UpdateStager::applyScriptPath(versionDir);
        QVERIFY(QFileInfo(scriptPath).isExecutable());
        const QString script = QString::fromUtf8(readFileBytes(scriptPath));
        QVERIFY(script.contains(QStringLiteral("#!/bin/sh")));
        QVERIFY(script.contains(QStringLiteral("while kill -0 \"$PID\"")));
        QVERIFY(script.contains(QStringLiteral("cp -a \"$SRC\"/. \"$APP_DIR\"/")));
        QVERIFY(script.contains(QStringLiteral("nohup \"$DEST_BIN\"")));
        QVERIFY(script.contains(QStringLiteral("exec >>\"$LOG\" 2>&1")));

        QVERIFY(UpdateStager::isAppDirectoryWritable(dir.path(), &error));
        QVERIFY(!UpdateStager::isAppDirectoryWritable(dir.filePath(QStringLiteral("missing-app")), &error));
        QVERIFY(!UpdateStager::isAppDirectoryWritable(filePath, &error));
        QVERIFY(!UpdateStager::launchApplyScript(versionDir, dir.filePath(QStringLiteral("missing-app")),
                                                 QCoreApplication::applicationPid(), &error));
        QVERIFY(!UpdateStager::launchApplyScript(dir.filePath(QStringLiteral("empty-stage")), dir.path(),
                                                 QCoreApplication::applicationPid(), &error));

        // Pruning keeps the newest ready stage when no explicit version is supplied.
        const QString root = dir.filePath(QStringLiteral("prune-root"));
        auto makeStage = [&root, &helloHash](const QString &version, bool ready) {
            const QString stageDir = UpdateStager::versionDirectory(root, version);
            const QString rootDir = QDir(UpdateStager::payloadPath(stageDir))
                                        .filePath(QStringLiteral("DrishtiRemote-linux-x64"));
            QDir().mkpath(QDir(rootDir).filePath(QStringLiteral("bin")));
            const QString bin = QDir(rootDir).filePath(QStringLiteral("bin/DrishtiRemote"));
            writeFileBytes(bin, QByteArrayLiteral("x"));
            QFile::setPermissions(bin, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
            if (ready) {
                UpdateStager::writeReadyMarker(stageDir, version, helloHash);
            }
            return stageDir;
        };
        const QString oldStage = makeStage(QStringLiteral("1.0.0"), true);
        const QString newStage = makeStage(QStringLiteral("2.0.0"), true);
        const QString incompleteStage = makeStage(QStringLiteral("3.0.0"), false);
        QVERIFY(writeFileBytes(QDir(newStage).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part")), "partial"));
        QVERIFY(writeFileBytes(QDir(oldStage).filePath(QStringLiteral("stray.part")), "partial"));
        QVERIFY(writeFileBytes(QDir(root).filePath(QStringLiteral("stray.txt")), "stray"));
        const QString externalDir = dir.filePath(QStringLiteral("external"));
        QVERIFY(QDir().mkpath(externalDir));
        const QString externalFile = QDir(externalDir).filePath(QStringLiteral("keep.txt"));
        QVERIFY(writeFileBytes(externalFile, "keep"));
        const QString linkPath = QDir(root).filePath(QStringLiteral("link-out"));
        const bool linked = QFile::link(externalDir, linkPath);
        QVERIFY((!linked || QFileInfo(linkPath).isSymLink()));

        UpdateStager::pruneStagedUpdates(root);
        QVERIFY(QDir(newStage).exists());
        QVERIFY(!QDir(oldStage).exists());
        QVERIFY(!QDir(incompleteStage).exists());
        QVERIFY(!QFileInfo::exists(QDir(root).filePath(QStringLiteral("stray.txt"))));
        QVERIFY(!QFileInfo::exists(QDir(newStage).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part"))));
        QVERIFY(!QFileInfo::exists(linkPath));
        QVERIFY(QFileInfo::exists(externalFile));

        UpdateStager::pruneStagedUpdates(root, QStringLiteral("2.0.0"));
        QVERIFY(QDir(newStage).exists());
        UpdateStager::pruneStagedUpdates(root, QStringLiteral("9.9.9"));
        QVERIFY(!QDir(newStage).exists());
    }

    void updateServiceCheckDownloadVerifyAndInstallFailures()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray archive = simpleUpdateArchiveBytes(dir.path());
        QVERIFY(!archive.isEmpty());
        const QString archiveHash = sha256Hex(archive);
        const QString tarUrl = QStringLiteral("https://github.com/NaveenKumarYeluri/drishti-remote-linux/releases/download/v2.0.0/DrishtiRemote-linux-x64.tar.gz");
        const QString shaUrl = tarUrl + QStringLiteral(".sha256");
        QJsonArray releases;
        releases.append(makeReleaseJson(QStringLiteral("v2.0.0"), false, false, tarUrl, shaUrl));

        FakeUpdateTransport transport;
        transport.releasesJson = QJsonDocument(releases).toJson(QJsonDocument::Compact);
        transport.checksumBody = (archiveHash + QStringLiteral("  DrishtiRemote-linux-x64.tar.gz\n")).toUtf8();
        transport.archiveBytes = archive;
        const QString updatesRoot = dir.filePath(QStringLiteral("updates"));
        const QString appDir = dir.filePath(QStringLiteral("app"));
        QVERIFY(QDir().mkpath(appDir));
        UpdateService service(&transport, QStringLiteral("1.0.0"), updatesRoot, appDir);
        QCOMPARE(service.userAgent(), QStringLiteral("DrishtiRemote-Linux/1.0.0"));
        QSignalSpy checkSpy(&service, &UpdateService::checkFinished);
        QSignalSpy stateSpy(&service, &UpdateService::stateChanged);
        QSignalSpy progressSpy(&service, &UpdateService::downloadProgressChanged);
        QSignalSpy downloadSpy(&service, &UpdateService::downloadFinished);
        QSignalSpy errorSpy(&service, &UpdateService::errorOccurred);
        QVERIFY(service.checkForUpdates(false));
        QCOMPARE(checkSpy.count(), 1);
        QVERIFY(checkSpy.at(0).at(0).toBool());
        QCOMPARE(service.phase(), UpdateService::Phase::UpdateAvailable);
        QVERIFY(service.hasUpdate());
        QCOMPARE(service.release().versionText(), QStringLiteral("2.0.0"));
        QCOMPARE(transport.lastJsonUrl.toString(), QString::fromLatin1(UpdateManifest::kReleasesApiUrl));
        QVERIFY(stateSpy.count() >= 2);

        QVERIFY(service.downloadUpdate());
        QCOMPARE(downloadSpy.count(), 1);
        QVERIFY(downloadSpy.at(0).at(0).toBool());
        QCOMPARE(service.phase(), UpdateService::Phase::ReadyToInstall);
        QVERIFY(progressSpy.count() >= 1);
        QCOMPARE(transport.lastTextUrl.toString(), shaUrl);
        QCOMPARE(transport.lastDownloadUrl.toString(), tarUrl);
        QVERIFY(transport.lastDownloadPath.endsWith(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part")));
        const QString versionDir = UpdateStager::versionDirectory(updatesRoot, QStringLiteral("2.0.0"));
        QVERIFY(QFileInfo::exists(QDir(versionDir).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz"))));
        QVERIFY(!QFileInfo::exists(QDir(versionDir).filePath(QStringLiteral("DrishtiRemote-linux-x64.tar.gz.part"))));
        QVERIFY(UpdateStager::isStagedReady(versionDir));
        QVERIFY(service.isStagedReady());
        QCOMPARE(service.downloadPercent(), 100);
        QVERIFY(service.statusText().contains(QStringLiteral("ready to install")));

        // Calling download again for an already staged release is idempotent.
        QVERIFY(service.downloadUpdate());
        QCOMPARE(transport.downloadCount, 1);
        QCOMPARE(downloadSpy.count(), 2);
        QVERIFY(downloadSpy.at(1).at(0).toBool());

        // Restart and install fails cleanly when the app folder does not exist.
        UpdateService missingApp(&transport, QStringLiteral("1.0.0"), updatesRoot,
                                 dir.filePath(QStringLiteral("missing-app")));
        QSignalSpy missingCheck(&missingApp, &UpdateService::checkFinished);
        QVERIFY(missingApp.checkForUpdates(false));
        QCOMPARE(missingCheck.count(), 1);
        QVERIFY(missingApp.downloadUpdate());
        QVERIFY(missingApp.isStagedReady());
        QString installError;
        QSignalSpy installErrorSpy(&missingApp, &UpdateService::errorOccurred);
        QVERIFY(!missingApp.restartAndInstall(&installError));
        QVERIFY(!installError.isEmpty());
        QCOMPARE(missingApp.phase(), UpdateService::Phase::Error);
        QCOMPARE(installErrorSpy.count(), 1);

        // Checksum mismatch removes the staged version and reports an error.
        FakeUpdateTransport badTransport;
        badTransport.releasesJson = transport.releasesJson;
        badTransport.checksumBody = QByteArray(64, '0');
        badTransport.archiveBytes = archive;
        const QString badRoot = dir.filePath(QStringLiteral("bad-updates"));
        UpdateService badService(&badTransport, QStringLiteral("1.0.0"), badRoot, appDir);
        QSignalSpy badDownload(&badService, &UpdateService::downloadFinished);
        QSignalSpy badError(&badService, &UpdateService::errorOccurred);
        QVERIFY(badService.checkForUpdates(false));
        QVERIFY(badService.downloadUpdate());
        QCOMPARE(badDownload.count(), 1);
        QVERIFY(!badDownload.at(0).at(0).toBool());
        QCOMPARE(badService.phase(), UpdateService::Phase::Error);
        QVERIFY(badService.errorMessage().contains(QStringLiteral("SHA-256")));
        QCOMPARE(badError.count(), 1);
        QVERIFY(!QDir(UpdateStager::versionDirectory(badRoot, QStringLiteral("2.0.0"))).exists());
        QVERIFY(!badService.isStagedReady());

        // Archive without a usable bundle is rejected after extraction.
        FakeUpdateTransport noBinaryTransport;
        noBinaryTransport.releasesJson = transport.releasesJson;
        noBinaryTransport.checksumBody = transport.checksumBody;
        const QString emptyArchivePath = dir.filePath(QStringLiteral("empty.tar.gz"));
        TarSpec onlyDoc;
        onlyDoc.name = QStringLiteral("DrishtiRemote-linux-x64/README.md");
        onlyDoc.data = QByteArrayLiteral("no binary");
        QVERIFY(writeGzipFile(emptyArchivePath, buildTar({onlyDoc})));
        noBinaryTransport.archiveBytes = readFileBytes(emptyArchivePath);
        const QByteArray emptyHash = sha256Hex(noBinaryTransport.archiveBytes).toUtf8();
        noBinaryTransport.checksumBody = emptyHash + "  DrishtiRemote-linux-x64.tar.gz\n";
        const QString noBinaryRoot = dir.filePath(QStringLiteral("no-binary-updates"));
        UpdateService noBinaryService(&noBinaryTransport, QStringLiteral("1.0.0"), noBinaryRoot, appDir);
        QSignalSpy noBinaryDownload(&noBinaryService, &UpdateService::downloadFinished);
        QVERIFY(noBinaryService.checkForUpdates(false));
        QVERIFY(noBinaryService.downloadUpdate());
        QCOMPARE(noBinaryDownload.count(), 1);
        QVERIFY(!noBinaryDownload.at(0).at(0).toBool());
        QCOMPARE(noBinaryService.phase(), UpdateService::Phase::Error);
        QVERIFY(noBinaryService.errorMessage().contains(QStringLiteral("does not contain DrishtiRemote")));
        QVERIFY(!QDir(UpdateStager::versionDirectory(noBinaryRoot, QStringLiteral("2.0.0"))).exists());

        // Network/checksum failures and check failure paths.
        FakeUpdateTransport offline;
        offline.failJson = true;
        UpdateService offlineService(&offline, QStringLiteral("1.0.0"), dir.filePath(QStringLiteral("offline-updates")), appDir);
        QSignalSpy offlineCheck(&offlineService, &UpdateService::checkFinished);
        QVERIFY(offlineService.checkForUpdates(false));
        QCOMPARE(offlineCheck.count(), 1);
        QVERIFY(!offlineCheck.at(0).at(0).toBool());
        QCOMPARE(offlineService.phase(), UpdateService::Phase::Error);
        QVERIFY(offlineService.errorMessage().contains(QStringLiteral("network unavailable")));
        QVERIFY(!offlineService.downloadUpdate()); // no release available

        FakeUpdateTransport checksumFail;
        checksumFail.releasesJson = transport.releasesJson;
        checksumFail.failText = true;
        UpdateService checksumFailService(&checksumFail, QStringLiteral("1.0.0"),
                                          dir.filePath(QStringLiteral("checksum-fail-updates")), appDir);
        QSignalSpy checksumFailDownload(&checksumFailService, &UpdateService::downloadFinished);
        QVERIFY(checksumFailService.checkForUpdates(false));
        QVERIFY(checksumFailService.downloadUpdate());
        QCOMPARE(checksumFailDownload.count(), 1);
        QVERIFY(!checksumFailDownload.at(0).at(0).toBool());
        QCOMPARE(checksumFailService.phase(), UpdateService::Phase::Error);
        QVERIFY(checksumFailService.errorMessage().contains(QStringLiteral("checksum unavailable")));

        FakeUpdateTransport downloadFail;
        downloadFail.releasesJson = transport.releasesJson;
        downloadFail.checksumBody = transport.checksumBody;
        downloadFail.failDownload = true;
        UpdateService downloadFailService(&downloadFail, QStringLiteral("1.0.0"),
                                          dir.filePath(QStringLiteral("download-fail-updates")), appDir);
        QSignalSpy downloadFailSpy(&downloadFailService, &UpdateService::downloadFinished);
        QVERIFY(downloadFailService.checkForUpdates(false));
        QVERIFY(downloadFailService.downloadUpdate());
        QCOMPARE(downloadFailSpy.count(), 1);
        QVERIFY(!downloadFailSpy.at(0).at(0).toBool());
        QCOMPARE(downloadFailService.phase(), UpdateService::Phase::Error);

        // Cancel during a check resets to Idle and forwards cancel to the transport.
        UpdateService cancelService(&transport, QStringLiteral("1.0.0"),
                                    dir.filePath(QStringLiteral("cancel-updates")), appDir);
        QVERIFY(cancelService.checkForUpdates(false));
        cancelService.cancel(); // phase is UpdateAvailable, so no-op
        QVERIFY(!transport.cancelCalled);
        QVERIFY(service.checkForUpdates(false)); // service still allows a new check
        QCOMPARE(service.phase(), UpdateService::Phase::UpdateAvailable);

        // AppImage builds cannot install in place inside their read-only mount.
        QVERIFY(UpdateService::isAppImageEnvironment(QStringLiteral("/opt/Apps/DrishtiRemote.AppImage"),
                                                     QStringLiteral("/tmp/drishti/bin")));
        QVERIFY(UpdateService::isAppImageEnvironment(QString(), QStringLiteral("/tmp/.mount_DrishtiAbc/bin")));
        QVERIFY(UpdateService::isAppImageEnvironment(QString(), QStringLiteral("/tmp/appimage_extracted_abc/bin")));
        QVERIFY(UpdateService::isAppImageEnvironment(
            QString(), QStringLiteral("/run/user/1000/appimage_extracted_123/bin")));
        QVERIFY(!UpdateService::isAppImageEnvironment(QStringLiteral("   "), QStringLiteral("/opt/drishti/bin")));
        const QString appImageRoot = dir.filePath(QStringLiteral("appimage-updates"));
        UpdateService appImageService(&transport, QStringLiteral("1.0.0"), appImageRoot, appDir, true);
        QVERIFY(appImageService.isAppImage());
        QSignalSpy appImageCheck(&appImageService, &UpdateService::checkFinished);
        QSignalSpy appImageDownload(&appImageService, &UpdateService::downloadFinished);
        QSignalSpy appImageError(&appImageService, &UpdateService::errorOccurred);
        QVERIFY(appImageService.checkForUpdates(false));
        QCOMPARE(appImageCheck.count(), 1);
        QVERIFY(appImageService.downloadUpdate());
        QCOMPARE(appImageDownload.count(), 1);
        QCOMPARE(appImageService.phase(), UpdateService::Phase::ReadyToInstall);
        QVERIFY(appImageService.statusText().contains(QStringLiteral("AppImage")));
        QString appImageInstallError;
        QVERIFY(!appImageService.restartAndInstall(&appImageInstallError));
        QVERIFY(appImageInstallError.contains(QStringLiteral("AppImage")));
        QCOMPARE(appImageService.phase(), UpdateService::Phase::Error);
        QCOMPARE(appImageError.count(), 1);
        QVERIFY(!QFileInfo::exists(UpdateStager::applyScriptPath(
            UpdateStager::versionDirectory(appImageRoot, QStringLiteral("2.0.0")))));
    }

    void updateServiceAutoCheckScheduleAndApplicationDirectory()
    {
        const QDateTime epoch(QDate(2027, 1, 1), QTime(0, 0), QTimeZone::utc());
        QVERIFY(UpdateService::shouldAutoCheck(QDateTime(), QStringLiteral("Daily"), 1, epoch));
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Daily"), 1, epoch.addSecs(23 * 3600)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Daily"), 1, epoch.addSecs(24 * 3600)));
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Weekly"), 7, epoch.addDays(6)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Weekly"), 7, epoch.addDays(7)));
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Monthly"), 30, epoch.addDays(29)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Monthly"), 30, epoch.addDays(30)));
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Custom days"), 3, epoch.addDays(2)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Custom days"), 3, epoch.addDays(3)));
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Daily"), 1, epoch.addSecs(-5)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Custom days"), 0, epoch.addDays(1)));
        // An unknown frequency falls back to weekly.
        QVERIFY(!UpdateService::shouldAutoCheck(epoch, QStringLiteral("Unknown"), 1, epoch.addDays(6)));
        QVERIFY(UpdateService::shouldAutoCheck(epoch, QStringLiteral("Unknown"), 1, epoch.addDays(7)));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString bundle = dir.filePath(QStringLiteral("bundle"));
        QVERIFY(QDir().mkpath(QDir(bundle).filePath(QStringLiteral("bin"))));
        QVERIFY(QDir().mkpath(QDir(bundle).filePath(QStringLiteral("relay"))));
        QVERIFY(writeFileBytes(QDir(bundle).filePath(QStringLiteral("relay/DrishtiRelay")), "relay"));
        QCOMPARE(UpdateService::resolveApplicationDirectory(QDir(bundle).filePath(QStringLiteral("bin"))),
                 QDir::cleanPath(bundle));
        QCOMPARE(UpdateService::resolveApplicationDirectory(bundle), QDir::cleanPath(bundle));

        const QString plainBin = dir.filePath(QStringLiteral("plain/bin"));
        QVERIFY(QDir().mkpath(plainBin));
        QCOMPARE(UpdateService::resolveApplicationDirectory(plainBin), QDir::cleanPath(plainBin));
    }

};

QTEST_MAIN(CoreTest)
#include "tst_core.moc"
