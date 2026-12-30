#include "x11_screen_capture.h"

#include <QBuffer>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QPainter>
#include <QSysInfo>

#include <bit>
#include <mutex>
#include <utility>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xfixes.h>

namespace drishti {
namespace {

DisplayInfo rootDisplay(Display *display)
{
    XWindowAttributes attributes{};
    XGetWindowAttributes(display, DefaultRootWindow(display), &attributes);
    return {0, QStringLiteral("Primary Display"), 0, 0, attributes.width, attributes.height, true};
}

XImage *readRootImage(Display *connection, const DisplayInfo &area)
{
    // Keep the root size stable across the bounds check and XGetImage request.
    XGrabServer(connection);
    const DisplayInfo root = rootDisplay(connection);
    XImage *image = nullptr;
    if (area.x >= 0 && area.y >= 0 && area.width > 0 && area.height > 0
        && qint64(area.x) + area.width <= root.width && qint64(area.y) + area.height <= root.height
        && qint64(area.width) * area.height <= 40'000'000) {
        image = XGetImage(connection, DefaultRootWindow(connection), area.x, area.y, area.width,
                          area.height, AllPlanes, ZPixmap);
    }
    XUngrabServer(connection);
    XFlush(connection);
    return image;
}

int channel(unsigned long pixel, unsigned long mask)
{
    const int shift = std::countr_zero(mask);
    return mask ? int((quint64((pixel & mask) >> shift) * 255) / (mask >> shift)) : 0;
}

void ensureXlibThreads()
{
    static std::once_flag threadsOnce;
    std::call_once(threadsOnce, [] { XInitThreads(); });
}

} // namespace

class X11ScreenCapture::Private {
public:
    bool initializeLocked()
    {
        if (initialized) {
            return true;
        }
        ensureXlibThreads();
        display = XOpenDisplay(nullptr);
        if (!display) {
            return false;
        }
        initialized = true;
        return true;
    }

