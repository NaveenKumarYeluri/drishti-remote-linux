#include "portal_screen_capture.h"

#include "linux_session.h"
#include "portal_screencast_helpers.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingCall>
#include <QDBusUnixFileDescriptor>
#include <QDBusVariant>
#include <QImage>
#include <QLibrary>
#include <QMutex>
#include <QMutexLocker>
#include <QPoint>
#include <QSize>
#include <QTimer>
#include <QVariantMap>
#include <QtGlobal>

#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unistd.h>
#include <utility>

#ifdef DRISHTI_HAVE_PIPEWIRE
#include <pipewire/context.h>
#include <pipewire/core.h>
#include <pipewire/keys.h>
#include <pipewire/pipewire.h>
#include <pipewire/properties.h>
#include <pipewire/stream.h>
#include <pipewire/thread-loop.h>
#include <spa/buffer/buffer.h>
#include <spa/param/buffers.h>
#include <spa/param/format.h>
#include <spa/param/param.h>
#include <spa/param/video/raw-utils.h>
#include <spa/param/video/raw.h>
#include <spa/pod/builder.h>
#include <spa/utils/defs.h>
#endif

namespace drishti {

namespace {

const QString kPortalService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPortalObject = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kScreenCastInterface = QStringLiteral("org.freedesktop.portal.ScreenCast");
const QString kRequestInterface = QStringLiteral("org.freedesktop.portal.Request");
const QString kSessionInterface = QStringLiteral("org.freedesktop.portal.Session");

constexpr int kPermissionTimeoutMs = 120000;
constexpr int kStreamTimeoutMs = 15000;
constexpr int kCursorQueryTimeoutMs = 500;

QVariant unwrapVariant(QVariant value)
{
    while (value.userType() == qMetaTypeId<QDBusVariant>()) {
        value = value.value<QDBusVariant>().variant();
    }
    return value;
}

QString variantToObjectPath(const QVariant &raw)
{
    const QVariant value = unwrapVariant(raw);
    if (value.userType() == qMetaTypeId<QDBusObjectPath>()) {
        return value.value<QDBusObjectPath>().path();
    }
    return value.toString();
}

QString portalErrorText(const QDBusMessage &reply, const QString &fallback)
{
    const QString errorName = reply.errorName();
    if (errorName == QStringLiteral("org.freedesktop.DBus.Error.ServiceUnknown")
        || errorName == QStringLiteral("org.freedesktop.DBus.Error.NameHasNoOwner")
        || reply.errorMessage().contains(QStringLiteral("org.freedesktop.portal.Desktop"),
                                         Qt::CaseInsensitive)) {
        return QStringLiteral("The desktop screen sharing portal is not available on this system.");
    }
    return fallback;
}

bool parseCoords(const QVariant &raw, int &first, int &second)
{
    const QVariant value = unwrapVariant(raw);
    if (value.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument argument = value.value<QDBusArgument>();
        int a = 0;
        int b = 0;
        argument.beginStructure();
        argument >> a >> b;
        argument.endStructure();
        first = a;
        second = b;
        return true;
    }
    if (value.userType() == QMetaType::QVariantList) {
        const QVariantList list = value.toList();
        if (list.size() == 2) {
            first = list.at(0).toInt();
            second = list.at(1).toInt();
            return true;
        }
    }
    return false;
}

bool parseSizeValue(const QVariant &raw, QSize &out)
{
    const QVariant value = unwrapVariant(raw);
    if (value.userType() == qMetaTypeId<QSize>()) {
        const QSize size = value.toSize();
        if (size.width() > 0 && size.height() > 0) {
            out = size;
            return true;
        }
        return false;
    }
    int width = 0;
    int height = 0;
    if (!parseCoords(value, width, height) || width <= 0 || height <= 0) {
        return false;
    }
    out = QSize(width, height);
    return true;
}

bool parsePointValue(const QVariant &raw, QPoint &out)
{
    const QVariant value = unwrapVariant(raw);
    if (value.userType() == qMetaTypeId<QPoint>()) {
        out = value.toPoint();
        return true;
    }
    int x = 0;
    int y = 0;
    if (!parseCoords(value, x, y)) {
        return false;
    }
    out = QPoint(x, y);
    return true;
}

} // namespace

#ifdef DRISHTI_HAVE_PIPEWIRE

namespace {

struct PipeWireApi {
    decltype(&pw_init) init = nullptr;
    decltype(&pw_thread_loop_new) threadLoopNew = nullptr;
    decltype(&pw_thread_loop_start) threadLoopStart = nullptr;
    decltype(&pw_thread_loop_stop) threadLoopStop = nullptr;
    decltype(&pw_thread_loop_lock) threadLoopLock = nullptr;
    decltype(&pw_thread_loop_unlock) threadLoopUnlock = nullptr;
    decltype(&pw_thread_loop_destroy) threadLoopDestroy = nullptr;
    decltype(&pw_thread_loop_get_loop) threadLoopGetLoop = nullptr;
    decltype(&pw_context_new) contextNew = nullptr;
    decltype(&pw_context_destroy) contextDestroy = nullptr;
    decltype(&pw_context_connect_fd) contextConnectFd = nullptr;
    decltype(&pw_properties_new) propertiesNew = nullptr;
    decltype(&pw_stream_new) streamNew = nullptr;
    decltype(&pw_stream_add_listener) streamAddListener = nullptr;
    decltype(&pw_stream_connect) streamConnect = nullptr;
    decltype(&pw_stream_update_params) streamUpdateParams = nullptr;
    decltype(&pw_stream_dequeue_buffer) streamDequeueBuffer = nullptr;
    decltype(&pw_stream_queue_buffer) streamQueueBuffer = nullptr;
    decltype(&pw_stream_destroy) streamDestroy = nullptr;

