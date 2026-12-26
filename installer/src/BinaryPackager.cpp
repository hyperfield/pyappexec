#include "PythonProject.hpp"
#include "installer/BinaryPackager.hpp"
#include "AppMetadata.hpp"
#include "AppPaths.hpp"
#include "SpecConfig.hpp"
#include "Utils.hpp"
#include "Sha256.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cwchar>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include "installer/RuntimeDependencies.hpp"
#endif

#ifdef __APPLE__
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLibraryInfo>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#endif

namespace installer {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

const std::string kManifest = ".pyappexec-install.json";
const std::string kIni = "pyappexec.ini";
#ifdef __APPLE__
const std::string kReset = "reset_pyappexec.command";
#else
const std::string kReset = "reset_pyappexec.sh";
#endif
const std::string kJournal = ".transaction.json";

[[noreturn]] void fail(const std::string& message)
{
    throw std::runtime_error(message);
}

bool artifactExists(const fs::path& path)
{
    return fs::exists(path) || AppPaths::isLink(path);
}

void writeFile(const fs::path& path, const std::string& contents)
{
    fs::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();
    if (!file) {
        fail("Unable to write " + AppPaths::toUtf8(path));
    }
}

std::string readFile(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        fail("Unable to read " + AppPaths::toUtf8(path));
    }
    std::array<char, 65536> buffer{};
    std::string contents;
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        contents.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
    }
    if (file.bad() || !file.eof()) {
        fail("Unable to read " + AppPaths::toUtf8(path));
    }
    return contents;
}

void copyFile(const fs::path& source, const fs::path& destination)
{
    fs::create_directories(destination.parent_path());
    if (!fs::copy_file(source, destination)) {
        fail("Unable to copy " + AppPaths::toUtf8(source) + " to " + AppPaths::toUtf8(destination));
    }
}

// Installer-managed names always remain within the canonical project root.
// Reject links in every existing destination component, including junctions.
fs::path checkedTarget(const fs::path& root, const std::string& relative)
{
    const auto path = AppPaths::fromUtf8(relative);
    if (relative.empty() || path.is_absolute() || path.has_root_name() ||
        relative.find_first_of("\\:") != std::string::npos) {
        fail("Invalid installation path: " + relative);
    }
    fs::path target = root;
    for (const auto& component : path) {
        if (!AppPaths::safeFilename(AppPaths::toUtf8(component))) {
            fail("Invalid installation path: " + relative);
        }
        target /= component;
        if (AppPaths::isLink(target)) {
            fail("Refusing to replace a linked path: " + AppPaths::toUtf8(target));
        }
    }
    return target;
}

fs::path launcherSourcePath(const fs::path& executableDirectory, bool preferCli)
{
#ifdef _WIN32
    const char* name = preferCli ? "pyappexec_cli.exe" : "pyappexec.exe";
#else
    const char* name = preferCli ? "pyappexec_cli" : "pyappexec";
#endif
    const auto candidate = executableDirectory / name;
    if (fs::is_regular_file(candidate)) {
        return candidate;
    }
#ifdef __APPLE__
    const char* templateName = preferCli ? "PyAppExecCliLauncher.app" : "PyAppExecLauncher.app";
    const auto bundled = executableDirectory / "../Resources" / templateName / "Contents/MacOS" / name;
    if (fs::is_regular_file(bundled)) {
        return fs::canonical(bundled);
    }
#endif
    return {};
}

std::string artifactDigest(const fs::path& path)
{
    if (fs::is_regular_file(path)) {
        return Utils::sha256(path);
    }
    if (!fs::is_directory(path) || AppPaths::isLink(path)) {
        fail("Invalid installation artifact: " + AppPaths::toUtf8(path));
    }
    std::vector<fs::path> entries;
    for (const auto& entry : fs::recursive_directory_iterator(path)) {
        entries.push_back(entry.path());
    }
    std::sort(entries.begin(), entries.end());
    Sha256 hash;
    for (const auto& entry : entries) {
        hash.append(AppPaths::toUtf8(entry.lexically_relative(path)));
        hash.append(std::string_view("\0", 1));
        if (AppPaths::isLink(entry)) {
            hash.append(std::string_view("link\0", 5));
            hash.append(AppPaths::toUtf8(fs::read_symlink(entry)));
        } else if (fs::is_regular_file(entry)) {
            hash.append(std::string_view("file\0", 5));
            hash.append(Utils::sha256(entry));
        } else if (fs::is_directory(entry)) {
            hash.append(std::string_view("dir\0", 4));
        } else {
            fail("Unsupported installation artifact: " + AppPaths::toUtf8(entry));
        }
        hash.append(std::string_view("\0", 1));
    }
    return hash.hexDigest();
}

