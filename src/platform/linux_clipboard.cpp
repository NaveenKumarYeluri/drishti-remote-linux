#include "linux_clipboard.h"

#include <QGuiApplication>
#include <QClipboard>
#include <QMimeData>
#include <QImage>
#include <QBuffer>
#include <QUrl>

namespace drishti {

LinuxClipboard::LinuxClipboard(QObject *parent)
    : QObject(parent)
{
    if (QGuiApplication::clipboard()) {
        connect(QGuiApplication::clipboard(), &QClipboard::dataChanged,
                this, &LinuxClipboard::onClipboardChanged);
    }
}

QString LinuxClipboard::text()
{
    if (!QGuiApplication::clipboard()) {
        return QString();
    }
    return QGuiApplication::clipboard()->text();
}

bool LinuxClipboard::setText(const QString &value)
{
    if (!QGuiApplication::clipboard()) {
        return false;
    }
    m_lastText = value;
    QGuiApplication::clipboard()->setText(value);
    return true;
}

QByteArray LinuxClipboard::imagePng()
{
    if (!QGuiApplication::clipboard()) {
        return QByteArray();
    }
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime || !mime->hasImage()) {
        return QByteArray();
    }
    const QImage img = qvariant_cast<QImage>(mime->imageData());
    if (img.isNull()) {
        return QByteArray();
    }
    QByteArray ba;
    QBuffer buffer(&ba);
    buffer.open(QIODevice::WriteOnly);
    img.save(&buffer, "PNG");
    return ba;
}

bool LinuxClipboard::setImagePng(const QByteArray &png)
{
    if (!QGuiApplication::clipboard() || png.isEmpty()) {
        return false;
    }
    QImage img = QImage::fromData(png);
    if (img.isNull()) {
        return false;
    }
    QMimeData *mime = new QMimeData();
    mime->setImageData(img);
    QGuiApplication::clipboard()->setMimeData(mime);
    return true;
}

QStringList LinuxClipboard::files()
{
    if (!QGuiApplication::clipboard()) {
        return QStringList();
    }
    const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
    if (!mime || !mime->hasUrls()) {
        return QStringList();
    }
    QStringList list;
    for (const QUrl &url : mime->urls()) {
        if (url.isLocalFile()) {
            list.append(url.toLocalFile());
        }
    }
    return list;
}

bool LinuxClipboard::setFiles(const QStringList &paths)
{
    if (!QGuiApplication::clipboard() || paths.isEmpty()) {
        return false;
    }
    QList<QUrl> urls;
    for (const QString &path : paths) {
        urls.append(QUrl::fromLocalFile(path));
    }
    QMimeData *mime = new QMimeData();
    mime->setUrls(urls);
    QGuiApplication::clipboard()->setMimeData(mime);
    return true;
}

void LinuxClipboard::onClipboardChanged()
{
    const QString txt = text();
    if (!txt.isEmpty() && txt != m_lastText) {
        m_lastText = txt;
        emit clipboardTextChanged(txt);
    }
}

} // namespace drishti