    bool resolve(QLibrary &library)
    {
        auto load = [&library](auto &target, const char *name) {
            using Pointer = std::remove_reference_t<decltype(target)>;
            target = reinterpret_cast<Pointer>(library.resolve(name));
            return target != nullptr;
        };
        return load(init, "pw_init")
            && load(threadLoopNew, "pw_thread_loop_new")
            && load(threadLoopStart, "pw_thread_loop_start")
            && load(threadLoopStop, "pw_thread_loop_stop")
            && load(threadLoopLock, "pw_thread_loop_lock")
            && load(threadLoopUnlock, "pw_thread_loop_unlock")
            && load(threadLoopDestroy, "pw_thread_loop_destroy")
            && load(threadLoopGetLoop, "pw_thread_loop_get_loop")
            && load(contextNew, "pw_context_new")
            && load(contextDestroy, "pw_context_destroy")
            && load(contextConnectFd, "pw_context_connect_fd")
            && load(propertiesNew, "pw_properties_new")
            && load(streamNew, "pw_stream_new")
            && load(streamAddListener, "pw_stream_add_listener")
            && load(streamConnect, "pw_stream_connect")
            && load(streamUpdateParams, "pw_stream_update_params")
            && load(streamDequeueBuffer, "pw_stream_dequeue_buffer")
            && load(streamQueueBuffer, "pw_stream_queue_buffer")
            && load(streamDestroy, "pw_stream_destroy");
    }
};

PipeWireApi *loadPipeWireApi(QString *reason = nullptr)
{
    static std::once_flag once;
    static PipeWireApi *api = nullptr;
    static QString failure;
    std::call_once(once, [] {
        auto library = std::make_unique<QLibrary>(QStringLiteral("libpipewire-0.3.so.0"));
        if (!library->load()) {
            failure = QStringLiteral("the PipeWire runtime library (libpipewire-0.3.so.0) is not installed");
            return;
        }
        auto loaded = std::make_unique<PipeWireApi>();
        if (!loaded->resolve(*library)) {
            failure = QStringLiteral("the installed PipeWire library is missing required symbols");
            return;
        }
        int argc = 1;
        char program[] = "DrishtiRemote";
        char *argvData[] = { program, nullptr };
        char **argv = argvData;
        loaded->init(&argc, &argv);
        api = loaded.release();
        library.release();
    });
    if (!api && reason) {
        *reason = failure;
    }
    return api;
}

QImage::Format imageFormatForSpa(spa_video_format format)
{
    switch (format) {
    case SPA_VIDEO_FORMAT_BGRx:
        return QImage::Format_RGB32;
    case SPA_VIDEO_FORMAT_BGRA:
        return QImage::Format_ARGB32;
    case SPA_VIDEO_FORMAT_RGBx:
        return QImage::Format_RGBX8888;
    case SPA_VIDEO_FORMAT_RGBA:
        return QImage::Format_RGBA8888;
    default:
        return QImage::Format_Invalid;
    }
}

struct PortalStream {
    uint nodeId = 0;
    bool hasSerial = false;
    qulonglong serial = 0;
    bool hasSize = false;
    QSize size;
    bool hasPosition = false;
    QPoint position;
};

void parseStreamProperties(const QVariantMap &rawProperties, PortalStream &stream)
{
    QVariantMap properties;
    for (auto it = rawProperties.cbegin(); it != rawProperties.cend(); ++it) {
        properties.insert(it.key(), unwrapVariant(it.value()));
    }

    if (properties.contains(QStringLiteral("size"))) {
        QSize size;
        if (parseSizeValue(properties.value(QStringLiteral("size")), size)) {
            stream.hasSize = true;
            stream.size = size;
        }
    }
    if (properties.contains(QStringLiteral("position"))) {
        QPoint position;
        if (parsePointValue(properties.value(QStringLiteral("position")), position)) {
            stream.hasPosition = true;
            stream.position = position;
        }
    }
    if (properties.contains(QStringLiteral("pipewire-serial"))) {
        bool ok = false;
        const qulonglong serial = properties.value(QStringLiteral("pipewire-serial")).toULongLong(&ok);
        if (ok) {
            stream.hasSerial = true;
            stream.serial = serial;
        }
    }
}

bool parseStreamList(const QVariant &raw, QList<PortalStream> &out)
{
    const QVariant value = unwrapVariant(raw);
    if (value.userType() != qMetaTypeId<QDBusArgument>()) {
        return false;
    }
    const QDBusArgument argument = value.value<QDBusArgument>();
    if (argument.currentType() != QDBusArgument::ArrayType) {
        return false;
    }
    argument.beginArray();
    while (!argument.atEnd()) {
        argument.beginStructure();
        uint nodeId = 0;
        QVariantMap properties;
        argument >> nodeId >> properties;
        argument.endStructure();
        PortalStream stream;
        stream.nodeId = nodeId;
        parseStreamProperties(properties, stream);
        out.append(stream);
    }
    argument.endArray();
    return !out.isEmpty();
}

} // namespace

#endif // DRISHTI_HAVE_PIPEWIRE

class PortalScreenCapture::Private {
public:
    enum class Stage {
        Idle,
        QueryCursor,
        CreateSession,
        SelectSources,
        Start,
        OpenRemote,
        WaitingStream,
        Running
    };

