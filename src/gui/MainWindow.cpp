#include <QDebug>
#include <QPointer>
#include <algorithm>
#include "core/BackupEngine.h"
#include "core/RestoreEngine.h"
#include "database/DatabaseManager.h"
#include "storage/ChunkStorage.h"
#include "storage/SnapshotDeleter.h"
#include "storage/BackupSizeCalculator.h"
#include "core/ChunkIndex.h"
#include "core/SnapshotComparator.h"
#include <QTableWidget>
#include <QHeaderView>
#include <QListWidget>
#include <QListWidgetItem>
#include <QDateTime>
#include <QTimer>
#include <QStyle>

#include <QScrollArea>
#include <QTabWidget>
#include <QSplitter>
#include <QStackedWidget>
#include <QThread>
#include <QMetaObject>

#include <QLineEdit>
#include <QComboBox>
#include <QProgressBar>
#include "gui/MainWindow.h"

#include "gui/FileSelectionWidget.h"
#include "gui/PopupDialog.h"

#include <QFileDialog>
#include <QInputDialog>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QWidget>

namespace bv {

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      vaultPathLabel(nullptr),
      dashboardVaultPathLabel(nullptr),
      chooseVaultButton(nullptr),
      resetVaultButton(nullptr),
      fileSelectionWidget(nullptr),
      snapshotNameInput(nullptr),
      startBackupButton(nullptr),
backupProgressBar(nullptr),
backupStatusLabel(nullptr),
backupCurrentFileLabel(nullptr),
backupFilesLabel(nullptr),
backupBytesLabel(nullptr),
      storageUsedLabel(nullptr),
      originalSizeLabel(nullptr),
      spaceSavedLabel(nullptr),
      snapshotCountLabel(nullptr),
      storageProgressBar(nullptr),
      refreshStorageButton(nullptr),
      storageThread(nullptr),
            snapshotListWidget(nullptr),
      snapshotFilesWidget(nullptr),
      refreshSnapshotsButton(nullptr),
      deleteSnapshotButton(nullptr),
     snapshotSearchInput(nullptr),
     snapshotDateFilter(nullptr),
     clearSnapshotFiltersButton(nullptr),
      olderSnapshotCombo(nullptr),
      newerSnapshotCombo(nullptr),
      compareSnapshotsButton(nullptr),
      refreshComparisonSnapshotsButton(nullptr),
      addedCountLabel(nullptr),
      deletedCountLabel(nullptr),
      modifiedCountLabel(nullptr),
      unchangedCountLabel(nullptr),
      comparisonStatusLabel(nullptr),
      comparisonResultsTable(nullptr),
      pageStack(nullptr),
      dashboardButton(nullptr),
      newBackupButton(nullptr),
      backupsButton(nullptr),
      restoreButton(nullptr),
      settingsButton(nullptr),
      backupThread(nullptr),
      comparisonThread(nullptr),
      restoreSnapshotCombo(nullptr),
      restoreDestinationInput(nullptr),
      browseRestoreDestinationButton(nullptr),
      startRestoreButton(nullptr),
      restoreProgressBar(nullptr),
      restoreStatusLabel(nullptr),
      restoreSummaryLabel(nullptr),
      restoreThread(nullptr),
      deleteThread(nullptr)
{
    setupUi();
    setupStyles();
    updateVaultLocation();
    refreshStorageUsage();

    setWindowTitle("BackupVault");
    resize(1150, 820);
    setMinimumSize(900, 520);
}

MainWindow::~MainWindow()
{
    if (restoreThread != nullptr) {
        restoreThread->wait();
        delete restoreThread;
        restoreThread = nullptr;
    }

    if (comparisonThread != nullptr) {
        comparisonThread->wait();
        delete comparisonThread;
        comparisonThread = nullptr;
    }

    if (storageThread != nullptr) {
        storageThread->wait();
        delete storageThread;
        storageThread = nullptr;
    }

    if (backupThread != nullptr) {
        backupThread->wait();
        delete backupThread;
        backupThread = nullptr;
    }
    if (deleteThread != nullptr) {
        deleteThread->wait();
        delete deleteThread;
        deleteThread = nullptr;
    }
}

void MainWindow::setupUi()
{
    QWidget *centralWidget = new QWidget(this);
    setCentralWidget(centralWidget);

    QHBoxLayout *windowLayout = new QHBoxLayout(centralWidget);
    windowLayout->setContentsMargins(0, 0, 0, 0);
    windowLayout->setSpacing(0);

    // ---------------- Sidebar ----------------

    QFrame *sidebar = new QFrame;
    sidebar->setObjectName("sidebar");
    sidebar->setFixedWidth(220);

    QVBoxLayout *sidebarLayout = new QVBoxLayout(sidebar);
    sidebarLayout->setContentsMargins(22, 28, 22, 22);
    sidebarLayout->setSpacing(20);

    QLabel *brandLabel = new QLabel("BackupVault");
    brandLabel->setObjectName("brandLabel");

    QLabel *brandSubtitle = new QLabel("SECURE BACKUP MANAGER");
    brandSubtitle->setObjectName("brandSubtitle");

    sidebarLayout->addWidget(brandLabel);
    sidebarLayout->addWidget(brandSubtitle);
    sidebarLayout->addSpacing(30);

    QLabel *navigationLabel = new QLabel("WORKSPACE");
    navigationLabel->setObjectName("sectionLabel");
    sidebarLayout->addWidget(navigationLabel);

    dashboardButton = new QPushButton("Dashboard");
    dashboardButton->setObjectName("activeNavigation");
    dashboardButton->setCursor(Qt::PointingHandCursor);
    sidebarLayout->addWidget(dashboardButton);

    newBackupButton = new QPushButton("New Backup");
    newBackupButton->setObjectName("navigationLabel");
    newBackupButton->setCursor(Qt::PointingHandCursor);
    sidebarLayout->addWidget(newBackupButton);

    backupsButton = new QPushButton("Backups");
    backupsButton->setObjectName("navigationLabel");
    backupsButton->setCursor(Qt::PointingHandCursor);
    sidebarLayout->addWidget(backupsButton);

    restoreButton = new QPushButton("Restore");
    restoreButton->setObjectName("navigationLabel");
    restoreButton->setCursor(Qt::PointingHandCursor);
    sidebarLayout->addWidget(restoreButton);

    settingsButton = new QPushButton("Settings");
    settingsButton->setObjectName("navigationLabel");
    settingsButton->setCursor(Qt::PointingHandCursor);
    sidebarLayout->addWidget(settingsButton);

    sidebarLayout->addStretch();

    QLabel *versionLabel = new QLabel("BackupVault  |  v0.1");
    versionLabel->setObjectName("versionLabel");
    sidebarLayout->addWidget(versionLabel);

    // ---------------- Main content ----------------

    QWidget *content = new QWidget;
    content->setObjectName("content");

    QVBoxLayout *contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(32, 24, 32, 20);   // was 36, 30, 36, 26
    contentLayout->setSpacing(16);

    // Header
    QHBoxLayout *headerLayout = new QHBoxLayout;

    QVBoxLayout *headingLayout = new QVBoxLayout;
    headingLayout->setSpacing(5);

    QLabel *pageTitle = new QLabel("Dashboard");
    pageTitle->setObjectName("pageTitle");

    QLabel *pageSubtitle = new QLabel(
        "Manage your storage and prepare your next backup."
    );
    pageSubtitle->setObjectName("pageSubtitle");

    headingLayout->addWidget(pageTitle);
    headingLayout->addWidget(pageSubtitle);

    headerLayout->addLayout(headingLayout);
    headerLayout->addStretch();

    QLabel *statusLabel = new QLabel(QStringLiteral("\u2713  SYSTEM READY"));
    statusLabel->setObjectName("systemStatus");
    statusLabel->setMaximumHeight(34);
    statusLabel->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    statusLabel->setAlignment(Qt::AlignCenter);
    headerLayout->addWidget(statusLabel);

    contentLayout->addLayout(headerLayout);

    // Current vault location card
    QFrame *vaultCard = new QFrame;
    vaultCard->setObjectName("card");

    QVBoxLayout *vaultLayout = new QVBoxLayout(vaultCard);
    vaultLayout->setContentsMargins(22, 16, 22, 16);
    vaultLayout->setSpacing(10);

    QLabel *vaultHeading = new QLabel("Current Vault Location");
    vaultHeading->setObjectName("cardTitle");

    QLabel *vaultDescription = new QLabel(
        "Your backup database and stored chunks are located here."
    );
    vaultDescription->setObjectName("cardDescription");

    dashboardVaultPathLabel = new QLabel;
    dashboardVaultPathLabel->setObjectName("vaultPath");
    dashboardVaultPathLabel->setWordWrap(true);
    dashboardVaultPathLabel->setMinimumHeight(42);

    vaultLayout->addWidget(vaultHeading);
    vaultLayout->addWidget(vaultDescription);
    vaultLayout->addWidget(dashboardVaultPathLabel);

    contentLayout->addWidget(vaultCard);
        // Dashboard statistics
    storageUsedLabel = new QLabel("Calculating...");
    originalSizeLabel = new QLabel("Calculating...");
    spaceSavedLabel = new QLabel("Calculating...");
    snapshotCountLabel = new QLabel("Calculating...");

    QHBoxLayout *statisticsLayout = new QHBoxLayout;
    statisticsLayout->setSpacing(14);

    auto createStatCard = [](const QString &heading, QLabel *valueLabel) {
        QFrame *statCard = new QFrame;
        statCard->setObjectName("statCard");
        statCard->setMaximumHeight(105);
        statCard->setMinimumHeight(90);

        QVBoxLayout *statLayout = new QVBoxLayout(statCard);
        statLayout->setContentsMargins(16, 12, 16, 12);
        statLayout->setSpacing(5);

        QLabel *headingLabel = new QLabel(heading);
        headingLabel->setObjectName("statHeading");

        valueLabel->setObjectName("statValue");
        valueLabel->setWordWrap(true);

        statLayout->addWidget(headingLabel);
        statLayout->addWidget(valueLabel);


        return statCard;
    };

    statisticsLayout->addWidget(
        createStatCard("STORAGE USED", storageUsedLabel), 1
    );
    statisticsLayout->addWidget(
        createStatCard("ORIGINAL DATA", originalSizeLabel), 1
    );
    statisticsLayout->addWidget(
        createStatCard("SPACE SAVED", spaceSavedLabel), 1
    );
    statisticsLayout->addWidget(
        createStatCard("SNAPSHOTS", snapshotCountLabel), 1
    );

    contentLayout->addLayout(statisticsLayout);

    // Storage Usage card
    QFrame *storageCard = new QFrame;
    storageCard->setObjectName("card");

    QVBoxLayout *storageLayout = new QVBoxLayout(storageCard);
    storageLayout->setContentsMargins(22, 16, 22, 16);
    storageLayout->setSpacing(10);

    QHBoxLayout *storageHeaderLayout = new QHBoxLayout;

    QLabel *storageHeading = new QLabel("Storage Usage");
    storageHeading->setObjectName("cardTitle");

    refreshStorageButton = new QPushButton("Refresh");
    refreshStorageButton->setObjectName("secondaryButton");
    refreshStorageButton->setCursor(Qt::PointingHandCursor);

    storageHeaderLayout->addWidget(storageHeading);
    storageHeaderLayout->addStretch();
    storageHeaderLayout->addWidget(refreshStorageButton);

    QLabel *storageDescription = new QLabel(
        "Compare the space occupied by your stored data with its original size."
    );
    storageDescription->setObjectName("cardDescription");

    storageProgressBar = new QProgressBar;
    storageProgressBar->setRange(0, 100);
    storageProgressBar->setValue(0);
    storageProgressBar->setFormat("Stored vs original: %p%");
    storageProgressBar->setTextVisible(true);

    storageLayout->addLayout(storageHeaderLayout);
    storageLayout->addWidget(storageDescription);
    storageLayout->addWidget(storageProgressBar);

    contentLayout->addWidget(storageCard);

    connect(
        refreshStorageButton,
        &QPushButton::clicked,
        this,
        &MainWindow::refreshStorageUsage
    );

    // ---------------- New Backup page ----------------
    QWidget *newBackupPage = new QWidget;
    newBackupPage->setObjectName("content");

    QVBoxLayout *newBackupLayout = new QVBoxLayout(newBackupPage);
    newBackupLayout->setContentsMargins(32, 24, 32, 20);
    newBackupLayout->setSpacing(16);

    QLabel *newBackupTitle = new QLabel("New Backup");
    newBackupTitle->setObjectName("pageTitle");

    QLabel *newBackupSubtitle = new QLabel(
        "Select files and folders, then create a secure snapshot."
    );
    newBackupSubtitle->setObjectName("pageSubtitle");

    newBackupLayout->addWidget(newBackupTitle);
    newBackupLayout->addWidget(newBackupSubtitle);

    // ---------------- Settings page ----------------
    QWidget *settingsPage = new QWidget;
    settingsPage->setObjectName("content");

    QVBoxLayout *settingsLayout = new QVBoxLayout(settingsPage);
    settingsLayout->setContentsMargins(32, 24, 32, 20);
    settingsLayout->setSpacing(16);

    QLabel *settingsTitle = new QLabel("Settings");
    settingsTitle->setObjectName("pageTitle");

    QLabel *settingsSubtitle = new QLabel(
        "Application information and storage management."
    );
    settingsSubtitle->setObjectName("pageSubtitle");

    settingsLayout->addWidget(settingsTitle);
    settingsLayout->addWidget(settingsSubtitle);

    QFrame *applicationCard = new QFrame;
    applicationCard->setObjectName("card");

    QVBoxLayout *applicationLayout = new QVBoxLayout(applicationCard);
    applicationLayout->setContentsMargins(22, 18, 22, 18);
    applicationLayout->setSpacing(10);

    QLabel *applicationHeading = new QLabel("Application information");
    applicationHeading->setObjectName("cardTitle");

    QLabel *applicationDescription = new QLabel(
        "BackupVault  |  Version 0.1\n"
        "Secure backup storage and snapshot management."
    );
    applicationDescription->setObjectName("cardDescription");
    applicationDescription->setWordWrap(true);

    applicationLayout->addWidget(applicationHeading);
    applicationLayout->addWidget(applicationDescription);

    settingsLayout->addWidget(applicationCard);

    QFrame *settingsStorageCard = new QFrame;
    settingsStorageCard->setObjectName("card");

    QVBoxLayout *settingsStorageLayout =
        new QVBoxLayout(settingsStorageCard);
    settingsStorageLayout->setContentsMargins(22, 18, 22, 18);
    settingsStorageLayout->setSpacing(10);

    QLabel *settingsStorageHeading = new QLabel("Vault Storage Location");
    settingsStorageHeading->setObjectName("cardTitle");

    QLabel *settingsStorageDescription = new QLabel(
        "Choose where BackupVault stores its database and backup chunks."
    );
    settingsStorageDescription->setObjectName("cardDescription");
    settingsStorageDescription->setWordWrap(true);

    vaultPathLabel = new QLabel;
    vaultPathLabel->setObjectName("vaultPath");
    vaultPathLabel->setWordWrap(true);
    vaultPathLabel->setMinimumHeight(52);

    QHBoxLayout *vaultSettingsButtonLayout = new QHBoxLayout;
    vaultSettingsButtonLayout->setSpacing(10);

    chooseVaultButton = new QPushButton("Choose Location");
    chooseVaultButton->setObjectName("primaryButton");
    chooseVaultButton->setCursor(Qt::PointingHandCursor);

    resetVaultButton = new QPushButton("Use Default");
    resetVaultButton->setObjectName("secondaryButton");
    resetVaultButton->setCursor(Qt::PointingHandCursor);
    resetVaultButton->setToolTip(
        "Restore the default backup storage location."
    );

    vaultSettingsButtonLayout->addWidget(resetVaultButton);
    vaultSettingsButtonLayout->addWidget(chooseVaultButton);
    vaultSettingsButtonLayout->addStretch();

    QLabel *vaultSafetyNote = new QLabel(
        "Changing the location does not move or delete backups stored "
        "in the previous location."
    );
    vaultSafetyNote->setObjectName("cardDescription");
    vaultSafetyNote->setWordWrap(true);

    settingsStorageLayout->addWidget(settingsStorageHeading);
    settingsStorageLayout->addWidget(settingsStorageDescription);
    settingsStorageLayout->addWidget(vaultPathLabel);
    settingsStorageLayout->addLayout(vaultSettingsButtonLayout);
    settingsStorageLayout->addWidget(vaultSafetyNote);
    settingsLayout->addWidget(settingsStorageCard);
    settingsLayout->addStretch();
    // File selection card
    QFrame *selectionCard = new QFrame;
    selectionCard->setObjectName("card");

    QVBoxLayout *selectionLayout = new QVBoxLayout(selectionCard);
    selectionLayout->setContentsMargins(22, 16, 22, 16);
    selectionLayout->setSpacing(10);

    QLabel *selectionHeading = new QLabel("Backup sources");
    selectionHeading->setObjectName("cardTitle");

    QLabel *selectionDescription = new QLabel(
        "Add the files and folders you want to include in your backup."
    );
    selectionDescription->setObjectName("cardDescription");

    fileSelectionWidget = new FileSelectionWidget;
    fileSelectionWidget->setMaximumHeight(270);

    selectionLayout->addWidget(selectionHeading);
    selectionLayout->addWidget(selectionDescription);
    selectionLayout->addWidget(fileSelectionWidget, 1);

    // Snapshot name input
    snapshotNameInput = new QLineEdit;
    snapshotNameInput->setPlaceholderText("Enter snapshot name...");
    snapshotNameInput->setMinimumHeight(40);

    selectionLayout->addWidget(snapshotNameInput);

    // Start backup button
    startBackupButton = new QPushButton("Start Backup");
    startBackupButton->setObjectName("primaryButton");
    startBackupButton->setMinimumHeight(44);
    startBackupButton->setCursor(Qt::PointingHandCursor);

    selectionLayout->addWidget(startBackupButton);

    // Backup progress bar
    backupProgressBar = new QProgressBar;
    backupProgressBar->setRange(0, 100);
    backupProgressBar->setValue(0);
    backupProgressBar->setTextVisible(true);

    selectionLayout->addWidget(backupProgressBar);
    // Backup progress information
backupStatusLabel = new QLabel("Status: Ready");
backupCurrentFileLabel = new QLabel("Current file: None");
backupFilesLabel = new QLabel("Files: 0 / 0");
backupBytesLabel = new QLabel("Data: 0 B / 0 B");

backupStatusLabel->setObjectName("cardDescription");
backupCurrentFileLabel->setObjectName("cardDescription");
backupFilesLabel->setObjectName("cardDescription");
backupBytesLabel->setObjectName("cardDescription");

selectionLayout->addWidget(backupStatusLabel);
selectionLayout->addWidget(backupCurrentFileLabel);
selectionLayout->addWidget(backupFilesLabel);
selectionLayout->addWidget(backupBytesLabel);

    newBackupLayout->addWidget(selectionCard);
    newBackupLayout->addStretch();

    // ---------------- Backups page ----------------

    QWidget *backupsPage = new QWidget;
    backupsPage->setObjectName("content");

    QVBoxLayout *backupsLayout = new QVBoxLayout(backupsPage);
    backupsLayout->setContentsMargins(32, 24, 32, 20);
    backupsLayout->setSpacing(16);

    QLabel *backupsTitle = new QLabel("Backups");
    backupsTitle->setObjectName("pageTitle");

    QLabel *backupsSubtitle = new QLabel(
        "Browse your previous backups and compare snapshots."
    );
    backupsSubtitle->setObjectName("pageSubtitle");

    backupsLayout->addWidget(backupsTitle);
    backupsLayout->addWidget(backupsSubtitle);

    // Main History and Compare tabs
    QTabWidget *backupsTabs = new QTabWidget;
    backupsTabs->setDocumentMode(true);

    // ================= History tab =================

    QWidget *historyTab = new QWidget;
    QVBoxLayout *historyLayout = new QVBoxLayout(historyTab);
    historyLayout->setContentsMargins(12, 12, 12, 12);

    QFrame *historyCard = new QFrame;
    historyCard->setObjectName("card");

    QVBoxLayout *historyCardLayout = new QVBoxLayout(historyCard);
    historyCardLayout->setContentsMargins(22, 18, 22, 18);
    historyCardLayout->setSpacing(12);

    QLabel *historyTitle = new QLabel("Snapshot History");
    historyTitle->setObjectName("cardTitle");

    QLabel *historyDescription = new QLabel(
        "Select a snapshot to view its contents. Select two snapshots to compare them."
    );
    historyDescription->setObjectName("cardDescription");
    historyDescription->setWordWrap(true);

    // Snapshot search and date filters
    QHBoxLayout *filterLayout = new QHBoxLayout;

    snapshotSearchInput = new QLineEdit;
    snapshotSearchInput->setPlaceholderText("Search snapshots by name...");
    snapshotSearchInput->setClearButtonEnabled(true);

    snapshotDateFilter = new QComboBox;
    snapshotDateFilter->addItem("All Dates", "all");
    snapshotDateFilter->addItem("Today", "today");
    snapshotDateFilter->addItem("Last 7 Days", "7");
    snapshotDateFilter->addItem("Last 30 Days", "30");

    clearSnapshotFiltersButton = new QPushButton("Clear Filters");
    clearSnapshotFiltersButton->setObjectName("secondaryButton");

    filterLayout->addWidget(snapshotSearchInput, 2);
    filterLayout->addWidget(snapshotDateFilter, 1);
    filterLayout->addWidget(clearSnapshotFiltersButton);

    // History action buttons
    QHBoxLayout *historyActionLayout = new QHBoxLayout;

    refreshSnapshotsButton = new QPushButton("Refresh History");
    refreshSnapshotsButton->setObjectName("secondaryButton");

    deleteSnapshotButton = new QPushButton("Delete Snapshot");
    deleteSnapshotButton->setObjectName("secondaryButton");
    deleteSnapshotButton->setEnabled(false);

    historyActionLayout->addWidget(refreshSnapshotsButton);
    historyActionLayout->addStretch();
    historyActionLayout->addWidget(deleteSnapshotButton);

    // Master/detail horizontal splitter
    QSplitter *historySplitter = new QSplitter(Qt::Horizontal);
    historySplitter->setChildrenCollapsible(false);

    snapshotListWidget = new QListWidget;
    snapshotListWidget->setSelectionMode(
        QAbstractItemView::ExtendedSelection
    );
    snapshotListWidget->setMinimumWidth(220);

    QFrame *contentsPanel = new QFrame;
    contentsPanel->setObjectName("card");

    QVBoxLayout *contentsLayout = new QVBoxLayout(contentsPanel);
    contentsLayout->setContentsMargins(16, 14, 16, 14);
    contentsLayout->setSpacing(10);

    QLabel *contentsTitle = new QLabel("Snapshot Contents");
    contentsTitle->setObjectName("cardTitle");

    snapshotFilesWidget = new QListWidget;

    contentsLayout->addWidget(contentsTitle);
    contentsLayout->addWidget(snapshotFilesWidget, 1);

    QFrame *snapshotListPanel = new QFrame;
    snapshotListPanel->setObjectName("card");

    QVBoxLayout *snapshotListLayout =
        new QVBoxLayout(snapshotListPanel);
    snapshotListLayout->setContentsMargins(12, 12, 12, 12);
    snapshotListLayout->addWidget(snapshotListWidget);

    historySplitter->addWidget(snapshotListPanel);
    historySplitter->addWidget(contentsPanel);
    historySplitter->setStretchFactor(0, 1);
    historySplitter->setStretchFactor(1, 2);
    historySplitter->setSizes({300, 600});

    historyCardLayout->addWidget(historyTitle);
    historyCardLayout->addWidget(historyDescription);
    historyCardLayout->addLayout(filterLayout);
    historyCardLayout->addLayout(historyActionLayout);
    historyCardLayout->addWidget(historySplitter, 1);

    historyLayout->addWidget(historyCard, 1);

    backupsTabs->addTab(historyTab, "History");

    // ================= Compare tab =================

    QWidget *comparisonTab = new QWidget;
    QVBoxLayout *comparisonTabLayout =
        new QVBoxLayout(comparisonTab);
    comparisonTabLayout->setContentsMargins(12, 12, 12, 12);

    QFrame *comparisonCard = new QFrame;
    comparisonCard->setObjectName("card");

    QVBoxLayout *comparisonLayout =
        new QVBoxLayout(comparisonCard);
    comparisonLayout->setContentsMargins(22, 18, 22, 18);
    comparisonLayout->setSpacing(12);

// Compact snapshot selection controls
    olderSnapshotCombo = new QComboBox;
    olderSnapshotCombo->setObjectName("snapshotSelectionCombo");
    olderSnapshotCombo->setMinimumHeight(38);
    olderSnapshotCombo->setMinimumWidth(0);

    newerSnapshotCombo = new QComboBox;
    newerSnapshotCombo->setObjectName("snapshotSelectionCombo");
    newerSnapshotCombo->setMinimumHeight(38);
    newerSnapshotCombo->setMinimumWidth(0);

    QLabel *olderSnapshotLabel = new QLabel("OLDER SNAPSHOT");
    olderSnapshotLabel->setObjectName("snapshotFieldLabel");

    QLabel *newerSnapshotLabel = new QLabel("NEWER SNAPSHOT");
    newerSnapshotLabel->setObjectName("snapshotFieldLabel");

    QVBoxLayout *olderSelectionLayout = new QVBoxLayout;
    olderSelectionLayout->setSpacing(4);
    olderSelectionLayout->addWidget(olderSnapshotLabel);
    olderSelectionLayout->addWidget(olderSnapshotCombo);

    QVBoxLayout *newerSelectionLayout = new QVBoxLayout;
    newerSelectionLayout->setSpacing(4);
    newerSelectionLayout->addWidget(newerSnapshotLabel);
    newerSelectionLayout->addWidget(newerSnapshotCombo);

    QLabel *snapshotDirectionLabel = new QLabel("VS");
    snapshotDirectionLabel->setObjectName("snapshotFieldLabel");
    snapshotDirectionLabel->setAlignment(Qt::AlignCenter);

    compareSnapshotsButton = new QPushButton("Compare");
    compareSnapshotsButton->setObjectName("primaryButton");
    compareSnapshotsButton->setMinimumHeight(38);

    refreshComparisonSnapshotsButton =
        new QPushButton("Refresh");
    refreshComparisonSnapshotsButton->setObjectName("secondaryButton");
    refreshComparisonSnapshotsButton->setMinimumHeight(38);

    QHBoxLayout *snapshotPairLayout = new QHBoxLayout;
    snapshotPairLayout->setSpacing(10);
    snapshotPairLayout->addLayout(olderSelectionLayout, 1);
    snapshotPairLayout->addWidget(snapshotDirectionLabel);
    snapshotPairLayout->addLayout(newerSelectionLayout, 1);
    snapshotPairLayout->addWidget(compareSnapshotsButton);
    snapshotPairLayout->addWidget(refreshComparisonSnapshotsButton);
    // Comparison summary counters
    QHBoxLayout *comparisonSummaryLayout = new QHBoxLayout;

    addedCountLabel = new QLabel("Added: 0");
    deletedCountLabel = new QLabel("Deleted: 0");
    modifiedCountLabel = new QLabel("Modified: 0");
    unchangedCountLabel = new QLabel("Unchanged: 0");

    comparisonSummaryLayout->addWidget(addedCountLabel);
    comparisonSummaryLayout->addWidget(deletedCountLabel);
    comparisonSummaryLayout->addWidget(modifiedCountLabel);
    comparisonSummaryLayout->addWidget(unchangedCountLabel);
    comparisonSummaryLayout->addStretch();

    // Comparison status
    comparisonStatusLabel = new QLabel(
        "Select two snapshots to compare."
    );
    comparisonStatusLabel->setObjectName("cardDescription");
    comparisonStatusLabel->setWordWrap(true);

    // Comparison results table
    comparisonResultsTable = new QTableWidget(0, 4);
    comparisonResultsTable->setHorizontalHeaderLabels(
        {"Change", "File Path", "Old Size", "New Size"}
    );

    comparisonResultsTable->horizontalHeader()->setSectionResizeMode(
        0, QHeaderView::ResizeToContents
    );
    comparisonResultsTable->horizontalHeader()->setSectionResizeMode(
        1, QHeaderView::Stretch
    );
    comparisonResultsTable->horizontalHeader()->setSectionResizeMode(
        2, QHeaderView::ResizeToContents
    );
    comparisonResultsTable->horizontalHeader()->setSectionResizeMode(
        3, QHeaderView::ResizeToContents
    );

    comparisonResultsTable->setEditTriggers(
        QAbstractItemView::NoEditTriggers
    );
    comparisonResultsTable->setSelectionBehavior(
        QAbstractItemView::SelectRows
    );
    comparisonResultsTable->setAlternatingRowColors(true);

    comparisonLayout->addLayout(snapshotPairLayout);
    comparisonLayout->addLayout(comparisonSummaryLayout);
    comparisonLayout->addWidget(comparisonStatusLabel);
    comparisonLayout->addWidget(comparisonResultsTable, 1);

    comparisonTabLayout->addWidget(comparisonCard, 1);

    backupsTabs->addTab(comparisonTab, "Compare");

        backupsLayout->addWidget(backupsTabs, 1);
// ---------------- Restore page ----------------

QWidget *restorePage = new QWidget;
restorePage->setObjectName("content");

QVBoxLayout *restorePageLayout = new QVBoxLayout(restorePage);
restorePageLayout->setContentsMargins(32, 24, 32, 20);
restorePageLayout->setSpacing(16);

// Page heading
QLabel *restorePageTitle = new QLabel("Restore Backup");
restorePageTitle->setObjectName("pageTitle");

QLabel *restorePageDescription = new QLabel(
    "Select a completed snapshot and restore your files to a new folder."
);
restorePageDescription->setObjectName("pageSubtitle");

restorePageLayout->addWidget(restorePageTitle);
restorePageLayout->addWidget(restorePageDescription);

// Restore card
QFrame *restoreCard = new QFrame;
restoreCard->setObjectName("card");

QVBoxLayout *restoreCardLayout = new QVBoxLayout(restoreCard);
restoreCardLayout->setContentsMargins(22, 20, 22, 20);
restoreCardLayout->setSpacing(14);

QLabel *restoreCardTitle = new QLabel("Restore from snapshot");
restoreCardTitle->setObjectName("cardTitle");

QLabel *restoreSnapshotLabel = new QLabel("Select snapshot");
restoreSnapshotLabel->setObjectName("cardDescription");

restoreSnapshotCombo = new QComboBox;
restoreSnapshotCombo->setMinimumHeight(38);
restoreSnapshotCombo->setPlaceholderText("Select a completed snapshot");

QLabel *restoreDestinationLabel = new QLabel("Destination folder");
restoreDestinationLabel->setObjectName("cardDescription");

QHBoxLayout *restoreDestinationLayout = new QHBoxLayout;
restoreDestinationLayout->setSpacing(10);

restoreDestinationInput = new QLineEdit;
restoreDestinationInput->setPlaceholderText(
    "Choose a new folder for restored files..."
);

browseRestoreDestinationButton = new QPushButton("Browse");
browseRestoreDestinationButton->setObjectName("secondaryButton");
browseRestoreDestinationButton->setCursor(Qt::PointingHandCursor);

restoreDestinationLayout->addWidget(restoreDestinationInput, 1);
restoreDestinationLayout->addWidget(browseRestoreDestinationButton);

startRestoreButton = new QPushButton("Restore Backup");
startRestoreButton->setObjectName("primaryButton");
startRestoreButton->setCursor(Qt::PointingHandCursor);

restoreProgressBar = new QProgressBar;
restoreProgressBar->setRange(0, 0);
restoreProgressBar->setTextVisible(false);
restoreProgressBar->setVisible(false);

restoreStatusLabel = new QLabel("Select a snapshot and destination to begin.");
restoreStatusLabel->setObjectName("cardDescription");
restoreStatusLabel->setWordWrap(true);

restoreSummaryLabel = new QLabel;
restoreSummaryLabel->setObjectName("cardDescription");
restoreSummaryLabel->setWordWrap(true);

restoreCardLayout->addWidget(restoreCardTitle);
restoreCardLayout->addWidget(restoreSnapshotLabel);
restoreCardLayout->addWidget(restoreSnapshotCombo);
restoreCardLayout->addWidget(restoreDestinationLabel);
restoreCardLayout->addLayout(restoreDestinationLayout);
restoreCardLayout->addWidget(startRestoreButton);
restoreCardLayout->addWidget(restoreProgressBar);
restoreCardLayout->addWidget(restoreStatusLabel);
restoreCardLayout->addWidget(restoreSummaryLabel);

restorePageLayout->addWidget(restoreCard);
restorePageLayout->addStretch();
// Create page navigation container
pageStack = new QStackedWidget;

auto makeScrollablePage = [](QWidget *page) -> QScrollArea * {
    QScrollArea *area = new QScrollArea;
    area->setObjectName("contentScroll");
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(page);
    return area;
};

pageStack->addWidget(makeScrollablePage(content));
pageStack->addWidget(backupsPage);
pageStack->addWidget(makeScrollablePage(restorePage));
pageStack->addWidget(makeScrollablePage(newBackupPage));
pageStack->addWidget(makeScrollablePage(settingsPage));

pageStack->setCurrentIndex(0);

windowLayout->addWidget(sidebar);
windowLayout->addWidget(pageStack, 1);

    connect(
        chooseVaultButton,
        &QPushButton::clicked,
        this,
        &MainWindow::chooseVaultFolder
    );

    connect(
        resetVaultButton,
        &QPushButton::clicked,
        this,
        &MainWindow::resetVaultFolder
    );

    connect(
        startBackupButton,
        &QPushButton::clicked,
        this,
        &MainWindow::startBackup
    );

    connect(
        refreshSnapshotsButton,
        &QPushButton::clicked,
        this,
        &MainWindow::refreshSnapshotHistory
    );

    connect(deleteSnapshotButton, &QPushButton::clicked, this, &MainWindow::deleteSelectedSnapshot);

    connect(
        compareSnapshotsButton,
        &QPushButton::clicked,
        this,
        &MainWindow::compareSnapshots
    );

    connect(
        refreshComparisonSnapshotsButton,
        &QPushButton::clicked,
        this,
        &MainWindow::refreshSnapshotHistory
    );

    // Apply filters whenever search text changes
    connect(
        snapshotSearchInput,
        &QLineEdit::textChanged,
        this,
        [this](const QString &) {
            applySnapshotFilters();
        }
    );

    // Apply filters whenever date selection changes
    connect(
        snapshotDateFilter,
        &QComboBox::currentIndexChanged,
        this,
        [this](int) {
            applySnapshotFilters();
        }
    );

    // Reset both filters
    connect(
        clearSnapshotFiltersButton,
        &QPushButton::clicked,
        this,
        [this]() {
            snapshotSearchInput->clear();
            snapshotDateFilter->setCurrentIndex(0);
            applySnapshotFilters();
        }
    );

        // Shared page navigation
    auto navigateToPage = [this](int pageIndex)
    {
        pageStack->setCurrentIndex(pageIndex);

        QList<QPushButton*> navigationButtons = {
            dashboardButton,
            backupsButton,
            restoreButton,
            newBackupButton,
            settingsButton
        };

        for (int i = 0; i < navigationButtons.size(); ++i) {
            QPushButton *button = navigationButtons.at(i);

            button->setObjectName(
                i == pageIndex ? "activeNavigation" : "navigationLabel"
            );

            button->style()->unpolish(button);
            button->style()->polish(button);
        }
    };

    connect(dashboardButton, &QPushButton::clicked,
            this, [navigateToPage]() {
        navigateToPage(0);
    });

    connect(backupsButton, &QPushButton::clicked,
            this, [this, navigateToPage]() {
        navigateToPage(1);
        refreshSnapshotHistory();
    });

    connect(restoreButton, &QPushButton::clicked,
            this, [this, navigateToPage]() {
        navigateToPage(2);
        refreshRestoreSnapshots();
    });

    connect(newBackupButton, &QPushButton::clicked,
            this, [this, navigateToPage]() {
        navigateToPage(3);


    });

    connect(settingsButton, &QPushButton::clicked,
            this, [navigateToPage]() {
        navigateToPage(4);
    });
    connect(
        browseRestoreDestinationButton,
        &QPushButton::clicked,
        this,
        &MainWindow::chooseRestoreDestination
    );

    connect(
        startRestoreButton,
        &QPushButton::clicked,
        this,
        &MainWindow::startRestore
    );

    connect(
        snapshotListWidget,
        &QListWidget::currentItemChanged,
        this,
        [this](QListWidgetItem *current, QListWidgetItem *)
        {
            Q_UNUSED(current);
            showSelectedSnapshotFiles();
        }
    );
    connect(
        snapshotListWidget,
        &QListWidget::itemSelectionChanged,
        this,
        [this]()
        {
            const bool oneSelected =
                snapshotListWidget->selectedItems().size() == 1;

            const bool workersIdle =
                backupThread == nullptr &&
                storageThread == nullptr &&
                comparisonThread == nullptr &&
                restoreThread == nullptr &&
                deleteThread == nullptr;

            deleteSnapshotButton->setEnabled(
                oneSelected && workersIdle
            );
        }
    );

    refreshSnapshotHistory();

    statusBar()->showMessage("Ready");
}

void MainWindow::setupStyles()
{
    setStyleSheet(R"(
        QMainWindow {
            background-color: #F3F6FB;
        }

        QWidget#content {
            background-color: #F3F6FB;
        }

        QScrollArea#contentScroll {
            background-color: #F3F6FB;
            border: none;
        }

