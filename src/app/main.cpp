#include "main_window.h"
#include "platform/linux_paths.h"
#include "styles/icons.h"

#include <QApplication>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRemote"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));
    app.setWindowIcon(drishti::Icons::appIcon());

    drishti::LinuxPaths::ensureDirectories();

    drishti::MainWindow mainWindow;
    mainWindow.show();

    return app.exec();
}
