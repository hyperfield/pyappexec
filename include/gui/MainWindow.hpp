#ifndef MAINWINDOW_HPP
#define MAINWINDOW_HPP

#include "CliParser.hpp"
#include <QMainWindow>
#include <QProcess>
#include <QStringList>
#include <QFile>
#include <filesystem>

class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QCheckBox;
class QCloseEvent;
class QString;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(const CliOptions& options,
                        const std::filesystem::path& configPath,
                        const QString& stateFilePath,
                        const QString& logFilePath,
                        const QString& appDisplayName,
                        const QString& pythonDownloadUrl,
                        bool autoSuppressAfterSuccess,
                        QWidget* parent = nullptr);
    int result() const { return result_; }

private slots:
    void handleStdOutput();
    void handleStdError();
    void handleProcessFinished(int exitCode, QProcess::ExitStatus status);
    void handleProcessError(QProcess::ProcessError error);
    void showAboutPyAppExec();
    void showAboutQt();

private:
    void startProcess(RecoveryAction action = RecoveryAction::None);
    void openLogs();
    void recover(RecoveryAction action);
    void chooseInterpreter();
    void openPythonDownloads();
    void appendOutput(const QString& text, bool isError);
    void persistGuiPreference(bool suppress);
    void closeEvent(QCloseEvent* event) override;

    CliOptions options_;
    std::filesystem::path configPath_;
    QString stateFilePath_;
    QString appDisplayName_;
    QString pythonDownloadUrl_;
    QPlainTextEdit* terminalView_ {nullptr};
    QProgressBar* progressBar_ {nullptr};
    QLabel* statusLabel_ {nullptr};
    QPushButton* closeButton_ {nullptr};
    QWidget* recovery_ {nullptr};
    QCheckBox* suppressCheckBox_ {nullptr};
    QProcess* process_ {nullptr};
    bool completedSuccessfully_ {false};
    bool autoSuppressAfterSuccess_ {false};
    QFile logFile_;
    int result_{1};
};

#endif
