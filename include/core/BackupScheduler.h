#pragma once

#include "common/Result.h"
#include "core/BackupSchedule.h"

#include <QList>
#include <QString>

namespace bv {

class BackupScheduler {
public:
    explicit BackupScheduler(const QString &vaultRoot);

    Status load();

    QList<BackupSchedule> schedules() const;

    Status addSchedule(
        BackupSchedule schedule,
        const QDateTime &nowLocal = QDateTime::currentDateTime()
    );

    Status updateSchedule(
        BackupSchedule schedule,
        const QDateTime &nowLocal = QDateTime::currentDateTime()
    );

    Status removeSchedule(const QString &id);

    Status setEnabled(
        const QString &id,
        bool enabled,
        const QDateTime &nowLocal = QDateTime::currentDateTime()
    );

    Result<QList<BackupSchedule>> takeDueSchedules(
        const QDateTime &nowUtc = QDateTime::currentDateTimeUtc()
    );

private:
    Status saveSchedules(
        const QList<BackupSchedule> &schedules
    ) const;

    QString m_scheduleFilePath;
    QList<BackupSchedule> m_schedules;
};

} // namespace bv
