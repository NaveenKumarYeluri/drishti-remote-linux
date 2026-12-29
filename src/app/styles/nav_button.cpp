#include "nav_button.h"

#include "styles/ui_helpers.h"

#include <QHBoxLayout>
#include <QPainter>
#include <QStyleOption>

namespace drishti {

NavButton::NavButton(const QString &text, QWidget *parent)
    : QAbstractButton(parent)
{
    setAccessibleName(text);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
}

NavButton::NavButton(const QString &text, Icons::Name icon, QWidget *parent)
    : NavButton(text, parent)
{
    setObjectName(QStringLiteral("navButton"));
    setMinimumHeight(42);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(12, 0, 12, 0);
    row->setSpacing(12);
    auto *glyph = new QLabel(this);
    glyph->setAttribute(Qt::WA_TransparentForMouseEvents);
    glyph->setFixedSize(16, 16);
    glyph->setPixmap(Icons::pixmap(icon, QStringLiteral("#74809A"), 16));
    auto *title = Ui::label(text, "navText", this);
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(glyph);
    row->addWidget(title, 1);
}

void NavButton::paintEvent(QPaintEvent *)
{
    QStyleOption option;
    option.initFrom(this);
    option.state |= isChecked() ? QStyle::State_On : QStyle::State_Off;
    if (isDown()) {
        option.state |= QStyle::State_Sunken;
    }
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
}

ModeCard::ModeCard(const QString &title, const QString &caption, Icons::Name icon, bool direct, QWidget *parent)
    : NavButton(title, parent)
{
    setObjectName(QStringLiteral("modeButton"));
    setAccessibleDescription(caption);
    setMinimumHeight(72);
    auto *row = new QHBoxLayout(this);
    row->setSpacing(12);
    row->setContentsMargins(14, 14, 14, 14);
    auto *tile = Ui::iconTile(icon, direct ? QStringLiteral("iconSuccess") : QStringLiteral("iconAccent"), this);
    tile->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(tile, 0, Qt::AlignTop);
    auto *text = new QVBoxLayout;
    text->setSpacing(2);
    auto *heading = Ui::label(title, "h3", this);
    auto *description = Ui::caption(caption, this);
    heading->setWordWrap(true);
    heading->setAttribute(Qt::WA_TransparentForMouseEvents);
    description->setAttribute(Qt::WA_TransparentForMouseEvents);
    text->addWidget(heading);
    text->addWidget(description);
    row->addLayout(text, 1);
}

} // namespace drishti
