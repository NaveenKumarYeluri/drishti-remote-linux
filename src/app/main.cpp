#include <QApplication>
#include <QFile>
#include "main_window.h"
#include "platform/linux_paths.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRemote"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));

    drishti::LinuxPaths::ensureDirectories();

    QFile styleFile(QStringLiteral(":/styles/theme.qss"));
    if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
    }

    drishti::MainWindow mainWindow;
    mainWindow.show();

    return app.exec();
}