        QFrame#sidebar {
            background-color: #17243A;
            border: none;
        }

        QLabel#brandLabel {
            color: #FFFFFF;
            font-size: 21px;
            font-weight: 700;
        }

        QLabel#brandSubtitle {
            color: #91A4BD;
            font-size: 9px;
            font-weight: 600;
            letter-spacing: 1px;
        }

        QLabel#sectionLabel {
            color: #8295AF;
            font-size: 10px;
            font-weight: 700;
        }

        QPushButton#activeNavigation {
            background-color: #29466B;
            color: #FFFFFF;
            border: 1px solid #54769D;
            padding: 12px 14px;
            border-radius: 7px;
            text-align: left;
            font-size: 13px;
            font-weight: 600;
        }

        QPushButton#navigationLabel {
            background-color: transparent;
            color: #B6C4D6;
            border: 1px solid transparent;
            padding: 12px 14px;
            border-radius: 7px;
            text-align: left;
            font-size: 13px;
            font-weight: 500;
        }

        QPushButton#navigationLabel:hover {
            background-color: #243B59;
            color: #FFFFFF;
            border: 1px solid #354F70;
        }
        QLabel#versionLabel {
            color: #8295AF;
            font-size: 10px;
        }

        QLabel#pageTitle {
            color: #17243A;
            font-size: 27px;
            font-weight: 700;
        }

        QLabel#pageSubtitle {
            color: #718096;
            font-size: 12px;
        }

        QLabel#systemStatus {
            color: #23845B;
            background-color: #E3F5EB;
            padding: 9px 12px;
            border-radius: 12px;
            font-size: 10px;
            font-weight: 700;
        }

        QFrame#welcomeCard {
            background-color: #244B78;
            border: none;
            border-radius: 12px;
        }

        QLabel#welcomeTitle {
            color: #FFFFFF;
            font-size: 21px;
            font-weight: 700;
        }

        QLabel#welcomeDescription {
            color: #D5E4F4;
            font-size: 12px;
        }

        QFrame#card {
            background-color: #FFFFFF;
            border: 1px solid #E4EAF2;
            border-radius: 11px;
        }

                QFrame#statCard {
            background-color: #FFFFFF;
            border: 1px solid #E1E8F0;
            border-radius: 12px;
        }

        QLabel#statHeading {
            color: #8290A3;
            font-size: 10px;
            font-weight: 700;
        }

        QLabel#statValue {
            color: #172E4D;
            font-size: 21px;
            font-weight: 700;
        }
