#include "linux_audio.h"

#include <QThread>
#include <QAtomicInt>
#include <functional>

#include <pulse/simple.h>
#include <pulse/error.h>

namespace drishti {

class LinuxAudioCapture::Private : public QThread {
public:
    pa_simple *pa = nullptr;
    QAtomicInt running{false};
    std::function<void(const QByteArray &)> callback;
    QString errorString;

    void run() override
    {
        pa_sample_spec ss;
        ss.format = PA_SAMPLE_S16LE;
        ss.rate = 48000;
        ss.channels = 2;

        int error = 0;
        pa = pa_simple_new(nullptr, "DrishtiRemote", PA_STREAM_RECORD, nullptr, "record", &ss, nullptr, nullptr, &error);
        if (!pa) {
            errorString = QString::fromUtf8(pa_strerror(error));
            return;
        }

        constexpr int kChunkSize = 4096;
        QByteArray buf(kChunkSize, '\0');
        while (running.loadAcquire()) {
            if (pa_simple_read(pa, buf.data(), buf.size(), &error) < 0) {
                msleep(10);
                continue;
            }
            if (callback) {
                callback(QByteArray(buf.constData(), kChunkSize));
            }
        }
        pa_simple_free(pa);
        pa = nullptr;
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
    return d->errorString;
}

bool LinuxAudioCapture::tryStart(std::function<void(const QByteArray &)> onPcmChunk)
{
    if (d->running.loadAcquire()) {
        return true;
    }
    d->callback = onPcmChunk;
    d->running.storeRelaxed(true);
    d->start();
    return true;
}

void LinuxAudioCapture::stop()
{
    if (!d->running.loadAcquire()) {
        return;
    }
    d->running.storeRelaxed(false);
    d->wait(1000);
}

class LinuxAudioPlayback::Private {
public:
    pa_simple *pa = nullptr;
    int volume = 100;
    bool running = false;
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
    return d->running;
}

void LinuxAudioPlayback::setVolume(int volume)
{
    d->volume = qBound(0, volume, 100);
}

int LinuxAudioPlayback::volume() const
{
    return d->volume;
}

bool LinuxAudioPlayback::start()
{
    if (d->pa) {
        return true;
    }
    pa_sample_spec ss;
    ss.format = PA_SAMPLE_S16LE;
    ss.rate = 48000;
    ss.channels = 2;

    int error = 0;
    d->pa = pa_simple_new(nullptr, "DrishtiRemote", PA_STREAM_PLAYBACK, nullptr, "playback", &ss, nullptr, nullptr, &error);
    if (d->pa) {
        d->running = true;
        return true;
    }
    return false;
}

void LinuxAudioPlayback::addPcm(const QByteArray &pcm)
{
    if (!d->pa || pcm.isEmpty()) {
        return;
    }
    int error = 0;
    pa_simple_write(d->pa, pcm.constData(), pcm.size(), &error);
}

void LinuxAudioPlayback::stop()
{
    d->running = false;
    if (d->pa) {
        pa_simple_free(d->pa);
        d->pa = nullptr;
    }
}

} // namespace drishti
