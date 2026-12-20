#include "installer/ProjectInspector.hpp"

#include <QDir>
#include <QFileInfo>
#include <QObject>

namespace installer {
namespace {

QString findEntry(const QDir& directory, const QString& filename, const QDir& root)
{
    if (QFileInfo(directory.filePath(filename)).isFile()) {
        return root.relativeFilePath(directory.filePath(filename));
    }
    const auto children = directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                                                  QDir::Name);
    for (const auto& child : children) {
        const QString name = child.fileName();
        if (name.startsWith(QLatin1Char('.')) || name == QStringLiteral("build") ||
            name == QStringLiteral("dist") || name == QStringLiteral("__pycache__") ||
            name.endsWith(QStringLiteral(".app")) ||
            QFileInfo::exists(QDir(child.absoluteFilePath()).filePath(QStringLiteral("pyvenv.cfg")))) {
            continue;
        }
        const auto match = findEntry(QDir(child.absoluteFilePath()), filename, root);
        if (!match.isEmpty()) {
            return match;
        }
    }
    return {};
}

} // namespace

InspectionResult ProjectInspector::inspect(const QString& projectRoot) const
{
    InspectionResult result;
    if (projectRoot.trimmed().isEmpty() || !QFileInfo(projectRoot).isDir()) {
        result.notes << QObject::tr("Select an existing project directory.");
        return result;
    }
    const QDir dir(projectRoot);
    result.success = true;
    result.suggestedAppName = dir.dirName();
    QString packageName = result.suggestedAppName;
    packageName.replace('-', '_');

    QStringList candidates{
        QStringLiteral("src/%1/__main__.py").arg(packageName),
        QStringLiteral("%1/__main__.py").arg(packageName),
        QStringLiteral("src/%1/main.py").arg(packageName),
        QStringLiteral("%1/main.py").arg(packageName),
        QStringLiteral("__main__.py"),
        QStringLiteral("main.py")
    };
    for (const auto& candidate : candidates) {
        if (QFileInfo(dir.filePath(candidate)).isFile()) {
            result.suggestedExecPath = candidate;
            break;
        }
    }
    if (result.suggestedExecPath.isEmpty()) {
        result.suggestedExecPath = findEntry(dir, QStringLiteral("__main__.py"), dir);
    }
    if (result.suggestedExecPath.isEmpty()) {
        result.suggestedExecPath = findEntry(dir, QStringLiteral("main.py"), dir);
    }
    if (result.suggestedExecPath.isEmpty()) {
        result.notes << QObject::tr("Could not automatically locate an entry point. Specify the Python script.");
    }
    if (QFileInfo(dir.filePath(QStringLiteral("requirements.txt"))).isFile()) {
        result.suggestedRequirementsPath = QStringLiteral("requirements.txt");
    } else {
        result.notes << QObject::tr("requirements.txt not found; dependency installation will be skipped.");
    }
    return result;
}

} // namespace installer