    explicit Private(PortalScreenCapture *owner)
        : q(owner)
    {
        timeoutTimer = new QTimer(q);
        timeoutTimer->setSingleShot(true);
        cursorTimer = new QTimer(q);
        cursorTimer->setSingleShot(true);
    }

    QString nextToken(const QString &prefix)
    {
        ++tokenCounter;
        return QStringLiteral("drishti_%1_%2").arg(prefix).arg(tokenCounter);
    }

    void clearResponseSubscriptions()
    {
        QDBusConnection connection = QDBusConnection::sessionBus();
        for (const QString &path : std::as_const(connectedResponsePaths)) {
            connection.disconnect(kPortalService, path, kRequestInterface, QStringLiteral("Response"), q,
                                  SLOT(onPortalResponse(uint, QVariantMap)));
        }
        connectedResponsePaths.clear();
    }

    void connectResponsePath(const QString &path)
    {
        if (path.isEmpty() || connectedResponsePaths.contains(path)) {
            return;
        }
        QDBusConnection connection = QDBusConnection::sessionBus();
        if (connection.connect(kPortalService, path, kRequestInterface, QStringLiteral("Response"), q,
                               SLOT(onPortalResponse(uint, QVariantMap)))) {
            connectedResponsePaths.append(path);
        }
    }

    void closePortalSession()
    {
        if (sessionHandle.isEmpty()) {
            return;
        }
        QDBusConnection connection = QDBusConnection::sessionBus();
        if (connection.isConnected()) {
            QDBusMessage message = QDBusMessage::createMethodCall(
                kPortalService, sessionHandle, kSessionInterface, QStringLiteral("Close"));
            connection.asyncCall(message);
        }
        sessionHandle.clear();
    }

    void teardownPipeWire()
    {
#ifdef DRISHTI_HAVE_PIPEWIRE
        if (pw) {
            if (threadLoop) {
                pw->threadLoopLock(threadLoop);
                if (stream) {
                    pw->streamDestroy(stream);
                    stream = nullptr;
                }
                if (context) {
                    pw->contextDestroy(context);
                    context = nullptr;
                }
                core = nullptr;
                pw->threadLoopUnlock(threadLoop);
                if (threadLoopStarted) {
                    pw->threadLoopStop(threadLoop);
                    threadLoopStarted = false;
                }
                pw->threadLoopDestroy(threadLoop);
                threadLoop = nullptr;
            } else {
                if (stream) {
                    pw->streamDestroy(stream);
                    stream = nullptr;
                }
                if (context) {
                    pw->contextDestroy(context);
                    context = nullptr;
                }
                core = nullptr;
            }
        }
        pw = nullptr;
        streamHook = {};
        negotiatedWidth = 0;
        negotiatedHeight = 0;
        negotiatedStride = 0;
        negotiatedFormat = 0;
#endif
    }

    void cleanup()
    {
        if (timeoutTimer) {
            timeoutTimer->stop();
        }
        if (cursorTimer) {
            cursorTimer->stop();
        }
        clearResponseSubscriptions();
        closePortalSession();
        teardownPipeWire();
        {
            const QMutexLocker locker(&frameMutex);
            latestFrame = QImage();
        }
        frameNotified = false;
        copiedAnyFrame = false;
        started = false;
        stage = Stage::Idle;
        pendingRequestPath.clear();
        hasStreamSerial = false;
        streamSerial = 0;
        streamNodeId = 0;
        hasStreamSize = false;
        streamSize = QSize();
        hasStreamPosition = false;
        streamPosition = QPoint();
    }

    void issueRequest(Stage nextStage, const QString &method, const QString &errorText,
                      const std::function<void(QDBusMessage &, const QString &)> &addArguments)
    {
        const quint64 requestGeneration = generation.load();
        stage = nextStage;
        clearResponseSubscriptions();
        const QString handleToken = nextToken(QStringLiteral("request"));
        const QString predictedPath = portalRequestPath(QDBusConnection::sessionBus().baseService(), handleToken);
        connectResponsePath(predictedPath);
        pendingRequestPath = predictedPath;

        QDBusMessage message = QDBusMessage::createMethodCall(kPortalService, kPortalObject,
                                                              kScreenCastInterface, method);
        addArguments(message, handleToken);
        QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(message);
        auto *watcher = new QDBusPendingCallWatcher(pending, q);
        PortalScreenCapture *owner = q;
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner,
                         [this, owner, watcher, requestGeneration, nextStage, predictedPath,
                          errorText](QDBusPendingCallWatcher *) {
                             watcher->deleteLater();
                             if (generation.load() != requestGeneration || stage != nextStage) {
                                 return;
                             }
                             const QDBusMessage reply = watcher->reply();
                             if (reply.type() == QDBusMessage::ErrorMessage) {
                                 owner->finishFailed(portalErrorText(reply, errorText));
                                 return;
                             }
                             const QString actualPath = variantToObjectPath(reply.arguments().value(0));
                             if (!actualPath.isEmpty() && actualPath != predictedPath) {
                                 connectResponsePath(actualPath);
                             }
                         });
    }

