#include "xdg_autostart.h"
#include "linux_paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace drishti {

namespace {

QString desktopExecQuote(const QString &path)
{
    bool needsQuotes = false;
    for (const QChar ch : path) {
        if (ch.isSpace() || ch == QLatin1Char('"') || ch == QLatin1Char('\'')
            || ch == QLatin1Char('\\') || ch == QLatin1Char('$') || ch == QLatin1Char('`')
            || ch == QLatin1Char('>') || ch == QLatin1Char('<') || ch == QLatin1Char('~')
            || ch == QLatin1Char('|') || ch == QLatin1Char('&') || ch == QLatin1Char(';')
            || ch == QLatin1Char('*') || ch == QLatin1Char('?') || ch == QLatin1Char('#')
            || ch == QLatin1Char('(') || ch == QLatin1Char(')')) {
            needsQuotes = true;
            break;
        }
    }
    QString escaped;
    escaped.reserve(path.size() + 4);
    if (needsQuotes) {
        escaped += QLatin1Char('"');
    }
    for (const QChar ch : path) {
        if (ch == QLatin1Char('%')) {
            // Percent is the desktop-entry field-code prefix, so literal percent signs are doubled.
            escaped += QStringLiteral("%%");
            continue;
        }
        if (needsQuotes
            && (ch == QLatin1Char('"') || ch == QLatin1Char('\\') || ch == QLatin1Char('$')
                || ch == QLatin1Char('`'))) {
            escaped += QLatin1Char('\\');
        }
        escaped += ch;
    }
    if (needsQuotes) {
        escaped += QLatin1Char('"');
    }
    return escaped;
}

} // namespace

bool XdgAutostart::isEnabled()
{
    return QFileInfo::exists(LinuxPaths::autostartFilePath());
}

bool XdgAutostart::setEnabled(bool enabled, const QString &executablePath)
{
    const QString path = LinuxPaths::autostartFilePath();
    if (!enabled) {
        if (QFileInfo::exists(path)) {
            return QFile::remove(path);
        }
        return true;
    }

    QString executable = executablePath.trimmed();
    if (executable.isEmpty()) {
        executable = QCoreApplication::applicationFilePath();
    }
    if (executable.isEmpty() || !QFileInfo(executable).isAbsolute()) {
        return false;
    }
    for (const QChar ch : executable) {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f) {
            return false;
        }
    }

    const QString directory = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(directory)) {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    const QByteArray contents =
        QByteArrayLiteral("[Desktop Entry]\n"
                          "Type=Application\n"
                          "Name=Drishti Remote\n"
                          "Comment=Secure Remote Desktop and Support\n"
                          "Exec=")
        + desktopExecQuote(executable).toUtf8()
        + QByteArrayLiteral("\n"
                            "Icon=drishti\n"
                            "Terminal=false\n"
                            "Categories=Network;RemoteAccess;\n"
                            "X-GNOME-Autostart-enabled=true\n");
    if (file.write(contents) != contents.size()) {
        file.cancelWriting();
        return false;
    }
    return file.commit();
}

} // namespace drishti
