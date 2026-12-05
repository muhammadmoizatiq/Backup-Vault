#ifndef POPUPDIALOG_H
#define POPUPDIALOG_H

#include <QMessageBox>
#include <QString>

class QWidget;

namespace bv {

class PopupDialog
{
public:
    static void information(
        QWidget *parent,
        const QString &title,
        const QString &message
    );

    static void warning(
        QWidget *parent,
        const QString &title,
        const QString &message
    );

    static void critical(
        QWidget *parent,
        const QString &title,
        const QString &message
    );

    static QMessageBox::StandardButton question(
        QWidget *parent,
        const QString &title,
        const QString &message,
        QMessageBox::StandardButtons buttons = QMessageBox::Yes | QMessageBox::No,
        QMessageBox::StandardButton defaultButton = QMessageBox::No
    );
};

}

#endif
