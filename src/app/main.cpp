#include <QApplication>
#include <QFile>
#include <QDebug>
#include "main_window.h"
#include "platform/linux_paths.h"
#include "platform/linux_session.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRemote"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));

    drishti::LinuxPaths::ensureDirectories();

    // Load QSS theme
    QFile styleFile(QStringLiteral(":/styles/theme.qss"));
    if (!styleFile.open(QFile::ReadOnly)) {
        // Try local file fallback for dev builds
        styleFile.setFileName(QStringLiteral("src/app/styles/theme.qss"));
    }
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
    }

    drishti::MainWindow mainWindow;
    mainWindow.show();

    return app.exec();
}
