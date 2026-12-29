#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>

class QLabel;

namespace drishti {

struct VideoFramePacket;

/// Remote screen viewer, laid out like the Windows edition: a surface-colored toolbar with a
/// monitor tile, host name, view-only chip and stats on the right, and the screen below.
class ViewerWindow : public QDialog {
public:
    explicit ViewerWindow(const QString &hostName, QWidget *parent);
    void showFrame(const VideoFramePacket &frame);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void decodeNextFrame();
    void refreshImage();
    void updateStats();

    QLabel *m_screen = nullptr;
    QLabel *m_stats = nullptr;
    QImage m_image;
    QFutureWatcher<QImage> m_decoder;
    QByteArray m_pendingFrame;
    bool m_decoding = false;
    qint64 m_frames = 0;
    qint64 m_lastStatsMs = 0;
    double m_fps = 0.0;
};

} // namespace drishti
