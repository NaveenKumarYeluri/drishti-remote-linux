#include "chip.h"

#include <QApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>

namespace drishti {

namespace {

struct ChipColors {
    QColor background;
    QColor text;
};

ChipColors colors(const QString &tone, const QPalette &palette)
{
    const bool light = palette.color(QPalette::Window).lightness() > 128;
    if (tone == QLatin1String("chipOnline")) {
        return {QColor(light ? "#E7F8EE" : "#12301F"), QColor(light ? "#15803D" : "#5EE597")};
    }
    if (tone == QLatin1String("chipWarn")) {
        return {QColor(light ? "#FEF3C7" : "#36280D"), QColor(light ? "#B45309" : "#FCC24D")};
    }
    if (tone == QLatin1String("chipError")) {
        return {QColor(light ? "#FDECEC" : "#3A1619"), QColor(light ? "#B91C1C" : "#FCA5A5")};
    }
    if (tone == QLatin1String("chipAccent")) {
        return {QColor(light ? "#EEF2FF" : "#232752"), QColor(light ? "#4338CA" : "#B4BBFF")};
    }
    return {QColor(light ? "#F1F4FA" : "#1B2132"), QColor(light ? "#64748B" : "#74809A")};
}

} // namespace

Chip::Chip(const QString &text, QWidget *parent)
    : QLabel(text, parent)
{
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignCenter);
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
}

void Chip::setTone(const QString &tone)
{
    m_tone = tone;
    update();
}

QSize Chip::sizeHint() const
{
    const QSize text = QLabel::sizeHint();
    return {text.width() + 20, text.height() + 8};
}

void Chip::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    const ChipColors c = colors(m_tone, qApp->palette());
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(c.background);
    painter.drawRoundedRect(rect(), height() / 2.0, height() / 2.0);
    painter.setPen(c.text);
    QFont f = font();
    f.setPixelSize(12);
    f.setWeight(QFont::DemiBold);
    painter.setFont(f);
    painter.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignCenter, text());
}

} // namespace drishti
