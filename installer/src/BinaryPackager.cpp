#include "installer/BinaryPackager.hpp"
#include "AppMetadata.hpp"
#include "AppPaths.hpp"
#include "SpecConfig.hpp"

#include <array>
#include <algorithm>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLibraryInfo>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <stdexcept>

namespace installer {
namespace {
namespace fs = std::filesystem;

const QString kManifest = QStringLiteral(".pyappexec-install.json");
const QString kIni = QStringLiteral("pyappexec.ini");
#if defined(Q_OS_MAC)
const QString kReset = QStringLiteral("reset_pyappexec.command");
#else
const QString kReset = QStringLiteral("reset_pyappexec.sh");
#endif

fs::path pathOf(const QString& value)
{
    return AppPaths::fromUtf8(value.toStdString());
}

QString textOf(const fs::path& value)
{
    return QString::fromStdString(AppPaths::toUtf8(value));
}

[[noreturn]] void fail(const QString& message)
{
    throw std::runtime_error(message.toStdString());
}

bool artifactExists(const fs::path& path)
{
    return fs::exists(path) || AppPaths::isLink(path);
}

void writeFile(const QString& path, const QByteArray& contents)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        fail(QObject::tr("Unable to create directory for %1").arg(path));
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write(contents) != contents.size() || !file.flush()) {
        fail(QObject::tr("Unable to write %1").arg(path));
    }
}

QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        fail(QObject::tr("Unable to read %1").arg(path));
    }
    const QByteArray bytes = file.readAll();
    if (file.error() != QFile::NoError) {
        fail(QObject::tr("Unable to read %1").arg(path));
    }
    return bytes;
}

void copyFile(const QString& source, const QString& destination)
{
    if (!QDir().mkpath(QFileInfo(destination).absolutePath()) ||
        !QFile::copy(source, destination)) {
        fail(QObject::tr("Unable to copy %1 to %2").arg(source, destination));
    }
}

// Installer-managed names always remain within the canonical project root.
// Reject links in every existing destination component, including junctions.
fs::path checkedTarget(const fs::path& root, const QString& relative)
{
    const auto path = pathOf(relative);
    if (relative.isEmpty() || path.is_absolute() || path.has_root_name() ||
        relative.contains(QLatin1Char('\\')) || relative.contains(QLatin1Char(':'))) {
        fail(QObject::tr("Invalid installation path: %1").arg(relative));
    }
    fs::path target = root;
    for (const auto& component : path) {
        if (!AppPaths::safeFilename(AppPaths::toUtf8(component))) {
            fail(QObject::tr("Invalid installation path: %1").arg(relative));
        }
        target /= component;
        if (AppPaths::isLink(target)) {
            fail(QObject::tr("Refusing to replace a linked path: %1").arg(textOf(target)));
        }
    }
    return target;
}

QString launcherSourcePath(bool preferCli)
{
    const QDir appDir(QCoreApplication::applicationDirPath());
#ifdef Q_OS_WIN
    const QString name = preferCli ? QStringLiteral("pyappexec_cli.exe") : QStringLiteral("pyappexec.exe");
#else
    const QString name = preferCli ? QStringLiteral("pyappexec_cli") : QStringLiteral("pyappexec");
#endif
    const QString candidate = appDir.filePath(name);
    if (QFileInfo(candidate).isFile()) {
        return candidate;
    }
#ifdef Q_OS_MAC
    const QString templateName = preferCli ? QStringLiteral("PyAppExecCliLauncher.app")
                                          : QStringLiteral("PyAppExecLauncher.app");
    const QString bundled = appDir.filePath(
        QStringLiteral("../Resources/%1/Contents/MacOS/%2").arg(templateName, name));
    if (QFileInfo(bundled).isFile()) {
        return QFileInfo(bundled).canonicalFilePath();
    }
#endif
    return {};
}

QByteArray fileDigest(const fs::path& path)
{
    QFile file(textOf(path));
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        fail(QObject::tr("Unable to verify %1").arg(textOf(path)));
    }
    return hash.result().toHex();
}