    void beginCreateSession()
    {
        const QString sessionToken = nextToken(QStringLiteral("session"));
        issueRequest(Stage::CreateSession, QStringLiteral("CreateSession"),
                     q->tr("The desktop screen sharing portal could not create a session."),
                     [sessionToken](QDBusMessage &message, const QString &handleToken) {
                         QVariantMap options;
                         options.insert(QStringLiteral("handle_token"), handleToken);
                         options.insert(QStringLiteral("session_handle_token"), sessionToken);
                         message << options;
                     });
    }

    void beginSelectSources()
    {
        const uint cursor = cursorMode;
        const QString handle = sessionHandle;
        issueRequest(Stage::SelectSources, QStringLiteral("SelectSources"),
                     q->tr("The desktop rejected the screen sharing selection."),
                     [handle, cursor](QDBusMessage &message, const QString &handleToken) {
                         QVariantMap options;
                         options.insert(QStringLiteral("handle_token"), handleToken);
                         options.insert(QStringLiteral("types"), QVariant::fromValue<uint>(1u));
                         options.insert(QStringLiteral("multiple"), false);
                         options.insert(QStringLiteral("cursor_mode"), QVariant::fromValue<uint>(cursor));
                         message << QDBusObjectPath(handle) << options;
                     });
    }

    void beginStart()
    {
        const QString handle = sessionHandle;
        issueRequest(Stage::Start, QStringLiteral("Start"),
                     q->tr("The desktop could not start screen sharing."),
                     [handle](QDBusMessage &message, const QString &handleToken) {
                         QVariantMap options;
                         options.insert(QStringLiteral("handle_token"), handleToken);
                         message << QDBusObjectPath(handle) << QString() << options;
                     });
    }

    void beginOpenRemote()
    {
        const quint64 requestGeneration = generation.load();
        stage = Stage::OpenRemote;
        clearResponseSubscriptions();
        if (timeoutTimer) {
            timeoutTimer->start(kStreamTimeoutMs);
        }

        QDBusMessage message = QDBusMessage::createMethodCall(kPortalService, kPortalObject,
                                                              kScreenCastInterface,
                                                              QStringLiteral("OpenPipeWireRemote"));
        QVariantMap options;
        message << QDBusObjectPath(sessionHandle) << options;
        QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(message);
        auto *watcher = new QDBusPendingCallWatcher(pending, q);
        PortalScreenCapture *owner = q;
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner,
                         [this, owner, watcher, requestGeneration](QDBusPendingCallWatcher *) {
                             watcher->deleteLater();
                             if (generation.load() != requestGeneration || stage != Stage::OpenRemote) {
                                 return;
                             }
                             const QDBusMessage reply = watcher->reply();
                             if (reply.type() == QDBusMessage::ErrorMessage) {
                                 owner->finishFailed(portalErrorText(
                                     reply,
                                     owner->tr("The desktop did not provide a screen capture stream.")));
                                 return;
                             }
                             QDBusUnixFileDescriptor descriptor;
                             const QVariant first = reply.arguments().value(0);
                             if (first.userType() == qMetaTypeId<QDBusUnixFileDescriptor>()) {
                                 descriptor = first.value<QDBusUnixFileDescriptor>();
                             } else if (first.userType() == qMetaTypeId<QDBusArgument>()) {
                                 const QDBusArgument argument = first.value<QDBusArgument>();
                                 argument >> descriptor;
                             }
                             const int fd = descriptor.takeFileDescriptor();
                             if (fd < 0) {
                                 owner->finishFailed(
                                     owner->tr("The desktop did not provide a screen capture stream."));
                                 return;
                             }
                             owner->startPipeWire(fd);
                         });
    }

    void queryCursorModes()
    {
        const quint64 requestGeneration = generation.load();
        stage = Stage::QueryCursor;
        if (cursorTimer) {
            cursorTimer->start(kCursorQueryTimeoutMs);
        }

        QDBusMessage message = QDBusMessage::createMethodCall(
            kPortalService, kPortalObject, QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("Get"));
        message << kScreenCastInterface << QStringLiteral("AvailableCursorModes");
        QDBusPendingCall pending = QDBusConnection::sessionBus().asyncCall(message);
        auto *watcher = new QDBusPendingCallWatcher(pending, q);
        QObject::connect(watcher, &QDBusPendingCallWatcher::finished, q,
                         [this, watcher, requestGeneration](QDBusPendingCallWatcher *) {
                             watcher->deleteLater();
                             if (generation.load() != requestGeneration || stage != Stage::QueryCursor) {
                                 return;
                             }
                             if (cursorTimer) {
                                 cursorTimer->stop();
                             }
                             uint modes = 0;
                             const QDBusMessage reply = watcher->reply();
                             if (reply.type() != QDBusMessage::ErrorMessage) {
                                 modes = unwrapVariant(reply.arguments().value(0)).toUInt();
                             }
                             cursorMode = (modes & 2u) != 0 ? 2u : 1u;
                             beginCreateSession();
                         });
    }

    void onCursorQueryTimedOut()
    {
        if (stage != Stage::QueryCursor) {
            return;
        }
        cursorMode = 1;
        beginCreateSession();
    }

