#include "gui/GuiRunner.hpp"
#include "gui/MainWindow.hpp"
#include "AppPaths.hpp"

#include <QApplication>
#include <QStringList>

int runGuiApplication(int argc, char** argv,
                      const std::vector<std::string>& forwardedArgs,
                      const std::filesystem::path& configPath,
                      const std::filesystem::path& guiStatePath,
                      const std::string& appDisplayName,
                      bool autoSuppressAfterSuccess)
{
    // Application arguments belong to the Python process, not Qt.
    int qtArgc = 1;
    char* qtArgv[] = {argv[0], nullptr};
    QApplication app(qtArgc, qtArgv);

    QStringList args{QStringLiteral("--gui-worker"), QStringLiteral("--no-gui"),
                     QStringLiteral("--config"), QString::fromStdString(AppPaths::toUtf8(configPath)),
                     QStringLiteral("--")};
    for (const auto& entry : forwardedArgs) {
        args << QString::fromStdString(entry);
    }

    MainWindow window(args,
                      QString::fromStdString(AppPaths::toUtf8(guiStatePath)),
                      QString::fromStdString(AppPaths::toUtf8(configPath.parent_path() / ".pyappexec_gui.log")),
                      QString::fromStdString(appDisplayName),
                      autoSuppressAfterSuccess);
    window.show();
    app.exec();
    return window.result();
}
