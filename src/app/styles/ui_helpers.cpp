#include "ui_helpers.h"

#include "icons.h"

#include <QApplication>
#include <QPalette>
#include <QHBoxLayout>
#include <QStyle>

namespace drishti {

namespace Ui {

QLabel *label(const QString &text, const char *styleClass, QWidget *parent)
{
    auto *l = new QLabel(text, parent);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(QString::fromLatin1(styleClass));
    const QByteArrayView style(styleClass);
    l->setWordWrap(style == "subtitle" || style == "caption" || style == "infoText" || style == "errorText"
                   || style == "statusText" || style == "bannerText");
    return l;
}

QLabel *h1(const QString &text, QWidget *parent)
{
    return label(text, "h1", parent);
}

QLabel *h2(const QString &text, QWidget *parent)
{
    return label(text, "h2", parent);
}

QLabel *subtitle(const QString &text, QWidget *parent)
{
    return label(text, "subtitle", parent);
}

QLabel *caption(const QString &text, QWidget *parent)
{
    return label(text, "caption", parent);
}

QLabel *fieldLabel(const QString &text, QWidget *parent)
{
    return label(text, "label", parent);
}

QFrame *card(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("card"));
    return f;
}

QFrame *subtle(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("subtle"));
    return f;
}

QFrame *codeBox(QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("codeBox"));
    return f;
}

QFrame *infoBox(const QString &text, QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("infoBox"));
    auto *layout = new QHBoxLayout(f);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(10);
    auto *glyph = new QLabel(f);
    glyph->setObjectName(QStringLiteral("iconGlyph"));
    glyph->setFixedSize(18, 18);
    glyph->setPixmap(Icons::pixmap(Icons::Name::Lock, qApp->palette().color(QPalette::WindowText).name(), 18));
    glyph->setAlignment(Qt::AlignTop);
    auto *l = label(text, "infoText", f);
    layout->addWidget(glyph, 0, Qt::AlignTop);
    layout->addWidget(l, 1);
    return f;
}

QFrame *errorBox(const QString &text, QWidget *parent)
{
    auto *f = new QFrame(parent);
    f->setObjectName(QStringLiteral("errorBox"));
    auto *layout = new QHBoxLayout(f);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(10);
    auto *glyph = new QLabel(f);
    glyph->setObjectName(QStringLiteral("iconGlyph"));
    glyph->setFixedSize(18, 18);
    glyph->setPixmap(Icons::pixmap(Icons::Name::Warning, QStringLiteral("#FCA5A5"), 18));
    glyph->setAlignment(Qt::AlignTop);
    auto *l = label(text, "errorText", f);
    layout->addWidget(glyph, 0, Qt::AlignTop);
    layout->addWidget(l, 1);
    return f;
}

Chip *chip(const QString &text, const QString &tone, QWidget *parent)
{
    auto *c = new Chip(text, parent);
    c->setTone(tone);
    return c;
}

QFrame *iconTile(Icons::Name name, const QString &tone, QWidget *parent)
{
    auto *tile = new QFrame(parent);
    tile->setObjectName(tone == QStringLiteral("iconSuccess") ? QStringLiteral("iconSuccess")
                                                              : QStringLiteral("iconAccent"));
    tile->setFixedSize(38, 38);
    auto *layout = new QHBoxLayout(tile);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *glyph = new QLabel(tile);
    glyph->setPixmap(Icons::pixmap(name, QStringLiteral("#B4BBFF"), 17));
    glyph->setAlignment(Qt::AlignCenter);
    layout->addWidget(glyph, 0, Qt::AlignCenter);
    return tile;
}

QPushButton *button(const QString &text, const char *styleClass, QWidget *parent, Icons::Name icon)
{
    auto *b = new QPushButton(text, parent);
    b->setObjectName(QString::fromLatin1(styleClass));
    if (icon != static_cast<Icons::Name>(-1)) {
        b->setIcon(Icons::pixmap(icon, QStringLiteral("#FFFFFF"), 18));
        b->setIconSize(QSize(18, 18));
    }
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

void showInlineError(QLabel *l, const QString &text)
{
    l->setText(text);
    l->setVisible(!text.isEmpty());
}

} // namespace Ui
} // namespace drishti