#ifdef DRISHTI_HAVE_PIPEWIRE
    static void onStreamStateChanged(void *data, pw_stream_state oldState, pw_stream_state state,
                                     const char *error)
    {
        Q_UNUSED(oldState);
        Private *self = static_cast<Private *>(data);
        if (!self || !self->q) {
            return;
        }
        if (state == PW_STREAM_STATE_ERROR) {
            const quint64 callbackGeneration = self->generation.load();
            const QString message = error ? QString::fromUtf8(error) : QString();
            QMetaObject::invokeMethod(
                self->q,
                [self, callbackGeneration, message]() {
                    if (self->generation.load() != callbackGeneration) {
                        return;
                    }
                    self->q->handlePipeWireFailed(message);
                },
                Qt::QueuedConnection);
        }
    }

    void updateBufferParams()
    {
        if (!pw || !stream || negotiatedWidth <= 0 || negotiatedHeight <= 0) {
            return;
        }
        uint8_t buffer[1024];
        spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
        struct spa_pod_frame frame;
        spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers);
        spa_pod_builder_add(&builder,
                            SPA_PARAM_BUFFERS_dataType,
                            SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemPtr) | (1 << SPA_DATA_MemFd)),
                            0);
        const spa_pod *params[1] = { static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frame)) };
        pw->streamUpdateParams(stream, params, 1);
    }

    static void onStreamParamChanged(void *data, uint32_t id, const spa_pod *param)
    {
        Private *self = static_cast<Private *>(data);
        if (!self || !self->pw || !self->stream || !param) {
            return;
        }
        if (id == SPA_PARAM_Format) {
            spa_video_info_raw info{};
            if (spa_format_video_raw_parse(param, &info) < 0) {
                return;
            }
            if (imageFormatForSpa(info.format) == QImage::Format_Invalid || info.size.width == 0
                || info.size.height == 0 || info.size.width > 16384 || info.size.height > 16384) {
                return;
            }
            const int oldWidth = self->negotiatedWidth;
            const int oldHeight = self->negotiatedHeight;
            self->negotiatedFormat = info.format;
            self->negotiatedWidth = static_cast<int>(info.size.width);
            self->negotiatedHeight = static_cast<int>(info.size.height);
            self->negotiatedStride = self->negotiatedWidth * 4;
            self->updateBufferParams();
            if (self->started && !self->hasStreamSize
                && (oldWidth != self->negotiatedWidth || oldHeight != self->negotiatedHeight)) {
                QMetaObject::invokeMethod(
                    self->q,
                    [self]() {
                        if (self->started) {
                            emit self->q->displaysChanged();
                        }
                    },
                    Qt::QueuedConnection);
            }
        }
    }

    static void onStreamProcess(void *data)
    {
        Private *self = static_cast<Private *>(data);
        if (!self || !self->pw || !self->stream) {
            return;
        }
        pw_buffer *buffer = self->pw->streamDequeueBuffer(self->stream);
        if (!buffer) {
            return;
        }

        const spa_buffer *spaBuffer = buffer->buffer;
        if (spaBuffer && spaBuffer->n_datas > 0 && self->negotiatedWidth > 0
            && self->negotiatedHeight > 0) {
            const spa_data &plane = spaBuffer->datas[0];
            const int width = self->negotiatedWidth;
            const int height = self->negotiatedHeight;
            const int minStride = width * 4;
            const int stride = (plane.chunk && plane.chunk->stride > 0) ? plane.chunk->stride
                                                                         : self->negotiatedStride;
            const auto now = std::chrono::steady_clock::now();
            const bool throttled = self->copiedAnyFrame
                && (now - self->lastCopy) < std::chrono::milliseconds(40);
            if (plane.data && plane.chunk && stride >= minStride && !throttled) {
                const uint32_t offset = plane.chunk->offset < plane.maxsize ? plane.chunk->offset
                                                                             : plane.maxsize;
                const qint64 available = static_cast<qint64>(plane.maxsize) - offset;
                const qint64 needed = static_cast<qint64>(height - 1) * stride + minStride;
                if (needed > 0 && static_cast<qint64>(plane.chunk->size) >= needed && available >= needed) {
                    const QImage::Format format = imageFormatForSpa(
                        static_cast<spa_video_format>(self->negotiatedFormat));
                    if (format != QImage::Format_Invalid) {
                        QImage frame(width, height, format);
                        if (!frame.isNull()) {
                            const auto *source = static_cast<const uchar *>(plane.data) + offset;
                            for (int row = 0; row < height; ++row) {
                                std::memcpy(frame.scanLine(row), source + static_cast<qint64>(row) * stride,
                                            static_cast<size_t>(minStride));
                            }
                            {
                                const QMutexLocker locker(&self->frameMutex);
                                self->latestFrame = std::move(frame);
                            }
                            self->lastCopy = now;
                            self->copiedAnyFrame = true;
                            if (!self->frameNotified) {
                                self->frameNotified = true;
                                const quint64 callbackGeneration = self->generation.load();
                                QMetaObject::invokeMethod(
                                    self->q,
                                    [self, callbackGeneration]() {
                                        if (self->generation.load() == callbackGeneration) {
                                            self->q->handlePipeWireFrame();
                                        }
                                    },
                                    Qt::QueuedConnection);
                            }
                        }
                    }
                }
            }
        }
        self->pw->streamQueueBuffer(self->stream, buffer);
    }
