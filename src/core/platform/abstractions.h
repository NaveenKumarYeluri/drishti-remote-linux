#pragma once

#include "core/protocol/packets.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace drishti {

/// One encoded screen frame produced by a platform screen capturer.
struct CapturedScreen {
    int width = 0;
    int height = 0;
    int x = 0;
    int y = 0;
    QByteArray jpeg;
    qint64 frameHash = 0;
};

/// Platform screen capture abstraction.
class IScreenCapture {
public:
    virtual ~IScreenCapture() = default;
    virtual QList<DisplayInfo> displays() = 0;
    virtual bool capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                         CapturedScreen &out) = 0;
};

/// Platform input injection abstraction. Normalized coordinates are 0..1 within the display.
class IInputSink {
public:
    virtual ~IInputSink() = default;
    virtual void mouseMove(double nx, double ny, const DisplayInfo &display) = 0;
    virtual void mouseButton(const QString &button, bool down, double nx, double ny,
                             const DisplayInfo &display) = 0;
    virtual void mouseWheel(int delta) = 0;
    virtual void key(int virtualKey, bool down, bool extended) = 0;
    virtual void text(const QString &value) = 0;
    /// Releases any keys still held when a session ends so they do not stick on the host.
    virtual void releaseAll() {}
};

/// Clipboard abstraction: plain text, PNG images, and copied file paths.
class IClipboardAccess {
public:
    virtual ~IClipboardAccess() = default;
    virtual QString text() = 0;
    virtual bool setText(const QString &value) = 0;
    virtual QByteArray imagePng() = 0;
    virtual bool setImagePng(const QByteArray &png) = 0;
    virtual QStringList files() = 0;
    virtual bool setFiles(const QStringList &paths) = 0;
};

/// Host system-audio capture abstraction delivering 48 kHz, 16-bit stereo little-endian PCM.
class IAudioCapture {
public:
    virtual ~IAudioCapture() = default;
    virtual QString lastError() const = 0;
    virtual bool tryStart(std::function<void(const QByteArray &)> onPcmChunk) = 0;
    virtual void stop() = 0;
};

/// Controller audio playback abstraction for 48 kHz, 16-bit stereo little-endian PCM.
class IAudioPlayback {
public:
    virtual ~IAudioPlayback() = default;
    virtual bool isRunning() const = 0;
    virtual void setVolume(int volume) = 0;
    virtual int volume() const = 0;
    virtual bool start() = 0;
    virtual void addPcm(const QByteArray &pcm) = 0;
    virtual void stop() = 0;
};

} // namespace drishti
