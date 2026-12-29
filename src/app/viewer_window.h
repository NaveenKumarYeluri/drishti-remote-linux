#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QImage>

class QLabel;

namespace drishti {

struct VideoFramePacket;

class ViewerWindow : public QDialog {
public:
    explicit ViewerWindow(const QString &hostName, QWidget *parent);
    void showFrame(const VideoFramePacket &frame);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void decodeNextFrame();
    void refreshImage();

    QLabel *m_screen;
    QImage m_image;
    QFutureWatcher<QImage> m_decoder;
    QByteArray m_pendingFrame;
    bool m_decoding = false;
};

} // namespace drishti