#endif

    PortalScreenCapture *q = nullptr;
    Stage stage = Stage::Idle;
    bool started = false;
    QString lastError;
    QString sessionHandle;
    QString pendingRequestPath;
    QTimer *timeoutTimer = nullptr;
    QTimer *cursorTimer = nullptr;
    QStringList connectedResponsePaths;
    int tokenCounter = 0;
    std::atomic<quint64> generation{0};
    uint cursorMode = 1;
    uint streamNodeId = 0;
    bool hasStreamSerial = false;
    qulonglong streamSerial = 0;
    bool hasStreamSize = false;
    QSize streamSize;
    bool hasStreamPosition = false;
    QPoint streamPosition;

    mutable QMutex frameMutex;
    QImage latestFrame;
    bool frameNotified = false;

#ifdef DRISHTI_HAVE_PIPEWIRE
    PipeWireApi *pw = nullptr;
    pw_thread_loop *threadLoop = nullptr;
    bool threadLoopStarted = false;
    pw_context *context = nullptr;
    pw_core *core = nullptr;
    pw_stream *stream = nullptr;
    spa_hook streamHook{};
    pw_stream_events streamEvents{};
    int negotiatedWidth = 0;
    int negotiatedHeight = 0;
    int negotiatedStride = 0;
    int negotiatedFormat = 0;
    std::chrono::steady_clock::time_point lastCopy{};
    bool copiedAnyFrame = false;
#endif
};

PortalScreenCapture::PortalScreenCapture(QObject *parent)
    : QObject(parent)
    , d(new Private(this))
{
    connect(d->timeoutTimer, &QTimer::timeout, this, [this]() {
        if (d->stage == Private::Stage::WaitingStream || d->stage == Private::Stage::OpenRemote) {
            finishFailed(tr("Timed out waiting for the screen capture stream."));
        } else if (d->stage != Private::Stage::Idle) {
            finishFailed(tr("Timed out waiting for screen sharing permission."));
        }
    });
    connect(d->cursorTimer, &QTimer::timeout, this, [this]() { d->onCursorQueryTimedOut(); });
}

PortalScreenCapture::~PortalScreenCapture()
{
    ++d->generation;
    d->cleanup();
    delete d;
}

bool PortalScreenCapture::isSupported(QString *reason)
{
    const QString prerequisiteIssue = portalScreenCastPrerequisiteIssue();
    if (!prerequisiteIssue.isEmpty()) {
        if (reason) {
            *reason = prerequisiteIssue;
        }
        return false;
    }
    if (!QDBusConnection::sessionBus().isConnected()) {
        if (reason) {
            *reason = tr("the desktop session bus is not reachable");
        }
        return false;
    }
#ifdef DRISHTI_HAVE_PIPEWIRE
    if (!loadPipeWireApi(reason)) {
        return false;
    }
    return true;
#else
    if (reason) {
        *reason = tr("PipeWire headers were not available when Drishti Remote was built");
    }
    return false;
#endif
}

void PortalScreenCapture::start()
{
    if (d->stage != Private::Stage::Idle || d->started) {
        ++d->generation;
        d->cleanup();
    }
    d->lastError.clear();
    ++d->generation;

    QString reason;
    if (!isSupported(&reason)) {
        const QString message = tr("Wayland screen sharing is unavailable: %1.").arg(reason);
        d->lastError = message;
        emit failed(message);
        return;
    }

    d->timeoutTimer->start(kPermissionTimeoutMs);
    d->queryCursorModes();
}

void PortalScreenCapture::stop()
{
    ++d->generation;
    d->cleanup();
}

bool PortalScreenCapture::isRunning() const
{
    return d->started;
}

bool PortalScreenCapture::isStarting() const
{
    return d->stage != Private::Stage::Idle && !d->started;
}

QString PortalScreenCapture::lastError() const
{
    return d->lastError;
}

void PortalScreenCapture::finishFailed(const QString &message)
{
    const bool wasActive = d->stage != Private::Stage::Idle || d->started;
    d->lastError = message;
    ++d->generation;
    d->cleanup();
    if (wasActive) {
        emit failed(message);
    }
}