bool legacyLauncher(const fs::path& path)
{
    if (AppPaths::isLink(path) || !fs::is_regular_file(path)) {
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return false;
    }
    std::array<unsigned char, 4> magic{};
    file.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()));
    if (!file) {
        return false;
    }
    const auto header = (static_cast<unsigned long>(magic[0]) << 24) |
                        (static_cast<unsigned long>(magic[1]) << 16) |
                        (static_cast<unsigned long>(magic[2]) << 8) | magic[3];
    if ((magic[0] != 'M' || magic[1] != 'Z') && header != 0x7f454c46 &&
        header != 0xfeedface && header != 0xfeedfacf && header != 0xcefaedfe &&
        header != 0xcffaedfe && header != 0xcafebabe && header != 0xcafebabf &&
        header != 0xbebafeca && header != 0xbfbafeca) {
        return false;
    }
    constexpr std::string_view project = AppMetadata::kGithub;
    constexpr std::string_view help = "PyAppExec - Cross-platform Python bootstrapper";
    bool hasProject = false;
    bool hasHelp = false;
    std::array<char, 65536> buffer{};
    std::string tail;
    file.seekg(0);
    while (file) {
        file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        std::string chunk = tail;
        chunk.append(buffer.data(), static_cast<std::size_t>(file.gcount()));
        hasProject = hasProject || chunk.find(project) != std::string::npos;
        hasHelp = hasHelp || chunk.find(help) != std::string::npos;
        if (hasProject && hasHelp) {
            return true;
        }
        tail = chunk.substr(chunk.size() > 128 ? chunk.size() - 128 : 0);
    }
    return false;
}

bool legacyReset(const fs::path& path)
{
    if (!fs::is_regular_file(path) || fs::file_size(path) > 65536 || AppPaths::isLink(path)) {
        return false;
    }
    const auto content = readFile(path);
    return content.find("pyappexec.ini") != std::string::npos &&
           (content.find("Removing virtual environment at") != std::string::npos ||
            content.find("--reset-venv") != std::string::npos);
}

struct Manifest {
    std::string launcher;
    std::optional<bool> cliOnly;
    bool selfContained{false};
    std::map<std::string, std::string> files;
};

bool sameArtifactName(const std::string& first, const std::string& second)
{
#ifdef _WIN32
    return _wcsicmp(AppPaths::fromUtf8(first).c_str(), AppPaths::fromUtf8(second).c_str()) == 0;
#else
    return first == second;
#endif
}

bool launcherArtifact(const fs::path& target)
{
    if (legacyLauncher(target)) {
        return true;
    }
#ifdef __APPLE__
    if (!AppPaths::isLink(target) && fs::is_directory(target / "Contents/MacOS")) {
        for (const auto& entry : fs::directory_iterator(target / "Contents/MacOS")) {
            if (legacyLauncher(entry.path())) {
                return true;
            }
        }
    }
#endif
    return false;
}

// Older Windows installers recorded Qt platform DLLs alongside ordinary runtime
// libraries. Accept those entries so an upgrade can remove owned Qt artifacts.
bool managedLibrary(const std::string& relative)
{
#ifdef _WIN32
    const auto name = lowerAscii(relative);
    return name.ends_with(".dll") &&
           (name.find('/') == std::string::npos || name.starts_with("platforms/") ||
            name.starts_with("styles/"));
#else
    (void)relative;
    return false;
#endif
}

