#pragma once

#include "core/platform/abstractions.h"
#include <QObject>

namespace drishti {

class LinuxClipboard : public QObject, public IClipboardAccess {
    Q_OBJECT
public:
    explicit LinuxClipboard(QObject *parent = nullptr);
    ~LinuxClipboard() override = default;

    QString text() override;
    bool setText(const QString &value) override;
    QByteArray imagePng() override;
    bool setImagePng(const QByteArray &png) override;
    QStringList files() override;
    bool setFiles(const QStringList &paths) override;

signals:
    void clipboardTextChanged(const QString &text);
    void clipboardImageChanged(const QByteArray &pngData);

private slots:
    void onClipboardChanged();

private:
    QString m_lastText;
};

} // namespace drishti
