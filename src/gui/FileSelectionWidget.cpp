#include "gui/FileSelectionWidget.h"

#include <QAbstractItemModel>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <QDialog>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>


namespace bv {

FileSelectionWidget::FileSelectionWidget(QWidget *parent)
    : QWidget(parent),
      pathList(new QListWidget(this)),
      addFolderButton(new QPushButton("Add Folder", this)),
      addFilesButton(new QPushButton("Add Files", this)),
      removeButton(new QPushButton("Remove Selected", this))
{
    pathList->setMinimumHeight(130);
    pathList->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    pathList->setIconSize(QSize(20, 20));
    pathList->setTextElideMode(Qt::ElideMiddle);
    pathList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);

    addFolderButton->setObjectName("secondaryButton");
    addFilesButton->setObjectName("secondaryButton");
    removeButton->setObjectName("dangerButton");
    removeButton->setEnabled(false);

    addFolderButton->setMinimumHeight(40);
    addFilesButton->setMinimumHeight(40);
    removeButton->setMinimumHeight(40);

    addFolderButton->setCursor(Qt::PointingHandCursor);
    addFilesButton->setCursor(Qt::PointingHandCursor);
    removeButton->setCursor(Qt::PointingHandCursor);

    QLabel *countLabel = new QLabel("No items added yet", this);
    countLabel->setObjectName("cardDescription");

    QHBoxLayout *buttonLayout = new QHBoxLayout;
    buttonLayout->setSpacing(10);

    buttonLayout->addWidget(addFolderButton, 1);
    buttonLayout->addWidget(addFilesButton, 1);
    buttonLayout->addWidget(removeButton, 1);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(10);

    mainLayout->addWidget(pathList, 1);
    mainLayout->addWidget(countLabel);
    mainLayout->addLayout(buttonLayout);

    auto onListChanged = [this, countLabel]() {
        const int n = pathList->count();

        countLabel->setText(
            n == 0 ? QString("No items added yet")
                   : QString("%1 item%2 selected")
                         .arg(n)
                         .arg(n == 1 ? "" : "s"));

        emit pathsChanged();
    };

    connect(pathList->model(), &QAbstractItemModel::rowsInserted,
            this, onListChanged);

    connect(pathList->model(), &QAbstractItemModel::rowsRemoved,
            this, onListChanged);

    connect(pathList, &QListWidget::itemSelectionChanged, this, [this]() {
        removeButton->setEnabled(!pathList->selectedItems().isEmpty());
    });

    connect(addFolderButton, &QPushButton::clicked,
            this, &FileSelectionWidget::addFolder);

    connect(addFilesButton, &QPushButton::clicked,
            this, &FileSelectionWidget::addFiles);

    connect(removeButton, &QPushButton::clicked,
            this, &FileSelectionWidget::removeSelected);
}

void FileSelectionWidget::addFolder()
{
    QString folderPath = QFileDialog::getExistingDirectory(
        this, "Select Folder");

    if (!folderPath.isEmpty()) {
        addPath(folderPath);
    }
}

void FileSelectionWidget::addFiles()
{
    QStringList filePaths = QFileDialog::getOpenFileNames(
        this, "Select Files");

    for (const QString &filePath : filePaths) {
        addPath(filePath);
    }
}

