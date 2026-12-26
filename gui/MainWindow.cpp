#include "gui/MainWindow.hpp"
#include "AppPaths.hpp"

#include <QAction>
#include "AppMetadata.hpp"
#include <QCheckBox>
#include <QCloseEvent>
#include <QCoreApplication>
// cppcheck-suppress missingIncludeSystem
#include <QDialog>
#include <QDialogButtonBox>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#ifndef _WIN32
#include <signal.h>
#include <unistd.h>
#endif
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
// cppcheck-suppress missingIncludeSystem
#include <QMessageBox>
#include <QPlainTextEdit>
// cppcheck-suppress missingIncludeSystem
#include <QProcess>
#include <QCursor>
#include <QTimer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QPixmap>
#include <QTextCursor>
#include <QUrl>
// cppcheck-suppress missingIncludeSystem
#include <QVBoxLayout>
#include <QObject>

namespace {

QString terminalTitle()
{
#if defined(_WIN32)
    return QObject::tr("Embedded PowerShell output");
#elif defined(__APPLE__)
    return QObject::tr("Embedded Terminal output (macOS)");
#else
    return QObject::tr("Embedded Terminal output (Linux)");
#endif
}

}


MainWindow::MainWindow(const CliOptions& options,
                       const std::filesystem::path& configPath,
                       const QString& stateFilePath,
                       const QString& logFilePath,
                       const QString& appDisplayName,
                       const QString& pythonDownloadUrl,
                       bool autoSuppressAfterSuccess,
                       QWidget* parent) :
    QMainWindow(parent),
    options_(options), configPath_(configPath),
    stateFilePath_(stateFilePath),
    appDisplayName_(appDisplayName.isEmpty() ? tr("PyAppExec") : appDisplayName),
    pythonDownloadUrl_(pythonDownloadUrl),
    autoSuppressAfterSuccess_(autoSuppressAfterSuccess)
{
    setWindowTitle(QStringLiteral("%1 (via PyAppExec)").arg(appDisplayName_));
    resize(600, 600);

    QMenu* helpMenu = nullptr;
#if defined(Q_OS_MAC)
    helpMenu = menuBar()->addMenu(tr("Help"));
#else
    helpMenu = menuBar()->addMenu(tr("&Help"));
#endif
    auto* aboutAction = helpMenu->addAction(tr("About PyAppExec"));
    aboutAction->setMenuRole(QAction::NoRole);
    connect(aboutAction, &QAction::triggered, this, &MainWindow::showAboutPyAppExec);
    auto* aboutQtAction = helpMenu->addAction(tr("About Qt"));
    aboutQtAction->setMenuRole(QAction::NoRole);
    connect(aboutQtAction, &QAction::triggered, this, &MainWindow::showAboutQt);

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    statusLabel_ = new QLabel(tr("Status: waiting to start"), central);
    layout->addWidget(statusLabel_);

    auto* terminalHeader = new QLabel(terminalTitle(), central);
    layout->addWidget(terminalHeader);

    terminalView_ = new QPlainTextEdit(central);
    terminalView_->setReadOnly(true);
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    terminalView_->setFont(font);
    terminalView_->setMaximumBlockCount(5000);
    layout->addWidget(terminalView_);

    progressBar_ = new QProgressBar(central);
    progressBar_->setRange(0, 0);
    layout->addWidget(progressBar_);

    recovery_ = new QWidget(central);
    auto* recoveryLayout = new QVBoxLayout(recovery_);
    recoveryLayout->setContentsMargins(0, 0, 0, 0);
    auto* recoveryButtons = new QHBoxLayout();
    auto* pythonButtons = new QHBoxLayout();
    recoveryLayout->addLayout(recoveryButtons);
    recoveryLayout->addLayout(pythonButtons);
    recoveryButtons->setContentsMargins(0, 0, 0, 0);
    auto* retry = new QPushButton(tr("Retry"), recovery_);
    auto* installPython = new QPushButton(tr("Install Python"), recovery_);
    auto* choosePython = new QPushButton(tr("Choose Python..."), recovery_);
    auto* downloads = new QPushButton(tr("Python downloads"), recovery_);
    auto* repair = new QPushButton(tr("Repair Environment"), recovery_);
    auto* clearCache = new QPushButton(tr("Clear Cache"), recovery_);
    recoveryButtons->addWidget(retry);
    recoveryButtons->addWidget(repair);
    recoveryButtons->addWidget(clearCache);
    recoveryButtons->addStretch();
    connect(repair, &QPushButton::clicked, this, [this] { recover(RecoveryAction::RepairEnvironment); });
    connect(clearCache, &QPushButton::clicked, this, [this] { recover(RecoveryAction::ClearCache); });
    pythonButtons->addWidget(installPython);
    pythonButtons->addWidget(choosePython);
    pythonButtons->addWidget(downloads);
    pythonButtons->addStretch();
    layout->addWidget(recovery_);
    recovery_->hide();

    connect(retry, &QPushButton::clicked, this, [this] {
        appendOutput(tr("\nRetrying setup...\n"), false);
        startProcess();
    });
    connect(installPython, &QPushButton::clicked, this, [this] {
        options_.python.executable.reset();
        options_.python.mode = PythonInstallMode::Managed;
        appendOutput(tr("\nPreparing a managed Python interpreter...\n"), false);
        startProcess();
    });
    connect(choosePython, &QPushButton::clicked, this, &MainWindow::chooseInterpreter);
    connect(downloads, &QPushButton::clicked, this, &MainWindow::openPythonDownloads);

    auto* buttons = new QHBoxLayout();
    buttons->addStretch();
    suppressCheckBox_ = new QCheckBox(tr("Hide setup on future runs"), central);
    suppressCheckBox_->setEnabled(false);
    suppressCheckBox_->setToolTip(tr("If checked, the GUI stays hidden on future successful runs (it reappears automatically if a run fails)."));
    buttons->addWidget(suppressCheckBox_);

    closeButton_ = new QPushButton(tr("Close"), central);
    closeButton_->setEnabled(false);
    auto* openLogs = new QPushButton(tr("Open Logs"), central);
    connect(openLogs, &QPushButton::clicked, this, &MainWindow::openLogs);
    buttons->addWidget(openLogs);
    buttons->addWidget(closeButton_);
    layout->addLayout(buttons);

    setCentralWidget(central);

    connect(closeButton_, &QPushButton::clicked, this, &QWidget::close);

    logFile_.setFileName(logFilePath);
    if (!logFile_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString stateDir = QFileInfo(stateFilePath_).absolutePath();
        QDir().mkpath(stateDir);
        logFile_.setFileName(QDir(stateDir).filePath(QStringLiteral(".pyappexec_gui.log")));
        if (!logFile_.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            appendOutput(tr("Unable to open the GUI log file.\n"), true);
        }
    }
    startProcess();
}


