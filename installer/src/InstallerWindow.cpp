#include <QHBoxLayout>
#include "PythonProject.hpp"
#include "installer/InstallerWindow.hpp"

#include "AppMetadata.hpp"
#include "installer/BinaryPackager.hpp"
#include "installer/IniTemplate.hpp"
#include "installer/UiWidgets.hpp"
#include "AppPaths.hpp"
#include "SpecConfig.hpp"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFile>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QPixmap>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QUrl>

namespace installer {

namespace {

BinaryPackager makePackager()
{
    return BinaryPackager(AppPaths::fromUtf8(QCoreApplication::applicationDirPath().toStdString()));
}

} // namespace

InstallerWindow::InstallerWindow(QWidget* parent) : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("PyAppExec Installer %1").arg(QString::fromUtf8(AppMetadata::kVersion.data())));
    resize(600, 480);

    QMenu* helpMenu = nullptr;
#if defined(Q_OS_MAC)
    helpMenu = menuBar()->addMenu(tr("Help"));
#else
    helpMenu = menuBar()->addMenu(tr("&Help"));
#endif
    auto* aboutAction = helpMenu->addAction(tr("About PyAppExec Installer"));
    aboutAction->setMenuRole(QAction::NoRole);
    connect(aboutAction, &QAction::triggered, this, &InstallerWindow::showAboutInstaller);
    auto* aboutQtAction = helpMenu->addAction(tr("About Qt"));
    aboutQtAction->setMenuRole(QAction::NoRole);
    connect(aboutQtAction, &QAction::triggered, this, &InstallerWindow::showAboutQtDialog);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setSpacing(8);

    BrowseRow projectRow = createBrowseRow(tr("Python project:"), central);
    projectPathEdit_ = projectRow.lineEdit;
    layout->addWidget(projectRow.container);
    connect(projectRow.browseButton, &QPushButton::clicked, this, &InstallerWindow::browseForProject);
    connect(projectPathEdit_, &QLineEdit::editingFinished, this, &InstallerWindow::refreshInspection);
    connect(projectPathEdit_, &QLineEdit::textChanged, this, &InstallerWindow::updateActionButtons);

    BrowseRow appNameRow = createBrowseRow(tr("App name:"), central);
    appNameEdit_ = appNameRow.lineEdit;
    appNameRow.browseButton->hide();
    layout->addWidget(appNameRow.container);

    BrowseRow exeRow = createBrowseRow(tr("Executable name:"), central);
    executableNameEdit_ = exeRow.lineEdit;
    exeRow.browseButton->hide();
    layout->addWidget(exeRow.container);

    BrowseRow entryRow = createBrowseRow(tr("Entry point:"), central);
    entryPointEdit_ = entryRow.lineEdit;
    entryPointEdit_->setPlaceholderText(tr("Path, -m package, script:name or package.module:function"));
    entryRow.browseButton->hide();
    layout->addWidget(entryRow.container);

    BrowseRow requirementsRow = createBrowseRow(tr("Dependencies (optional):"), central);
    requirementsEdit_ = requirementsRow.lineEdit;
    requirementsEdit_->setPlaceholderText(tr("requirements.txt or pyproject.toml"));
    requirementsRow.browseButton->hide();
    layout->addWidget(requirementsRow.container);

    BrowseRow appIdRow = createBrowseRow(tr("App ID (6-20 letters/numbers):"), central);
    appIdEdit_ = appIdRow.lineEdit;
    appIdRow.browseButton->hide();
    appIdEdit_->setText(QString::fromStdString(generateAppId()));
    layout->addWidget(appIdRow.container);

#if defined(Q_OS_MAC)
    BrowseRow iconRow = createBrowseRow(tr("App icon (PNG/ICNS):"), central);
    iconPathEdit_ = iconRow.lineEdit;
    layout->addWidget(iconRow.container);
    connect(iconRow.browseButton, &QPushButton::clicked, this, &InstallerWindow::browseForIcon);