QString artifactDigest(const fs::path& path)
{
    if (fs::is_regular_file(path)) {
        return QString::fromLatin1(fileDigest(path));
    }
    if (!fs::is_directory(path) || AppPaths::isLink(path)) {
        fail(QObject::tr("Invalid installation artifact: %1").arg(textOf(path)));
    }
    std::vector<fs::path> entries;
    for (const auto& entry : fs::recursive_directory_iterator(path)) {
        entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const auto& entry : entries) {
        hash.addData(textOf(entry.lexically_relative(path)).toUtf8());
        hash.addData(QByteArray(1, '\0'));
        if (AppPaths::isLink(entry)) {
            hash.addData(QByteArray("link\0", 5));
            hash.addData(textOf(fs::read_symlink(entry)).toUtf8());
        } else if (fs::is_regular_file(entry)) {
            hash.addData(QByteArray("file\0", 5));
            hash.addData(fileDigest(entry));
        } else if (fs::is_directory(entry)) {
            hash.addData(QByteArray("dir\0", 4));
        } else {
            fail(QObject::tr("Unsupported installation artifact: %1").arg(textOf(entry)));
        }
        hash.addData(QByteArray(1, '\0'));
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool legacyLauncher(const fs::path& path)
{
    if (AppPaths::isLink(path) || !fs::is_regular_file(path)) {
        return false;
    }
    QFile file(textOf(path));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray magic = file.peek(4);
    if (!magic.startsWith("MZ") && magic != QByteArray("\x7f" "ELF", 4) &&
        magic.toHex() != "feedface" && magic.toHex() != "feedfacf" &&
        magic.toHex() != "cefaedfe" && magic.toHex() != "cffaedfe" &&
        magic.toHex() != "cafebabe" && magic.toHex() != "cafebabf" &&
        magic.toHex() != "bebafeca" && magic.toHex() != "bfbafeca") {
        return false;
    }
    const QByteArray project(AppMetadata::kGithub.data(), static_cast<qsizetype>(AppMetadata::kGithub.size()));
    const QByteArray help("PyAppExec - Cross-platform Python bootstrapper");
    bool hasProject = false;
    bool hasHelp = false;
    QByteArray tail;
    while (!file.atEnd()) {
        const QByteArray bytes = file.read(65536);
        if (bytes.isEmpty()) {
            break;
        }
        const QByteArray chunk = tail + bytes;
        hasProject = hasProject || chunk.contains(project);
        hasHelp = hasHelp || chunk.contains(help);
        if (hasProject && hasHelp) {
            return true;
        }
        tail = chunk.right(128);
    }
    return false;
}

bool legacyReset(const fs::path& path)
{
    if (!fs::is_regular_file(path) || fs::file_size(path) > 65536 || AppPaths::isLink(path)) {
        return false;
    }
    const auto content = readFile(textOf(path));
    return content.contains("pyappexec.ini") &&
           (content.contains("Removing virtual environment at") || content.contains("--reset-venv"));
}

struct Manifest {
    QString launcher;
    QMap<QString, QString> files;
};

bool launcherArtifact(const fs::path& target)
{
    if (legacyLauncher(target)) {
        return true;
    }
#ifdef Q_OS_MAC
    if (!AppPaths::isLink(target) && fs::is_directory(target / "Contents" / "MacOS")) {
        for (const auto& entry : fs::directory_iterator(target / "Contents" / "MacOS")) {
            if (legacyLauncher(entry.path())) {
                return true;
            }
        }
    }
#endif
    return false;
}

Manifest loadManifest(const fs::path& root)
{
    Manifest manifest;
    const auto path = checkedTarget(root, kManifest);
    if (!artifactExists(path)) {
        return manifest;
    }
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(readFile(textOf(path)), &error);
    const auto object = doc.object();
    if (error.error != QJsonParseError::NoError || object.value("version").toInt() != 1 ||
        !object.value("files").isObject()) {
        fail(QObject::tr("Invalid PyAppExec installation manifest."));
    }
    manifest.launcher = object.value("launcher").toString();
    if (manifest.launcher.contains(QLatin1Char('/')) ||
        (!manifest.launcher.isEmpty() && !AppPaths::safeFilename(manifest.launcher.toStdString()))) {
        fail(QObject::tr("Invalid installed launcher name."));
    }
    const auto files = object.value("files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto target = checkedTarget(root, it.key());
        if (!it.value().isString() || it.value().toString().size() != 64 || it.key() == kManifest) {
            fail(QObject::tr("Invalid PyAppExec installation manifest entry."));
        }
        const bool metadata = it.key() == kIni || it.key() == kReset;
#ifdef Q_OS_WIN
        const bool library = it.key().endsWith(QStringLiteral(".dll"), Qt::CaseInsensitive) &&
            (!it.key().contains(QLatin1Char('/')) || it.key().startsWith(QStringLiteral("platforms/")));
#else
        const bool library = false;
#endif
        const bool launcher = it.key() == manifest.launcher ||
            (!it.key().contains(QLatin1Char('/')) && it.key().endsWith(QStringLiteral(".app")));
        if (!metadata && !library && !launcher) {
            fail(QObject::tr("Installation manifest contains an unexpected artifact: %1").arg(it.key()));
        }
        if (launcher && artifactExists(target) && artifactDigest(target) == it.value().toString() &&
            !launcherArtifact(target)) {
            fail(QObject::tr("Installation manifest refers to an unrecognized launcher."));
        }
        manifest.files.insert(it.key(), it.value().toString());
    }
    if (!manifest.launcher.isEmpty()) {
        checkedTarget(root, manifest.launcher);
    }
    return manifest;
}

QByteArray serializeManifest(const Manifest& manifest)
{
    QJsonObject files;
    for (auto it = manifest.files.begin(); it != manifest.files.end(); ++it) {
        files.insert(it.key(), it.value());
    }
    return QJsonDocument(QJsonObject{
        {QStringLiteral("version"), 1},
        {QStringLiteral("launcher"), manifest.launcher},
        {QStringLiteral("files"), files}
    }).toJson();
}

struct Change {
    QString relative;
    bool install;
};

const QString kJournal = QStringLiteral(".transaction.json");

void saveJournal(const fs::path& stage, const QJsonObject& journal)
{
    QSaveFile file(textOf(stage) + QLatin1Char('/') + kJournal);
    const auto data = QJsonDocument(journal).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        fail(QObject::tr("Unable to save installation recovery information."));
    }
}

// The project lock is held by the caller. An interruption before the final
// commit marker leaves all replaced files in the staging directory.
void recoverTransactions(const fs::path& root)
{
    const QDir project(textOf(root));
    const auto stages = project.entryInfoList(
        {QStringLiteral(".pyappexec-stage-*"), QStringLiteral(".pyappexec-uninstall-*")},
        QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto& info : stages) {
        const auto stage = pathOf(info.absoluteFilePath());
        const auto journalPath = stage / pathOf(kJournal);
        if (!fs::is_regular_file(journalPath) || AppPaths::isLink(journalPath)) {
            continue;
        }
        const auto journal = QJsonDocument::fromJson(readFile(textOf(journalPath))).object();
        if (journal.value("root").toString() != textOf(root) || !journal.value("changes").isArray()) {
            fail(QObject::tr("Invalid recovery information in %1").arg(info.absoluteFilePath()));
        }
        if (!journal.value("committed").toBool()) {
            const auto changes = journal.value("changes").toArray();
            for (qsizetype index = changes.size(); index > 0; --index) {
                const auto change = changes.at(index - 1).toObject();
                const QString relative = change.value("path").toString();
                const auto target = checkedTarget(root, relative);
                const auto backup = stage / ".backups" / std::to_string(index - 1);
                const auto source = stage / pathOf(relative);
                if (AppPaths::isLink(backup)) {
                    fail(QObject::tr("Invalid installation backup."));
                }
                const bool installed = change.value("install").toBool() && !artifactExists(source);
                if (artifactExists(backup) || (installed && !change.value("original").toBool())) {
                    const bool metadata = relative == kManifest || relative == kIni || relative == kReset;
#ifdef Q_OS_WIN
                    const bool library = relative.endsWith(QStringLiteral(".dll"), Qt::CaseInsensitive) &&
                        (!relative.contains(QLatin1Char('/')) || relative.startsWith(QStringLiteral("platforms/")));
#else
                    const bool library = false;
#endif
                    if (!metadata && !library && !launcherArtifact(backup) &&
                        !launcherArtifact(target) && !launcherArtifact(source)) {
                        fail(QObject::tr("Unrecognized artifact in the installation recovery information."));
                    }
                    if (artifactExists(target)) {
                        const QString expected = change.value("digest").toString();
                        if (!installed || expected.isEmpty() || artifactDigest(target) != expected) {
                            fail(QObject::tr("An interrupted installation has modified files. Originals are in %1.")
                                 .arg(textOf(stage / ".backups")));
                        }
                        AppPaths::removeTree(target);
                    }
                    if (artifactExists(backup)) {
                        fs::rename(backup, target);
                    }
                }
            }
        }
        AppPaths::removeTree(stage);
    }
}

void commitChanges(const fs::path& root, QTemporaryDir& temporary, const std::vector<Change>& changes)
{
    const fs::path stage = pathOf(temporary.path());
    const fs::path backups = stage / ".backups";
    fs::create_directory(backups);
    QJsonArray recorded;
    for (const auto& change : changes) {
        const auto target = checkedTarget(root, change.relative);
        recorded.append(QJsonObject{
            {QStringLiteral("path"), change.relative},
            {QStringLiteral("original"), artifactExists(target)},
            {QStringLiteral("install"), change.install},
            {QStringLiteral("digest"), change.install ?
                artifactDigest(stage / pathOf(change.relative)) : QString{}}
        });
    }
    QJsonObject journal{{QStringLiteral("root"), textOf(root)},
                        {QStringLiteral("changes"), recorded},
                        {QStringLiteral("committed"), false}};
    saveJournal(stage, journal);
    struct Applied {
        fs::path target;
        fs::path backup;
        bool installed{false};
    };
    std::vector<Applied> applied;
    applied.reserve(changes.size());
    try {
        for (const auto& change : changes) {
            auto target = checkedTarget(root, change.relative);
            auto source = stage / pathOf(change.relative);
            Applied entry{target, {}, false};
            if (artifactExists(target)) {
                entry.backup = backups / std::to_string(applied.size());
                fs::rename(target, entry.backup);
            }
            applied.push_back(std::move(entry));
            if (change.install) {
                fs::create_directories(target.parent_path());
                fs::rename(source, target);
                applied.back().installed = true;
            }
        }
        journal.insert(QStringLiteral("committed"), true);
        saveJournal(stage, journal);
    } catch (...) {
        bool restored = true;
        for (auto it = applied.rbegin(); it != applied.rend(); ++it) {
            try {
                if (it->installed) {
                    AppPaths::removeTree(it->target);
                }
                if (!it->backup.empty()) {
                    fs::rename(it->backup, it->target);
                }
            } catch (const std::exception&) {
                restored = false;
            }
        }
        if (!restored) {
            temporary.setAutoRemove(false);
            fail(QObject::tr("Installation rollback could not finish. Original files are preserved in %1.")
                 .arg(textOf(backups)));
        }
        throw;
    }
}

QString shellQuote(QString value)
{
    value.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QStringLiteral("'") + value + QStringLiteral("'");
}

#ifndef Q_OS_WIN
void writeResetScript(const QString& path, const QString& launcher)
{
    const QString body = QStringLiteral(
        "#!/bin/sh\n"
        "set -eu\n"
        "SCRIPT_DIR=\"$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\"\n"
        "exec \"$SCRIPT_DIR/\"%1 --no-gui --reset-venv --config \"$SCRIPT_DIR/pyappexec.ini\"\n")
        .arg(shellQuote(launcher));
    writeFile(path, body.toUtf8());
    if (!QFile::setPermissions(path, QFile::permissions(path) |
                              QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther)) {
        fail(QObject::tr("Unable to make the reset helper executable."));
    }
}
#endif
#ifdef Q_OS_MAC
QString sanitizeIdentifierFragment(const QString& value)
{
    QString fragment;
    fragment.reserve(value.size());
    for (QChar ch : value) {
        if (ch.isLetterOrNumber()) {
            fragment.append(ch.toLower());
        }
    }
    if (fragment.isEmpty()) {
        fragment = QStringLiteral("pyappexecapp");
    } else if (!fragment.at(0).isLetter()) {
        fragment.prepend(QStringLiteral("a"));
    }
    return fragment;
}

bool writeInfoPlist(const QString& contentsPath,
                    const SettingsModel& settings,
                    const QString& executableName,
                    const QString& iconFileName,
                    QString* errorMessage)
{
    QString displayName = settings.appName.trimmed();
    if (displayName.isEmpty()) {
        displayName = settings.executableName.trimmed();
    }
    if (displayName.isEmpty()) {
        displayName = QStringLiteral("PyAppExec");
    }

    const QString identifier = QStringLiteral("com.pyappexec.%1")
        .arg(sanitizeIdentifierFragment(displayName));
    const QString version = QString::fromUtf8(AppMetadata::kVersion.data());
    QString iconBlock;
    if (!iconFileName.isEmpty()) {
        iconBlock = QStringLiteral(
            "  <key>CFBundleIconFile</key>\n"
            "  <string>%1</string>\n").arg(iconFileName.toHtmlEscaped());
    }

    const QString plist = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "  <key>CFBundleName</key>\n"
        "  <string>%1</string>\n"
        "  <key>CFBundleDisplayName</key>\n"
        "  <string>%1</string>\n"
        "  <key>CFBundleIdentifier</key>\n"
        "  <string>%2</string>\n"
        "  <key>CFBundleExecutable</key>\n"
        "  <string>%3</string>\n"
        "  <key>CFBundlePackageType</key>\n"
        "  <string>APPL</string>\n"
        "  <key>CFBundleVersion</key>\n"
        "  <string>%4</string>\n"
        "  <key>CFBundleShortVersionString</key>\n"
        "  <string>%4</string>\n"
        "  <key>LSMinimumSystemVersion</key>\n"
        "  <string>11.0</string>\n"
        "  <key>NSHighResolutionCapable</key>\n"
        "  <true/>\n"
        "%5"
        "</dict>\n"
        "</plist>\n")
        .arg(displayName.toHtmlEscaped(), identifier.toHtmlEscaped(), executableName.toHtmlEscaped(), version, iconBlock);

    QFile plistFile(contentsPath + QStringLiteral("/Info.plist"));
    if (!plistFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to write Info.plist inside bundle.");
        }
        return false;
    }
    plistFile.write(plist.toUtf8());
    plistFile.close();

    QFile pkgInfo(contentsPath + QStringLiteral("/PkgInfo"));
    if (pkgInfo.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        pkgInfo.write("APPL????");
        pkgInfo.close();
    }

    return true;
}

