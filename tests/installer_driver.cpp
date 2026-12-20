#include "installer/BinaryPackager.hpp"
#include "installer/IniTemplate.hpp"
#include "installer/ProjectInspector.hpp"

#include <QCoreApplication>
#include <QTextStream>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 4) {
        return 2;
    }
    installer::SettingsModel settings;
    settings.projectPath = args[2];
    settings.appName = QStringLiteral("Regression fixture");
    settings.executableName = args[3];
    settings.appId = QStringLiteral("REVIEW0001");
    settings.copyCliOnly = args[1] == QStringLiteral("install-cli");
    installer::BinaryPackager packager;
    QString error;
    bool ok = false;
    if (args[1] == QStringLiteral("uninstall")) {
        ok = packager.uninstall(settings, &error);
    } else {
        const auto inspection = installer::ProjectInspector().inspect(settings.projectPath);
        const auto ini = installer::IniTemplate().generate(settings, inspection);
        ok = packager.install(settings, ini, nullptr, &error, false, true);
    }
    if (!ok) {
        QTextStream(stderr) << error << Qt::endl;
    }
    return ok ? 0 : 1;
}