#endif

    handoffCheck_ = new QCheckBox(tr("Close setup when the application starts"), central);
    layout->addWidget(handoffCheck_);
    hideGuiCheck_ = new QCheckBox(tr("Hide GUI/CLI after successful runs"), central);
    layout->addWidget(hideGuiCheck_);

    copyCliOnlyCheck_ = new QCheckBox(tr("Copy only the CLI version (reduces the size)"), central);
    layout->addWidget(copyCliOnlyCheck_);

    auto* actions = new QHBoxLayout();
    installButton_ = new QPushButton(tr("Install PyAppExec"), central);
    repairButton_ = new QPushButton(tr("Update / Repair"), central);
    uninstallButton_ = new QPushButton(tr("Uninstall PyAppExec"), central);
    actions->addWidget(installButton_);
    actions->addWidget(repairButton_);
    actions->addWidget(uninstallButton_);
    layout->addLayout(actions);
    connect(installButton_, &QPushButton::clicked, this, &InstallerWindow::handleInstall);
    connect(repairButton_, &QPushButton::clicked, this, &InstallerWindow::handleRepair);
    connect(uninstallButton_, &QPushButton::clicked, this, &InstallerWindow::handleUninstall);
    updateActionButtons();

#if defined(Q_OS_MAC)
    createBundleButton_ = new QPushButton(tr("Create macOS .app bundle"), central);
    createBundleButton_->setFixedWidth(220);
    createBundleButton_->setEnabled(false);
    layout->addWidget(createBundleButton_, 0, Qt::AlignHCenter);
    connect(createBundleButton_, &QPushButton::clicked, this, &InstallerWindow::handleCreateBundle);
#endif

    logView_ = new QTextEdit(central);
    logView_->setReadOnly(true);
    layout->addWidget(logView_, 1);

    setCentralWidget(central);
}

void InstallerWindow::browseForProject()
{
    QString dir = QFileDialog::getExistingDirectory(this, tr("Select Python project"));
    if (dir.isEmpty()) {
        return;
    }
    projectPathEdit_->setText(dir);
    refreshInspection();
}

void InstallerWindow::browseForIcon()
{
#if defined(Q_OS_MAC)
    if (!iconPathEdit_) {
        return;
    }
    const QString file = QFileDialog::getOpenFileName(
        this,
        tr("Select application icon"),
        QString(),
        tr("Icon files (*.icns *.png *.jpg *.jpeg *.bmp)"));
    if (!file.isEmpty()) {
        iconPathEdit_->setText(file);
    }
#else
    Q_UNUSED(this);
#endif
}

void InstallerWindow::refreshInspection()
{
    const QString project = QFileInfo(projectPathEdit_->text().trimmed()).canonicalFilePath();
    if (project == inspectedProject_) {
        updateActionButtons();
        return;
    }
    inspectedProject_ = project;
    lastInspection_ = inspector_.inspect(project.toStdString());
    appNameEdit_->clear();
    executableNameEdit_->clear();
    entryPointEdit_->setText(QString::fromStdString(lastInspection_.suggestedExecPath));
    requirementsEdit_->setText(QString::fromStdString(lastInspection_.suggestedRequirementsPath));
    appIdEdit_->setText(QString::fromStdString(generateAppId()));
    handoffCheck_->setChecked(false);
    hideGuiCheck_->setChecked(false);
    if (!lastInspection_.suggestedAppName.empty()) {
        appNameEdit_->setText(QString::fromStdString(lastInspection_.suggestedAppName));
    }
    if (!lastInspection_.suggestedAppName.empty()) {
        executableNameEdit_->setText(QString::fromStdString(lastInspection_.suggestedAppName).toLower());
    }

    for (const std::string& note : lastInspection_.notes) {
        logMessage(QString::fromStdString(note));
    }

    const QString iniPath = QDir(projectPathEdit_->text()).filePath(QStringLiteral("pyappexec.ini"));

#if defined(Q_OS_MAC)
    const bool hasIni = QFileInfo::exists(iniPath);
    if (createBundleButton_) {
        createBundleButton_->setEnabled(hasIni);
    }
#endif

    // If an existing INI is present, prefer its metadata for app name/id and GUI preference
    if (QFileInfo::exists(iniPath)) {
        try {
            const SpecConfig ini(AppPaths::fromUtf8(iniPath.toStdString()));
            const auto section = AppPaths::osPrefix() + ":main";
            auto value = [&](const std::string& key) {
                return QString::fromStdString(ini.get_value(section, key)).trimmed();
            };
            const QString iniAppName = value("app_name");
            if (!iniAppName.isEmpty()) {
                appNameEdit_->setText(iniAppName);
            }
            const QString iniAppId = value("app_id");
            if (!iniAppId.isEmpty()) {
                appIdEdit_->setText(iniAppId);
            }
            QString handoff = value("GUI_CLOSE_AFTER_LAUNCH");
            if (!handoff.isEmpty()) {
                const QString lowered = handoff.trimmed().toLower();
                const bool close = (lowered == QStringLiteral("1") ||
                                   lowered == QStringLiteral("true") ||
                                   lowered == QStringLiteral("yes") ||
                                   lowered == QStringLiteral("on"));
                handoffCheck_->setChecked(close);
            }
            QString guiHide = value("GUI_CLI_HIDE_AFTER_SUCCESS");
            if (guiHide.isEmpty()) {
                guiHide = value("GUI_HIDE_AFTER_SUCCESS");
            }
            if (!guiHide.isEmpty()) {
                const QString lowered = guiHide.trimmed().toLower();
                const bool hide = (lowered == QStringLiteral("1") ||
                                   lowered == QStringLiteral("true") ||
                                   lowered == QStringLiteral("yes") ||
                                   lowered == QStringLiteral("on"));
                hideGuiCheck_->setChecked(hide);
            }
            const auto state = AppPaths::stateFromConfig(ini);
            const QDir projectDir(project);
            const auto target = PythonEntry::read(ini, section);
            const auto entry = AppPaths::resolve(target.path, state.appDir);
            const auto requirements = AppPaths::resolve(ini.get_value(section, "requirements_file"), state.appDir);
            if (!entry.empty()) {
                entryPointEdit_->setText(projectDir.relativeFilePath(QString::fromStdString(AppPaths::toUtf8(entry))));
            } else {
                entryPointEdit_->setText(QString::fromStdString(target.field()));
            }
            requirementsEdit_->setText(requirements.empty() ? QString{} :
                projectDir.relativeFilePath(QString::fromStdString(AppPaths::toUtf8(requirements))));
        } catch (const std::exception& error) {
            logMessage(QString::fromUtf8(error.what()));
        }
    }

    try {
        const auto launcher = makePackager().installedLauncher(project.toStdString());
        if (!launcher.empty()) {
            executableNameEdit_->setText(QString::fromStdString(launcher));
        }
    } catch (const std::exception& error) {
        logMessage(QString::fromUtf8(error.what()));
    }

    updateActionButtons();
}

