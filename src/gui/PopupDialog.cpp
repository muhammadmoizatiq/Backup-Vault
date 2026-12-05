#include "gui/PopupDialog.h"

#include <QColor>
#include <QDialog>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWidget>

namespace bv {

namespace {

QMessageBox::StandardButton showPopup(
    QWidget *parent,
    const QString &title,
    const QString &message,
    const QString &icon,
    QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton,
    bool returnSelectedButton
) {
    QDialog dialog(parent);

    dialog.setModal(true);
    dialog.setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    dialog.setAttribute(Qt::WA_TranslucentBackground);
    dialog.setMinimumWidth(440);

    QVBoxLayout *outerLayout = new QVBoxLayout(&dialog);
    outerLayout->setContentsMargins(24, 24, 24, 24);

    QFrame *card = new QFrame;
    card->setObjectName("popupCard");

    QGraphicsDropShadowEffect *shadow =
        new QGraphicsDropShadowEffect(card);
    shadow->setBlurRadius(32);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(15, 23, 42, 110));
    card->setGraphicsEffect(shadow);

    outerLayout->addWidget(card);

    QVBoxLayout *cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 26, 28, 22);
    cardLayout->setSpacing(22);

    QHBoxLayout *bodyLayout = new QHBoxLayout;
    bodyLayout->setSpacing(18);

    QLabel *iconLabel = new QLabel(icon);
    iconLabel->setObjectName("popupIcon");
    iconLabel->setFixedSize(44, 44);
    iconLabel->setAlignment(Qt::AlignCenter);

    QVBoxLayout *textLayout = new QVBoxLayout;
    textLayout->setSpacing(6);

    QLabel *titleLabel = new QLabel(title);
    titleLabel->setObjectName("popupTitle");

    QLabel *messageLabel = new QLabel(message);
    messageLabel->setObjectName("popupMessage");
    messageLabel->setWordWrap(true);

    textLayout->addWidget(titleLabel);
    textLayout->addWidget(messageLabel);

    bodyLayout->addWidget(iconLabel, 0, Qt::AlignTop);
    bodyLayout->addLayout(textLayout, 1);

    QHBoxLayout *buttonLayout = new QHBoxLayout;
    buttonLayout->addStretch();

    const QList<QPair<QMessageBox::StandardButton, QString>> buttonOptions = {
        {QMessageBox::Ok, "OK"},
        {QMessageBox::Yes, "Yes"},
        {QMessageBox::No, "No"},
        {QMessageBox::Cancel, "Cancel"},
        {QMessageBox::Close, "Close"},
        {QMessageBox::Save, "Save"},
        {QMessageBox::Discard, "Discard"},
        {QMessageBox::Retry, "Retry"},
        {QMessageBox::Abort, "Abort"},
        {QMessageBox::Ignore, "Ignore"},
        {QMessageBox::Apply, "Apply"},
        {QMessageBox::Reset, "Reset"},
        {QMessageBox::Help, "Help"}
    };

    QMessageBox::StandardButton firstButton = QMessageBox::NoButton;

    for (const auto &option : buttonOptions) {
        const QMessageBox::StandardButton standardButton = option.first;

        if (!buttons.testFlag(standardButton)) {
            continue;
        }

        if (firstButton == QMessageBox::NoButton) {
            firstButton = standardButton;
        }

        QPushButton *button = new QPushButton(option.second);
        button->setObjectName("popupButton");
        button->setCursor(Qt::PointingHandCursor);

        if (standardButton == defaultButton) {
            button->setDefault(true);
        }

        buttonLayout->addWidget(button);

        QObject::connect(
            button,
            &QPushButton::clicked,
            &dialog,
            [&dialog, standardButton, returnSelectedButton]() {
                if (returnSelectedButton) {
                    dialog.done(static_cast<int>(standardButton));
                } else {
                    dialog.accept();
                }
            }
        );
    }

    if (firstButton == QMessageBox::NoButton) {
        return QMessageBox::NoButton;
    }

    if (defaultButton == QMessageBox::NoButton ||
        !buttons.testFlag(defaultButton)) {
        for (int i = 0; i < buttonLayout->count(); ++i) {
            QPushButton *button =
                qobject_cast<QPushButton *>(
                    buttonLayout->itemAt(i)->widget()
                );

            if (button) {
                button->setDefault(true);
                break;
            }
        }
    }

    cardLayout->addLayout(bodyLayout);
    cardLayout->addLayout(buttonLayout);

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

    const int result = dialog.exec();

    if (returnSelectedButton) {
        return static_cast<QMessageBox::StandardButton>(result);
    }

    return QMessageBox::Ok;
}

}

void PopupDialog::information(
    QWidget *parent,
    const QString &title,
    const QString &message
) {
    showPopup(
        parent, title, message, "i",
        QMessageBox::Ok, QMessageBox::Ok, false
    );
}

void PopupDialog::warning(
    QWidget *parent,
    const QString &title,
    const QString &message
) {
    showPopup(
        parent, title, message, "!",
        QMessageBox::Ok, QMessageBox::Ok, false
    );
}

void PopupDialog::critical(
    QWidget *parent,
    const QString &title,
    const QString &message
) {
    showPopup(
        parent, title, message, "×",
        QMessageBox::Ok, QMessageBox::Ok, false
    );
}

QMessageBox::StandardButton PopupDialog::question(
    QWidget *parent,
    const QString &title,
    const QString &message,
    QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton defaultButton
) {
    return showPopup(
        parent, title, message, "?",
        buttons, defaultButton, true
    );
}

}