Manifest loadManifest(const fs::path& root)
{
    Manifest manifest;
    const auto path = checkedTarget(root, kManifest);
    if (!artifactExists(path)) {
        return manifest;
    }
    const auto document = Json::parse(readFile(path), nullptr, false);
    if (!document.is_object() || !document.contains("version") ||
        !document["version"].is_number_integer() || document["version"] != 1 ||
        !document.contains("files") || !document["files"].is_object()) {
        fail("Invalid PyAppExec installation manifest.");
    }
    manifest.launcher = document.value("launcher", std::string{});
    if (!manifest.launcher.empty() && !AppPaths::safeFilename(manifest.launcher)) {
        fail("Invalid installed launcher name.");
    }
    if (document.contains("cli_only")) {
        manifest.cliOnly = document.at("cli_only").get<bool>();
    }
    manifest.selfContained = document.value("self_contained", false);
    for (const auto& [relative, value] : document["files"].items()) {
        const auto target = checkedTarget(root, relative);
        if (!value.is_string() || value.get_ref<const std::string&>().size() != 64 || relative == kManifest) {
            fail("Invalid PyAppExec installation manifest entry.");
        }
        const bool metadata = relative == kIni || relative == kReset;
        const bool launcher = relative == manifest.launcher ||
            (relative.find('/') == std::string::npos && relative.ends_with(".app"));
        if (!metadata && !managedLibrary(relative) && !launcher) {
            fail("Installation manifest contains an unexpected artifact: " + relative);
        }
        const auto digest = value.get<std::string>();
        if (launcher && artifactExists(target) && artifactDigest(target) == digest &&
            !launcherArtifact(target)) {
            fail("Installation manifest refers to an unrecognized launcher.");
        }
        manifest.files.emplace(relative, digest);
    }
    if (!manifest.launcher.empty()) {
        checkedTarget(root, manifest.launcher);
    }
    return manifest;
}

std::string serializeManifest(const Manifest& manifest)
{
    return Json{{"version", 1}, {"launcher", manifest.launcher}, {"files", manifest.files},
                {"cli_only", manifest.cliOnly.value()}, {"self_contained", manifest.selfContained}}.dump(4) + '\n';
}

struct Change {
    std::string relative;
    bool install;
};

class StageDirectory {
public:
    StageDirectory(const fs::path& root, const char* prefix)
    {
        do {
            path_ = Utils::uniqueSibling(root / prefix);
        } while (!fs::create_directory(path_));
    }

    ~StageDirectory()
    {
        if (!preserved_) {
            try {
                AppPaths::removeTree(path_);
            } catch (const std::exception&) {
                // The committed recovery journal can clean up any remaining files.
            }
        }
    }

    StageDirectory(const StageDirectory&) = delete;
    StageDirectory& operator=(const StageDirectory&) = delete;

    const fs::path& path() const { return path_; }
    void preserve() { preserved_ = true; }

private:
    fs::path path_;
    bool preserved_{false};
};

void saveJournal(const fs::path& stage, const Json& journal)
{
    Utils::atomicWrite(stage / kJournal, journal.dump());
}

