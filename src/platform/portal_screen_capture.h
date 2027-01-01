#pragma once

#include "core/platform/abstractions.h"

#include <QObject>
#include <QString>
#include <QVariant>

namespace drishti {

/// Wayland screen capture through xdg-desktop-portal ScreenCast and PipeWire.
/// The portal prompt is the permission boundary; capture starts asynchronously and emits
/// started() once the first frame is available (or failed() with a user-facing reason).
class PortalScreenCapture : public QObject, public IScreenCapture {
    Q_OBJECT
public:
    explicit PortalScreenCapture(QObject *parent = nullptr);
    ~PortalScreenCapture() override;

    static bool isSupported(QString *reason = nullptr);

    void start();
    void stop();
    bool isRunning() const;
    bool isStarting() const;
    QString lastError() const;

    QList<DisplayInfo> displays() override;
    bool capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                 CapturedScreen &out) override;

signals:
    void started();
    void failed(const QString &message);
    void displaysChanged();

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void finishFailed(const QString &message);
    void handlePipeWireFrame();
    void handlePipeWireFailed(const QString &message);
    void startPipeWire(int fd);

    class Private;
    Private *d = nullptr;
};

} // namespace drishti