void MainWindow::startProcess(RecoveryAction action)
{
    if (process_ && process_->state() != QProcess::NotRunning) {
        return;
    }
    if (!process_) {
        process_ = new QProcess(this);
        process_->setProcessChannelMode(QProcess::SeparateChannels);
#if defined(Q_OS_UNIX) && QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        process_->setChildProcessModifier([] { ::setpgid(0, 0); });
#endif

        connect(process_, &QProcess::readyReadStandardOutput, this, &MainWindow::handleStdOutput);
        connect(process_, &QProcess::readyReadStandardError, this, &MainWindow::handleStdError);
        connect(process_, &QProcess::finished, this, &MainWindow::handleProcessFinished);
        connect(process_, &QProcess::errorOccurred, this, &MainWindow::handleProcessError);
    }

    options_.recovery = action;
    completedSuccessfully_ = false;
    result_ = 1;
    recovery_->hide();
    closeButton_->setEnabled(false);
    suppressCheckBox_->setChecked(false);
    suppressCheckBox_->setEnabled(false);
    progressBar_->setRange(0, 0);
    QStringList args;
    for (const auto& argument : guiWorkerArguments(options_, configPath_)) {
        args << QString::fromStdString(argument);
    }

    statusLabel_->setText(tr("Status: running setup..."));
    process_->start(QCoreApplication::applicationFilePath(), args);
}