void PortalScreenCapture::onPortalResponse(uint response, const QVariantMap &results)
{
    if (d->stage == Private::Stage::Idle || d->stage == Private::Stage::Running) {
        return;
    }
    if (response == 1) {
        finishFailed(tr("Screen sharing permission was cancelled."));
        return;
    }
    if (response == 2) {
        finishFailed(tr("The screen sharing session ended before capture could start."));
        return;
    }
    if (response != 0) {
        finishFailed(tr("Screen sharing was not granted."));
        return;
    }

    const Private::Stage stage = d->stage;
    switch (stage) {
    case Private::Stage::CreateSession: {
        d->clearResponseSubscriptions();
        const QString handle = variantToObjectPath(results.value(QStringLiteral("session_handle")));
        if (handle.isEmpty()) {
            finishFailed(tr("The desktop did not create a screen sharing session."));
            return;
        }
        d->sessionHandle = handle;
        d->beginSelectSources();
        break;
    }
    case Private::Stage::SelectSources:
        d->clearResponseSubscriptions();
        d->beginStart();
        break;
    case Private::Stage::Start: {
        d->clearResponseSubscriptions();
        QList<PortalStream> streams;
        if (!parseStreamList(results.value(QStringLiteral("streams")), streams)) {
            finishFailed(tr("The desktop did not provide a screen capture stream."));
            return;
        }
        const PortalStream &stream = streams.constFirst();
        d->streamNodeId = stream.nodeId;
        d->hasStreamSerial = stream.hasSerial && stream.serial != 0;
        d->streamSerial = stream.serial;
        if (!d->hasStreamSerial && d->streamNodeId == 0) {
            finishFailed(tr("The desktop did not provide a usable screen capture stream."));
            return;
        }
        d->hasStreamSize = stream.hasSize;
        d->streamSize = stream.size;
        d->hasStreamPosition = stream.hasPosition;
        d->streamPosition = stream.position;
        d->beginOpenRemote();
        break;
    }
    default:
        break;
    }
}

void PortalScreenCapture::handlePipeWireFrame()
{
    if (d->stage != Private::Stage::WaitingStream || d->started) {
        return;
    }
    int width = 0;
    int height = 0;
    {
        const QMutexLocker locker(&d->frameMutex);
        if (d->latestFrame.isNull()) {
            return;
        }
        width = d->latestFrame.width();
        height = d->latestFrame.height();
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    d->timeoutTimer->stop();
    d->stage = Private::Stage::Running;
    d->started = true;
    emit displaysChanged();
    emit started();
}

void PortalScreenCapture::handlePipeWireFailed(const QString &message)
{
    if (d->stage == Private::Stage::Idle) {
        return;
    }
    ++d->generation;
    d->lastError = message;
    d->cleanup();
    emit failed(message.isEmpty()
                    ? tr("Wayland screen capture stopped because the PipeWire stream failed.")
                    : tr("Wayland screen capture failed: %1").arg(message));
}

void PortalScreenCapture::startPipeWire(int fd)
{
#ifdef DRISHTI_HAVE_PIPEWIRE
    PipeWireApi *api = loadPipeWireApi();
    if (!api) {
        ::close(fd);
        finishFailed(tr("PipeWire is not available for Wayland screen capture."));
        return;
    }

    d->stage = Private::Stage::WaitingStream;
    d->timeoutTimer->start(kStreamTimeoutMs);
    d->pw = api;
    d->frameNotified = false;
    d->copiedAnyFrame = false;

    bool fdTransferred = false;
    auto fail = [this, &fd, &fdTransferred](const QString &message) {
        if (!fdTransferred && fd >= 0) {
            ::close(fd);
        }
        finishFailed(message);
    };

    d->threadLoop = api->threadLoopNew("drishti-capture", nullptr);
    if (!d->threadLoop) {
        fail(tr("Wayland screen capture failed to start the PipeWire loop."));
        return;
    }
    if (api->threadLoopStart(d->threadLoop) < 0) {
        api->threadLoopDestroy(d->threadLoop);
        d->threadLoop = nullptr;
        fail(tr("Wayland screen capture failed to start the PipeWire loop."));
        return;
    }
    d->threadLoopStarted = true;

    api->threadLoopLock(d->threadLoop);
    d->context = api->contextNew(api->threadLoopGetLoop(d->threadLoop), nullptr, 0);
    if (!d->context) {
        api->threadLoopUnlock(d->threadLoop);
        fail(tr("Wayland screen capture failed to create a PipeWire context."));
        return;
    }

    d->core = api->contextConnectFd(d->context, fd, nullptr, 0);
    fdTransferred = true;
    if (!d->core) {
        api->threadLoopUnlock(d->threadLoop);
        fail(tr("Wayland screen capture could not connect to PipeWire."));
        return;
    }

    QByteArray serialText;
    pw_properties *properties = nullptr;
    if (d->hasStreamSerial) {
        serialText = QByteArray::number(static_cast<qulonglong>(d->streamSerial));
        properties = api->propertiesNew(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture",
                                        PW_KEY_MEDIA_ROLE, "Screen", PW_KEY_TARGET_OBJECT,
                                        serialText.constData(), nullptr);
    } else {
        properties = api->propertiesNew(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture",
                                        PW_KEY_MEDIA_ROLE, "Screen", nullptr);
    }
    if (!properties) {
        api->threadLoopUnlock(d->threadLoop);
        fail(tr("Wayland screen capture failed to configure the PipeWire stream."));
        return;
    }

    d->stream = api->streamNew(d->core, "drishti-screen-capture", properties);
    if (!d->stream) {
        api->threadLoopUnlock(d->threadLoop);
        fail(tr("Wayland screen capture failed to create a PipeWire stream."));
        return;
    }

    d->streamEvents = {};
    d->streamEvents.version = PW_VERSION_STREAM_EVENTS;
    d->streamEvents.state_changed = &Private::onStreamStateChanged;
    d->streamEvents.param_changed = &Private::onStreamParamChanged;
    d->streamEvents.process = &Private::onStreamProcess;
    api->streamAddListener(d->stream, &d->streamHook, &d->streamEvents, d);

    uint8_t paramBuffer[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(paramBuffer, sizeof(paramBuffer));
    struct spa_pod_frame frame;
    spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat);
    struct spa_rectangle defaultSize = SPA_RECTANGLE(1920, 1080);
    struct spa_rectangle minSize = SPA_RECTANGLE(1, 1);
    struct spa_rectangle maxSize = SPA_RECTANGLE(16384, 16384);
    struct spa_fraction defaultFps = SPA_FRACTION(30, 1);
    struct spa_fraction minFps = SPA_FRACTION(0, 1);
    struct spa_fraction maxFps = SPA_FRACTION(240, 1);
    spa_pod_builder_add(&builder,
                        SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
                        SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
                        SPA_FORMAT_VIDEO_format,
                        SPA_POD_CHOICE_ENUM_Id(4, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRA,
                                               SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_RGBA),
                        SPA_FORMAT_VIDEO_size,
                        SPA_POD_CHOICE_RANGE_Rectangle(&defaultSize, &minSize, &maxSize),
                        SPA_FORMAT_VIDEO_framerate,
                        SPA_POD_CHOICE_RANGE_Fraction(&defaultFps, &minFps, &maxFps),
                        0);
    const spa_pod *params[1] = { static_cast<const spa_pod *>(spa_pod_builder_pop(&builder, &frame)) };
    const uint32_t targetId = d->hasStreamSerial ? PW_ID_ANY : d->streamNodeId;
    const int result = api->streamConnect(d->stream, PW_DIRECTION_INPUT, targetId,
                                          static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT
                                                                      | PW_STREAM_FLAG_MAP_BUFFERS),
                                          params, 1);
    api->threadLoopUnlock(d->threadLoop);
    if (result < 0) {
        fail(tr("Wayland screen capture could not connect the PipeWire stream."));
        return;
    }
#else
    Q_UNUSED(fd);
    finishFailed(tr("Wayland screen capture is unavailable in this build."));
#endif
}

