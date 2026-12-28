#include <QApplication>
#include <QMessageBox>
#include <QDebug>
#include "platform/linux_paths.h"
#include "platform/linux_session.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRemote"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));

    drishti::LinuxPaths::ensureDirectories();
    qDebug() << "Drishti Remote Linux starting..."
             << "Session type:" << drishti::LinuxSession::typeName(drishti::LinuxSession::detect())
             << "Config dir:" << drishti::LinuxPaths::configDir();

    // In Phase 4, MainWindow will be initialized here.
    return 0;
}
