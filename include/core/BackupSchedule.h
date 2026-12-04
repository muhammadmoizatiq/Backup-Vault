#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QTime>

namespace bv {

enum class BackupScheduleFrequency {
    Daily,
    Weekly
};

struct BackupSchedule {
    QString id;
    QString name;

    QStringList sourcePaths;
    QString snapshotName;

    BackupScheduleFrequency frequency =
        BackupScheduleFrequency::Daily;

    QTime scheduledTime;

    Qt::DayOfWeek dayOfWeek = Qt::Monday;

    bool enabled = true;

    QDateTime nextRunUtc;
};

} // namespace bv