QLabel#cardTitle {
            color: #1D2D44;
            font-size: 16px;
            font-weight: 700;
        }

        QLabel#cardDescription {
            color: #78879A;
            font-size: 11px;
        }

        QLabel#vaultPath {
            background-color: #F3F6FA;
            color: #35465D;
            border: 1px solid #E4EAF2;
            border-radius: 6px;
            padding: 10px;
            font-size: 11px;
        }

        QPushButton#primaryButton {
            background-color: #2869B2;
            color: #FFFFFF;
            border: none;
            border-radius: 6px;
            padding: 11px 17px;
            font-size: 11px;
            font-weight: 600;
        }

        QPushButton#primaryButton:hover {
            background-color: #1F5797;
        }

        QPushButton#primaryButton:pressed {
            background-color: #194879;
        }

        QPushButton#primaryButton:disabled {
            background-color: #A9BDD6;
            color: #EEF3FA;
        }

        QPushButton#secondaryButton {
            background-color: #FFFFFF;
            color: #2869B2;
            border: 1px solid #2869B2;
            border-radius: 6px;
            padding: 10px 16px;
            font-size: 11px;
            font-weight: 600;
        }

        QPushButton#secondaryButton:hover {
            background-color: #EEF3FA;
        }

        QPushButton#secondaryButton:disabled {
            color: #A9BDD6;
            border-color: #A9BDD6;
        }

        QListWidget {
            background-color: #F8FAFD;
            border: 1px solid #E4EAF2;
            border-radius: 7px;
            padding: 7px;
            color: #35465D;
            font-size: 11px;
            outline: none;
        }

        QListWidget::item {
            padding: 9px;
            border-radius: 5px;
        }

        QListWidget::item:selected {
            background-color: #E2EDFA;
            color: #1F5797;
        }

        QPushButton {
            background-color: #EDF2F8;
            color: #34465D;
            border: 1px solid #D5DFEB;
            border-radius: 6px;
            padding: 9px 13px;
            font-size: 12px;
            font-weight: 600;
        }

        QPushButton:hover {
            background-color: #DCE8F5;
            border: 1px solid #B8CCE3;
        }

        QPushButton:pressed {
            background-color: #C9DAED;
        }

        QPushButton:disabled {
            color: #A0ACBB;
        }

        QLineEdit {
            background-color: #FFFFFF;
            border: 1px solid #D5DFEB;
            border-radius: 6px;
            padding: 8px 12px;
            color: #35465D;
            font-size: 12px;
        }

        QLineEdit:focus {
            border: 1px solid #2869B2;
        }

        QTabWidget::pane {
            background-color: #FFFFFF;
            border: 1px solid #E4EAF2;
            border-radius: 8px;
            top: -1px;
        }

        QTabBar::tab {
            background-color: transparent;
            color: #718096;
            border: none;
            border-bottom: 3px solid transparent;
            padding: 11px 20px;
            margin-right: 5px;
            font-size: 12px;
            font-weight: 600;
        }

        QTabBar::tab:selected {
            color: #2869B2;
            border-bottom: 3px solid #2869B2;
        }

        QTabBar::tab:hover:!selected {
            color: #1F5797;
            background-color: #EEF3FA;
        }

        QComboBox {
            background-color: #FFFFFF;
            color: #35465D;
            border: 1px solid #D5DFEB;
            border-radius: 8px;
            padding: 8px 12px;
            min-height: 20px;
            font-size: 12px;
        }

        QComboBox:hover {
            border-color: #A9BDD6;
        }

        QComboBox:focus {
            border: 1px solid #2869B2;
        }

        QComboBox::drop-down {
            border: none;
            width: 28px;
        }

        QComboBox QAbstractItemView {
            background-color: #FFFFFF;
            color: #35465D;
            border: 1px solid #D5DFEB;
            selection-background-color: #E2EDFA;
            selection-color: #1F5797;
            outline: none;
        }
        QLabel#snapshotFieldLabel {
            color: #52647A;
            font-size: 11px;
            font-weight: 600;
        }

        QComboBox#snapshotSelectionCombo {
            background-color: #F8FAFD;
            color: #35465D;
            border: 1px solid #D5DFEB;
            border-radius: 8px;
            padding: 9px 14px;
            font-size: 12px;
            min-height: 24px;
        }

        QComboBox#snapshotSelectionCombo:hover {
            background-color: #FFFFFF;
            border-color: #A9BDD6;
        }

        QComboBox#snapshotSelectionCombo:focus {
            background-color: #FFFFFF;
            border: 1px solid #2869B2;
        }
        QProgressBar {
            background-color: #E4EAF2;
            border: none;
            border-radius: 9px;
            min-height: 18px;
            max-height: 18px;
            text-align: center;
            color: #35465D;
            font-size: 10px;
            font-weight: 600;
        }

        QProgressBar::chunk {
            background-color: #7FB0E6;
            border-radius: 9px;
        }

        QStatusBar {
            background-color: #FFFFFF;
            color: #718096;
            border-top: 1px solid #E4EAF2;
            font-size: 10px;
        }
    )");
}

