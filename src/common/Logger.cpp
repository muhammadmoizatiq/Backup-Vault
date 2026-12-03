#include "common/Logger.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QTextStream>

#include <cstdio>

namespace bv {

namespace {
    QFile logFile;
    QMutex logMutex;
}

void Logger::initialize()
{
    QMutexLocker locker(&logMutex);

    // Get the application's writable data directory.
    QString logDirectory =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);

    // Create the directory if it does not exist.
    QDir().mkpath(logDirectory);

    // Open the log file in append mode.
    logFile.setFileName(logDirectory + "/BackupVault.log");

    if (!logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        std::fprintf(stderr, "BackupVault: Could not open log file.\n");
        return;
    }

    // Redirect Qt logging messages to our handler.
    qInstallMessageHandler(Logger::messageHandler);

       QTextStream stream(&logFile);
    stream << "[INFO] BackupVault logging initialized.\n";
    stream.flush();
}

void Logger::messageHandler(
    QtMsgType type,
    const QMessageLogContext &context,
    const QString &message)
{
    QMutexLocker locker(&logMutex);

    QString level;

    switch (type) {
    case QtDebugMsg:
        level = "DEBUG";
        break;

    case QtInfoMsg:
        level = "INFO";
        break;

    case QtWarningMsg:
        level = "WARNING";
        break;

    case QtCriticalMsg:
        level = "CRITICAL";
        break;

    case QtFatalMsg:
        level = "FATAL";
        break;
    }

    QString timestamp =
        QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss");

    QTextStream stream(&logFile);

    stream << "[" << timestamp << "] "
           << "[" << level << "] "
           << message;

    if (context.file) {
        stream << " (" << context.file
               << ":" << context.line << ")";
    }

    stream << "\n";
    stream.flush();
}

} // namespace bv