QString iconutilExecutable()
{
    const QString path = QStandardPaths::findExecutable(QStringLiteral("iconutil"));
    return path;
}

bool generateIcnsFromImage(const QString& sourceImage,
                           const QString& destinationIcns,
                           QString* errorMessage)
{
    QImage image(sourceImage);
    if (image.isNull()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Unable to load icon image: %1").arg(sourceImage);
        }
        return false;
    }

    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Failed to create a temporary directory for icon conversion.");
        }
        return false;
    }

    const QString iconsetPath = tempDir.path() + QStringLiteral("/icon.iconset");
    QDir().mkpath(iconsetPath);

    struct IconSpec {
        QString name;
        int size;
    };
    const std::array<IconSpec, 10> specs{{
        {QStringLiteral("icon_16x16.png"), 16},
        {QStringLiteral("icon_16x16@2x.png"), 32},
        {QStringLiteral("icon_32x32.png"), 32},
        {QStringLiteral("icon_32x32@2x.png"), 64},
        {QStringLiteral("icon_128x128.png"), 128},
        {QStringLiteral("icon_128x128@2x.png"), 256},
        {QStringLiteral("icon_256x256.png"), 256},
        {QStringLiteral("icon_256x256@2x.png"), 512},
        {QStringLiteral("icon_512x512.png"), 512},
        {QStringLiteral("icon_512x512@2x.png"), 1024},
    }};

    for (const auto& spec : specs) {
        QImage scaled = image.scaled(spec.size, spec.size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (!scaled.save(iconsetPath + QLatin1Char('/') + spec.name, "PNG")) {
            if (errorMessage) {
                *errorMessage = QObject::tr("Failed to write %1 inside temporary iconset.").arg(spec.name);
            }
            return false;
        }
    }

    const QString iconutilPath = iconutilExecutable();
    if (iconutilPath.isEmpty()) {
        if (errorMessage) {
            *errorMessage = QObject::tr("Could not locate 'iconutil'. Install Xcode command-line tools to enable icon conversion.");
        }
        return false;
    }

    QProcess iconutil;
    iconutil.start(iconutilPath, {
        QStringLiteral("-c"),
        QStringLiteral("icns"),
        QStringLiteral("-o"),
        destinationIcns,
        iconsetPath
    });
    if (!iconutil.waitForFinished() || iconutil.exitStatus() != QProcess::NormalExit || iconutil.exitCode() != 0) {
        if (errorMessage) {
            QString stderrOut = QString::fromUtf8(iconutil.readAllStandardError());
            if (stderrOut.isEmpty()) {
                stderrOut = QString::fromUtf8(iconutil.readAllStandardOutput());
            }
            if (stderrOut.isEmpty()) {
                stderrOut = QObject::tr("Unknown error.");
            }
            *errorMessage = QObject::tr("iconutil failed: %1").arg(stderrOut.trimmed());
        }
        return false;
    }

    return true;
}

