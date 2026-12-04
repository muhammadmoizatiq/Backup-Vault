#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

#include "config/VaultSettings.h"

class QLabel;
class QPushButton;
class QLineEdit;
class QProgressBar;
class QThread;
class QListWidget;
class QStackedWidget;

namespace bv {

class FileSelectionWidget;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private:
    void startBackup();
    void chooseVaultFolder();
    void resetVaultFolder();
    bool confirmVaultChangeAllowed();

    void setupUi();
    void setupStyles();
    void updateVaultLocation();

    void refreshSnapshotHistory();
    void showSelectedSnapshotFiles();

    VaultSettings vaultSettings;

    QLabel *vaultPathLabel;
    QPushButton *chooseVaultButton;
    QPushButton *resetVaultButton;

  // Backup integration
FileSelectionWidget *fileSelectionWidget;
QLineEdit *snapshotNameInput;
QPushButton *startBackupButton;
QProgressBar *backupProgressBar;

QLabel *backupStatusLabel;
QLabel *backupCurrentFileLabel;
QLabel *backupFilesLabel;
QLabel *backupBytesLabel;

    // Snapshot history
    QListWidget *snapshotListWidget;
    QListWidget *snapshotFilesWidget;
    QPushButton *refreshSnapshotsButton;
    // Page navigation
QStackedWidget *pageStack;
QPushButton *dashboardButton;
QPushButton *backupsButton;

    // Background backup thread
    QThread *backupThread;
};

}

#endif