void MainWindow::chooseInterpreter()
{
    auto initial = configPath_.parent_path();
    if (options_.python.executable) {
        initial = AppPaths::fromUtf8(*options_.python.executable).parent_path();
    }
    const auto selected = QFileDialog::getOpenFileName(this, tr("Choose a Python interpreter"),
                                                       QString::fromStdString(AppPaths::toUtf8(initial)));
    if (!selected.isEmpty()) {
        options_.python.executable = selected.toStdString();
        options_.python.mode = PythonInstallMode::ExistingOnly;
        appendOutput(tr("\nRetrying with Python: %1\n").arg(selected), false);
        startProcess();
    }
}

void MainWindow::openLogs()
{
    QString path = logFile_.fileName();
    const auto appLog = QFileInfo(stateFilePath_).dir().filePath(QStringLiteral(".pyappexec_app.log"));
    if (options_.closeAfterLaunch && QFileInfo(appLog).isFile()) {
        QMenu menu(this);
        auto* setup = menu.addAction(tr("Setup log"));
        auto* application = menu.addAction(tr("Application log"));
        const auto* choice = menu.exec(QCursor::pos());
        if (choice == application) {
            path = appLog;
        } else if (choice != setup) {
            return;
        }
    }
    if (!QFileInfo(path).isFile() || !QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
        QMessageBox::warning(this, appDisplayName_, tr("Unable to open log: %1").arg(path));
    }
}

void MainWindow::recover(RecoveryAction action)
{
    const bool repair = action == RecoveryAction::RepairEnvironment;
    const auto message = repair
        ? tr("Close the application first. This rebuilds its managed virtual environment, reinstalls configured "
             "dependencies and retries the launch. Packages you installed manually may need to be installed again.")
        : tr("Remove this app's cached downloads and checksums? The next setup may need network access. "
             "Installed tools, Python and your virtual environment are kept.");
    if (QMessageBox::question(this, repair ? tr("Repair Environment") : tr("Clear Cache"), message,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
        appendOutput(repair ? tr("\nRepairing the Python environment and retrying...\n") :
                              tr("\nClearing the download cache...\n"), false);
        startProcess(action);
    }
}

void MainWindow::openPythonDownloads()
{
    const QUrl url(pythonDownloadUrl_);
    if (!url.isValid() || (url.scheme() != QStringLiteral("https") && url.scheme() != QStringLiteral("http")) ||
        !QDesktopServices::openUrl(url)) {
        QMessageBox::warning(this, appDisplayName_, tr("Unable to open Python downloads: %1").arg(pythonDownloadUrl_));
    }
}

void MainWindow::handleStdOutput()
{
    appendOutput(QString::fromUtf8(process_->readAllStandardOutput()), false);
}


void MainWindow::handleStdError()
{
    appendOutput(QString::fromUtf8(process_->readAllStandardError()), true);
}


void MainWindow::handleProcessFinished(int exitCode, QProcess::ExitStatus status)
{
    handleStdOutput();
    handleStdError();
    completedSuccessfully_ = (status == QProcess::NormalExit && exitCode == 0);
    result_ = status == QProcess::NormalExit ? exitCode : 1;
    progressBar_->setRange(0, 1);
    progressBar_->setValue(completedSuccessfully_ ? 1 : 0);
    closeButton_->setEnabled(true);

    if (completedSuccessfully_ && options_.recovery == RecoveryAction::ClearCache) {
        completedSuccessfully_ = false;
        result_ = 1; // The failed application has not been retried.
        statusLabel_->setText(tr("Download cache cleared. Choose Retry to run setup again."));
        recovery_->show();
        return;
    }
    if (completedSuccessfully_) {
        statusLabel_->setText(tr("Status: completed successfully"));
        suppressCheckBox_->setEnabled(true);
        if (autoSuppressAfterSuccess_) {
            suppressCheckBox_->setChecked(true);
        }
        if (options_.closeAfterLaunch) {
            // Use the normal close path so the future-run preference is saved.
            QTimer::singleShot(0, this, &QWidget::close);
        }
    } else {
        statusLabel_->setText(tr("Status: failed (exit code %1)").arg(exitCode));
        suppressCheckBox_->setChecked(false);
        suppressCheckBox_->setEnabled(false);
        persistGuiPreference(false);
        recovery_->show();
    }
}


void MainWindow::handleProcessError(QProcess::ProcessError error)
{
    if (error != QProcess::FailedToStart) {
        return;
    }
    completedSuccessfully_ = false;
    result_ = 1;
    progressBar_->setRange(0, 1);
    progressBar_->setValue(0);
    closeButton_->setEnabled(true);
    statusLabel_->setText(tr("Status: failed to start launching process"));
    QMessageBox::critical(this, appDisplayName_, tr("Unable to start the launcher process."));
    suppressCheckBox_->setChecked(false);
    suppressCheckBox_->setEnabled(false);
    persistGuiPreference(false);
    recovery_->show();
}


void MainWindow::appendOutput(const QString& text, bool isError)
{
    if (text.isEmpty()) {
        return;
    }

    QString payload = text;
    if (isError) {
        payload = QStringLiteral("[stderr] ") + payload;
    }
    if (logFile_.isOpen()) {
        logFile_.write(payload.toUtf8());
        logFile_.flush();
    }

    terminalView_->moveCursor(QTextCursor::End);
    terminalView_->insertPlainText(payload);
    terminalView_->verticalScrollBar()->setValue(terminalView_->verticalScrollBar()->maximum());
}


void MainWindow::persistGuiPreference(bool suppress)
{
    if (stateFilePath_.isEmpty()) {
        return;
    }

    if (suppress) {
        QDir().mkpath(QFileInfo(stateFilePath_).absolutePath());
        QSaveFile file(stateFilePath_);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write("suppress_gui=1\n");
            if (!file.commit()) {
                appendOutput(tr("Unable to save the GUI preference.\n"), true);
            }
        }
    } else {
        QFile::remove(stateFilePath_);
    }
}