bool maybeAttachIcon(const SettingsModel& settings,
                     const QString& resourcesPath,
                     QString* outIconFileName,
                     QString* errorMessage)
{
    const QString iconSource = settings.iconPath.trimmed();

    QString iconTargetName = settings.executableFileName().trimmed();
    if (iconTargetName.isEmpty()) {
        iconTargetName = QStringLiteral("PyAppExec");
    }
    iconTargetName += QStringLiteral(".icns");
    const QString destination = resourcesPath + QLatin1Char('/') + iconTargetName;

    if (QFile::exists(destination)) {
        QFile::remove(destination);
    }

    if (iconSource.isEmpty()) {
        const QString resourceIcon = QStringLiteral(":/net/quicknode/pyappexec/icons/PyAppExec.icns");
        if (!QFile::exists(resourceIcon)) {
            if (errorMessage) {
                *errorMessage = QObject::tr("Built-in icon resource is missing.");
            }
            return false;
        }
        if (!QFile::copy(resourceIcon, destination)) {
            if (errorMessage) {
                *errorMessage = QObject::tr("Failed to copy the default PyAppExec icon into the bundle.");
            }
            return false;
        }
    } else {
        QFileInfo info(iconSource);
        if (!info.exists() || !info.isFile()) {
            if (errorMessage) {
                *errorMessage = QObject::tr("Icon file %1 does not exist.").arg(iconSource);
            }
            return false;
        }

        if (info.suffix().compare(QStringLiteral("icns"), Qt::CaseInsensitive) == 0) {
            if (!QFile::copy(iconSource, destination)) {
                if (errorMessage) {
                    *errorMessage = QObject::tr("Failed to copy icon into bundle.");
                }
                return false;
            }
        } else {
            if (!generateIcnsFromImage(iconSource, destination, errorMessage)) {
                return false;
            }
        }
    }

    if (outIconFileName) {
        *outIconFileName = iconTargetName;
    }
    return true;
}

