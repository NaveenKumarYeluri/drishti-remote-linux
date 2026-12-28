#include "x11_screen_capture.h"

#include <QBuffer>
#include <QImage>
#include <QPainter>
#include <QCryptographicHash>

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xfixes.h>

namespace drishti {

class X11ScreenCapture::Private {
public:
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
    if (d->display) {
        XCloseDisplay(d->display);
    }
    delete d;
}

bool X11ScreenCapture::initialize()
{
    if (d->initialized) {
        return true;
    }
    d->display = XOpenDisplay(nullptr);
    if (!d->display) {
        return false;
    }
    d->initialized = true;
    return true;
}

bool X11ScreenCapture::isAvailable() const
{
    if (!d->initialized) {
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
    if (!initialize() || !d->display) {
        DisplayInfo info;
        info.index = 0;
        info.name = QStringLiteral("Primary Display");
        info.x = 0;
        info.y = 0;
        info.width = DisplayWidth(d->display ? d->display : XOpenDisplay(nullptr), DefaultScreen(d->display ? d->display : XOpenDisplay(nullptr)));
        info.height = DisplayHeight(d->display ? d->display : XOpenDisplay(nullptr), DefaultScreen(d->display ? d->display : XOpenDisplay(nullptr)));
        info.primary = true;
        list.append(info);
        return list;
    }

    Window root = DefaultRootWindow(d->display);
    XRRScreenResources *res = XRRGetScreenResources(d->display, root);
    if (!res) {
        DisplayInfo info;
        info.index = 0;
        info.name = QStringLiteral("Primary Display");
        info.x = 0;
        info.y = 0;
        info.width = DisplayWidth(d->display, DefaultScreen(d->display));
        info.height = DisplayHeight(d->display, DefaultScreen(d->display));
        info.primary = true;
        list.append(info);
        return list;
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
                XRRFreeCrtcInfo(crtc);
            }
            XRRFreeOutputInfo(output);
        }
    }
    XRRFreeScreenResources(res);

    if (list.isEmpty()) {
        DisplayInfo info;
        info.index = 0;
        info.name = QStringLiteral("Primary Display");
        info.x = 0;
        info.y = 0;
        info.width = DisplayWidth(d->display, DefaultScreen(d->display));
        info.height = DisplayHeight(d->display, DefaultScreen(d->display));
        info.primary = true;
        list.append(info);
    }
    return list;
}

bool X11ScreenCapture::capture(const DisplayInfo &display, int jpegQuality, double scale, bool includeCursor,
                              CapturedScreen &out)
{
    if (!initialize() || !d->display) {
        return false;
    }

    Window root = DefaultRootWindow(d->display);
    XImage *ximg = XGetImage(d->display, root, display.x, display.y, display.width, display.height, AllPlanes, ZPixmap);
    if (!ximg) {
        return false;
    }

    QImage img(reinterpret_cast<const uchar *>(ximg->data), ximg->width, ximg->height, ximg->bytes_per_line, QImage::Format_RGB32);
    QImage rgbImg = img.copy();
    XDestroyImage(ximg);

    if (includeCursor) {
        XFixesCursorImage *cursor = XFixesGetCursorImage(d->display);
        if (cursor) {
            QImage cursorImg(reinterpret_cast<const uchar *>(cursor->pixels), cursor->width, cursor->height, cursor->width * 4, QImage::Format_ARGB32_Premultiplied);
            int cx = cursor->x - display.x - cursor->xhot;
            int cy = cursor->y - display.y - cursor->yhot;
            QPainter painter(&rgbImg);
            painter.drawImage(cx, cy, cursorImg);
            painter.end();
            XFree(cursor);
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
    finalImg.save(&buffer, "JPG", jpegQuality > 0 ? jpegQuality : 80);
    out.jpeg = ba;
    out.frameHash = QCryptographicHash::hash(ba, QCryptographicHash::Md5).toHex().toLongLong(nullptr, 16);

    return true;
}

} // namespace drishti
