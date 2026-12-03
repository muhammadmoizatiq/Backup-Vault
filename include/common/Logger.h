#pragma once

#include <QString>
#include <QLoggingCategory>

namespace bv {

class Logger {
public:
    static void initialize();

private:
    static void messageHandler(
        QtMsgType type,
        const QMessageLogContext &context,
        const QString &message
    );
};

} // namespace bv