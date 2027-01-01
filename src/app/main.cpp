#include "main_window.h"
#include "app/services/app_log.h"
#include "app/services/update_stager.h"
#include "platform/linux_paths.h"
#include "platform/linux_platform.h"
#include "styles/icons.h"

#include <QApplication>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("DrishtiRemote"));
    app.setApplicationVersion(QStringLiteral(DRISHTI_VERSION));
    app.setDesktopFileName(QStringLiteral("drishti-remote"));
    app.setWindowIcon(drishti::Icons::appIcon());

    drishti::LinuxPaths::ensureDirectories();
    drishti::UpdateStager::pruneStagedUpdates(drishti::LinuxPaths::updatesDir());
    drishti::AppLog::initialize(drishti::LinuxPaths::logsDir(), app.applicationVersion());
    drishti::AppLog::info(QStringLiteral("app"),
                          QStringLiteral("Drishti Remote %1 starting").arg(app.applicationVersion()));
    drishti::AppLog::info(QStringLiteral("platform"),
                          QStringLiteral("Platform diagnostics: %1")
                              .arg(drishti::LinuxPlatform::diagnostics().replace(QLatin1Char('\n'), QStringLiteral(" | "))));

    int result = 0;
    {
        drishti::MainWindow mainWindow;
        mainWindow.show();
        result = app.exec();
    }
    drishti::AppLog::info(QStringLiteral("app"), QStringLiteral("Drishti Remote exiting (code %1)").arg(result));
    drishti::AppLog::shutdown();
    return result;
}
