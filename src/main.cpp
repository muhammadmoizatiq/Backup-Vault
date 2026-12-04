
#include <QApplication>
#include "gui/MainWindow.h"
#include "common/Logger.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    app.setOrganizationName("Bro Code");
    app.setApplicationName("BackupVault");

          bv::Logger::initialize();

    bv::MainWindow window;
    window.show();

    return app.exec();
}