    mutable QMutex mutex;
    Display *display = nullptr;
    bool initialized = false;
};

X11ScreenCapture::X11ScreenCapture(QObject *parent)
    : QObject(parent)
    , d(new Private())
{
}

X11ScreenCapture::~X11ScreenCapture()
{
    {
        const QMutexLocker locker(&d->mutex);
        if (d->display) {
            XCloseDisplay(d->display);
        }
    }
    delete d;
}

bool X11ScreenCapture::initialize()
{
    const QMutexLocker locker(&d->mutex);
    return d->initializeLocked();
}

bool X11ScreenCapture::isAvailable() const
{
    const QMutexLocker locker(&d->mutex);
    if (!d->initialized) {
        ensureXlibThreads();
        Display *testDisp = XOpenDisplay(nullptr);
        if (testDisp) {
            XCloseDisplay(testDisp);
            return true;
        }
        return false;
    }
    return d->display != nullptr;
}

QList<DisplayInfo> X11ScreenCapture::displays()
{
    QList<DisplayInfo> list;
    const QMutexLocker locker(&d->mutex);
    if (!d->initializeLocked()) {
        return list;
    }

    const Window root = DefaultRootWindow(d->display);
    int eventBase = 0;
    int errorBase = 0;
    XRRScreenResources *res = XRRQueryExtension(d->display, &eventBase, &errorBase)
        ? XRRGetScreenResources(d->display, root) : nullptr;
    if (!res) {
        return {rootDisplay(d->display)};
    }

    int index = 0;
    for (int i = 0; i < res->noutput; ++i) {
        XRROutputInfo *output = XRRGetOutputInfo(d->display, res, res->outputs[i]);
        if (output && output->connection == RR_Connected && output->crtc) {
            XRRCrtcInfo *crtc = XRRGetCrtcInfo(d->display, res, output->crtc);
            if (crtc && crtc->width > 0 && crtc->height > 0) {
                DisplayInfo info;
                info.index = index++;
                info.name = QString::fromUtf8(output->name);
                info.x = crtc->x;
                info.y = crtc->y;
                info.width = crtc->width;
                info.height = crtc->height;
                info.primary = (i == 0);
                list.append(info);
            }
            if (crtc) {
                XRRFreeCrtcInfo(crtc);
            }
        }
        if (output) {
            XRRFreeOutputInfo(output);
        }
    }
    XRRFreeScreenResources(res);

    if (list.isEmpty()) {
        list.append(rootDisplay(d->display));
    }
    return list;
}

bool X11ScreenCapture::capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                              CapturedScreen &out)
{
    QImage rgbImg;
    {
        const QMutexLocker locker(&d->mutex);
        if (!d->initializeLocked() || !d->display) {
            return false;
        }

        XImage *ximg = readRootImage(d->display, display);
        if (!ximg) {
            return false;
        }

        if (ximg->bits_per_pixel == 32 && ximg->red_mask == 0xff0000 && ximg->green_mask == 0xff00
            && ximg->blue_mask == 0xff && ximg->byte_order == (QSysInfo::ByteOrder == QSysInfo::LittleEndian
                                                                 ? LSBFirst : MSBFirst)) {
            const QImage view(reinterpret_cast<const uchar *>(ximg->data), ximg->width, ximg->height,
                              ximg->bytes_per_line, QImage::Format_RGB32);
            rgbImg = view.copy();
        } else if (ximg->red_mask && ximg->green_mask && ximg->blue_mask) {
            rgbImg = QImage(ximg->width, ximg->height, QImage::Format_RGB32);
            for (int y = 0; !rgbImg.isNull() && y < rgbImg.height(); ++y) {
                auto *row = reinterpret_cast<QRgb *>(rgbImg.scanLine(y));
                for (int x = 0; x < rgbImg.width(); ++x) {
                    const unsigned long pixel = XGetPixel(ximg, x, y);
                    row[x] = qRgb(channel(pixel, ximg->red_mask), channel(pixel, ximg->green_mask),
                                  channel(pixel, ximg->blue_mask));
                }
            }
        }
        XDestroyImage(ximg);
        if (rgbImg.isNull()) {
            return false;
        }

        int eventBase = 0;
        int errorBase = 0;
        if (includeCursor && XFixesQueryExtension(d->display, &eventBase, &errorBase)) {
            if (auto *cursor = XFixesGetCursorImage(d->display)) {
                QImage overlay(cursor->width, cursor->height, QImage::Format_ARGB32_Premultiplied);
                for (int y = 0; !overlay.isNull() && y < overlay.height(); ++y) {
                    auto *row = reinterpret_cast<QRgb *>(overlay.scanLine(y));
                    for (int x = 0; x < overlay.width(); ++x) {
                        row[x] = QRgb(cursor->pixels[y * overlay.width() + x]);
                    }
                }
                QPainter painter(&rgbImg);
                painter.drawImage(cursor->x - display.x - cursor->xhot, cursor->y - display.y - cursor->yhot,
                                  overlay);
                XFree(cursor);
            }
        }
    }

    QImage finalImg = rgbImg;
    if (scale > 0.0 && scale < 1.0) {
        int targetW = qMax(1, static_cast<int>(finalImg.width() * scale));
        int targetH = qMax(1, static_cast<int>(finalImg.height() * scale));
        finalImg = finalImg.scaled(targetW, targetH, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    out.width = finalImg.width();
    out.height = finalImg.height();
    out.x = display.x;
    out.y = display.y;

    QByteArray ba;
    QBuffer buffer(&ba);
    buffer.open(QIODevice::WriteOnly);
    if (!finalImg.save(&buffer, "JPEG", jpegQuality > 0 ? jpegQuality : 80)
        || ba.size() > 15 * 1024 * 1024) {
        return false;
    }
    out.frameHash = static_cast<qint64>(qHash(ba));
    out.jpeg = std::move(ba);

    return true;
}

} // namespace drishti