// The project lock is held by the caller. An interruption before the final
// commit marker leaves all replaced files in the staging directory.
void recoverTransactions(const fs::path& root)
{
    std::vector<fs::path> stages;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto name = AppPaths::toUtf8(entry.path().filename());
        if ((name.starts_with(".pyappexec-stage-") || name.starts_with(".pyappexec-uninstall-")) &&
            !AppPaths::isLink(entry.path()) && entry.is_directory()) {
            stages.push_back(entry.path());
        }
    }
    std::sort(stages.begin(), stages.end());
    for (const auto& stage : stages) {
        const auto journalPath = stage / kJournal;
        if (!fs::is_regular_file(journalPath) || AppPaths::isLink(journalPath)) {
            continue;
        }
        const auto journal = Json::parse(readFile(journalPath), nullptr, false);
        if (!journal.is_object() || !journal.contains("changes") || !journal["changes"].is_array()) {
            fail("Invalid recovery information in " + AppPaths::toUtf8(stage));
        }
        const auto recordedRoot = AppPaths::fromUtf8(journal.value("root", std::string{}));
        std::error_code error;
        if (!recordedRoot.is_absolute() || !fs::equivalent(recordedRoot, root, error) ||
            AppPaths::isLink(stage / ".backups")) {
            fail("Invalid recovery information in " + AppPaths::toUtf8(stage));
        }
        if (!journal.value("committed", false)) {
            const auto& changes = journal["changes"];
            for (std::size_t index = changes.size(); index > 0; --index) {
                const auto& change = changes.at(index - 1);
                const auto relative = change.value("path", std::string{});
                const auto target = checkedTarget(root, relative);
                const auto backup = stage / ".backups" / std::to_string(index - 1);
                const auto source = stage / AppPaths::fromUtf8(relative);
                if (AppPaths::isLink(backup)) {
                    fail("Invalid installation backup.");
                }
                const bool installed = change.value("install", false) && !artifactExists(source);
                if (artifactExists(backup) || (installed && !change.value("original", false))) {
                    const bool metadata = relative == kManifest || relative == kIni || relative == kReset;
                    if (!metadata && !managedLibrary(relative) && !launcherArtifact(backup) &&
                        !launcherArtifact(target) && !launcherArtifact(source)) {
                        fail("Unrecognized artifact in the installation recovery information.");
                    }
                    if (artifactExists(target)) {
                        const auto expected = change.value("digest", std::string{});
                        if (!installed || expected.empty() || artifactDigest(target) != expected) {
                            fail("An interrupted installation has modified files. Originals are in " +
                                 AppPaths::toUtf8(stage / ".backups") + ".");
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

void commitChanges(const fs::path& root, StageDirectory& temporary, const std::vector<Change>& changes)
{
    const auto& stage = temporary.path();
    const auto backups = stage / ".backups";
    fs::create_directory(backups);
    Json recorded = Json::array();
    for (const auto& change : changes) {
        const auto target = checkedTarget(root, change.relative);
        recorded.push_back({
            {"path", change.relative},
            {"original", artifactExists(target)},
            {"install", change.install},
            {"digest", change.install ? artifactDigest(stage / AppPaths::fromUtf8(change.relative)) : std::string{}}
        });
    }
    Json journal{{"root", AppPaths::toUtf8(root)}, {"changes", recorded}, {"committed", false}};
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
            auto source = stage / AppPaths::fromUtf8(change.relative);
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
        journal["committed"] = true;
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
            temporary.preserve();
            fail("Installation rollback could not finish. Original files are preserved in " +
                 AppPaths::toUtf8(backups) + ".");
        }
        throw;
    }
}

#ifndef _WIN32
std::string shellQuote(const std::string& value)
{
    std::string quoted = "'";
    for (const char ch : value) {
        if (ch == '\'') {
            quoted += "'\\''";
        } else {
            quoted += ch;
        }
    }
    return quoted + "'";
}

void writeResetScript(const fs::path& path, const std::string& launcher)
{
    const std::string body =
        "#!/bin/sh\n"
        "set -eu\n"
        "SCRIPT_DIR=\"$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\"\n"
        "exec \"$SCRIPT_DIR/\"" + shellQuote(launcher) +
        " --no-gui --reset-venv --config \"$SCRIPT_DIR/pyappexec.ini\"\n";
    writeFile(path, body);
    fs::permissions(path, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add);
}
#endif

#ifdef __APPLE__
fs::path pathOf(const QString& value)
{
    return AppPaths::fromUtf8(value.toStdString());
}

QString textOf(const fs::path& value)
{
    return QString::fromStdString(AppPaths::toUtf8(value));
}

[[noreturn]] void failQt(const QString& message)
{
    fail(message.toStdString());
}

void writeFile(const QString& path, const QByteArray& contents)
{
    writeFile(pathOf(path), std::string(contents.constData(), static_cast<std::size_t>(contents.size())));
}

void copyFile(const QString& source, const QString& destination)
{
    copyFile(pathOf(source), pathOf(destination));
}

void writeResetScript(const QString& path, const QString& launcher)
{
    writeResetScript(pathOf(path), launcher.toStdString());
}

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
    QString displayName = QString::fromStdString(settings.appName).trimmed();
    if (displayName.isEmpty()) {
        displayName = QString::fromStdString(settings.executableName).trimmed();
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
    const QString iconSource = QString::fromStdString(settings.iconPath).trimmed();

    QString iconTargetName = QString::fromStdString(settings.executableFileName()).trimmed();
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
    const SpecConfig config(pathOf(project.filePath(QString::fromStdString(kIni))));
    const auto state = AppPaths::stateFromConfig(config);
    const auto root = pathOf(project.absolutePath());
    const std::string section = "MacOS:main";
    const auto entry = AppPaths::resolve(PythonEntry::read(config, section).path, state.appDir);
    const auto requirements = AppPaths::resolve(config.get_value(section, "requirements_file"), state.appDir);
    if (!AppPaths::contains(root, state.appDir) || (!entry.empty() && !AppPaths::contains(root, entry)) ||
        (!requirements.empty() && !AppPaths::contains(root, requirements))) {
        failQt(QObject::tr("The bundled entry point and requirements must belong to the selected project."));
    }
    QMap<QString, QString> replacements{
        {QStringLiteral("python_app_dir"), QStringLiteral("../Resources/app/") +
            textOf(AppPaths::normalize(state.appDir).lexically_relative(AppPaths::normalize(root)))},
        {QStringLiteral("exec_app_path"), entry.empty() ? QString{} : textOf(fs::relative(entry, state.appDir))},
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
        failQt(QObject::tr("The configuration is missing [MacOS:main]."));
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
            (current == root && (previous.files.contains(AppPaths::toUtf8(relative)) ||
                                name == QString::fromStdString(kIni) || name == QString::fromStdString(kReset) || (name == launcher && legacyLauncher(entry.path()))))) {
            continue;
        }
        const auto target = destination / entry.path().filename();
        if (AppPaths::isLink(entry.path())) {
            const auto link = fs::read_symlink(entry.path());
            if (link.is_absolute() || !AppPaths::contains(root, entry.path().parent_path() / link)) {
                failQt(QObject::tr("Cannot bundle a link outside the project: %1").arg(textOf(entry.path())));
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
        failQt(QObject::tr("%1 failed: %2").arg(action, QString::fromLocal8Bit(process.readAllStandardError())));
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
        failQt(QObject::tr("Unable to create the macOS bundle."));
    }
    const QString destination = macos + QLatin1Char('/') + QString::fromStdString(settings.executableFileName());
    if (deployedTemplate) {
        const QString templateExecutable = macos + QLatin1Char('/') + QFileInfo(source).fileName();
        if (templateExecutable != destination && !QFile::rename(templateExecutable, destination)) {
            failQt(QObject::tr("Unable to rename the deployed launcher."));
        }
    } else {
        copyFile(source, destination);
    }
    QString error;
    QString icon;
    if (!maybeAttachIcon(settings, resources, &icon, &error) ||
        !writeInfoPlist(contents, settings, QString::fromStdString(settings.executableFileName()), icon, &error)) {
        failQt(error);
    }
    if (selfContained) {
        const auto root = pathOf(project.absolutePath());
        copyProject(root, pathOf(resources + QStringLiteral("/app")), root, previous,
                    QString::fromStdString(settings.executableFileName()));
        writeFile(macos + QLatin1Char('/') + QString::fromStdString(kIni), rewriteBundledIni(iniContents, project).toUtf8());
        writeResetScript(macos + QLatin1Char('/') + QString::fromStdString(kReset), QString::fromStdString(settings.executableFileName()));
    }

    if (!deployedTemplate) {
        QString deploy = QStandardPaths::findExecutable(QStringLiteral("macdeployqt"),
            {QLibraryInfo::path(QLibraryInfo::BinariesPath)});
        if (deploy.isEmpty()) {
            deploy = QStandardPaths::findExecutable(QStringLiteral("macdeployqt"));
        }
        if (deploy.isEmpty()) {
            failQt(QObject::tr("macdeployqt or a deployed launcher template is required to create a portable bundle."));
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

BinaryPackager::BinaryPackager(std::filesystem::path executableDirectory)
    : executableDirectory_(std::move(executableDirectory))
{
}

std::string BinaryPackager::installedLauncher(const std::string& projectPath) const
{
    const auto root = AppPaths::fromUtf8(projectPath);
    if (!fs::is_directory(root)) {
        return {};
    }
    const auto path = checkedTarget(fs::canonical(root), kManifest);
    if (!fs::is_regular_file(path)) {
        return {};
    }
    const auto document = Json::parse(readFile(path), nullptr, false);
    if (!document.is_object() || !document.contains("launcher") || !document["launcher"].is_string()) {
        return {};
    }
    const auto launcher = document["launcher"].get<std::string>();
    return AppPaths::safeFilename(launcher) ? launcher : std::string{};
}

bool BinaryPackager::install(const SettingsModel& settings, const std::string& iniContents,
                             std::string* createdIniPath, std::string* errorMessage,
                             bool createBundle, bool writeIni) const
{
    SettingsModel target = settings;
    target.bundleProject = createBundle && settings.bundleProject;
    return deploy(std::move(target), iniContents, createdIniPath, errorMessage,
                  writeIni ? Deployment::Install : Deployment::Bundle);
}

bool BinaryPackager::update(const SettingsModel& settings, std::string* errorMessage) const
{
    return deploy(settings, {}, nullptr, errorMessage, Deployment::Update);
}

bool BinaryPackager::deploy(SettingsModel settings, const std::string& iniContents,
                            std::string* createdIniPath, std::string* errorMessage, Deployment mode) const
{
    const bool update = mode == Deployment::Update;
    try {
        const auto project = AppPaths::fromUtf8(settings.projectPath);
        if (!fs::is_directory(project)) {
            fail("Select an existing Python project directory.");
        }
        const auto root = fs::canonical(project);
        AppPaths::Lock lock(root / ".pyappexec-install.lock");
        recoverTransactions(root);

        const Manifest previous = loadManifest(root);
        if (update) {
            const auto ini = checkedTarget(root, kIni);
            if (!fs::is_regular_file(ini)) {
                fail("Update / Repair requires an existing pyappexec.ini. Use Install to create one.");
            }
            if (!previous.launcher.empty()) {
                settings.executableName = previous.launcher;
                if (settings.launcherArtifactName() != previous.launcher ||
                    !previous.files.contains(previous.launcher)) {
                    fail("The installation manifest does not identify a managed launcher for this platform.");
                }
            }
            if (previous.cliOnly.has_value()) {
                settings.copyCliOnly = *previous.cliOnly;
            } else {
                // Older manifests lack launcher mode. Use the original GUI preference as a fallback.
                const SpecConfig config(ini);
                const auto gui = lowerAscii(trimText(config.get_value(AppPaths::osPrefix() + ":main", "GUI")));
                if (!gui.empty()) {
                    settings.copyCliOnly = gui == "false" || gui == "0" || gui == "off" || gui == "no";
                }
            }
        }
        if (!settings.hasSafeExecutableName()) {
            fail("Choose a launcher filename without path separators or reserved names.");
        }
        const auto source = launcherSourcePath(executableDirectory_, settings.copyCliOnly);
        if (source.empty()) {
            fail("Could not locate the requested PyAppExec launcher near the installer.");
        }
        StageDirectory stage(root, ".pyappexec-stage-");
        std::vector<std::string> artifacts;
        const auto launcher = settings.launcherArtifactName();

        const bool additionalBundle = mode == Deployment::Bundle;
        if (mode == Deployment::Install) {
            writeFile(stage.path() / kIni, iniContents);
            artifacts.push_back(kIni);
        }

#ifdef __APPLE__
        const bool selfContained = update
            ? previous.selfContained || fs::is_regular_file(checkedTarget(root, launcher) / "Contents/MacOS" / kIni)
            : settings.bundleProject;
        const auto contents = update && selfContained ? readFile(checkedTarget(root, kIni)) : iniContents;
        stageMacBundle(settings, textOf(source), textOf(stage.path() / AppPaths::fromUtf8(launcher)),
                       QString::fromStdString(contents), QDir(textOf(root)), previous,
                       selfContained);
#else
        const auto destination = stage.path() / AppPaths::fromUtf8(launcher);
        copyFile(source, destination);
#ifndef _WIN32
        fs::permissions(destination, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                        fs::perm_options::add);
#endif
#endif
        artifacts.push_back(launcher);

#ifndef _WIN32
        std::string resetLauncher = launcher;
#ifdef __APPLE__
        resetLauncher += "/Contents/MacOS/" + settings.executableFileName();
#endif
        writeResetScript(stage.path() / kReset, resetLauncher);
        artifacts.push_back(kReset);
#else
        for (const auto& dependency : windowsRuntimeDependencies(source)) {
            const auto name = AppPaths::toUtf8(dependency.filename());
            copyFile(dependency, stage.path() / dependency.filename());
            artifacts.push_back(name);
        }
#endif

        Manifest next = additionalBundle ? previous : Manifest{};
        if (update && previous.files.contains(kIni)) {
            // Keep the original installation digest. User edits never become installer output.
            next.files.emplace(kIni, previous.files.at(kIni));
        }
        next.cliOnly = settings.copyCliOnly;
#ifdef __APPLE__
        next.selfContained = selfContained;
#endif
        next.launcher = launcher;
        std::vector<Change> changes;
        for (const auto& relative : artifacts) {
            const auto target = checkedTarget(root, relative);
            const auto digest = artifactDigest(stage.path() / AppPaths::fromUtf8(relative));
            if (artifactExists(target)) {
                const auto current = artifactDigest(target);
                const auto entry = std::find_if(previous.files.begin(), previous.files.end(), [&](const auto& entry) {
                    return sameArtifactName(entry.first, relative);
                });
                const bool owned = entry != previous.files.end() && entry->second == current;
                const bool permittedLegacy = (relative == launcher && legacyLauncher(target)) ||
                                             (relative == kReset && legacyReset(target));
                if (relative == kIni || owned || permittedLegacy) {
                    // The UI explicitly approves replacement of a prior INI.
                } else if (relative != launcher && current == digest) {
                    // An identical shared library can be reused without taking ownership.
                    continue;
                } else {
                    fail("An unrelated or modified file already exists at " + AppPaths::toUtf8(target) +
                         ". Choose another name or location.");
                }
            }
            next.files[relative] = digest;
            changes.push_back({relative, true});
        }
        if (!additionalBundle) {
            for (const auto& [relative, digest] : previous.files) {
                if (update && sameArtifactName(relative, kIni)) {
                    continue;
                }
                if (std::any_of(artifacts.begin(), artifacts.end(), [&](const auto& artifact) {
                    return sameArtifactName(artifact, relative);
                })) {
                    continue;
                }
                const auto target = checkedTarget(root, relative);
                if (artifactExists(target) && artifactDigest(target) == digest) {
                    changes.push_back({relative, false});
                }
            }
        }
        writeFile(stage.path() / kManifest, serializeManifest(next));
        changes.push_back({kManifest, true});
        commitChanges(root, stage, changes);
        if (createdIniPath) {
            *createdIniPath = AppPaths::toUtf8(root / kIni);
        }
        return true;
    } catch (const std::exception& error) {
        if (errorMessage) {
            *errorMessage = error.what();
        }
        return false;
    }
}

bool BinaryPackager::uninstall(const SettingsModel& settings, std::string* errorMessage) const
{
    try {
        const auto project = AppPaths::fromUtf8(settings.projectPath);
        if (!fs::exists(project)) {
            return true;
        }
        if (!fs::is_directory(project) || !settings.hasSafeExecutableName()) {
            fail("Invalid project or launcher name.");
        }
        const auto root = fs::canonical(project);
        AppPaths::Lock lock(root / ".pyappexec-install.lock");
        recoverTransactions(root);

        const auto ini = checkedTarget(root, kIni);
        const Manifest manifest = loadManifest(root);
        std::vector<Change> changes;
        if (!manifest.files.empty()) {
            for (const auto& [relative, digest] : manifest.files) {
                const auto target = checkedTarget(root, relative);
                if (artifactExists(target) && (relative == kIni || artifactDigest(target) == digest)) {
                    changes.push_back({relative, false});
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
        StageDirectory stage(root, ".pyappexec-uninstall-");
        commitChanges(root, stage, changes);
        return true;
    } catch (const std::exception& error) {
        if (errorMessage) {
            *errorMessage = error.what();
        }
        return false;
    }
}

} // namespace installer
