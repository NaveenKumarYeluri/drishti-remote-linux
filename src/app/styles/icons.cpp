#include "icons.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>
#include <QSvgRenderer>

namespace drishti {

namespace {

// Stroke-based glyphs (24x24 viewBox) drawn with QPainterPath. Each is a simplified
// equivalent of the Segoe MDL2 code point used by the Windows edition.
QPainterPath glyphPath(Icons::Name name)
{
    QPainterPath p;
    switch (name) {
    case Icons::Name::Home: // E80F
        p.moveTo(3, 11);
        p.lineTo(12, 3.5);
        p.lineTo(21, 11);
        p.moveTo(5.5, 9.5);
        p.lineTo(5.5, 20);
        p.lineTo(10, 20);
        p.lineTo(10, 14.5);
        p.lineTo(14, 14.5);
        p.lineTo(14, 20);
        p.lineTo(18.5, 20);
        p.lineTo(18.5, 9.5);
        break;
    case Icons::Name::Connect: // E72D (link)
        p.moveTo(10, 14);
        p.lineTo(14, 10);
        p.moveTo(8.5, 16.5);
        p.lineTo(7, 18);
        p.arcTo(QRectF(3, 14, 8, 8), 225, 270);
        p.moveTo(15.5, 7.5);
        p.lineTo(17, 6);
        p.arcTo(QRectF(13, 2, 8, 8), 45, 270);
        break;
    case Icons::Name::Sessions: // E81C (history)
        p.addEllipse(QRectF(4, 4, 16, 16));
        p.moveTo(12, 7.5);
        p.lineTo(12, 12.5);
        p.lineTo(15.5, 14.5);
        p.moveTo(2, 9);
        p.lineTo(4, 4);
        p.lineTo(8, 5);
        break;
    case Icons::Name::Settings: // E713
        p.addEllipse(QRectF(9, 9, 6, 6));
        p.moveTo(12, 3);
        p.lineTo(12, 6);
        p.moveTo(12, 18);
        p.lineTo(12, 21);
        p.moveTo(3, 12);
        p.lineTo(6, 12);
        p.moveTo(18, 12);
        p.lineTo(21, 12);
        p.moveTo(5.6, 5.6);
        p.lineTo(7.8, 7.8);
        p.moveTo(16.2, 16.2);
        p.lineTo(18.4, 18.4);
        p.moveTo(5.6, 18.4);
        p.lineTo(7.8, 16.2);
        p.moveTo(16.2, 7.8);
        p.lineTo(18.4, 5.6);
        break;
    case Icons::Name::About: // E946 (info)
        p.addEllipse(QRectF(4, 4, 16, 16));
        p.moveTo(12, 11);
        p.lineTo(12, 16.5);
        p.moveTo(12, 7.5);
        p.lineTo(12, 7.6);
        break;
    case Icons::Name::Lock: // E72E
        p.addRoundedRect(QRectF(5.5, 10.5, 13, 10), 2, 2);
        p.moveTo(8.5, 10.5);
        p.lineTo(8.5, 8);
        p.arcTo(QRectF(8.5, 3.5, 7, 9), 270, 180);
        p.lineTo(15.5, 10.5);
        break;
    case Icons::Name::Shield:
        p.moveTo(12, 3);
        p.lineTo(19.5, 6);
        p.lineTo(19.5, 12);
        p.cubicTo(19.5, 16.5, 16.5, 19.5, 12, 21);
        p.cubicTo(7.5, 19.5, 4.5, 16.5, 4.5, 12);
        p.lineTo(4.5, 6);
        p.closeSubpath();
        p.moveTo(8.8, 12);
        p.lineTo(11.2, 14.4);
        p.lineTo(15.4, 10);
        break;
    case Icons::Name::Copy: // E8C8
        p.addRoundedRect(QRectF(8.5, 8.5, 11, 12), 1.5, 1.5);
        p.moveTo(15.5, 8.5);
        p.lineTo(15.5, 4);
        p.lineTo(4.5, 4);
        p.lineTo(4.5, 15.5);
        p.lineTo(8.5, 15.5);
        break;
    case Icons::Name::Refresh: // E72C
        p.arcMoveTo(QRectF(4.5, 5, 15, 14), 40);
        p.arcTo(QRectF(4.5, 5, 15, 14), 40, 300);
        p.moveTo(19.8, 6.5);
        p.lineTo(19.8, 11);
        p.lineTo(15.3, 11);
        break;
    case Icons::Name::Monitor: // E7F4
        p.addRoundedRect(QRectF(3, 4.5, 18, 12.5), 1.5, 1.5);
        p.moveTo(9.5, 20.5);
        p.lineTo(14.5, 20.5);
        p.moveTo(12, 17);
        p.lineTo(12, 20.5);
        break;
    case Icons::Name::Globe: // E774
        p.addEllipse(QRectF(3.5, 3.5, 17, 17));
        p.moveTo(3.5, 12);
        p.lineTo(20.5, 12);
        p.moveTo(12, 3.5);
        p.cubicTo(15.5, 7, 15.5, 17, 12, 20.5);
        p.cubicTo(8.5, 17, 8.5, 7, 12, 3.5);
        break;
    case Icons::Name::Chat: // E8BD
        p.addRoundedRect(QRectF(3.5, 4.5, 17, 12), 2, 2);
        p.moveTo(8, 16.5);
        p.lineTo(8, 20.5);
        p.lineTo(12.5, 16.5);
        break;
    case Icons::Name::File: // folder/files
        p.moveTo(3.5, 6.5);
        p.lineTo(3.5, 19);
        p.quadTo(3.5, 20.5, 5, 20.5);
        p.lineTo(19, 20.5);
        p.quadTo(20.5, 20.5, 20.5, 19);
        p.lineTo(20.5, 9.5);
        p.quadTo(20.5, 8, 19, 8);
        p.lineTo(11.5, 8);
        p.lineTo(9.5, 5.5);
        p.lineTo(5, 5.5);
        p.quadTo(3.5, 5.5, 3.5, 6.5);
        break;
    case Icons::Name::Send: // upload arrow
        p.moveTo(12, 16);
        p.lineTo(12, 4.5);
        p.moveTo(7.5, 9);
        p.lineTo(12, 4.5);
        p.lineTo(16.5, 9);
        p.moveTo(4.5, 15.5);
        p.lineTo(4.5, 19.5);
        p.lineTo(19.5, 19.5);
        p.lineTo(19.5, 15.5);
        break;
    case Icons::Name::Speaker: // E767 (volume)
        p.moveTo(4, 9.5);
        p.lineTo(8, 9.5);
        p.lineTo(12.5, 5.5);
        p.lineTo(12.5, 18.5);
        p.lineTo(8, 14.5);
        p.lineTo(4, 14.5);
        p.closeSubpath();
        p.moveTo(15.5, 9);
        p.cubicTo(16.8, 10.5, 16.8, 13.5, 15.5, 15);
        p.moveTo(18, 6.5);
        p.cubicTo(20.5, 9.5, 20.5, 14.5, 18, 17.5);
        break;
    case Icons::Name::Record:
        p.addEllipse(QRectF(6, 6, 12, 12));
        break;
    case Icons::Name::Recordings: // video camera
        p.addRoundedRect(QRectF(3, 6, 13, 12), 2, 2);
        p.moveTo(16, 10);
        p.lineTo(21, 7);
        p.lineTo(21, 17);
        p.lineTo(16, 14);
        p.closeSubpath();
        break;
    case Icons::Name::Info:
        p.addEllipse(QRectF(4, 4, 16, 16));
        p.moveTo(12, 11);
        p.lineTo(12, 16.5);
        p.moveTo(12, 7.5);
        p.lineTo(12, 7.6);
        break;
    case Icons::Name::Warning: // E7BA
        p.moveTo(12, 3.5);
        p.lineTo(21, 19.5);
        p.lineTo(3, 19.5);
        p.closeSubpath();
        p.moveTo(12, 9.5);
        p.lineTo(12, 14);
        p.moveTo(12, 16.5);
        p.lineTo(12, 16.6);
        break;
    }
    return p;
}

QString cacheKey(Icons::Name name, const QString &color, int size)
{
    return QStringLiteral("drishti-icon:%1:%2:%3").arg(static_cast<int>(name)).arg(color).arg(size);
}

} // namespace

QPixmap Icons::pixmap(Name name, const QString &color, int size)
{
    const QString key = cacheKey(name, color, size);
    QPixmap cached;
    if (QPixmapCache::find(key, &cached)) {
        return cached;
    }
    const int scale = 4;
    QPixmap pm(size * scale, size * scale);
    pm.fill(Qt::transparent);
    QPainter painter(&pm);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.scale(size * scale / 24.0, size * scale / 24.0);
    const QColor tint(color);
    painter.setBrush(Qt::NoBrush);
    QPen pen(tint, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    if (name == Name::Record) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(tint);
        painter.drawEllipse(QRectF(6, 6, 12, 12));
    } else {
        painter.drawPath(glyphPath(name));
    }
    // Dots in info/warning glyphs are drawn as small filled circles so they stay round.
    if (name == Name::Info || name == Name::About || name == Name::Warning) {
        painter.setBrush(tint);
        painter.setPen(Qt::NoPen);
        const QPointF c = name == Name::Warning ? QPointF(12, 16.5) : QPointF(12, 7.5);
        painter.drawEllipse(c, 0.95, 0.95);
    }
    painter.end();
    pm.setDevicePixelRatio(scale);
    QPixmapCache::insert(key, pm);
    return pm;
}

QIcon Icons::appIcon()
{
    static QIcon cached;
    if (cached.isNull()) {
        cached = QIcon(QStringLiteral(":/branding/drishti-icon.svg"));
        if (cached.isNull()) {
            QPixmap pm(64, 64);
            pm.fill(Qt::transparent);
            QPainter painter(&pm);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setBrush(QColor(QStringLiteral("#6366F1")));
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(QRectF(0, 0, 64, 64), 16, 16);
            painter.setBrush(QColor(QStringLiteral("#FFFFFF")));
            painter.drawEllipse(QRectF(18, 18, 28, 28));
            painter.end();
            cached = QIcon(pm);
        }
    }
    return cached;
}

} // namespace drishti