void FileSelectionWidget::addPath(const QString &path)
{
   if (paths.contains(path)) {
        QDialog dialog(this);
        dialog.setModal(true);
        dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
        dialog.setAttribute(Qt::WA_TranslucentBackground);
        dialog.setMinimumWidth(440);

        // Outer margin leaves room for the shadow.
        QVBoxLayout *outerLayout = new QVBoxLayout(&dialog);
        outerLayout->setContentsMargins(24, 24, 24, 24);

        QFrame *card = new QFrame;
        card->setObjectName("popupCard");

        QGraphicsDropShadowEffect *shadow = new QGraphicsDropShadowEffect(card);
        shadow->setBlurRadius(32);
        shadow->setOffset(0, 6);
        shadow->setColor(QColor(15, 23, 42, 110));
        card->setGraphicsEffect(shadow);

        outerLayout->addWidget(card);

        QVBoxLayout *cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(28, 26, 28, 22);
        cardLayout->setSpacing(22);

        // Icon + text
        QHBoxLayout *bodyLayout = new QHBoxLayout;
        bodyLayout->setSpacing(18);

        QLabel *iconLabel = new QLabel("i");
        iconLabel->setObjectName("popupIcon");
        iconLabel->setFixedSize(44, 44);
        iconLabel->setAlignment(Qt::AlignCenter);

        QVBoxLayout *textLayout = new QVBoxLayout;
        textLayout->setSpacing(6);

        QLabel *titleLabel = new QLabel("Already selected");
        titleLabel->setObjectName("popupTitle");

        QLabel *messageLabel = new QLabel(
            "This file or folder has already been added to your backup sources."
        );
        messageLabel->setObjectName("popupMessage");
        messageLabel->setWordWrap(true);

        textLayout->addWidget(titleLabel);
        textLayout->addWidget(messageLabel);

        bodyLayout->addWidget(iconLabel, 0, Qt::AlignTop);
        bodyLayout->addLayout(textLayout, 1);

        // Button row
        QHBoxLayout *buttonLayout = new QHBoxLayout;
        buttonLayout->addStretch();

        QPushButton *okButton = new QPushButton("OK");
        okButton->setObjectName("popupButton");
        okButton->setCursor(Qt::PointingHandCursor);
        okButton->setDefault(true);
        buttonLayout->addWidget(okButton);

        cardLayout->addLayout(bodyLayout);
        cardLayout->addLayout(buttonLayout);

        connect(okButton, &QPushButton::clicked, &dialog, &QDialog::accept);

        dialog.setStyleSheet(R"(
            QFrame#popupCard {
    background-color: #FFFFFF;
    border: 2px solid #2869B2;
    border-radius: 14px;
}

            QLabel {
                background: transparent;
                font-family: "Segoe UI";
            }

            QLabel#popupIcon {
                background-color: #E3EEFA;
                color: #2869B2;
                border-radius: 22px;
                font-size: 22px;
                font-weight: 700;
            }

            QLabel#popupTitle {
                color: #17243A;
                font-size: 16px;
                font-weight: 700;
            }

            QLabel#popupMessage {
                color: #64748B;
                font-size: 13px;
            }

            QPushButton#popupButton {
                background-color: #2869B2;
                color: #FFFFFF;
                border: none;
                border-radius: 8px;
                padding: 9px 30px;
                min-width: 80px;
                font-family: "Segoe UI";
                font-size: 13px;
                font-weight: 600;
            }

            QPushButton#popupButton:hover {
                background-color: #1F5797;
            }

            QPushButton#popupButton:pressed {
                background-color: #194879;
            }
        )");

        dialog.exec();
        return;
    }
    paths.append(path);

    static QFileIconProvider iconProvider;

    auto *item = new QListWidgetItem(
        iconProvider.icon(QFileInfo(path)), path);

    item->setToolTip(path);
    pathList->addItem(item);
}

void FileSelectionWidget::removeSelected()
{
    int row = pathList->currentRow();

    if (row < 0) {
        return;
    }

    delete pathList->takeItem(row);
    paths.removeAt(row);
}

QStringList FileSelectionWidget::selectedPaths() const
{
    return paths;
}

void FileSelectionWidget::markPathsBackedUp(
    const QStringList &backedUpPaths)
{
    for (int i = 0; i < paths.size(); ++i)
    {
        if (backedUpPaths.contains(paths[i]))
        {
            pathList->item(i)->setText(
                paths[i] + "  [✓ Backed up]"
            );
        }
    }
}

}