SettingsModel InstallerWindow::gatherSettings() const
{
    SettingsModel settings;
    settings.projectPath = projectPathEdit_->text().trimmed().toStdString();
    settings.appName = appNameEdit_->text().trimmed().toStdString();
    settings.executableName = executableNameEdit_->text().trimmed().toStdString();
    settings.appId = appIdEdit_->text().trimmed().toStdString();
    if (iconPathEdit_) {
        settings.iconPath = iconPathEdit_->text().trimmed().toStdString();
    }
    settings.closeAfterLaunch = handoffCheck_->isChecked();
    settings.hideGuiAfterSuccess = hideGuiCheck_->isChecked();
    if (copyCliOnlyCheck_) {
        settings.copyCliOnly = copyCliOnlyCheck_->isChecked();
    }
    return settings;
}

void InstallerWindow::handleInstall()
{
    refreshInspection();
    SettingsModel settings = gatherSettings();
    if (!QFileInfo(QString::fromStdString(settings.projectPath)).isDir()) {
        QMessageBox::warning(this, tr("Missing information"), tr("Select a Python project directory."));
        return;
    }
    if (!settings.hasSafeExecutableName()) {
        QMessageBox::warning(this, tr("Invalid launcher name"), tr("Choose a filename without path separators or reserved names."));
        return;
    }

    if (settings.appId.empty()) {
        settings.appId = generateAppId();
        appIdEdit_->setText(QString::fromStdString(settings.appId));
        logMessage(tr("App ID was empty; generated %1").arg(QString::fromStdString(settings.appId)));
    }

    if (!isValidAppId(settings.appId)) {
        QMessageBox::warning(
            this,
            tr("Invalid App ID"),
            tr("App ID must be 6-20 characters of only letters and numbers."));
        return;
    }
#if defined(Q_OS_MAC)
    if (!settings.iconPath.empty() && !QFileInfo::exists(QString::fromStdString(settings.iconPath))) {
        QMessageBox::warning(this,
                             tr("Invalid icon"),
                             tr("The selected icon path does not exist. Please pick a valid file or leave the field blank."));
        return;
    }
#endif

    InspectionResult inspection = inspector_.inspect(settings.projectPath);
    inspection.suggestedExecPath = entryPointEdit_->text().trimmed().toStdString();
    inspection.suggestedRequirementsPath = requirementsEdit_->text().trimmed().toStdString();
    const QDir project(QString::fromStdString(settings.projectPath));
    const auto target = PythonEntry::fromField(inspection.suggestedExecPath);
    if (!target.valid() || (!target.path.empty() && !QFileInfo(project.filePath(QString::fromStdString(target.path))).isFile())) {
        QMessageBox::warning(this, tr("Missing entry point"), tr("Enter a script path, -m package, script:name or module:function."));
        return;
    }
    if (!inspection.suggestedRequirementsPath.empty() &&
        !QFileInfo(project.filePath(QString::fromStdString(inspection.suggestedRequirementsPath))).isFile()) {
        QMessageBox::warning(this, tr("Missing requirements file"), tr("Choose requirements.txt, pyproject.toml or another existing requirements file."));
        return;
    }
    IniTemplate iniTemplate;
    const std::string iniContents = iniTemplate.generate(settings, inspection);

    auto packager = makePackager();
    std::string createdIni;
    std::string error;

    const QString iniPath = QDir(QString::fromStdString(settings.projectPath)).filePath(QStringLiteral("pyappexec.ini"));
    if (QFileInfo::exists(iniPath)) {
        const auto response = QMessageBox::question(
            this,
            tr("Overwrite existing configuration?"),
            tr("%1 already exists. Use Update / Repair to keep it. Overwrite it with a new configuration?").arg(iniPath),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (response != QMessageBox::Yes) {
            logMessage(tr("Installation cancelled: existing pyappexec.ini left untouched."));
            return;
        }
    }

    if (!packager.install(settings, iniContents, &createdIni, &error, /*createBundle=*/false, /*writeIni=*/true)) {
        QMessageBox::critical(this, tr("Install failed"), error.empty() ? tr("Unknown error.") : QString::fromStdString(error));
        return;
    }

    logMessage(tr("Generated %1").arg(QString::fromStdString(createdIni)));
    logMessage(tr("Copied launcher as %1").arg(QString::fromStdString(settings.launcherArtifactName())));
    if (settings.copyCliOnly) {
        logMessage(tr("CLI-only mode: using the command-line launcher."));
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(createdIni)));
    QMessageBox::information(this, tr("Success"), tr("PyAppExec was installed for %1").arg(QString::fromStdString(settings.appName)));
    updateActionButtons();
}

