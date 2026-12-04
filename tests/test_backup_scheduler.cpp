#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimeZone>

#include <iostream>

#include "core/BackupScheduler.h"

using namespace bv;

static int failures = 0;

static void check(bool condition, const char *message)
{
    if (!condition) {
        std::cout << "FAIL: " << message << std::endl;
        ++failures;
    }
}

static BackupSchedule makeDailySchedule()
{
    BackupSchedule schedule;
    schedule.id = "daily-test";
    schedule.name = "Daily backup";
    schedule.sourcePaths = {"C:/TestData"};
    schedule.snapshotName = "Daily snapshot";
    schedule.frequency = BackupScheduleFrequency::Daily;
    schedule.scheduledTime = QTime(9, 0);
    schedule.enabled = true;
    return schedule;
}

static bool writeFile(
    const QString &path,
    const QByteArray &data
)
{
    QFile file(path);

    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    return file.write(data) == data.size();
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    QTemporaryDir temporaryDir;

    if (!temporaryDir.isValid()) {
        std::cout << "Cannot create temporary directory." << std::endl;
        return 1;
    }

    const QString vaultRoot = temporaryDir.path();

    const QDateTime fridayMorning(
        QDate(2026, 12, 4),
        QTime(8, 0)
    );

    // Test 1: Add a daily schedule.
    BackupScheduler scheduler(vaultRoot);

    check(
        scheduler.load().isOk(),
        "Loading a missing schedule file should succeed."
    );

    BackupSchedule daily = makeDailySchedule();

    check(
        scheduler.addSchedule(daily, fridayMorning).isOk(),
        "Should add a valid daily schedule."
    );

    check(
        scheduler.schedules().size() == 1,
        "Should contain one schedule after adding."
    );

    check(
        scheduler.schedules().first().nextRunUtc.toLocalTime().date() ==
            fridayMorning.date(),
        "Daily schedule should run today when its time is still ahead."
    );

    check(
        scheduler.schedules().first().nextRunUtc.toLocalTime().time() ==
            QTime(9, 0),
        "Daily schedule should retain its configured time."
    );

    check(
        !scheduler.schedules().first().id.isEmpty(),
        "Schedule should have an ID."
    );

    // Test 1b: UTC input should be normalized to local time.
    BackupScheduler utcScheduler(
        QDir(vaultRoot).filePath("utc-vault")
    );

    BackupSchedule utcSchedule = makeDailySchedule();
    utcSchedule.id = "utc-test";

    const QDateTime utcNow(
        QDate(2026, 12, 4),
        QTime(8, 0),
        QTimeZone::UTC
    );

    const QDateTime futureLocal = utcNow.toLocalTime().addSecs(7200);

    utcSchedule.scheduledTime = QTime(
        futureLocal.time().hour(),
        futureLocal.time().minute()
    );

    const QDateTime expectedLocalRun(
        futureLocal.date(),
        utcSchedule.scheduledTime
    );

    check(
        utcScheduler.addSchedule(utcSchedule, utcNow).isOk(),
        "Should accept UTC input when adding a schedule."
    );

    check(
        utcScheduler.schedules().first().nextRunUtc ==
            expectedLocalRun.toUTC(),
        "UTC input should produce the correct local-time recurrence."
    );

    // Test 2: Reject duplicate IDs.
    check(
        !scheduler.addSchedule(daily, fridayMorning).isOk(),
        "Should reject a duplicate schedule ID."
    );

    check(
        scheduler.schedules().size() == 1,
        "Duplicate insertion should not change the schedule list."
    );

    // Test 3: Reject invalid schedule data.
    BackupSchedule invalid = makeDailySchedule();
    invalid.name = " ";

    check(
        !scheduler.addSchedule(invalid, fridayMorning).isOk(),
        "Should reject a schedule with an empty name."
    );

    invalid = makeDailySchedule();
    invalid.sourcePaths.clear();

    check(
        !scheduler.addSchedule(invalid, fridayMorning).isOk(),
        "Should reject a schedule without source paths."
    );

    check(
        scheduler.schedules().size() == 1,
        "Invalid additions should not change the schedule list."
    );

    // Test 4: Persist schedules across scheduler instances.
    BackupScheduler reloadedScheduler(vaultRoot);

    check(
        reloadedScheduler.load().isOk(),
        "Should reload the saved schedule file."
    );

    check(
        reloadedScheduler.schedules().size() == 1,
        "Reloaded scheduler should contain the saved schedule."
    );

    check(
        reloadedScheduler.schedules().first().id == "daily-test",
        "Reloaded schedule should preserve its ID."
    );

    // Test 5: Update a schedule.
    BackupSchedule updated = reloadedScheduler.schedules().first();
    updated.name = "Updated daily backup";
    updated.scheduledTime = QTime(10, 30);

    check(
        reloadedScheduler.updateSchedule(updated, fridayMorning).isOk(),
        "Should update an existing schedule."
    );

    check(
        reloadedScheduler.schedules().first().name ==
            "Updated daily backup",
        "Updated schedule name should be stored."
    );

    check(
        reloadedScheduler.schedules().first().scheduledTime ==
            QTime(10, 30),
        "Updated schedule time should be stored."
    );

    // Test 6: Disable a schedule.
    check(
        reloadedScheduler.setEnabled(
            "daily-test",
            false,
            fridayMorning
        ).isOk(),
        "Should disable an existing schedule."
    );

    check(
        !reloadedScheduler.schedules().first().enabled,
        "Disabled schedule should report enabled=false."
    );

    check(
        !reloadedScheduler.schedules().first().nextRunUtc.isValid(),
        "Disabled schedule should not have a next run time."
    );

    // Test 7: Re-enable a schedule.
    check(
        reloadedScheduler.setEnabled(
            "daily-test",
            true,
            fridayMorning
        ).isOk(),
        "Should re-enable an existing schedule."
    );

    check(
        reloadedScheduler.schedules().first().nextRunUtc.isValid(),
        "Re-enabled schedule should have a valid next run time."
    );

    // Test 8: Reject updates and removals for missing IDs.
    check(
        !reloadedScheduler.removeSchedule("missing-id").isOk(),
        "Should reject removal of a missing schedule."
    );

    check(
        !reloadedScheduler.setEnabled(
            "missing-id",
            false,
            fridayMorning
        ).isOk(),
        "Should reject enabling or disabling a missing schedule."
    );

    // Test 9: Weekly recurrence.
    BackupScheduler weeklyScheduler(
        QDir(vaultRoot).filePath("weekly-vault")
    );

    BackupSchedule weekly = makeDailySchedule();
    weekly.id = "weekly-test";
    weekly.frequency = BackupScheduleFrequency::Weekly;
    weekly.dayOfWeek = Qt::Monday;
    weekly.scheduledTime = QTime(11, 0);

    check(
        weeklyScheduler.addSchedule(weekly, fridayMorning).isOk(),
        "Should add a valid weekly schedule."
    );

    check(
        weeklyScheduler.schedules().first().nextRunUtc.toLocalTime().date() ==
            QDate(2026, 12, 7),
        "Friday weekly schedule should next run on the following Monday."
    );

    // Test 10: A schedule should not be due before its next run.
    const QDateTime beforeDue =
        reloadedScheduler.schedules().first().nextRunUtc.addSecs(-60);

    Result<QList<BackupSchedule>> notDue =
        reloadedScheduler.takeDueSchedules(beforeDue);

    check(
        notDue.isOk() && notDue.value().isEmpty(),
        "Should return no schedules before their next run."
    );

    // Test 11: Due schedule should be returned and advanced.
    const QDateTime dueTime =
        reloadedScheduler.schedules().first().nextRunUtc;

    Result<QList<BackupSchedule>> due =
        reloadedScheduler.takeDueSchedules(dueTime);

    check(
        due.isOk() && due.value().size() == 1,
        "Should return a schedule when its next run is due."
    );

    check(
        reloadedScheduler.schedules().first().nextRunUtc > dueTime,
        "Taking a due schedule should advance its next run."
    );

    // Test 11b: Multiple missed days should produce only one due occurrence.
    BackupScheduler missedScheduler(
        QDir(vaultRoot).filePath("missed-vault")
    );

    BackupSchedule missedSchedule = makeDailySchedule();
    missedSchedule.id = "missed-test";

    check(
        missedScheduler.addSchedule(missedSchedule, fridayMorning).isOk(),
        "Should add a schedule for missed-run testing."
    );

    const QDateTime missedNow =
        missedScheduler.schedules().first().nextRunUtc.addDays(5);

    Result<QList<BackupSchedule>> missedDue =
        missedScheduler.takeDueSchedules(missedNow);

    check(
        missedDue.isOk() && missedDue.value().size() == 1,
        "Several missed days should produce only one due occurrence."
    );

    check(
        missedScheduler.schedules().first().nextRunUtc > missedNow,
        "Next run should advance beyond the current time."
    );

    Result<QList<BackupSchedule>> repeatedMissedDue =
        missedScheduler.takeDueSchedules(missedNow);

    check(
        repeatedMissedDue.isOk() && repeatedMissedDue.value().isEmpty(),
        "The same missed occurrence should not be returned twice."
    );

    // Test 12: Due time advancement should persist.
    BackupScheduler afterDueReload(vaultRoot);

    check(
        afterDueReload.load().isOk(),
        "Should reload after taking a due schedule."
    );

    check(
        afterDueReload.schedules().first().nextRunUtc ==
            reloadedScheduler.schedules().first().nextRunUtc,
        "Advanced next run should persist to disk."
    );

    // Test 13: Reject an invalid current time.
    Result<QList<BackupSchedule>> invalidTime =
        reloadedScheduler.takeDueSchedules(QDateTime());

    check(
        !invalidTime.isOk(),
        "Should reject an invalid current time."
    );

    // Test 14: Malformed JSON should fail without replacing memory.
    const QString scheduleFile =
        QDir(vaultRoot).filePath("storage/schedules.json");

    check(
        writeFile(scheduleFile, "{ invalid json"),
        "Should be able to prepare malformed JSON test data."
    );

    const int previousCount = reloadedScheduler.schedules().size();

    check(
        !reloadedScheduler.load().isOk(),
        "Should reject malformed schedule JSON."
    );

    check(
        reloadedScheduler.schedules().size() == previousCount,
        "Failed load should preserve the existing in-memory schedules."
    );

    // Test 15: Reject duplicate IDs in a schedule file.
    QJsonObject scheduleObject;
    scheduleObject["id"] = "duplicate";
    scheduleObject["name"] = "Duplicate";
    scheduleObject["sourcePaths"] = QJsonArray{"C:/TestData"};
    scheduleObject["snapshotName"] = "Duplicate snapshot";
    scheduleObject["frequency"] = "daily";
    scheduleObject["scheduledTime"] = "09:00";
    scheduleObject["dayOfWeek"] = static_cast<int>(Qt::Monday);
    scheduleObject["enabled"] = true;
    scheduleObject["nextRunUtc"] =
        QDateTime(QDate(2026, 12, 5), QTime(9, 0))
            .toUTC()
            .toString(Qt::ISODateWithMs);

    QJsonObject root;
    root["version"] = 1;
    root["schedules"] = QJsonArray{
        scheduleObject,
        scheduleObject
    };

    check(
        writeFile(
            scheduleFile,
            QJsonDocument(root).toJson()
        ),
        "Should be able to prepare duplicate-ID test data."
    );

    check(
        !reloadedScheduler.load().isOk(),
        "Should reject duplicate IDs in the schedule file."
    );

    check(
        reloadedScheduler.schedules().size() == previousCount,
        "Duplicate-ID load failure should preserve in-memory schedules."
    );

    // Test 16: Persistence failure must not change memory.
    const QString blockedVault =
        QDir(vaultRoot).filePath("blocked-vault");

    check(
        writeFile(blockedVault, "not a directory"),
        "Should prepare a blocked vault path."
    );

    BackupScheduler blockedScheduler(blockedVault);

    check(
        !blockedScheduler.addSchedule(
            makeDailySchedule(),
            fridayMorning
        ).isOk(),
        "Should report failure when the schedule directory cannot be created."
    );

    check(
        blockedScheduler.schedules().isEmpty(),
        "Failed persistence should not change in-memory schedules."
    );

    // Test 17: Remove a schedule.
    check(
        reloadedScheduler.removeSchedule("daily-test").isOk(),
        "Should remove an existing schedule."
    );

    check(
        reloadedScheduler.schedules().isEmpty(),
        "Schedule list should be empty after removal."
    );

    BackupScheduler afterRemovalReload(vaultRoot);

    check(
        afterRemovalReload.load().isOk() &&
            afterRemovalReload.schedules().isEmpty(),
        "Schedule removal should persist across reloads."
    );

    if (failures == 0) {
        std::cout << "All BackupScheduler tests passed!" << std::endl;
        return 0;
    }

    std::cout << failures << " test(s) failed." << std::endl;
    return 1;
}