QString rewriteBundledIni(const QString& original, const QDir& project)
{
    const SpecConfig config(pathOf(project.filePath(kIni)));
    const auto state = AppPaths::stateFromConfig(config);
    const auto root = pathOf(project.absolutePath());
    const std::string section = "MacOS:main";
    const auto entry = AppPaths::resolve(config.get_value(section, "exec_app_path", true), state.appDir);
    const auto requirements = AppPaths::resolve(config.get_value(section, "requirements_file"), state.appDir);
    if (!AppPaths::contains(root, state.appDir) || !AppPaths::contains(root, entry) ||
        (!requirements.empty() && !AppPaths::contains(root, requirements))) {
        fail(QObject::tr("The bundled entry point and requirements must belong to the selected project."));
    }
    QMap<QString, QString> replacements{
        {QStringLiteral("python_app_dir"), QStringLiteral("../Resources/app/") +
            textOf(AppPaths::normalize(state.appDir).lexically_relative(AppPaths::normalize(root)))},
        {QStringLiteral("exec_app_path"), textOf(fs::relative(entry, state.appDir))},
        {QStringLiteral("requirements_file"), requirements.empty() ? QString{} : textOf(fs::relative(requirements, state.appDir))},
        {QStringLiteral("config_root"), QString{}},
        {QStringLiteral("virtual_env_dir"), QString{}}
    };
    QStringList result;
    bool macSection = false;
    bool found = false;
    auto appendMissing = [&] {
        if (macSection) {
            for (auto it = replacements.begin(); it != replacements.end(); ++it) {
                result << it.key() + QStringLiteral(" = ") + it.value();
            }
            replacements.clear();
        }
    };
    for (const auto& line : original.split(QLatin1Char('\n'))) {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('['))) {
            appendMissing();
            macSection = trimmed.startsWith(QStringLiteral("[MacOS:main]"));
            found = found || macSection;
        }
        const QString key = trimmed.section(QLatin1Char('='), 0, 0).trimmed();
        if (macSection && replacements.contains(key)) {
            result << key + QStringLiteral(" = ") + replacements.take(key);
        } else {
            result << line;
        }
    }
    appendMissing();
    if (!found) {
        fail(QObject::tr("The configuration is missing [MacOS:main]."));
    }
    return result.join(QLatin1Char('\n'));
}

