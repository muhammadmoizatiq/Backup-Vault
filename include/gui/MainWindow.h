#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>

#include "config/VaultSettings.h"

class QLabel;
class QPushButton;
class QLineEdit;
class QComboBox;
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
    void refreshStorageUsage();

    void refreshSnapshotHistory();
    void applySnapshotFilters();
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

    // Storage usage
    QLabel *storageUsedLabel;
    QLabel *originalSizeLabel;
    QLabel *spaceSavedLabel;
    QLabel *snapshotCountLabel;
    QProgressBar *storageProgressBar;
    QPushButton *refreshStorageButton;

    // Background storage calculation thread
    QThread *storageThread;
    bool storageRefreshPending = false;

    // Snapshot history
    QListWidget *snapshotListWidget;
    QListWidget *snapshotFilesWidget;
    QPushButton *refreshSnapshotsButton;
    QLineEdit *snapshotSearchInput;
    QComboBox *snapshotDateFilter;
    QPushButton *clearSnapshotFiltersButton;
    // Page navigation
QStackedWidget *pageStack;
QPushButton *dashboardButton;
QPushButton *backupsButton;

    // Background backup thread
    QThread *backupThread;
};

}

#endif