void MainWindow::refreshStorageUsage()
{
    // Never calculate storage while a backup is modifying the vault.
    if (backupThread != nullptr || comparisonThread != nullptr || restoreThread != nullptr || deleteThread != nullptr) {
        storageRefreshPending = true;
        statusBar()->showMessage(
            "Storage usage will refresh after the backup completes."
        );
        return;
    }

    // Avoid overlapping storage calculations.
    if (storageThread != nullptr) {
        storageRefreshPending = true;
        return;
    }

    storageRefreshPending = false;

    const QString requestedVaultRoot = vaultSettings.vaultRoot();

    storageUsedLabel->setText("Calculating...");
    originalSizeLabel->setText("Calculating...");
    spaceSavedLabel->setText("Calculating...");
    snapshotCountLabel->setText("Calculating...");
    storageProgressBar->setValue(0);

    refreshStorageButton->setEnabled(false);
    startBackupButton->setEnabled(false);
    chooseVaultButton->setEnabled(false);
    resetVaultButton->setEnabled(false);

    QPointer<MainWindow> guard(this);

    QThread *thread = QThread::create(
        [guard, requestedVaultRoot]()
        {
            DatabaseManager database(requestedVaultRoot);

            Status openStatus = database.open();

            bool calculationOk = false;
            QString errorMessage;

            std::uint64_t storedSize = 0;
            std::uint64_t originalSize = 0;
            std::int64_t savedBytes = 0;
            double savedPercent = 0.0;
            std::uint64_t snapshotCount = 0;

            if (!openStatus.isOk()) {
                errorMessage = openStatus.message();
            } else {
                BackupSizeCalculator calculator(database);
                auto result = calculator.calculateVault();

                if (!result.isOk()) {
                    errorMessage = result.message();
                } else {
                    const VaultSize &vaultSize = result.value();

                    storedSize = vaultSize.size.storedSize;
                    originalSize = vaultSize.size.originalSize;
                    savedBytes = vaultSize.size.savedBytes();
                    savedPercent = vaultSize.size.savedPercent();
                    snapshotCount = vaultSize.snapshotCount;

                    calculationOk = true;
                }
            }

            database.close();

            if (!guard)
                return;

            QMetaObject::invokeMethod(
                guard.data(),
                [guard,
                 requestedVaultRoot,
                 calculationOk,
                 errorMessage,
                 storedSize,
                 originalSize,
                 savedBytes,
                 savedPercent,
                 snapshotCount]()
                {
                    if (!guard)
                        return;

                    // Do not display results from a previous vault location.
                    if (guard->vaultSettings.vaultRoot() != requestedVaultRoot)
                        return;

                    if (!calculationOk) {
                        guard->storageUsedLabel->setText(
                            "Unavailable"
                        );
                        guard->originalSizeLabel->setText(
                            "Unavailable"
                        );
                        guard->spaceSavedLabel->setText(
                            "Unavailable"
                        );
                        guard->snapshotCountLabel->setText(
                            "Unavailable"
                        );
                        guard->storageProgressBar->setValue(0);

                        guard->statusBar()->showMessage(
                            "Storage calculation failed: " + errorMessage,
                            10000
                        );

                        qWarning() << "Storage calculation failed:"
                                   << errorMessage;
                        return;
                    }

                    auto formatBytes = [](std::uint64_t bytes) -> QString {
                        const QStringList units = {
                            "B", "KB", "MB", "GB", "TB"
                        };

                        double value = static_cast<double>(bytes);
                        int unitIndex = 0;

                        while (value >= 1024.0 &&
                               unitIndex < units.size() - 1) {
                            value /= 1024.0;
                            ++unitIndex;
                        }

                        return QString("%1 %2")
                            .arg(value, 0, 'f',
                                 unitIndex == 0 ? 0 : 2)
                            .arg(units.at(unitIndex));
                    };

                    guard->storageUsedLabel->setText(
                        formatBytes(storedSize)
                    );

                    guard->originalSizeLabel->setText(
                        formatBytes(originalSize)
                    );

                    if (savedBytes >= 0) {
                        guard->spaceSavedLabel->setText(
                            QString("%1 (%2%)")
                                .arg(formatBytes(
                                    static_cast<std::uint64_t>(savedBytes)
                                ))
                                .arg(savedPercent, 0, 'f', 2)
                        );
                    } else {
                        guard->spaceSavedLabel->setText(
                            QString("Overhead: %1 (%2%)")
                                .arg(formatBytes(
                                    static_cast<std::uint64_t>(-savedBytes)
                                ))
                                .arg(-savedPercent, 0, 'f', 2)
                        );
                    }

                    guard->snapshotCountLabel->setText(
                        QString("%1")
                            .arg(static_cast<qulonglong>(snapshotCount))
                    );

                    int progress = 0;

                    if (originalSize > 0) {
                        const double percentage =
                            static_cast<double>(storedSize) /
                            static_cast<double>(originalSize) * 100.0;

                        progress = static_cast<int>(
                            std::clamp(percentage, 0.0, 100.0)
                        );
                    }

                    guard->storageProgressBar->setValue(progress);
                    guard->storageProgressBar->setFormat(
                        "Stored vs original: %p%"
                    );

                    guard->statusBar()->showMessage(
                        "Storage usage updated successfully.",
                        4000
                    );
                },
                Qt::QueuedConnection
            );
        }
    );

    storageThread = thread;

    connect(
        thread,
        &QThread::finished,
        this,
        [this, thread]()
        {
            if (storageThread == thread)
                storageThread = nullptr;

            thread->deleteLater();

            refreshStorageButton->setEnabled(true);
            startBackupButton->setEnabled(backupThread == nullptr);
            updateVaultLocation();

            if (storageRefreshPending) {
                storageRefreshPending = false;
                refreshStorageUsage();
            }
        }
    );

    thread->start();
}

