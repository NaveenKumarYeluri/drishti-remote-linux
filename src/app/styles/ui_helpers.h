#pragma once

#include "styles/chip.h"
#include "styles/icons.h"

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QString>
#include <QWidget>

namespace drishti {

/// Small helpers that build the recurring building blocks of the Windows edition's layout.
namespace Ui {

QLabel *label(const QString &text, const char *styleClass, QWidget *parent = nullptr);

/// Text labels mirroring the Windows theme's TextBlock classes.
QLabel *h1(const QString &text, QWidget *parent = nullptr);
QLabel *h2(const QString &text, QWidget *parent = nullptr);
QLabel *subtitle(const QString &text, QWidget *parent = nullptr);
QLabel *caption(const QString &text, QWidget *parent = nullptr);
QLabel *fieldLabel(const QString &text, QWidget *parent = nullptr);

/// Rounded card / subtle surface. Returns the frame; the caller sets a layout on it.
QFrame *card(QWidget *parent = nullptr);
QFrame *subtle(QWidget *parent = nullptr);
QFrame *codeBox(QWidget *parent = nullptr);
QFrame *infoBox(const QString &text, QWidget *parent = nullptr);
QFrame *errorBox(const QString &text, QWidget *parent = nullptr);

/// Small pill status chip. tone: "chip", "chipOnline", "chipWarn", "chipError", "chipAccent".
Chip *chip(const QString &text, const QString &tone = QStringLiteral("chip"), QWidget *parent = nullptr);

/// 38px rounded icon tile with a glyph inside. tone: "iconAccent" or "iconSuccess".
QFrame *iconTile(Icons::Name name, const QString &tone, QWidget *parent = nullptr);

/// Buttons. styleClass: "primary", "secondary", "ghost", "danger", "dangerOutline".
QPushButton *button(const QString &text, const char *styleClass, QWidget *parent = nullptr,
                     Icons::Name icon = static_cast<Icons::Name>(-1));

void showInlineError(QLabel *label, const QString &text);

} // namespace Ui
} // namespace drishti