void copyProject(const fs::path& root, const fs::path& destination,
                 const fs::path& current, const Manifest& previous, const QString& launcher)
{
    fs::create_directories(destination);
    for (const auto& entry : fs::directory_iterator(current)) {
        const auto relative = entry.path().lexically_relative(root);
        const QString name = textOf(entry.path().filename());
        if (name.startsWith(QStringLiteral(".pyappexec")) || name == QStringLiteral(".git") ||
            name == QStringLiteral("__pycache__") || name.endsWith(QStringLiteral(".app")) ||
            (entry.is_directory() && fs::exists(entry.path() / "pyvenv.cfg")) ||
            (current == root && (previous.files.contains(textOf(relative)) ||
                                name == kIni || name == kReset || (name == launcher && legacyLauncher(entry.path()))))) {
            continue;
        }
        const auto target = destination / entry.path().filename();
        if (AppPaths::isLink(entry.path())) {
            const auto link = fs::read_symlink(entry.path());
            if (link.is_absolute() || !AppPaths::contains(root, entry.path().parent_path() / link)) {
                fail(QObject::tr("Cannot bundle a link outside the project: %1").arg(textOf(entry.path())));
            }
            fs::copy_symlink(entry.path(), target);
        } else if (entry.is_directory()) {
            copyProject(root, target, entry.path(), previous, launcher);
        } else if (entry.is_regular_file()) {
            fs::copy_file(entry.path(), target);
        }
    }
}

void runDeployment(const QString& program, const QStringList& args, const QString& action)
{
    QProcess process;
    process.start(program, args);
    if (!process.waitForStarted() || !process.waitForFinished(120000) ||
        process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        fail(QObject::tr("%1 failed: %2").arg(action, QString::fromLocal8Bit(process.readAllStandardError())));
    }
}