void MainWindow::compareSnapshots()
{
    if (comparisonThread != nullptr ||
        backupThread != nullptr ||
        storageThread != nullptr ||
        restoreThread != nullptr ||
        deleteThread != nullptr) {
        comparisonStatusLabel->setText(
            "Another operation is already running. Please wait."
        );
        return;
    }

    bool olderIdOk = false;
    bool newerIdOk = false;

    const qlonglong olderId =
        olderSnapshotCombo->currentData().toLongLong(&olderIdOk);

    const qlonglong newerId =
        newerSnapshotCombo->currentData().toLongLong(&newerIdOk);

    if (!olderIdOk || !newerIdOk || olderId <= 0 || newerId <= 0) {
        comparisonStatusLabel->setText(
            "Please select two valid snapshots."
        );
        return;
    }

    if (olderId == newerId) {
        comparisonStatusLabel->setText(
            "Please select two different snapshots."
        );
        return;
    }

    const QString requestedVaultRoot = vaultSettings.vaultRoot();

    comparisonStatusLabel->setText("Comparing snapshots...");
    statusBar()->showMessage("Comparing snapshots...");

    addedCountLabel->setText("Added: 0");
    deletedCountLabel->setText("Deleted: 0");
    modifiedCountLabel->setText("Modified: 0");
    unchangedCountLabel->setText("Unchanged: 0");

    comparisonResultsTable->setRowCount(0);

    olderSnapshotCombo->setEnabled(false);
    newerSnapshotCombo->setEnabled(false);
    compareSnapshotsButton->setEnabled(false);
    refreshComparisonSnapshotsButton->setEnabled(false);
    refreshSnapshotsButton->setEnabled(false);

    startBackupButton->setEnabled(false);
    refreshStorageButton->setEnabled(false);
    chooseVaultButton->setEnabled(false);
    resetVaultButton->setEnabled(false);

    QPointer<MainWindow> guard(this);

    QThread *thread = QThread::create(
        [guard, requestedVaultRoot, olderId, newerId]()
        {
            DatabaseManager database(requestedVaultRoot);

            Status openStatus = database.open();

            bool comparisonOk = false;
            QString errorMessage;
            SnapshotComparison comparison;

            if (!openStatus.isOk()) {
                errorMessage = openStatus.message();
            } else {
                SnapshotComparator comparator(database);

                auto result = comparator.compare(
                    olderId,
                    newerId
                );

                if (!result.isOk()) {
                    errorMessage = result.message();
                } else {
                    comparison = result.value();
                    comparisonOk = true;
                }
            }

            database.close();

            if (!guard)
                return;

            QMetaObject::invokeMethod(
                guard.data(),
                [guard,
                 requestedVaultRoot,
                 comparisonOk,
                 errorMessage,
                 comparison]()
                {
                    if (!guard)
                        return;

                    if (guard->vaultSettings.vaultRoot() !=
                        requestedVaultRoot) {
                        return;
                    }

                    if (!comparisonOk) {
                        guard->comparisonStatusLabel->setText(
                            "Comparison failed: " + errorMessage
                        );

                        guard->statusBar()->showMessage(
                            "Snapshot comparison failed: " + errorMessage,
                            10000
                        );

                        qWarning() << "Snapshot comparison failed:"
                                   << errorMessage;
                        return;
                    }

                    guard->addedCountLabel->setText(
                        QString("Added: %1")
                            .arg(static_cast<qulonglong>(
                                comparison.addedCount
                            ))
                    );

                    guard->deletedCountLabel->setText(
                        QString("Deleted: %1")
                            .arg(static_cast<qulonglong>(
                                comparison.deletedCount
                            ))
                    );

                    guard->modifiedCountLabel->setText(
                        QString("Modified: %1")
                            .arg(static_cast<qulonglong>(
                                comparison.modifiedCount
                            ))
                    );

                    guard->unchangedCountLabel->setText(
                        QString("Unchanged: %1")
                            .arg(static_cast<qulonglong>(
                                comparison.unchangedCount
                            ))
                    );

                    auto formatEntrySize = [](const std::optional<FileEntryRecord> &entry) -> QString {
                        if (!entry.has_value() ||
                            entry->entryType != "file") {
                            return "-";
                        }

                        return QLocale().formattedDataSize(
                            static_cast<qint64>(entry->fileSize)
                        );
                    };

                    guard->comparisonResultsTable->setRowCount(
                        static_cast<int>(comparison.changes.size())
                    );

                    for (std::size_t i = 0;
                         i < comparison.changes.size();
                         ++i) {
                        const SnapshotChange &change =
                            comparison.changes[i];

                        QString changeType;

                        switch (change.type) {
                        case SnapshotChangeType::Added:
                            changeType = "Added";
                            break;

                        case SnapshotChangeType::Deleted:
                            changeType = "Deleted";
                            break;

                        case SnapshotChangeType::Modified:
                            changeType = "Modified";
                            break;

                        case SnapshotChangeType::Unchanged:
                            changeType = "Unchanged";
                            break;
                        }

                        const int row = static_cast<int>(i);

                        guard->comparisonResultsTable->setItem(
                            row, 0,
                            new QTableWidgetItem(changeType)
                        );

                        guard->comparisonResultsTable->setItem(
                            row, 1,
                            new QTableWidgetItem(change.relativePath)
                        );

                        guard->comparisonResultsTable->setItem(
                            row, 2,
                            new QTableWidgetItem(
                                formatEntrySize(change.oldEntry)
                            )
                        );

                        guard->comparisonResultsTable->setItem(
                            row, 3,
                            new QTableWidgetItem(
                                formatEntrySize(change.newEntry)
                            )
                        );
                    }

                    guard->comparisonStatusLabel->setText(
                        QString("Compared '%1' with '%2'.")
                            .arg(
                                comparison.olderSnapshot.name,
                                comparison.newerSnapshot.name
                            )
                    );

                    guard->statusBar()->showMessage(
                        QString("Snapshot comparison completed. %1 change(s) found.")
                            .arg(static_cast<qulonglong>(
                                comparison.addedCount +
                                comparison.deletedCount +
                                comparison.modifiedCount
                            )),
                        7000
                    );
                },
                Qt::QueuedConnection
            );
        }
    );

    comparisonThread = thread;

    connect(
        thread,
        &QThread::finished,
        this,
        [this, thread]()
        {
            if (comparisonThread == thread)
                comparisonThread = nullptr;

            thread->deleteLater();

            olderSnapshotCombo->setEnabled(true);
            newerSnapshotCombo->setEnabled(true);
            compareSnapshotsButton->setEnabled(true);
            refreshComparisonSnapshotsButton->setEnabled(true);
            refreshSnapshotsButton->setEnabled(true);

            startBackupButton->setEnabled(true);
            refreshStorageButton->setEnabled(true);

            updateVaultLocation();

            if (storageRefreshPending) {
                storageRefreshPending = false;
                refreshStorageUsage();
            }
        }
    );

    thread->start();
}

