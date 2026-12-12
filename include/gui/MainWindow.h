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
class QTableWidget;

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
    void deleteSelectedSnapshot();
    void refreshComparisonSnapshots();
    void compareSnapshots();
    void refreshRestoreSnapshots();
    void chooseRestoreDestination();
    void startRestore();

    VaultSettings vaultSettings;

    QLabel *vaultPathLabel;
    QLabel *dashboardVaultPathLabel;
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
    QPushButton *deleteSnapshotButton;
    QLineEdit *snapshotSearchInput;
    QComboBox *snapshotDateFilter;
    QPushButton *clearSnapshotFiltersButton;

    // Snapshot comparison
    QComboBox *olderSnapshotCombo;
    QComboBox *newerSnapshotCombo;
    QPushButton *compareSnapshotsButton;
    QPushButton *refreshComparisonSnapshotsButton;
    QLabel *addedCountLabel;
    QLabel *deletedCountLabel;
    QLabel *modifiedCountLabel;
    QLabel *unchangedCountLabel;
    QLabel *comparisonStatusLabel;
    QTableWidget *comparisonResultsTable;
    // Page navigation
QStackedWidget *pageStack;
QPushButton *dashboardButton;
QPushButton *newBackupButton;
QPushButton *backupsButton;
QPushButton *restoreButton;
QPushButton *settingsButton;

    // Background backup thread
    QThread *backupThread;
    QThread *comparisonThread;

    // Restore GUI and background worker
    QComboBox *restoreSnapshotCombo;
    QLineEdit *restoreDestinationInput;
    QPushButton *browseRestoreDestinationButton;
    QPushButton *startRestoreButton;
    QProgressBar *restoreProgressBar;
    QLabel *restoreStatusLabel;
    QLabel *restoreSummaryLabel;
    QThread *restoreThread;
    QThread *deleteThread;
};

}

#endif
