#pragma once

#include "styles/icons.h"

#include <QAbstractButton>

namespace drishti {

class NavButton : public QAbstractButton {
public:
    NavButton(const QString &text, Icons::Name icon, QWidget *parent);

protected:
    NavButton(const QString &text, QWidget *parent);
    void paintEvent(QPaintEvent *event) override;
};

class ModeCard : public NavButton {
public:
    ModeCard(const QString &title, const QString &caption, Icons::Name icon, bool direct, QWidget *parent);
};

} // namespace drishti