void MainWindow::refreshSnapshotHistory()
{
    snapshotListWidget->clear();
    snapshotFilesWidget->clear();
    olderSnapshotCombo->clear();
    newerSnapshotCombo->clear();

    DatabaseManager database(vaultSettings.vaultRoot());

    Status openStatus = database.open();

    if (!openStatus.isOk()) {
    qWarning() << "Could not open backup database while refreshing snapshot history:"
               << openStatus.message();

    snapshotListWidget->addItem("Could not open backup database.");

    statusBar()->showMessage(openStatus.message());
    return;
}

    auto result = database.getSnapshots();

    if (!result.isOk()) {
    qWarning() << "Could not load snapshot history:"
               << result.message();

    snapshotListWidget->addItem("Could not load snapshot history.");

    statusBar()->showMessage(result.message());
    return;
}

    const auto &snapshots = result.value();

    if (snapshots.empty()) {
        snapshotListWidget->addItem(
            "No completed backups found."
        );
        return;
    }

    for (const auto &snapshot : snapshots) {
        QString snapshotName = snapshot.name;

        if (snapshotName.isEmpty()) {
            snapshotName = QString("Snapshot #%1")
                .arg(static_cast<qlonglong>(snapshot.id));
        }

        QDateTime dateTime = QDateTime::fromString(
            snapshot.createdAt,
            Qt::ISODateWithMs
        );

        if (!dateTime.isValid()) {
            dateTime = QDateTime::fromString(
                snapshot.createdAt,
                Qt::ISODate
            );
        }

        QString dateText = dateTime.isValid()
            ? dateTime.toLocalTime().toString("dd MMM yyyy, hh:mm AP")
            : snapshot.createdAt;

        QString displayText = QString("%1\n%2")
            .arg(snapshotName)
            .arg(dateText);

        QListWidgetItem *item = new QListWidgetItem(displayText);

        item->setData(
            Qt::UserRole,
            QVariant::fromValue(static_cast<qlonglong>(snapshot.id))
        );

        item->setData(Qt::UserRole + 1, snapshotName);
        item->setData(Qt::UserRole + 2, dateTime);

        snapshotListWidget->addItem(item);

        QString shortDateText = dateTime.isValid()
            ? dateTime.toLocalTime().toString("dd MMM, hh:mm AP")
            : dateText;

        QString comparisonText = QString("%1 - %2")
            .arg(snapshotName)
            .arg(shortDateText);

        const qlonglong snapshotId =
            static_cast<qlonglong>(snapshot.id);

        olderSnapshotCombo->addItem(comparisonText, snapshotId);
        newerSnapshotCombo->addItem(comparisonText, snapshotId);

        const QString fullSnapshotText =
            QString("%1 - %2").arg(snapshotName).arg(dateText);

        olderSnapshotCombo->setItemData(
            olderSnapshotCombo->count() - 1,
            fullSnapshotText,
            Qt::ToolTipRole
        );

        newerSnapshotCombo->setItemData(
            newerSnapshotCombo->count() - 1,
            fullSnapshotText,
            Qt::ToolTipRole
        );
    }

    if (snapshots.size() >= 2) {
        olderSnapshotCombo->setCurrentIndex(1);
        newerSnapshotCombo->setCurrentIndex(0);
    }

    statusBar()->showMessage(
        QString("Loaded %1 completed backup(s).")
            .arg(snapshots.size()),
        5000
    );
    applySnapshotFilters();

}


void MainWindow::applySnapshotFilters()
{
    const QString searchText = snapshotSearchInput->text().trimmed();
    const QString dateFilter = snapshotDateFilter->currentData().toString();

    const QDateTime now = QDateTime::currentDateTime();

    int visibleCount = 0;

    for (int i = 0; i < snapshotListWidget->count(); ++i) {
        QListWidgetItem *item = snapshotListWidget->item(i);

        const QString snapshotName =
            item->data(Qt::UserRole + 1).toString();

        const QDateTime createdAt =
            item->data(Qt::UserRole + 2).toDateTime();

        const bool matchesSearch =
            snapshotName.contains(searchText, Qt::CaseInsensitive);

        bool matchesDate = true;

        if (dateFilter == "today") {
            matchesDate = createdAt.isValid()
                && createdAt.toLocalTime().date() == now.date();
        }
        else if (dateFilter == "7") {
            matchesDate = createdAt.isValid()
                && createdAt >= now.addDays(-7)
                && createdAt <= now;
        }
        else if (dateFilter == "30") {
            matchesDate = createdAt.isValid()
                && createdAt >= now.addDays(-30)
                && createdAt <= now;
        }

        const bool visible = matchesSearch && matchesDate;
        item->setHidden(!visible);

        if (visible) {
            ++visibleCount;
        }
    }

    if (visibleCount == 0) {
        statusBar()->showMessage(
            "No snapshots match your search and filters."
        );
    }
    else {
        statusBar()->showMessage(
            QString("Showing %1 snapshot(s).").arg(visibleCount),
            5000
        );
    }
}

void MainWindow::showSelectedSnapshotFiles()
{
    snapshotFilesWidget->clear();

    QListWidgetItem *selectedItem =
        snapshotListWidget->currentItem();

    if (selectedItem == nullptr) {
        return;
    }

    const qlonglong snapshotId =
        selectedItem->data(Qt::UserRole).toLongLong();

    DatabaseManager database(vaultSettings.vaultRoot());

    Status openStatus = database.open();

    if (!openStatus.isOk()) {
    qWarning() << "Could not open backup database while loading snapshot files:"
               << openStatus.message();

    PopupDialog::warning(this, "Database Error",
                         "Could not open backup database.");
    return;
}

    auto result = database.getSnapshotFiles(snapshotId);

   if (!result.isOk()) {
    qWarning() << "Could not load snapshot contents:"
               << result.status().message();

    PopupDialog::warning(this, "Database Error",
                         "Could not load snapshot contents.");
    statusBar()->showMessage(result.message());
    return;
}

    const auto &entries = result.value();

    if (entries.empty()) {
        snapshotFilesWidget->addItem(
            "This snapshot contains no files or folders."
        );
        return;
    }

    for (const auto &entry : entries) {
        QString displayText;

        if (entry.entryType == "directory") {
            displayText = QString("[Folder] %1")
                .arg(entry.relativePath);
        } else {
            displayText = QString("[File] %1  (%2 bytes)")
                .arg(entry.relativePath)
                .arg(static_cast<qulonglong>(entry.fileSize));
        }

        snapshotFilesWidget->addItem(displayText);
    }
}