void stageMacBundle(const SettingsModel& settings, const QString& source, const QString& bundle,
                    const QString& iniContents, const QDir& project, const Manifest& previous,
                    bool selfContained)
{
    const QString contents = bundle + QStringLiteral("/Contents");
    const QString macos = contents + QStringLiteral("/MacOS");
    const QString resources = contents + QStringLiteral("/Resources");
    const QDir sourceDir(QFileInfo(source).absolutePath());
    const QString sourceBundle = QFileInfo(sourceDir.filePath(QStringLiteral("../.."))).canonicalFilePath();
    const QString templateName = settings.copyCliOnly ? QStringLiteral("PyAppExecCliLauncher.app")
                                                     : QStringLiteral("PyAppExecLauncher.app");
    const bool deployedTemplate = QFileInfo(sourceBundle).fileName() == templateName;
    if (deployedTemplate) {
        fs::copy(pathOf(sourceBundle), pathOf(bundle),
                 fs::copy_options::recursive | fs::copy_options::copy_symlinks);
    }
    if (!QDir().mkpath(macos) || !QDir().mkpath(resources)) {
        fail(QObject::tr("Unable to create the macOS bundle."));
    }
    const QString destination = macos + QLatin1Char('/') + settings.executableFileName();
    if (deployedTemplate) {
        const QString templateExecutable = macos + QLatin1Char('/') + QFileInfo(source).fileName();
        if (templateExecutable != destination && !QFile::rename(templateExecutable, destination)) {
            fail(QObject::tr("Unable to rename the deployed launcher."));
        }
    } else {
        copyFile(source, destination);
    }
    QString error;
    QString icon;
    if (!maybeAttachIcon(settings, resources, &icon, &error) ||
        !writeInfoPlist(contents, settings, settings.executableFileName(), icon, &error)) {
        fail(error);
    }
    if (selfContained) {
        const auto root = pathOf(project.absolutePath());
        copyProject(root, pathOf(resources + QStringLiteral("/app")), root, previous,
                    settings.executableFileName());
        writeFile(macos + QLatin1Char('/') + kIni, rewriteBundledIni(iniContents, project).toUtf8());
        writeResetScript(macos + QLatin1Char('/') + kReset, settings.executableFileName());
    }

    if (!deployedTemplate) {
        QString deploy = QStandardPaths::findExecutable(QStringLiteral("macdeployqt"),
            {QLibraryInfo::path(QLibraryInfo::BinariesPath)});
        if (deploy.isEmpty()) {
            deploy = QStandardPaths::findExecutable(QStringLiteral("macdeployqt"));
        }
        if (deploy.isEmpty()) {
            fail(QObject::tr("macdeployqt or a deployed launcher template is required to create a portable bundle."));
        }
        QStringList deployArguments{bundle, QStringLiteral("-always-overwrite"), QStringLiteral("-no-strip")};
        if (settings.copyCliOnly) {
            deployArguments << QStringLiteral("-no-plugins");
        }
        runDeployment(deploy, deployArguments, QObject::tr("macOS dependency deployment"));
    }
    const QString identity = qEnvironmentVariable("CODESIGN_IDENTITY", QStringLiteral("-"));
    if (!identity.isEmpty()) {
        runDeployment(QStringLiteral("/usr/bin/codesign"),
                      {QStringLiteral("--force"), QStringLiteral("--deep"),
                       QStringLiteral("--timestamp=none"), QStringLiteral("--sign"), identity, bundle},
                      QObject::tr("Code signing"));
    }
}
#endif

} // namespace

