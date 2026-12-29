#pragma once

#include <QLabel>

namespace drishti {

/// Small rounded status pill matching the Windows edition's `Border.chip`. Painted directly so
/// the background follows the pill's rounded shape (QLabel's stylesheet background is square).
class Chip : public QLabel {
    Q_OBJECT
public:
    explicit Chip(const QString &text, QWidget *parent = nullptr);

    void setTone(const QString &tone);
    QString tone() const { return m_tone; }

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_tone = QStringLiteral("chip");
};

} // namespace drishti