void MainWindow::deleteSelectedSnapshot()
{
    QListWidgetItem *selectedItem =
        snapshotListWidget->currentItem();

    if (selectedItem == nullptr ||
        snapshotListWidget->selectedItems().size() != 1) {
        return;
    }

    bool idOk = false;
    const qlonglong snapshotId =
        selectedItem->data(Qt::UserRole).toLongLong(&idOk);

    if (!idOk || snapshotId <= 0) {
        return;
    }

    if (backupThread != nullptr ||
        storageThread != nullptr ||
        comparisonThread != nullptr ||
        restoreThread != nullptr ||
        deleteThread != nullptr) {
        return;
    }

    const QString snapshotName =
        selectedItem->data(Qt::UserRole + 1).toString();

    const QVariant dateValue =
        selectedItem->data(Qt::UserRole + 2);

    const QDateTime snapshotDate = dateValue.toDateTime();

    const QString dateText = snapshotDate.isValid()
        ? snapshotDate.toLocalTime().toString("dd MMM yyyy, hh:mm AP")
        : "Date unavailable";

    const QString message = QString(
        "Are you sure you want to permanently delete this snapshot?\n\n"
        "Snapshot: %1\n"
        "Date: %2\n\n"
        "This action cannot be undone.\n"
        "Chunks shared with other snapshots will be retained."
    ).arg(snapshotName, dateText);

    const QMessageBox::StandardButton answer =
        PopupDialog::question(
            this,
            "Delete Snapshot?",
            message,
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No
        );

    if (answer != QMessageBox::Yes) {
        return;
    }

    const QString requestedVaultRoot =
        vaultSettings.vaultRoot();

    deleteSnapshotButton->setEnabled(false);
    refreshSnapshotsButton->setEnabled(false);

    statusBar()->showMessage("Deleting snapshot...");

    QPointer<MainWindow> guard(this);

    QThread *thread = QThread::create(
        [guard, requestedVaultRoot, snapshotId]()
        {
            DatabaseManager database(requestedVaultRoot);

            Status openStatus = database.open();

            if (!openStatus.isOk()) {
                const QString errorMessage = openStatus.message();

                if (!guard) return;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        PopupDialog::critical(
                            guard.data(),
                            "Deletion Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage(
                            "Snapshot deletion failed.",
                            5000
                        );
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            ChunkStorage storage(requestedVaultRoot);

            bv::SnapshotDeleter deleter(
                requestedVaultRoot,
                database,
                storage
            );

            auto result = deleter.deleteSnapshot(snapshotId);

            database.close();

            if (!result.isOk()) {
                const QString errorMessage = result.message();

                if (!guard) return;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        PopupDialog::critical(
                            guard.data(),
                            "Deletion Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage(
                            "Snapshot deletion failed.",
                            5000
                        );
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            const bv::DeleteSummary summary = result.value();

            QString successMessage = QString(
                "Snapshot deleted successfully!\n\n"
                "Entries removed: %1\n"
                "Chunks deleted: %2\n"
                "Storage freed: %3"
            )
            .arg(static_cast<qulonglong>(summary.entriesRemoved))
            .arg(static_cast<qulonglong>(summary.chunksDeleted))
            .arg(
                QLocale().formattedDataSize(
                    static_cast<qint64>(summary.bytesFreed)
                )
            );

            if (!summary.warnings.empty()) {
                successMessage += "\n\nWarnings:";

                for (const QString &warning : summary.warnings) {
                    successMessage += "\n- " + warning;
                }
            }

            const bool hasWarnings = !summary.warnings.empty();

            if (!guard) return;

            QMetaObject::invokeMethod(
                guard.data(),
                [guard, successMessage, hasWarnings]()
                {
                    if (!guard) return;

                    if (hasWarnings) {
                        PopupDialog::warning(
                            guard.data(),
                            "Snapshot Deleted with Warnings",
                            successMessage
                        );
                    }
                    else {
                        PopupDialog::information(
                            guard.data(),
                            "Snapshot Deleted",
                            successMessage
                        );
                    }

                    guard->statusBar()->showMessage(
                        "Snapshot deleted successfully.",
                        5000
                    );
                },
                Qt::QueuedConnection
            );
        }
    );

    deleteThread = thread;

    connect(
        thread,
        &QThread::finished,
        this,
        [this, thread]()
        {
            if (deleteThread == thread) {
                deleteThread = nullptr;
            }

            refreshSnapshotsButton->setEnabled(true);

            refreshSnapshotHistory();
            refreshStorageUsage();

            thread->deleteLater();
        }
    );

    thread->start();
}
void MainWindow::updateVaultLocation()
{
    const QString path = vaultSettings.vaultRoot();

    QString text = path;

    if (!vaultSettings.isCustomRoot()) {
        text += "  (default location)";
    }

    const qint64 freeBytes = VaultSettings::freeSpaceBytes(path);

    if (freeBytes >= 0) {
        text += "\nFree space: " + QLocale().formattedDataSize(freeBytes);
    }

    vaultPathLabel->setText(text);
    vaultPathLabel->setToolTip(path);

    dashboardVaultPathLabel->setText(text);
    dashboardVaultPathLabel->setToolTip(path);

    const bool workersIdle =
        backupThread == nullptr && storageThread == nullptr && comparisonThread == nullptr && restoreThread == nullptr && deleteThread == nullptr;

    resetVaultButton->setEnabled(
        vaultSettings.isCustomRoot() && workersIdle
    );
    chooseVaultButton->setEnabled(workersIdle);
}

bool MainWindow::confirmVaultChangeAllowed()
{
    if (backupThread == nullptr && storageThread == nullptr && comparisonThread == nullptr && restoreThread == nullptr && deleteThread == nullptr) {
        return true;
    }

    PopupDialog::information(
        this,
        "Backup In Progress",
        "The backup destination cannot be changed while a backup is running. "
        "Please wait for the backup to finish."
    );

    return false;
}

void MainWindow::chooseVaultFolder()
{
    if (!confirmVaultChangeAllowed()) {
        return;
    }

    const QString currentRoot = vaultSettings.vaultRoot();

    // Start the dialog in the current vault, or its nearest existing parent.
    QString startDir = currentRoot;
    while (!QFileInfo::exists(startDir) && !QFileInfo(startDir).isRoot()) {
        const QString parent = QFileInfo(startDir).absolutePath();
        if (parent == startDir) {
            break;
        }
        startDir = parent;
    }

    const QString selectedPath = QFileDialog::getExistingDirectory(
        this,
        "Choose BackupVault Storage Location",
        startDir,
        QFileDialog::ShowDirsOnly
    );

    if (selectedPath.isEmpty()) {
        return;
    }

    const QString cleanSelected = QDir::cleanPath(selectedPath);

    if (cleanSelected == currentRoot) {
        statusBar()->showMessage(
            "That is already the backup destination.",
            5000
        );
        return;
    }

    // Validate: absolute, a real writable folder, not nested in the vault.
    const DestinationCheck check =
        vaultSettings.validateDestination(cleanSelected);

    if (!check.ok) {
        qWarning() << "Rejected backup destination:" << cleanSelected
                   << "-" << check.message;

        PopupDialog::warning(
            this,
            "Invalid Backup Destination",
            check.message
        );
        return;
    }

    // Describe what the user is about to choose.
    QString detail;

    if (VaultSettings::containsVault(cleanSelected)) {
        detail =
            "An existing BackupVault was found in the selected folder. "
            "Its snapshots will be used.\n\n";
    } else if (!VaultSettings::isEmptyOrMissing(cleanSelected)) {
        detail =
            "The selected folder is not empty and is not a BackupVault. "
            "BackupVault will add its own files (chunks, storage) next to "
            "your existing files. A new empty folder is recommended.\n\n";
    } else {
        detail =
            "A new, empty vault will be created in the selected folder.\n\n";
    }

    const qint64 freeBytes = VaultSettings::freeSpaceBytes(cleanSelected);
    if (freeBytes >= 0) {
        detail += "Free space there: "
                + QLocale().formattedDataSize(freeBytes) + "\n\n";
    }

    QMessageBox::StandardButton reply = PopupDialog::question(
        this,
        "Change Backup Destination?",
        detail
            + "Changing the destination does not move your existing backup data.\n"
              "Your current backups will stay in:\n"
            + currentRoot
            + "\n\nDo you want to continue?",
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (!vaultSettings.setVaultRoot(cleanSelected)) {
        qCritical() << "Could not save the vault location:"
                    << cleanSelected << vaultSettings.lastError();

        PopupDialog::critical(
            this,
            "Settings Error",
            vaultSettings.lastError().isEmpty()
                ? QString("Could not save the backup destination.")
                : vaultSettings.lastError()
        );
        return;
    }

    qInfo() << "Backup destination changed to:" << cleanSelected;

    updateVaultLocation();
    refreshSnapshotHistory();
    refreshStorageUsage();

    statusBar()->showMessage(
        "Backup destination updated successfully.",
        5000
    );
}

void MainWindow::resetVaultFolder()
{
    if (!confirmVaultChangeAllowed()) {
        return;
    }

    if (!vaultSettings.isCustomRoot()) {
        return;
    }

    QMessageBox::StandardButton reply = PopupDialog::question(
        this,
        "Use Default Location?",
        "BackupVault will go back to its default location:\n"
            + vaultSettings.defaultVaultRoot()
            + "\n\nYour backups in the current location are not moved or deleted.\n\n"
              "Do you want to continue?",
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );

    if (reply != QMessageBox::Yes) {
        return;
    }

    if (!vaultSettings.resetToDefault()) {
        qCritical() << "Could not restore default vault location:"
                    << vaultSettings.lastError();

        PopupDialog::critical(
            this,
            "Settings Error",
            vaultSettings.lastError()
        );
        return;
    }

    qInfo() << "Backup destination reset to default.";

    updateVaultLocation();
    refreshSnapshotHistory();
    refreshStorageUsage();

    statusBar()->showMessage(
        "Default backup destination restored.",
        5000
    );
}

void MainWindow::startBackup()
{
    // Prevent starting another backup while one is running.
    if (backupThread != nullptr || storageThread != nullptr || comparisonThread != nullptr || restoreThread != nullptr || deleteThread != nullptr) {
        return;
    }

    // Get selected files and folders.
    const QStringList selectedPaths = fileSelectionWidget->selectedPaths();

    // Get snapshot name.
    const QString snapshotName = snapshotNameInput->text().trimmed();

    // Get vault location.
    const QString vaultRoot = vaultSettings.vaultRoot();

    // Make sure the destination is still usable (drive unplugged, permissions
    // changed, ...) before any work starts.
    const DestinationCheck destinationCheck =
        vaultSettings.validateDestination(vaultRoot);

    if (!destinationCheck.ok) {
        qWarning() << "Backup destination unusable:" << vaultRoot
                   << "-" << destinationCheck.message;

        PopupDialog::warning(
            this,
            "Backup Destination Unavailable",
            destinationCheck.message
                + "\n\nPlease choose a different backup destination."
        );
        return;
    }

    // Validate selected paths.
    if (selectedPaths.isEmpty()) {
        PopupDialog::warning(
            this,
            "No Backup Sources",
            "Please select at least one file or folder."
        );
        return;
    }

    // Validate snapshot name.
    if (snapshotName.isEmpty()) {
        PopupDialog::warning(
            this,
            "Missing Snapshot Name",
            "Please enter a snapshot name."
        );
        return;
    }
    qInfo() << "User started backup. Snapshot:" << snapshotName
        << "Sources:" << selectedPaths.size()
        << "Vault:" << vaultRoot;
    // Prepare GUI.
startBackupButton->setEnabled(false);
chooseVaultButton->setEnabled(false);
resetVaultButton->setEnabled(false);
backupProgressBar->setValue(0);

backupStatusLabel->setText("Status: Running");
backupCurrentFileLabel->setText("Current file: Preparing...");
backupFilesLabel->setText("Files: 0 / 0");
backupBytesLabel->setText("Data: 0 / 0 bytes");

statusBar()->showMessage("Backup started...");

    QPointer<MainWindow> guard(this);

    // Create worker thread.
    QThread *thread = QThread::create(
        [guard, selectedPaths, snapshotName, vaultRoot]()
        {
            // Create database inside the worker thread.
            DatabaseManager database(vaultRoot);

            Status openStatus = database.open();

            if (!openStatus.isOk()) {
                const QString errorMessage = openStatus.message();
                qCritical() << "Backup worker could not open database:"
            << errorMessage;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        guard->backupStatusLabel->setText("Status: Failed");
guard->backupCurrentFileLabel->setText("Current file: None");

                        PopupDialog::critical(
                            guard.data(),
                            "Backup Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage("Backup failed.", 5000);
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            // Create backup dependencies inside the worker thread.
            ChunkStorage storage(vaultRoot);
            ChunkIndex index(database);

            BackupEngine engine(
                vaultRoot,
                database,
                storage,
                index
            );

            // Prepare backup request.
            BackupRequest request;
            request.sourcePaths = selectedPaths;
            request.snapshotName = snapshotName;

            // Start backup.
            auto result = engine.createBackup(
                request,

[guard](const BackupProgress &progress)
{
    int percentage = 0;

    if (progress.totalBytes > 0) {
        percentage = static_cast<int>(
            (static_cast<double>(progress.bytesProcessed) /
             static_cast<double>(progress.totalBytes)) * 100.0
        );
    }
    else if (progress.totalFiles > 0) {
        percentage = static_cast<int>(
            (static_cast<double>(progress.filesCompleted) /
             static_cast<double>(progress.totalFiles)) * 100.0
        );
    }

    percentage = std::clamp(percentage, 0, 100);

    const QString currentPath = progress.currentPath;
    const qulonglong filesCompleted =
        static_cast<qulonglong>(progress.filesCompleted);
    const qulonglong totalFiles =
        static_cast<qulonglong>(progress.totalFiles);
    const qulonglong bytesProcessed =
        static_cast<qulonglong>(progress.bytesProcessed);
    const qulonglong totalBytes =
        static_cast<qulonglong>(progress.totalBytes);

    if (!guard) return;

    QMetaObject::invokeMethod(
        guard.data(),
        [guard, percentage, currentPath,
         filesCompleted, totalFiles,
         bytesProcessed, totalBytes]()
        {
            if (!guard) return;

            guard->backupProgressBar->setValue(percentage);

            guard->backupStatusLabel->setText("Status: Running");

            guard->backupCurrentFileLabel->setText(
                currentPath.isEmpty()
                    ? "Current file: Preparing..."
                    : "Current file: " + currentPath
            );

            guard->backupFilesLabel->setText(
                QString("Files: %1 / %2")
                    .arg(filesCompleted)
                    .arg(totalFiles)
            );

            guard->backupBytesLabel->setText(
                QString("Data: %1 / %2 bytes")
                    .arg(bytesProcessed)
                    .arg(totalBytes)
            );

            guard->statusBar()->showMessage(
                currentPath.isEmpty()
                    ? "Backing up..."
                    : "Backing up: " + currentPath
            );
        },
        Qt::QueuedConnection
    );
}

            );

            // Handle backup failure.
            if (!result.isOk()) {
                const QString errorMessage = result.message();
                qCritical() << "Backup operation failed:" << errorMessage;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        guard->backupStatusLabel->setText("Status: Failed");
guard->backupCurrentFileLabel->setText("Current file: None");
                        PopupDialog::critical(
                            guard.data(),
                            "Backup Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage("Backup failed.", 5000);
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            // Get backup summary.
            const BackupSummary summary = result.value();

            const QString successMessage = QString(
                "Backup completed successfully!\n\n"
                "Files: %1\n"
                "Directories: %2\n"
                "Chunks: %3\n"
                "Snapshot ID: %4"
            )
            .arg(static_cast<qulonglong>(summary.filesBackedUp))
            .arg(static_cast<qulonglong>(summary.directoriesBackedUp))
            .arg(static_cast<qulonglong>(summary.chunksProcessed))
            .arg(static_cast<qlonglong>(summary.snapshotId));

            QMetaObject::invokeMethod(
                guard.data(),
                [guard, successMessage, selectedPaths]()
                {
                    if (!guard) return;

                   guard->backupProgressBar->setValue(100);

guard->backupStatusLabel->setText("Status: Completed");
guard->backupCurrentFileLabel->setText("Current file: None");

// Mark successfully backed-up files and folders.
guard->fileSelectionWidget->markPathsBackedUp(selectedPaths);

guard->refreshSnapshotHistory();
                    guard->refreshStorageUsage();

// Reset progress bar after 3 seconds.
QTimer::singleShot(3000, guard.data(), [guard]()
{
    if (!guard) return;

    guard->backupProgressBar->setValue(0);
});

guard->statusBar()->showMessage(
    "Backup completed successfully.",
    5000
);

                    PopupDialog::information(
                        guard.data(),
                        "Backup Complete",
                        successMessage
                    );
                },
                Qt::QueuedConnection
            );
        }
    );

    backupThread = thread;

    // Handle thread completion.
    connect(
        thread,
        &QThread::finished,
        this,
        [this, thread]()
        {
            if (backupThread == thread) {
                backupThread = nullptr;
            }

            startBackupButton->setEnabled(true);
            updateVaultLocation();

            if (storageRefreshPending) {
                storageRefreshPending = false;
                refreshStorageUsage();
            }
            thread->deleteLater();
        }
    );

    // Start the worker.
    thread->start();
}


// ---------------- Restore snapshot list ----------------

void MainWindow::refreshRestoreSnapshots()
{
    restoreSnapshotCombo->clear();

    DatabaseManager database(vaultSettings.vaultRoot());

    Status openStatus = database.open();

    if (!openStatus.isOk()) {
        restoreStatusLabel->setText(
            "Could not open backup database: " + openStatus.message()
        );
        startRestoreButton->setEnabled(false);
        return;
    }

    auto result = database.getSnapshots();

    if (!result.isOk()) {
        restoreStatusLabel->setText(
            "Could not load snapshots: " + result.message()
        );
        startRestoreButton->setEnabled(false);
        return;
    }

    const auto &snapshots = result.value();

    if (snapshots.empty()) {
        restoreSnapshotCombo->addItem("No completed snapshots available");
        restoreSnapshotCombo->setEnabled(false);
        startRestoreButton->setEnabled(false);
        restoreStatusLabel->setText(
            "Create a backup before starting a restore."
        );
        return;
    }

    restoreSnapshotCombo->setEnabled(true);

    for (const auto &snapshot : snapshots) {
        QString snapshotName = snapshot.name;

        if (snapshotName.isEmpty()) {
            snapshotName = QString("Snapshot #%1")
                .arg(static_cast<qlonglong>(snapshot.id));
        }

        QDateTime dateTime = QDateTime::fromString(
            snapshot.createdAt,
            Qt::ISODateWithMs
        );

        if (!dateTime.isValid()) {
            dateTime = QDateTime::fromString(
                snapshot.createdAt,
                Qt::ISODate
            );
        }

        QString dateText = dateTime.isValid()
            ? dateTime.toLocalTime().toString("dd MMM yyyy, hh:mm AP")
            : snapshot.createdAt;

        QString displayText = QString("%1 - %2")
            .arg(snapshotName)
            .arg(dateText);

        restoreSnapshotCombo->addItem(
            displayText,
            QVariant::fromValue(static_cast<qlonglong>(snapshot.id))
        );
    }

    startRestoreButton->setEnabled(true);
    restoreStatusLabel->setText(
        QString("Loaded %1 completed snapshot(s).")
            .arg(snapshots.size())
    );
}

// ---------------- Restore destination selection ----------------

void MainWindow::chooseRestoreDestination()
{
    const QString parentFolder = QFileDialog::getExistingDirectory(
        this,
        "Choose Parent Folder for Restore",
        QDir::homePath(),
        QFileDialog::ShowDirsOnly
    );

    if (parentFolder.isEmpty()) {
        return;
    }

    bool accepted = false;

    const QString folderName = QInputDialog::getText(
        this,
        "New Restore Folder",
        "Enter a name for the new restore folder:",
        QLineEdit::Normal,
        "Restored Backup",
        &accepted
    );

    if (!accepted) {
        return;
    }

    const QString cleanName = folderName.trimmed();

    if (cleanName.isEmpty() ||
        cleanName == "." ||
        cleanName == ".." ||
        cleanName.contains('/') ||
        cleanName.contains('\\')) {
        PopupDialog::warning(
            this,
            "Invalid Folder Name",
            "Please enter a valid folder name."
        );
        return;
    }

    const QString destinationPath = QDir(parentFolder).filePath(cleanName);

    if (QFileInfo::exists(destinationPath)) {
        PopupDialog::warning(
            this,
            "Folder Already Exists",
            "The selected destination already exists. Please choose another folder name."
        );
        return;
    }

    restoreDestinationInput->setText(
        QDir::cleanPath(destinationPath)
    );

    restoreStatusLabel->setText(
        "Restore destination selected. You can now start the restore."
    );
}

// ---------------- Restore operation ----------------

void MainWindow::startRestore()
{
    // Prevent overlapping operations.
    if (restoreThread != nullptr ||
        backupThread != nullptr ||
        storageThread != nullptr ||
        comparisonThread != nullptr ||
        deleteThread != nullptr) {
        PopupDialog::information(
            this,
            "Operation In Progress",
            "Another operation is already running. Please wait."
        );
        return;
    }

    // Validate selected snapshot.
    bool idOk = false;

    const qlonglong snapshotId =
        restoreSnapshotCombo->currentData().toLongLong(&idOk);

    if (!idOk || snapshotId <= 0) {
        PopupDialog::warning(
            this,
            "No Snapshot Selected",
            "Please select a completed snapshot."
        );
        return;
    }

    // Validate destination.
    const QString selectedDestination =
        restoreDestinationInput->text().trimmed();

    if (selectedDestination.isEmpty()) {
        PopupDialog::warning(
            this,
            "Missing Destination",
            "Please choose a destination folder for the restored files."
        );
        return;
    }

    const QString destinationPath =
        QDir::cleanPath(
            QFileInfo(selectedDestination).absoluteFilePath()
        );

    const QFileInfo destinationInfo(destinationPath);
    const QString parentPath = destinationInfo.absolutePath();

    if (!QFileInfo(parentPath).exists() ||
        !QFileInfo(parentPath).isDir()) {
        PopupDialog::warning(
            this,
            "Invalid Destination",
            "The parent folder does not exist or is not a directory."
        );
        return;
    }

    if (QFileInfo::exists(destinationPath)) {
        PopupDialog::warning(
            this,
            "Destination Already Exists",
            "The destination folder already exists. Please choose a new folder."
        );
        return;
    }

    // Validate the configured vault.
    const QString vaultRoot = vaultSettings.vaultRoot();

    if (!VaultSettings::containsVault(vaultRoot)) {
        PopupDialog::warning(
            this,
            "Backup Vault Not Found",
            "The configured backup vault or its database could not be found."
        );
        return;
    }

    // Confirm before restoring.
    const auto confirmation = PopupDialog::question(
        this,
        "Confirm Restore",
        QString(
            "Restore the selected snapshot into:\n\n%1\n\n"
            "The destination must remain a new folder."
        ).arg(destinationPath),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );

    if (confirmation != QMessageBox::Yes) {
        return;
    }

    qInfo() << "User started restore."
            << "Snapshot ID:" << snapshotId
            << "Destination:" << destinationPath
            << "Vault:" << vaultRoot;

    // Prepare GUI.
    startRestoreButton->setEnabled(false);
    browseRestoreDestinationButton->setEnabled(false);
    restoreSnapshotCombo->setEnabled(false);
    restoreDestinationInput->setEnabled(false);

    chooseVaultButton->setEnabled(false);
    resetVaultButton->setEnabled(false);

    restoreProgressBar->setRange(0, 0);
    restoreProgressBar->setVisible(true);

    restoreStatusLabel->setText(
        "Restore in progress. Please wait..."
    );

    restoreSummaryLabel->clear();

    statusBar()->showMessage("Restoring snapshot...");

    QPointer<MainWindow> guard(this);

    // Create worker thread.
    QThread *thread = QThread::create(
        [guard, snapshotId, destinationPath, vaultRoot]()
        {
            // DatabaseManager must be created and used
            // inside this worker thread.
            DatabaseManager database(vaultRoot);

            Status openStatus = database.open();

            if (!openStatus.isOk()) {
                const QString errorMessage = openStatus.message();

                qCritical() << "Restore worker could not open database:"
                            << errorMessage;

                if (!guard) return;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        guard->restoreStatusLabel->setText(
                            "Restore failed."
                        );

                        PopupDialog::critical(
                            guard.data(),
                            "Restore Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage(
                            "Restore failed.",
                            5000
                        );
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            // Create restore dependencies inside the worker.
            ChunkStorage storage(vaultRoot);

            RestoreEngine engine(
                vaultRoot,
                database,
                storage
            );

            // Prepare restore request.
            RestoreRequest request;
            request.snapshotId =
                static_cast<std::int64_t>(snapshotId);

            request.destinationPath = destinationPath;

            // Execute restore.
            auto result = engine.restore(request);

            // Handle restore failure.
            if (!result.isOk()) {
                const QString errorMessage = result.message();

                qCritical() << "Restore operation failed:"
                            << errorMessage;

                if (!guard) return;

                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, errorMessage]()
                    {
                        if (!guard) return;

                        guard->restoreStatusLabel->setText(
                            "Restore failed."
                        );

                        PopupDialog::critical(
                            guard.data(),
                            "Restore Failed",
                            errorMessage
                        );

                        guard->statusBar()->showMessage(
                            "Restore failed.",
                            5000
                        );
                    },
                    Qt::QueuedConnection
                );

                return;
            }

            // Read restore summary.
            const RestoreSummary summary = result.value();

            const QString successMessage = QString(
                "Restore completed successfully!\n\n"
                "Files restored: %1\n"
                "Directories restored: %2\n"
                "Chunks read: %3\n"
                "Data restored: %4"
            )
            .arg(static_cast<qulonglong>(summary.filesRestored))
            .arg(static_cast<qulonglong>(summary.directoriesRestored))
            .arg(static_cast<qulonglong>(summary.chunksRead))
            .arg(
                QLocale().formattedDataSize(
                    static_cast<qint64>(summary.bytesRestored)
                )
            );

            qInfo() << "Restore completed."
                    << "Snapshot ID:" << summary.snapshotId
                    << "Files:" << summary.filesRestored
                    << "Directories:" << summary.directoriesRestored
                    << "Chunks:" << summary.chunksRead
                    << "Bytes:" << summary.bytesRestored;

            if (!guard) return;

            // Send result back to the GUI thread.
            QMetaObject::invokeMethod(
                guard.data(),
                [guard, successMessage, destinationPath]()
                {
                    if (!guard) return;

                    guard->restoreStatusLabel->setText(
                        "Restore completed successfully."
                    );

                    guard->restoreSummaryLabel->setText(
                        successMessage +
                        "\n\nDestination: " + destinationPath
                    );

                    guard->statusBar()->showMessage(
                        "Restore completed successfully.",
                        5000
                    );

                    guard->refreshStorageUsage();

                    PopupDialog::information(
                        guard.data(),
                        "Restore Complete",
                        successMessage
                    );
                },
                Qt::QueuedConnection
            );
        }
    );

    restoreThread = thread;

    // Handle worker completion.
    connect(
        thread,
        &QThread::finished,
        this,
        [this, thread]()
        {
            if (restoreThread == thread) {
                restoreThread = nullptr;
            }

            restoreProgressBar->setVisible(false);

            const bool hasSnapshots =
                restoreSnapshotCombo->currentData().isValid();

            restoreSnapshotCombo->setEnabled(hasSnapshots);
            startRestoreButton->setEnabled(hasSnapshots);

            browseRestoreDestinationButton->setEnabled(true);
            restoreDestinationInput->setEnabled(true);

            chooseVaultButton->setEnabled(true);
            resetVaultButton->setEnabled(
                vaultSettings.isCustomRoot()
            );

            if (storageRefreshPending) {
                storageRefreshPending = false;
                refreshStorageUsage();
            }

            thread->deleteLater();
        }
    );

    // Start worker.
    thread->start();
}
}