void InstallerWindow::handleRepair()
{
    refreshInspection();
    const auto settings = gatherSettings();
    if (QMessageBox::question(this, tr("Update / Repair PyAppExec"),
            tr("Close the application first. Refresh its launcher and runtime files while keeping "
               "pyappexec.ini and application state? Use Install to apply configuration edits."),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    std::string error;
    if (!makePackager().update(settings, &error)) {
        QMessageBox::critical(this, tr("Update / Repair failed"), QString::fromStdString(error));
    } else {
        logMessage(tr("Update / Repair complete. Kept the existing pyappexec.ini."));
        QMessageBox::information(this, tr("Update / Repair complete"),
                                 tr("The launcher and runtime files are ready. Your pyappexec.ini was preserved."));
    }
    updateActionButtons();
}

void InstallerWindow::handleUninstall()
{
    refreshInspection();
    SettingsModel settings = gatherSettings();
    if (settings.projectPath.empty()) {
        QMessageBox::warning(this, tr("Missing information"), tr("Select a Python project directory to uninstall from."));
        return;
    }

    const auto response = QMessageBox::question(
        this,
        tr("Uninstall PyAppExec"),
        tr("This will remove the PyAppExec-managed launcher, runtime files, configuration and state for this app. Continue?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (response != QMessageBox::Yes) {
        return;
    }

    auto packager = makePackager();
    std::string error;
    if (!packager.uninstall(settings, &error)) {
        QMessageBox::critical(this, tr("Uninstall failed"), error.empty() ? tr("Unknown error.") : QString::fromStdString(error));
        return;
    }

    logMessage(tr("Uninstall completed for %1").arg(QString::fromStdString(settings.projectPath)));
    QMessageBox::information(this, tr("Success"), tr("PyAppExec was uninstalled."));
    updateActionButtons();
}

void InstallerWindow::handleCreateBundle()
{
#if defined(Q_OS_MAC)
    SettingsModel settings = gatherSettings();
    settings.bundleProject = true;

    if (settings.projectPath.empty()) {
        QMessageBox::warning(this, tr("Missing information"), tr("Select a Python project directory."));
        return;
    }

    const QString iniPath = QDir(QString::fromStdString(settings.projectPath)).filePath(QStringLiteral("pyappexec.ini"));
    if (!QFileInfo::exists(iniPath)) {
        QMessageBox::warning(this, tr("Missing configuration"), tr("pyappexec.ini not found in the selected directory."));
        return;
    }

    QFile iniFile(iniPath);
    if (!iniFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, tr("Unable to read INI"), tr("Could not read %1").arg(iniPath));
        return;
    }
    const QString iniContents = QString::fromUtf8(iniFile.readAll());
    iniFile.close();

    if (!iniContents.contains(QStringLiteral("[MacOS:main]"))) {
        QMessageBox::warning(this,
                             tr("Incomplete configuration"),
                             tr("pyappexec.ini is missing a [MacOS:main] section. Add it before creating a macOS bundle."));
        return;
    }

    auto packager = makePackager();
    std::string createdIni;
    std::string error;
    if (!packager.install(settings, iniContents.toStdString(), &createdIni, &error, /*createBundle=*/true, /*writeIni=*/false)) {
        QMessageBox::critical(this, tr("Bundle failed"), error.empty() ? tr("Unknown error.") : QString::fromStdString(error));
        return;
    }

    logMessage(tr("Created bundled app for %1").arg(QString::fromStdString(settings.appName)));
    QMessageBox::information(this, tr("Success"), tr("Bundled app created."));
#else
    QMessageBox::information(this, tr("Not supported"), tr("Bundle creation is macOS-only."));
#endif
}

void InstallerWindow::logMessage(const QString& message)
{
    if (!message.isEmpty()) {
        logView_->append(message);
    }
}

void InstallerWindow::showAboutInstaller()
{
    const QString body = tr(
        "<b>PyAppExec Installer</b><br><br>"
        "Version: %1<br>"
        "Author: %2<br>"
        "License: %3<br>"
        "Github: <a href=\"%4\">%4</a><br>"
        "Years: %5")
        .arg(QString::fromUtf8(AppMetadata::kVersion.data()),
             QString::fromUtf8(AppMetadata::kAuthor.data()),
             QString::fromUtf8(AppMetadata::kLicense.data()),
             QString::fromUtf8(AppMetadata::kGithub.data()),
             QString::fromUtf8(AppMetadata::kYears.data()));

    QMessageBox box(this);
    box.setWindowTitle(tr("About PyAppExec Installer"));
    box.setText(body);
    box.setTextFormat(Qt::RichText);
    box.setStandardButtons(QMessageBox::Ok);
    if (QPixmap logo(QStringLiteral(":/net/quicknode/pyappexec/logo_transparent.png")); !logo.isNull()) {
        box.setIconPixmap(logo.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    box.exec();
}

void InstallerWindow::showAboutQtDialog()
{
    QMessageBox::aboutQt(this);
}

void InstallerWindow::updateActionButtons()
{
    const bool hasProject = !projectPathEdit_->text().trimmed().isEmpty() &&
                            QFileInfo(projectPathEdit_->text().trimmed()).isDir();
    if (installButton_) {
        installButton_->setEnabled(hasProject);
    }

    repairButton_->setEnabled(false);
    bool hasInstallation = false;
    if (hasProject) {
        const QString iniPath = QDir(projectPathEdit_->text()).filePath(QStringLiteral("pyappexec.ini"));
        repairButton_->setEnabled(QFileInfo(iniPath).isFile());
        hasInstallation = QFileInfo::exists(iniPath) ||
            QFileInfo::exists(QDir(projectPathEdit_->text()).filePath(QStringLiteral(".pyappexec-install.json")));
    }
    if (uninstallButton_) {
        uninstallButton_->setEnabled(hasProject && hasInstallation);
        if (!hasInstallation) {
            uninstallButton_->setToolTip(tr("No PyAppExec installation found in the selected directory."));
        } else {
            uninstallButton_->setToolTip(QString());
        }
    }
#if defined(Q_OS_MAC)
    if (createBundleButton_) {
        createBundleButton_->setEnabled(hasProject &&
            QFileInfo::exists(QDir(projectPathEdit_->text()).filePath(QStringLiteral("pyappexec.ini"))));
    }
#endif
}

} // namespace installer