bool BinaryPackager::install(const SettingsModel& settings, const QString& iniContents,
                             QString* createdIniPath, QString* errorMessage,
                             bool createBundle, bool writeIni) const
{
    try {
        if (!settings.hasSafeExecutableName()) {
            fail(QObject::tr("Choose a launcher filename without path separators or reserved names."));
        }
        const QFileInfo projectInfo(settings.projectPath);
        if (!projectInfo.isDir()) {
            fail(QObject::tr("Select an existing Python project directory."));
        }
        const QDir project(projectInfo.canonicalFilePath());
        const fs::path root = pathOf(project.absolutePath());
        AppPaths::Lock lock(root / ".pyappexec-install.lock");
        recoverTransactions(root);

        const QString source = launcherSourcePath(settings.copyCliOnly);
        if (source.isEmpty()) {
            fail(QObject::tr("Could not locate the requested PyAppExec launcher near the installer."));
        }
        const Manifest previous = loadManifest(root);
        QTemporaryDir stage(project.filePath(QStringLiteral(".pyappexec-stage-XXXXXX")));
        if (!stage.isValid()) {
            fail(QObject::tr("Unable to stage installation in the selected project."));
        }
        const QDir staged(stage.path());
        QStringList artifacts;
        const QString launcher = settings.launcherArtifactName();

        if (writeIni) {
            writeFile(staged.filePath(kIni), iniContents.toUtf8());
            artifacts << kIni;
        }

#ifdef Q_OS_MAC
        stageMacBundle(settings, source, staged.filePath(launcher), iniContents,
                       project, previous, createBundle && settings.bundleProject);
#else
        Q_UNUSED(createBundle);
        copyFile(source, staged.filePath(launcher));
#ifdef Q_OS_UNIX
        if (!QFile::setPermissions(staged.filePath(launcher), QFile::permissions(staged.filePath(launcher)) |
                                   QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther)) {
            fail(QObject::tr("Unable to make the launcher executable."));
        }
#endif
#endif
        artifacts << launcher;

#ifndef Q_OS_WIN
        QString resetLauncher = launcher;
#ifdef Q_OS_MAC
        resetLauncher += QStringLiteral("/Contents/MacOS/") + settings.executableFileName();
#endif
        writeResetScript(staged.filePath(kReset), resetLauncher);
        artifacts << kReset;
#else
        const QDir sourceDir(QFileInfo(source).absolutePath());
        const auto dlls = sourceDir.entryInfoList({QStringLiteral("*.dll")}, QDir::Files | QDir::NoSymLinks);
        for (const auto& dll : dlls) {
            if (settings.copyCliOnly && dll.fileName().startsWith(QStringLiteral("Qt6"), Qt::CaseInsensitive)) {
                continue;
            }
            copyFile(dll.absoluteFilePath(), staged.filePath(dll.fileName()));
            artifacts << dll.fileName();
        }
        if (!settings.copyCliOnly) {
            QDirIterator plugins(sourceDir.filePath(QStringLiteral("platforms")),
                                 QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
            while (plugins.hasNext()) {
                const QString plugin = plugins.next();
                const QString relative = sourceDir.relativeFilePath(plugin);
                copyFile(plugin, staged.filePath(relative));
                artifacts << relative;
            }
        }
#endif

        Manifest next = writeIni ? Manifest{} : previous;
        next.launcher = launcher;
        std::vector<Change> changes;
        for (const auto& relative : artifacts) {
            const auto target = checkedTarget(root, relative);
            const QString digest = artifactDigest(pathOf(staged.filePath(relative)));
            if (artifactExists(target)) {
                const QString current = artifactDigest(target);
                const bool owned = previous.files.value(relative) == current;
                const bool permittedLegacy = (relative == launcher && legacyLauncher(target)) ||
                                             (relative == kReset && legacyReset(target));
                if (relative == kIni || owned || permittedLegacy) {
                    // The UI explicitly approves replacement of a prior INI.
                } else if (relative != launcher && current == digest) {
                    // An identical shared library or plugin can be reused
                    // without taking ownership of the application's file.
                    continue;
                } else {
                    fail(QObject::tr("An unrelated or modified file already exists at %1. Choose another name or location.")
                         .arg(textOf(target)));
                }
            }
            next.files.insert(relative, digest);
            changes.push_back({relative, true});
        }
        if (writeIni) {
            for (auto it = previous.files.begin(); it != previous.files.end(); ++it) {
                if (artifacts.contains(it.key())) {
                    continue;
                }
                const auto target = checkedTarget(root, it.key());
                if (artifactExists(target) && artifactDigest(target) == it.value()) {
                    changes.push_back({it.key(), false});
                }
            }
        }
        writeFile(staged.filePath(kManifest), serializeManifest(next));
        changes.push_back({kManifest, true});
        commitChanges(root, stage, changes);
        if (createdIniPath) {
            *createdIniPath = project.filePath(kIni);
        }
        return true;
    } catch (const std::exception& error) {
        if (errorMessage) {
            *errorMessage = QString::fromUtf8(error.what());
        }
        return false;
    }
}

bool BinaryPackager::uninstall(const SettingsModel& settings, QString* errorMessage) const
{
    try {
        const QFileInfo projectInfo(settings.projectPath);
        if (!projectInfo.exists()) {
            return true;
        }
        if (!projectInfo.isDir() || !settings.hasSafeExecutableName()) {
            fail(QObject::tr("Invalid project or launcher name."));
        }
        const QDir project(projectInfo.canonicalFilePath());
        const fs::path root = pathOf(project.absolutePath());
        AppPaths::Lock lock(root / ".pyappexec-install.lock");
        recoverTransactions(root);

        const auto ini = checkedTarget(root, kIni);
        const Manifest manifest = loadManifest(root);
        std::vector<Change> changes;
        if (!manifest.files.isEmpty()) {
            for (auto it = manifest.files.begin(); it != manifest.files.end(); ++it) {
                const auto target = checkedTarget(root, it.key());
                if (artifactExists(target) && (it.key() == kIni || artifactDigest(target) == it.value())) {
                    changes.push_back({it.key(), false});
                }
            }
            changes.push_back({kManifest, false});
        } else {
            // Older installers did not record file ownership. Remove only
            // recognizable launcher/reset files and the explicit configuration.
            const auto launcher = checkedTarget(root, settings.executableFileName());
            if (legacyLauncher(launcher)) {
                changes.push_back({settings.executableFileName(), false});
            }
            if (legacyReset(checkedTarget(root, kReset))) {
                changes.push_back({kReset, false});
            }
        }
        if (fs::is_regular_file(ini)) {
            const SpecConfig config(ini);
            const auto state = AppPaths::stateFromConfig(config);
            AppPaths::StateLocks stateLocks(state);
            AppPaths::removeManagedState(state);
            if (std::none_of(changes.begin(), changes.end(),
                             [](const Change& change) { return change.relative == kIni; })) {
                changes.push_back({kIni, false});
            }
        }
        QTemporaryDir stage(project.filePath(QStringLiteral(".pyappexec-uninstall-XXXXXX")));
        if (!stage.isValid()) {
            fail(QObject::tr("Unable to stage uninstallation."));
        }
        commitChanges(root, stage, changes);
        return true;
    } catch (const std::exception& error) {
        if (errorMessage) {
            *errorMessage = QString::fromUtf8(error.what());
        }
        return false;
    }
}

} // namespace installer
