#ifndef INSTALLER_INSTALLERWINDOW_HPP
#define INSTALLER_INSTALLERWINDOW_HPP

#include "installer/ProjectInspector.hpp"
#include "installer/SettingsModel.hpp"

#include <QMainWindow>

class QTextEdit;
class QLineEdit;
class QPushButton;
class QCheckBox;

namespace installer {

class InstallerWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit InstallerWindow(QWidget* parent = nullptr);

private slots:
    void browseForProject();
    void browseForIcon();
    void handleInstall();
    void handleCreateBundle();
    void handleRepair();
    void handleUninstall();
    void showAboutInstaller();
    void showAboutQtDialog();

private:
    void refreshInspection();
    SettingsModel gatherSettings() const;
    void logMessage(const QString& message);
    void updateActionButtons();

    ProjectInspector inspector_;
    InspectionResult lastInspection_;
    QString inspectedProject_;

    QLineEdit* projectPathEdit_{nullptr};
    QLineEdit* appNameEdit_{nullptr};
    QLineEdit* executableNameEdit_{nullptr};
    QLineEdit* entryPointEdit_{nullptr};
    QLineEdit* requirementsEdit_{nullptr};
    QLineEdit* appIdEdit_{nullptr};
    QLineEdit* iconPathEdit_{nullptr};
    QCheckBox* handoffCheck_{nullptr};
    QCheckBox* hideGuiCheck_{nullptr};
    QCheckBox* copyCliOnlyCheck_{nullptr};
    QCheckBox* bundleProjectCheck_{nullptr};
    QPushButton* createBundleButton_{nullptr};
    QTextEdit* logView_{nullptr};
    QPushButton* installButton_{nullptr};
    QPushButton* repairButton_{nullptr};
    QPushButton* uninstallButton_{nullptr};
};

} // namespace installer

#endif
