#include "linux_audio.h"

#include "core/protocol/rules.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>
#include <QtEndian>
#include <QtMath>
#include <atomic>

#include <pulse/context.h>
#include <pulse/error.h>
#include <pulse/introspect.h>
#include <pulse/mainloop.h>
#include <pulse/simple.h>

namespace drishti {

namespace {

struct ServerInfoRequest {
    QString defaultSink;
    bool done = false;
};

void serverInfoCallback(pa_context *, const pa_server_info *info, void *userdata)
{
    auto *request = static_cast<ServerInfoRequest *>(userdata);
    if (info && info->default_sink_name) {
        request->defaultSink = QString::fromUtf8(info->default_sink_name);
    }
    request->done = true;
}

/// Queries the default output sink name through libpulse introspection.
QString queryDefaultSink(QString *error)
{
    pa_mainloop *loop = pa_mainloop_new();
    if (!loop) {
        *error = QStringLiteral("Could not create a PulseAudio main loop.");
        return {};
    }
    pa_context *context = pa_context_new(pa_mainloop_get_api(loop), "DrishtiRemote");
    if (!context) {
        pa_mainloop_free(loop);
        *error = QStringLiteral("Could not create a PulseAudio context.");
        return {};
    }

    QString sink;
    QString failure;
    QElapsedTimer timer;
    timer.start();
    if (pa_context_connect(context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
        failure = QString::fromUtf8(pa_strerror(pa_context_errno(context)));
    } else {
        int ret = 0;
        bool ready = false;
        while (timer.elapsed() < 1500) {
            while (pa_mainloop_iterate(loop, 0, &ret) > 0) {
            }
            const pa_context_state_t state = pa_context_get_state(context);
            if (state == PA_CONTEXT_READY) {
                ready = true;
                break;
            }
            if (state == PA_CONTEXT_FAILED || state == PA_CONTEXT_TERMINATED) {
                failure = QString::fromUtf8(pa_strerror(pa_context_errno(context)));
                break;
            }
            QThread::msleep(5);
        }
        if (failure.isEmpty() && !ready) {
            failure = QStringLiteral("Timed out connecting to the audio server.");
        }
        if (ready) {
            ServerInfoRequest request;
            pa_operation *operation = pa_context_get_server_info(context, serverInfoCallback, &request);
            if (operation) {
                QElapsedTimer infoTimer;
                infoTimer.start();
                while (!request.done && infoTimer.elapsed() < 1500) {
                    pa_mainloop_iterate(loop, 0, &ret);
                    if (!request.done
                        && pa_operation_get_state(operation) != PA_OPERATION_RUNNING) {
                        pa_mainloop_iterate(loop, 0, &ret);
                        break;
                    }
                    if (!request.done) {
                        QThread::msleep(2);
                    }
                }
                pa_operation_unref(operation);
            }
            if (request.done) {
                sink = request.defaultSink;
            } else if (failure.isEmpty()) {
                failure = QStringLiteral("Timed out reading the audio server information.");
            }
        }
    }

    pa_context_disconnect(context);
    pa_context_unref(context);
    pa_mainloop_free(loop);
    if (!sink.isEmpty()) {
        *error = QString();
    } else if (failure.isEmpty()) {
        *error = QStringLiteral("No default audio output is configured.");
    } else {
        *error = failure;
    }
    return sink;
}

QString queryDefaultSinkWithPactl()
{
    QProcess process;
    process.start(QStringLiteral("pactl"), {QStringLiteral("get-default-sink")});
    if (!process.waitForStarted(300)) {
        return {};
    }
    if (!process.waitForFinished(700)) {
        process.kill();
        process.waitForFinished(100);
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return {};
    }
    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

QString resolveMonitorSource(QString *error)
{
    QString sink = queryDefaultSink(error);
    if (sink.isEmpty()) {
        sink = queryDefaultSinkWithPactl();
    }
    if (sink.isEmpty()) {
        if (error->isEmpty()) {
            *error = QStringLiteral("No default audio output is configured.");
        }
        return {};
    }
    if (!sink.endsWith(QStringLiteral(".monitor"))) {
        sink += QStringLiteral(".monitor");
    }
    return sink;
}

QByteArray applySoftwareVolume(const QByteArray &pcm, int volume)
{
    if (volume >= AudioRules::kMaxVolume) {
        return pcm;
    }
    QByteArray out = pcm;
    if (volume <= AudioRules::kMinVolume) {
        out.fill('\0');
        return out;
    }
    const double gain = double(volume) / double(AudioRules::kMaxVolume);
    for (int offset = 0; offset + 1 < out.size(); offset += 2) {
        const qint16 sample = qFromLittleEndian<qint16>(out.constData() + offset);
        const int scaled = qBound(-32768, qRound(double(sample) * gain), 32767);
        qToLittleEndian<qint16>(static_cast<qint16>(scaled), out.data() + offset);
    }
    return out;
}

} // namespace

class LinuxAudioCapture::Private : public QThread {
public:
    mutable QMutex mutex;
    QWaitCondition startCondition;
    std::function<void(const QByteArray &)> callback;
    QString errorString;
    QAtomicInt running{0};
    bool startFinished = false;
    bool startSucceeded = false;
    QString startError;

    void run() override
    {
        QString monitorError;
        const QString source = resolveMonitorSource(&monitorError);
        pa_simple *pa = nullptr;
        QString failure;
        if (source.isEmpty()) {
            failure = monitorError;
        } else {
            pa_sample_spec spec;
            spec.format = PA_SAMPLE_S16LE;
            spec.rate = AudioRules::kSampleRate;
            spec.channels = AudioRules::kChannels;
            int error = 0;
            pa = pa_simple_new(nullptr, "DrishtiRemote", PA_STREAM_RECORD, source.toUtf8().constData(),
                               "record", &spec, nullptr, nullptr, &error);
            if (!pa) {
                failure = QString::fromUtf8(pa_strerror(error));
            }
        }

        const bool shouldRun = running.loadAcquire() != 0;
        if (!failure.isEmpty() && !shouldRun && pa) {
            pa_simple_free(pa);
            pa = nullptr;
        }
        const bool started = pa != nullptr && shouldRun;
        if (!started && failure.isEmpty()) {
            failure = QStringLiteral("Audio capture was stopped before it started.");
        }
        {
            QMutexLocker locker(&mutex);
            startFinished = true;
            startSucceeded = started;
            startError = failure;
            errorString = started ? QString() : failure;
            startCondition.wakeAll();
        }
        if (!started) {
            if (pa) {
                pa_simple_free(pa);
            }
            running.storeRelease(0);
            return;
        }

        QByteArray buffer(AudioRules::kChunkBytes, '\0');
        while (running.loadAcquire() != 0) {
            int error = 0;
            if (pa_simple_read(pa, buffer.data(), buffer.size(), &error) < 0) {
                QMutexLocker locker(&mutex);
                errorString = QString::fromUtf8(pa_strerror(error));
                break;
            }
            if (running.loadAcquire() == 0) {
                break;
            }
            if (callback) {
                callback(QByteArray(buffer));
            }
        }
        pa_simple_free(pa);
        running.storeRelease(0);
    }
};

LinuxAudioCapture::LinuxAudioCapture(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

LinuxAudioCapture::~LinuxAudioCapture()
{
    stop();
    delete d;
}

QString LinuxAudioCapture::lastError() const
{
    QMutexLocker locker(&d->mutex);
    return d->errorString;
}

bool LinuxAudioCapture::tryStart(std::function<void(const QByteArray &)> onPcmChunk)
{
    if (d->running.loadAcquire() != 0 && d->isRunning()) {
        return true;
    }
    if (d->isRunning()) {
        d->running.storeRelease(0);
        d->wait(1500);
    }
    {
        QMutexLocker locker(&d->mutex);
        d->callback = std::move(onPcmChunk);
        d->errorString.clear();
        d->startFinished = false;
        d->startSucceeded = false;
        d->startError.clear();
    }
    d->running.storeRelease(1);
    d->start();

    bool timedOut = false;
    {
        QMutexLocker locker(&d->mutex);
        QDeadlineTimer deadline(5000);
        while (!d->startFinished) {
            if (!d->startCondition.wait(&d->mutex, deadline)) {
                timedOut = !d->startFinished;
                break;
            }
        }
        if (timedOut) {
            d->errorString = QStringLiteral("Timed out starting audio capture.");
            d->startError = d->errorString;
        }
    }
    if (timedOut) {
        d->running.storeRelease(0);
        d->wait(500);
        return false;
    }
    const bool ok = d->startSucceeded && d->running.loadAcquire() != 0;
    if (!ok) {
        d->running.storeRelease(0);
        d->wait(1500);
        return false;
    }
    return true;
}

void LinuxAudioCapture::stop()
{
    d->running.storeRelease(0);
    if (d->isRunning()) {
        if (!d->wait(2000)) {
            d->wait();
        }
    }
}

class LinuxAudioPlayback::Private : public QThread {
public:
    static constexpr int kMaxQueuedBytes = AudioRules::kBytesPerSecond / 2; // ~500 ms

    mutable QMutex mutex;
    QWaitCondition condition;
    QQueue<QByteArray> queue;
    int queuedBytes = 0;
    QAtomicInt running{0};
    QAtomicInt stopping{0};
    QAtomicInt volume{AudioRules::kDefaultVolume};
    bool startFinished = false;
    bool startSucceeded = false;
    QString startError;

    void run() override
    {
        pa_sample_spec spec;
        spec.format = PA_SAMPLE_S16LE;
        spec.rate = AudioRules::kSampleRate;
        spec.channels = AudioRules::kChannels;

        pa_buffer_attr attr;
        attr.maxlength = static_cast<uint32_t>(AudioRules::kBytesPerSecond / 5); // ~200 ms
        attr.tlength = static_cast<uint32_t>(AudioRules::kChunkBytes * 4);       // ~80 ms
        attr.prebuf = static_cast<uint32_t>(-1);
        attr.minreq = static_cast<uint32_t>(-1);

        int error = 0;
        pa_simple *pa = pa_simple_new(nullptr, "DrishtiRemote", PA_STREAM_PLAYBACK, nullptr, "playback",
                                      &spec, nullptr, &attr, &error);
        {
            QMutexLocker locker(&mutex);
            startFinished = true;
            startSucceeded = pa != nullptr;
            startError = pa ? QString() : QString::fromUtf8(pa_strerror(error));
            condition.wakeAll();
        }
        if (!pa) {
            running.storeRelease(0);
            return;
        }

        while (true) {
            QByteArray chunk;
            {
                QMutexLocker locker(&mutex);
                while (queue.isEmpty() && stopping.loadAcquire() == 0) {
                    condition.wait(&mutex);
                }
                if (stopping.loadAcquire() != 0) {
                    break;
                }
                chunk = queue.dequeue();
                queuedBytes -= chunk.size();
            }
            const QByteArray pcm = applySoftwareVolume(chunk, volume.loadAcquire());
            int writeError = 0;
            if (pa_simple_write(pa, pcm.constData(), pcm.size(), &writeError) < 0) {
                break;
            }
        }
        pa_simple_free(pa);
        running.storeRelease(0);
    }
};

LinuxAudioPlayback::LinuxAudioPlayback(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

LinuxAudioPlayback::~LinuxAudioPlayback()
{
    stop();
    delete d;
}

bool LinuxAudioPlayback::isRunning() const
{
    return d->running.loadAcquire() != 0;
}

void LinuxAudioPlayback::setVolume(int volume)
{
    d->volume.storeRelease(qBound(AudioRules::kMinVolume, volume, AudioRules::kMaxVolume));
}

int LinuxAudioPlayback::volume() const
{
    return d->volume.loadAcquire();
}

bool LinuxAudioPlayback::start()
{
    if (d->running.loadAcquire() != 0 && d->isRunning()) {
        return true;
    }
    if (d->isRunning()) {
        d->stopping.storeRelease(1);
        d->condition.wakeAll();
        d->wait(1500);
    }
    {
        QMutexLocker locker(&d->mutex);
        d->queue.clear();
        d->queuedBytes = 0;
        d->startFinished = false;
        d->startSucceeded = false;
        d->startError.clear();
        d->stopping.storeRelease(0);
    }
    d->running.storeRelease(1);
    d->start();

    bool timedOut = false;
    {
        QMutexLocker locker(&d->mutex);
        QDeadlineTimer deadline(5000);
        while (!d->startFinished) {
            if (!d->condition.wait(&d->mutex, deadline)) {
                timedOut = !d->startFinished;
                break;
            }
        }
    }
    if (timedOut) {
        d->stopping.storeRelease(1);
        d->running.storeRelease(0);
        d->condition.wakeAll();
        d->wait(1500);
        return false;
    }
    if (!d->startSucceeded) {
        d->running.storeRelease(0);
        d->wait(1500);
        return false;
    }
    return true;
}

void LinuxAudioPlayback::addPcm(const QByteArray &pcm)
{
    if (pcm.isEmpty() || d->running.loadAcquire() == 0) {
        return;
    }
    QByteArray data = pcm;
    if (data.size() > Private::kMaxQueuedBytes) {
        int excess = data.size() - Private::kMaxQueuedBytes;
        excess -= excess % AudioRules::kFrameBytes;
        data.remove(0, excess);
    }
    QMutexLocker locker(&d->mutex);
    if (d->stopping.loadAcquire() != 0 || d->running.loadAcquire() == 0) {
        return;
    }
    while (!d->queue.isEmpty() && d->queuedBytes + data.size() > Private::kMaxQueuedBytes) {
        d->queuedBytes -= d->queue.dequeue().size();
    }
    d->queue.enqueue(data);
    d->queuedBytes += data.size();
    d->condition.wakeAll();
}

void LinuxAudioPlayback::stop()
{
    d->running.storeRelease(0);
    if (!d->isRunning()) {
        QMutexLocker locker(&d->mutex);
        d->queue.clear();
        d->queuedBytes = 0;
        d->stopping.storeRelease(0);
        return;
    }
    {
        QMutexLocker locker(&d->mutex);
        d->stopping.storeRelease(1);
        d->queue.clear();
        d->queuedBytes = 0;
        d->condition.wakeAll();
    }
    if (!d->wait(2000)) {
        d->wait();
    }
    d->stopping.storeRelease(0);
}

} // namespace drishti