void MainWindow::closeEvent(QCloseEvent* event)
{
    if (process_ && process_->state() != QProcess::NotRunning) {
        if (QMessageBox::question(this, appDisplayName_,
                tr("Stop the launcher and close this window?"),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            event->ignore();
            return;
        }
#ifdef Q_OS_UNIX
        const auto pid = static_cast<pid_t>(process_->processId());
        if (pid > 0) {
            ::kill(-pid, SIGTERM);
        }
#endif
        process_->disconnect(this);
        process_->terminate();
        if (!process_->waitForFinished(3000)) {
#ifdef Q_OS_UNIX
            if (pid > 0) {
                ::kill(-pid, SIGKILL);
            }
#endif
            process_->kill();
            process_->waitForFinished(3000);
        }
    }
    if (completedSuccessfully_) {
        persistGuiPreference(suppressCheckBox_->isChecked());
    }
    QMainWindow::closeEvent(event);
}


void MainWindow::showAboutPyAppExec()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("About PyAppExec"));
    dialog.resize(420, 320);

    auto* layout = new QVBoxLayout(&dialog);

    if (QPixmap pix(QStringLiteral(":/net/quicknode/pyappexec/logo.png")); !pix.isNull()) {
        auto* logoLabel = new QLabel(&dialog);
        logoLabel->setAlignment(Qt::AlignHCenter);
        logoLabel->setPixmap(pix.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        layout->addWidget(logoLabel);
    }

    auto* textLabel = new QLabel(QStringLiteral(
        "<b>%1</b> is bootstrapped by %2.<br><br>"
        "PyAppExec prepares Python interpreters, virtual environments, and external tools so end users can run your "
        "packaged application without manual setup.<br><br>"
        "<b>Version:</b> %3<br>"
        "<b>Author:</b> %4<br>"
        "<b>License:</b> %5<br>"
        "<b>Github:</b> <a href=\"%6\">%6</a><br>"
        "<b>Years:</b> %7")
        .arg(appDisplayName_,
             QString::fromUtf8(AppMetadata::kAppName.data()),
             QString::fromUtf8(AppMetadata::kVersion.data()),
             QString::fromUtf8(AppMetadata::kAuthor.data()),
             QString::fromUtf8(AppMetadata::kLicense.data()),
             QString::fromUtf8(AppMetadata::kGithub.data()),
             QString::fromUtf8(AppMetadata::kYears.data())));
    textLabel->setWordWrap(true);
    textLabel->setTextFormat(Qt::RichText);
    textLabel->setOpenExternalLinks(true);
    layout->addWidget(textLabel);

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
    layout->addWidget(buttonBox);

    dialog.exec();
}


void MainWindow::showAboutQt()
{
    QMessageBox::aboutQt(this);
}
