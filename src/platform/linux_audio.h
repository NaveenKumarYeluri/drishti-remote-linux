#pragma once

#include "core/platform/abstractions.h"
#include <QObject>

namespace drishti {

class LinuxAudioCapture : public QObject, public IAudioCapture {
    Q_OBJECT
public:
    explicit LinuxAudioCapture(QObject *parent = nullptr);
    ~LinuxAudioCapture() override;

    QString lastError() const override;
    bool tryStart(std::function<void(const QByteArray &)> onPcmChunk) override;
    void stop() override;

private:
    class Private;
    Private *d = nullptr;
};

class LinuxAudioPlayback : public QObject, public IAudioPlayback {
    Q_OBJECT
public:
    explicit LinuxAudioPlayback(QObject *parent = nullptr);
    ~LinuxAudioPlayback() override;

    bool isRunning() const override;
    void setVolume(int volume) override;
    int volume() const override;
    bool start() override;
    void addPcm(const QByteArray &pcm) override;
    void stop() override;

private:
    class Private;
    Private *d = nullptr;
};

} // namespace drishti
