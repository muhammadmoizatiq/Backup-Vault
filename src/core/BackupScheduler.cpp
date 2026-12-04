#include "core/BackupScheduler.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

namespace bv {
namespace {

constexpr int kScheduleFileVersion = 1;

QString frequencyToString(BackupScheduleFrequency frequency)
{
    switch (frequency) {
    case BackupScheduleFrequency::Daily:
        return "daily";
    case BackupScheduleFrequency::Weekly:
        return "weekly";
    }

    return QString();
}

bool frequencyFromString(
    const QString &value,
    BackupScheduleFrequency &frequency
)
{
    if (value == "daily") {
        frequency = BackupScheduleFrequency::Daily;
        return true;
    }

    if (value == "weekly") {
        frequency = BackupScheduleFrequency::Weekly;
        return true;
    }

    return false;
}

QDateTime calculateNextRun(
    const BackupSchedule &schedule,
    const QDateTime &nowLocal
)
{
    if (!nowLocal.isValid() || !schedule.scheduledTime.isValid()) {
        return QDateTime();
    }

    // Always calculate recurrence using the machine's local timezone.
    const QDateTime localNow = nowLocal.toLocalTime();
    const QDate today = localNow.date();

    QDate nextDate = today;

    if (schedule.frequency == BackupScheduleFrequency::Daily) {
        const QDateTime candidate(nextDate, schedule.scheduledTime);

        if (candidate <= localNow) {
            nextDate = nextDate.addDays(1);
        }
    } else {
        const int targetDay = static_cast<int>(schedule.dayOfWeek);
        const int currentDay = today.dayOfWeek();

        int daysAhead = (targetDay - currentDay + 7) % 7;

        const QDateTime candidate(
            today.addDays(daysAhead),
            schedule.scheduledTime
        );

        if (candidate <= localNow) {
            daysAhead += 7;
        }

        nextDate = today.addDays(daysAhead);
    }

    return QDateTime(nextDate, schedule.scheduledTime).toUTC();
}

Status validateSchedule(const BackupSchedule &schedule)
{
    if (schedule.id.trimmed().isEmpty()) {
        return Status::failure("Schedule ID cannot be empty.");
    }

    if (schedule.name.trimmed().isEmpty()) {
        return Status::failure("Schedule name cannot be empty.");
    }

    if (schedule.sourcePaths.isEmpty()) {
        return Status::failure("A schedule must contain at least one source path.");
    }

    for (const QString &path : schedule.sourcePaths) {
        if (path.trimmed().isEmpty()) {
            return Status::failure("Schedule source paths cannot be empty.");
        }
    }

    if (schedule.snapshotName.trimmed().isEmpty()) {
        return Status::failure("Snapshot name cannot be empty.");
    }

    if (!schedule.scheduledTime.isValid()) {
        return Status::failure("Schedule time is invalid.");
    }

    if (schedule.frequency != BackupScheduleFrequency::Daily &&
        schedule.frequency != BackupScheduleFrequency::Weekly) {
        return Status::failure("Schedule frequency is invalid.");
    }

    if (schedule.frequency == BackupScheduleFrequency::Weekly) {
        const int day = static_cast<int>(schedule.dayOfWeek);

        if (day < static_cast<int>(Qt::Monday) ||
            day > static_cast<int>(Qt::Sunday)) {
            return Status::failure("Weekly schedule day is invalid.");
        }
    }


    return Status::success();
}

QJsonObject scheduleToJson(const BackupSchedule &schedule)
{
    QJsonArray sources;

    for (const QString &path : schedule.sourcePaths) {
        sources.append(path);
    }

    QJsonObject object;
    object["id"] = schedule.id;
    object["name"] = schedule.name;
    object["sourcePaths"] = sources;
    object["snapshotName"] = schedule.snapshotName;
    object["frequency"] = frequencyToString(schedule.frequency);
    object["scheduledTime"] = schedule.scheduledTime.toString("HH:mm");
    object["dayOfWeek"] = static_cast<int>(schedule.dayOfWeek);
    object["enabled"] = schedule.enabled;
    object["nextRunUtc"] = schedule.nextRunUtc.toUTC().toString(Qt::ISODateWithMs);

    return object;
}

bool scheduleFromJson(
    const QJsonObject &object,
    BackupSchedule &schedule
)
{
    if (!object["id"].isString() ||
        !object["name"].isString() ||
        !object["sourcePaths"].isArray() ||
        !object["snapshotName"].isString() ||
        !object["frequency"].isString() ||
        !object["scheduledTime"].isString() ||
        !object["dayOfWeek"].isDouble() ||
        !object["enabled"].isBool() ||
        !object["nextRunUtc"].isString()) {
        return false;
    }

    schedule.id = object["id"].toString();
    schedule.name = object["name"].toString();
    schedule.snapshotName = object["snapshotName"].toString();
    schedule.enabled = object["enabled"].toBool();

    if (!frequencyFromString(
            object["frequency"].toString(),
            schedule.frequency)) {
        return false;
    }

    schedule.scheduledTime =
        QTime::fromString(object["scheduledTime"].toString(), "HH:mm");

    schedule.dayOfWeek =
        static_cast<Qt::DayOfWeek>(object["dayOfWeek"].toInt());

    const QJsonArray sources = object["sourcePaths"].toArray();

    for (const QJsonValue &source : sources) {
        if (!source.isString()) {
            return false;
        }

        schedule.sourcePaths.append(source.toString());
    }

    const QString nextRunText = object["nextRunUtc"].toString();

    if (schedule.enabled) {
        schedule.nextRunUtc = QDateTime::fromString(
            nextRunText,
            Qt::ISODateWithMs
        );

        if (!schedule.nextRunUtc.isValid()) {
            return false;
        }

        schedule.nextRunUtc = schedule.nextRunUtc.toUTC();
    } else {
        schedule.nextRunUtc = QDateTime();
    }

    return validateSchedule(schedule).isOk();
}

} // namespace

BackupScheduler::BackupScheduler(const QString &vaultRoot)
{
    m_scheduleFilePath =
        QDir(vaultRoot).filePath("storage/schedules.json");
}

Status BackupScheduler::saveSchedules(
    const QList<BackupSchedule> &schedules
) const
{
    const QString directoryPath =
        QFileInfo(m_scheduleFilePath).absolutePath();

    if (!QDir().mkpath(directoryPath)) {
        return Status::failure(
            "Could not create schedule directory: " + directoryPath
        );
    }

    QJsonArray array;

    for (const BackupSchedule &schedule : schedules) {
        array.append(scheduleToJson(schedule));
    }

    QJsonObject root;
    root["version"] = kScheduleFileVersion;
    root["schedules"] = array;

    const QByteArray data =
        QJsonDocument(root).toJson(QJsonDocument::Indented);

    QSaveFile file(m_scheduleFilePath);

    if (!file.open(QIODevice::WriteOnly)) {
        return Status::failure(
            "Could not open schedule file for writing: " +
            file.errorString()
        );
    }

    if (file.write(data) != data.size()) {
        return Status::failure(
            "Could not write complete schedule file: " +
            file.errorString()
        );
    }

    if (!file.commit()) {
        return Status::failure(
            "Could not commit schedule file: " +
            file.errorString()
        );
    }

    return Status::success();
}

Status BackupScheduler::load()
{
    if (!QFileInfo::exists(m_scheduleFilePath)) {
        m_schedules.clear();
        return Status::success();
    }

    QFile file(m_scheduleFilePath);

    if (!file.open(QIODevice::ReadOnly)) {
        return Status::failure(
            "Could not open schedule file: " + file.errorString()
        );
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(file.readAll(), &parseError);

    if (parseError.error != QJsonParseError::NoError ||
        !document.isObject()) {
        return Status::failure(
            "Schedule file contains invalid JSON: " +
            parseError.errorString()
        );
    }

    const QJsonObject root = document.object();

    if (!root["version"].isDouble() ||
        root["version"].toInt() != kScheduleFileVersion ||
        !root["schedules"].isArray()) {
        return Status::failure(
            "Schedule file has an unsupported format or version."
        );
    }

    QList<BackupSchedule> loadedSchedules;
    const QJsonArray array = root["schedules"].toArray();

    for (const QJsonValue &value : array) {
        if (!value.isObject()) {
            return Status::failure(
                "Schedule file contains an invalid schedule entry."
            );
        }

        BackupSchedule schedule;

        if (!scheduleFromJson(value.toObject(), schedule)) {
            return Status::failure(
                "Schedule file contains an invalid schedule."
            );
        }

        for (const BackupSchedule &existing : loadedSchedules) {
            if (existing.id == schedule.id) {
                return Status::failure(
                    "Schedule file contains duplicate schedule IDs."
                );
            }
        }

        loadedSchedules.append(schedule);
    }

    m_schedules = loadedSchedules;
    return Status::success();
}

QList<BackupSchedule> BackupScheduler::schedules() const
{
    return m_schedules;
}

Status BackupScheduler::addSchedule(
    BackupSchedule schedule,
    const QDateTime &nowLocal
)
{
    if (schedule.id.trimmed().isEmpty()) {
        schedule.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    }

    const Status validation = validateSchedule(schedule);

    if (!validation.isOk()) {
        return validation;
    }

    for (const BackupSchedule &existing : m_schedules) {
        if (existing.id == schedule.id) {
            return Status::failure("A schedule with this ID already exists.");
        }
    }

    if (schedule.enabled) {
        schedule.nextRunUtc = calculateNextRun(schedule, nowLocal);

        if (!schedule.nextRunUtc.isValid()) {
            return Status::failure("Could not calculate the next schedule time.");
        }
    } else {
        schedule.nextRunUtc = QDateTime();
    }

    QList<BackupSchedule> updatedSchedules = m_schedules;
    updatedSchedules.append(schedule);

    const Status saveStatus = saveSchedules(updatedSchedules);

    if (!saveStatus.isOk()) {
        return saveStatus;
    }

    m_schedules = updatedSchedules;
    return Status::success();
}

Status BackupScheduler::updateSchedule(
    BackupSchedule schedule,
    const QDateTime &nowLocal
)
{
    const Status validation = validateSchedule(schedule);

    if (!validation.isOk()) {
        return validation;
    }

    QList<BackupSchedule> updatedSchedules = m_schedules;
    int index = -1;

    for (int i = 0; i < updatedSchedules.size(); ++i) {
        if (updatedSchedules[i].id == schedule.id) {
            index = i;
            break;
        }
    }

    if (index < 0) {
        return Status::failure("Schedule was not found.");
    }

    if (schedule.enabled) {
        schedule.nextRunUtc = calculateNextRun(schedule, nowLocal);

        if (!schedule.nextRunUtc.isValid()) {
            return Status::failure("Could not calculate the next schedule time.");
        }
    } else {
        schedule.nextRunUtc = QDateTime();
    }

    updatedSchedules[index] = schedule;

    const Status saveStatus = saveSchedules(updatedSchedules);

    if (!saveStatus.isOk()) {
        return saveStatus;
    }

    m_schedules = updatedSchedules;
    return Status::success();
}

Status BackupScheduler::removeSchedule(const QString &id)
{
    QList<BackupSchedule> updatedSchedules = m_schedules;

    for (int i = 0; i < updatedSchedules.size(); ++i) {
        if (updatedSchedules[i].id != id) {
            continue;
        }

        updatedSchedules.removeAt(i);

        const Status saveStatus = saveSchedules(updatedSchedules);

        if (!saveStatus.isOk()) {
            return saveStatus;
        }

        m_schedules = updatedSchedules;
        return Status::success();
    }

    return Status::failure("Schedule was not found.");
}

Status BackupScheduler::setEnabled(
    const QString &id,
    bool enabled,
    const QDateTime &nowLocal
)
{
    for (const BackupSchedule &schedule : m_schedules) {
        if (schedule.id != id) {
            continue;
        }

        BackupSchedule updated = schedule;
        updated.enabled = enabled;

        return updateSchedule(updated, nowLocal);
    }

    return Status::failure("Schedule was not found.");
}

Result<QList<BackupSchedule>> BackupScheduler::takeDueSchedules(
    const QDateTime &nowUtc
)
{
    if (!nowUtc.isValid()) {
        return Result<QList<BackupSchedule>>::failure(
            "Current UTC time is invalid."
        );
    }

    const QDateTime currentUtc = nowUtc.toUTC();

    QList<BackupSchedule> dueSchedules;
    QList<BackupSchedule> updatedSchedules = m_schedules;

    for (BackupSchedule &schedule : updatedSchedules) {
        if (!schedule.enabled ||
            !schedule.nextRunUtc.isValid() ||
            schedule.nextRunUtc > currentUtc) {
            continue;
        }

        dueSchedules.append(schedule);

        const QDateTime nowLocal = currentUtc.toLocalTime();
        schedule.nextRunUtc = calculateNextRun(schedule, nowLocal);

        if (!schedule.nextRunUtc.isValid()) {
            return Result<QList<BackupSchedule>>::failure(
                "Could not calculate the next schedule time."
            );
        }
    }

    if (dueSchedules.isEmpty()) {
        return Result<QList<BackupSchedule>>::success({});
    }

    const Status saveStatus = saveSchedules(updatedSchedules);

    if (!saveStatus.isOk()) {
        return Result<QList<BackupSchedule>>::failure(
            "Could not save updated schedule times: " +
            saveStatus.message()
        );
    }

    m_schedules = updatedSchedules;

    return Result<QList<BackupSchedule>>::success(dueSchedules);
}

} // namespace bv