QList<DisplayInfo> PortalScreenCapture::displays()
{
    int frameWidth = 0;
    int frameHeight = 0;
    {
        const QMutexLocker locker(&d->frameMutex);
        if (!d->latestFrame.isNull()) {
            frameWidth = d->latestFrame.width();
            frameHeight = d->latestFrame.height();
        }
    }

    DisplayInfo info;
    info.index = 0;
    info.name = QStringLiteral("Wayland Display");
    info.primary = true;
    if (d->hasStreamSize && d->streamSize.width() > 0 && d->streamSize.height() > 0) {
        info.width = d->streamSize.width();
        info.height = d->streamSize.height();
    } else if (frameWidth > 0 && frameHeight > 0) {
        info.width = frameWidth;
        info.height = frameHeight;
    } else {
        return {};
    }
    if (d->hasStreamPosition) {
        info.x = d->streamPosition.x();
        info.y = d->streamPosition.y();
    }
    return {info};
}

bool PortalScreenCapture::capture(const DisplayInfo &display, int jpegQuality, double scale,
                                  bool includeCursor, CapturedScreen &out)
{
    Q_UNUSED(includeCursor);
    QImage image;
    {
        const QMutexLocker locker(&d->frameMutex);
        if (d->latestFrame.isNull()) {
            return false;
        }
        image = d->latestFrame;
    }

    QImage finalImage = image;
    if (scale > 0.0 && scale < 1.0) {
        const int targetWidth = qMax(1, static_cast<int>(finalImage.width() * scale));
        const int targetHeight = qMax(1, static_cast<int>(finalImage.height() * scale));
        finalImage = finalImage.scaled(targetWidth, targetHeight, Qt::KeepAspectRatio,
                                       Qt::SmoothTransformation);
    }

    out.width = finalImage.width();
    out.height = finalImage.height();
    out.x = display.x;
    out.y = display.y;

    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!finalImage.save(&buffer, "JPEG", jpegQuality > 0 ? jpegQuality : 80)
        || bytes.size() > 15 * 1024 * 1024) {
        return false;
    }
    out.frameHash = static_cast<qint64>(qHash(bytes));
    out.jpeg = std::move(bytes);
    return true;
}

} // namespace drishti
