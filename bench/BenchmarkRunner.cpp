#include "BenchmarkRunner.h"

#include "core/BackupEngine.h"
#include "core/RestoreEngine.h"
#include "database/DatabaseManager.h"
#include "storage/ChunkStorage.h"
#include "storage/IntegrityVerifier.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <vector>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTextStream>
#include <QStringList>

namespace bv::bench {
namespace {

using Clock = std::chrono::steady_clock;

struct FileFingerprint {
    std::uint64_t size = 0;
    QString sha256;
};

struct SourceInventory {
    std::map<QString, FileFingerprint> files;
    std::set<QString> directories{"."};
    std::uint64_t totalBytes = 0;
};

struct TimedResult {
    QString operation;
    unsigned int repetition = 0;
    QString status;
    double milliseconds = 0.0;
    std::uint64_t progressNotifications = 0;
    QString details;
};

bool hashFile(const QString &path, FileFingerprint &fingerprint,
              QString &errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        errorMessage = "Cannot open file for hashing: " + path +
                       " (" + file.errorString() + ")";
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    std::uint64_t total = 0;
    constexpr qint64 kReadSize = 1024 * 1024;

    while (!file.atEnd()) {
        const QByteArray block = file.read(kReadSize);
        if (block.isEmpty() && file.error() != QFileDevice::NoError) {
            errorMessage = "Read failed while hashing " + path +
                           " (" + file.errorString() + ")";
            return false;
        }
        hash.addData(block);
        total += static_cast<std::uint64_t>(block.size());
    }

    fingerprint.size = total;
    fingerprint.sha256 = QString::fromLatin1(hash.result().toHex());
    return true;
}

bool buildStoredChunkInventory(
    const ChunkStorage &storage,
    const QString &vaultRoot,
    std::map<QString, FileFingerprint> &inventory,
    QString &errorMessage)
{
    inventory.clear();

    const auto hashesResult = storage.listStoredHashes();
    if (!hashesResult.isOk()) {
        errorMessage = "Cannot list stored chunks: " +
                       hashesResult.message();
        return false;
    }

    for (const QString &hash : hashesResult.value()) {
        const QString path =
            QDir(vaultRoot).filePath("chunks/" + hash);

        const QFileInfo info(path);
        if (!info.exists() || info.isSymLink() || !info.isFile()) {
            errorMessage = "Stored chunk is missing or unsafe: " + hash;
            return false;
        }

        FileFingerprint fingerprint;
        if (!hashFile(path, fingerprint, errorMessage))
            return false;

        inventory.emplace(hash, std::move(fingerprint));
    }

    return true;
}

bool storedChunkInventoriesMatch(
    const std::map<QString, FileFingerprint> &before,
    const std::map<QString, FileFingerprint> &after,
    QString &errorMessage)
{
    if (before.size() != after.size()) {
        errorMessage = "Stored chunk count changed during unchanged backup.";
        return false;
    }

    auto left = before.begin();
    auto right = after.begin();

    for (; left != before.end(); ++left, ++right) {
        if (left->first != right->first ||
            left->second.size != right->second.size ||
            left->second.sha256 != right->second.sha256) {
            errorMessage =
                "Stored chunk filename or contents changed: " + left->first;
            return false;
        }
    }

    return true;
}
bool buildInventory(const QString &rootPath, SourceInventory &inventory,
                    QString &errorMessage)
{
    inventory = SourceInventory{};

    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.exists() || !rootInfo.isDir() || rootInfo.isSymLink()) {
        errorMessage = "Dataset source must be an existing regular directory: " +
                       rootPath;
        return false;
    }

    const QString canonicalRoot = rootInfo.canonicalFilePath();
    if (canonicalRoot.isEmpty()) {
        errorMessage = "Cannot resolve dataset source directory: " + rootPath;
        return false;
    }

    QDirIterator iterator(
        canonicalRoot,
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
        QDirIterator::Subdirectories);

    const QDir root(canonicalRoot);

    while (iterator.hasNext()) {
        const QString path = iterator.next();
        const QFileInfo info = iterator.fileInfo();

        if (info.isSymLink()) {
            errorMessage = "Benchmark dataset contains a symbolic link: " + path;
            return false;
        }

        const QString relative =
            QDir::fromNativeSeparators(root.relativeFilePath(path));

        if (info.isDir()) {
            if (inventory.files.count(relative) != 0 ||
                !inventory.directories.insert(relative).second) {
                errorMessage = "Duplicate or conflicting directory path: " +
                               relative;
                return false;
            }
            continue;
        }

        if (!info.isFile()) {
            errorMessage = "Benchmark dataset contains an unsupported entry: " +
                           path;
            return false;
        }

        FileFingerprint fingerprint;
        if (!hashFile(path, fingerprint, errorMessage))
            return false;

        if (inventory.totalBytes >
            std::numeric_limits<std::uint64_t>::max() - fingerprint.size) {
            errorMessage = "Dataset byte count overflow.";
            return false;
        }

        if (inventory.directories.count(relative) != 0) {
            errorMessage = "File path conflicts with a directory: " + relative;
            return false;
        }

        const auto inserted =
            inventory.files.emplace(relative, std::move(fingerprint));

        if (!inserted.second) {
            errorMessage = "Duplicate file path in dataset: " + relative;
            return false;
        }

        inventory.totalBytes += inserted.first->second.size;
    }

    return true;
}

bool inventoriesMatch(const SourceInventory &expected,
                      const SourceInventory &actual,
                      QString &errorMessage)
{
    if (expected.files.size() != actual.files.size()) {
        errorMessage = QString("File count differs: expected %1, got %2.")
                           .arg(expected.files.size())
                           .arg(actual.files.size());
        return false;
    }

    if (expected.directories != actual.directories) {
        errorMessage = "Restored directory paths differ from the source.";
        return false;
    }

    if (expected.totalBytes != actual.totalBytes) {
        errorMessage = QString("Total bytes differ: expected %1, got %2.")
                           .arg(expected.totalBytes)
                           .arg(actual.totalBytes);
        return false;
    }

    auto left = expected.files.begin();
    auto right = actual.files.begin();

    for (; left != expected.files.end(); ++left, ++right) {
        if (left->first != right->first ||
            left->second.size != right->second.size ||
            left->second.sha256 != right->second.sha256) {
            errorMessage = "File content or relative path differs: " +
                           left->first;
            return false;
        }
    }

    return true;
}

bool validateSnapshot(DatabaseManager &database,
                      std::int64_t snapshotId,
                      const SourceInventory &inventory,
                      QString &errorMessage)
{
    const auto snapshotResult = database.getSnapshot(snapshotId);
    if (!snapshotResult.isOk()) {
        errorMessage = "Cannot read completed snapshot: " +
                       snapshotResult.message();
        return false;
    }

    const auto entriesResult = database.getSnapshotFiles(snapshotId);
    if (!entriesResult.isOk()) {
        errorMessage = "Cannot read snapshot entries: " +
                       entriesResult.message();
        return false;
    }

    std::set<QString> seenFiles;
    std::set<QString> seenDirectories;
    std::uint64_t totalBytes = 0;

    for (const FileEntryRecord &entry : entriesResult.value()) {
        if (entry.entryType == QStringLiteral("directory")) {
            if (inventory.files.count(entry.relativePath) != 0 ||
                inventory.directories.count(entry.relativePath) == 0 ||
                !seenDirectories.insert(entry.relativePath).second) {
                errorMessage =
                    "Snapshot contains an unexpected, duplicate, or conflicting directory: " +
                    entry.relativePath;
                return false;
            }
            continue;
        }

        if (entry.entryType != QStringLiteral("file")) {
            errorMessage = "Snapshot contains an unknown entry type.";
            return false;
        }

        if (inventory.directories.count(entry.relativePath) != 0 ||
            !seenFiles.insert(entry.relativePath).second) {
            errorMessage =
                "Snapshot contains a duplicate or conflicting file: " +
                entry.relativePath;
            return false;
        }

        const auto found = inventory.files.find(entry.relativePath);
        if (found == inventory.files.end()) {
            errorMessage = "Snapshot contains an unexpected file: " +
                           entry.relativePath;
            return false;
        }

        if (entry.fileSize != found->second.size ||
            entry.contentHash != found->second.sha256) {
            errorMessage = "Snapshot metadata differs for file: " +
                           entry.relativePath;
            return false;
        }

        if (totalBytes >
            std::numeric_limits<std::uint64_t>::max() - entry.fileSize) {
            errorMessage = "Snapshot byte count overflow.";
            return false;
        }

        totalBytes += entry.fileSize;
    }

    if (seenFiles.size() != inventory.files.size() ||
        seenDirectories != inventory.directories ||
        totalBytes != inventory.totalBytes) {
        errorMessage = "Snapshot entries do not exactly match the source inventory.";
        return false;
    }

    return true;
}

QString csvField(const QString &value)
{
    QString escaped = value;
    escaped.replace('"', "\"\"");
    return '"' + escaped + '"';
}

bool writeResultsCsv(const QString &path,
                     const std::vector<TimedResult> &results,
                     QString &errorMessage)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        errorMessage = "Cannot create results CSV: " + file.errorString();
        return false;
    }

    QTextStream out(&file);
    out << "operation,repetition,status,milliseconds,"
           "progress_notifications,details\n";

    for (const TimedResult &result : results) {
        out << csvField(result.operation) << ','
            << result.repetition << ','
            << csvField(result.status) << ','
            << QString::number(result.milliseconds, 'f', 3) << ','
            << result.progressNotifications << ','
            << csvField(result.details) << '\n';
    }

    out.flush();
    if (out.status() != QTextStream::Ok || !file.commit()) {
        errorMessage = "Cannot finalize results CSV: " + file.errorString();
        return false;
    }
    return true;
}

double median(std::vector<double> values)
{
    if (values.empty())
        return 0.0;

    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2;

    if (values.size() % 2 != 0)
        return values[middle];

    return (values[middle - 1] + values[middle]) / 2.0;
}

bool writeSummaryCsv(const QString &path,
                     const std::vector<TimedResult> &results,
                     QString &errorMessage)
{
    const QStringList operations = {
        "fresh_backup", "unchanged_backup", "restore", "integrity_verify"
    };

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        errorMessage = "Cannot create summary CSV: " + file.errorString();
        return false;
    }

    QTextStream out(&file);
    out << "operation,successful_runs,failed_runs,min_ms,median_ms,max_ms,"
           "mean_ms,sample_stddev_ms,coefficient_of_variation_percent\n";

    for (const QString &operation : operations) {
        std::vector<double> times;
        unsigned int failures = 0;

        for (const TimedResult &result : results) {
            if (result.operation != operation)
                continue;
            if (result.status == "success")
                times.push_back(result.milliseconds);
            else
                ++failures;
        }

        if (times.empty()) {
            out << csvField(operation) << ",0," << failures
                << ",,,,,,\n";
            continue;
        }

        const double mean =
            std::accumulate(times.begin(), times.end(), 0.0) /
            static_cast<double>(times.size());

        double variance = 0.0;
        if (times.size() > 1) {
            for (double value : times)
                variance += (value - mean) * (value - mean);
            variance /= static_cast<double>(times.size() - 1);
        }

        const double standardDeviation = std::sqrt(variance);
        const double coefficient =
            mean == 0.0 ? 0.0 : standardDeviation / mean * 100.0;

        const auto bounds = std::minmax_element(times.begin(), times.end());

        out << csvField(operation) << ','
            << times.size() << ',' << failures << ','
            << QString::number(*bounds.first, 'f', 3) << ','
            << QString::number(median(times), 'f', 3) << ','
            << QString::number(*bounds.second, 'f', 3) << ','
            << QString::number(mean, 'f', 3) << ','
            << QString::number(standardDeviation, 'f', 3) << ','
            << QString::number(coefficient, 'f', 2) << '\n';
    }

    out.flush();
    if (out.status() != QTextStream::Ok || !file.commit()) {
        errorMessage = "Cannot finalize summary CSV: " + file.errorString();
        return false;
    }
    return true;
}

QString currentGitCommit()
{
    QProcess process;
    process.setProgram("git");
    process.setArguments({"rev-parse", "HEAD"});
    process.start();

    if (!process.waitForStarted(2000) ||
        !process.waitForFinished(3000) ||
        process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0) {
        return "unavailable";
    }

    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

QString currentGitWorkingTreeStatus()
{
    QProcess process;
    process.setProgram("git");
    process.setArguments({
        "status", "--porcelain", "--untracked-files=normal"
    });
    process.start();

    if (!process.waitForStarted(2000) ||
        !process.waitForFinished(3000) ||
        process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0) {
        return "unknown";
    }

    return process.readAllStandardOutput().trimmed().isEmpty()
        ? "clean"
        : "dirty";
}

QString compilerDescription()
{
#if defined(_MSC_VER)
    return QString("MSVC %1").arg(_MSC_VER);
#elif defined(__clang__)
    return QString("Clang %1").arg(QString::fromLatin1(__clang_version__));
#elif defined(__GNUC__)
    return QString("GCC %1.%2.%3")
        .arg(__GNUC__).arg(__GNUC_MINOR__).arg(__GNUC_PATCHLEVEL__);
#else
    return "unknown";
#endif
}

bool writeMetadataJson(const QString &path,
                       const BenchmarkOptions &options,
                       const QString &datasetRoot,
                       const std::vector<TimedResult> &results,
                       QString &errorMessage)
{
    QFile manifestFile(QDir(datasetRoot).filePath("manifest.json"));
    if (!manifestFile.open(QIODevice::ReadOnly)) {
        errorMessage = "Cannot read dataset manifest for metadata: " +
                       manifestFile.errorString();
        return false;
    }

    const QByteArray manifestBytes = manifestFile.readAll();
    if (manifestFile.error() != QFileDevice::NoError) {
        errorMessage = "Cannot read complete dataset manifest.";
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument manifestDocument =
        QJsonDocument::fromJson(manifestBytes, &parseError);
    if (parseError.error != QJsonParseError::NoError ||
        !manifestDocument.isObject()) {
        errorMessage = "Dataset manifest is not valid JSON.";
        return false;
    }

    unsigned int successes = 0;
    unsigned int failures = 0;
    QJsonArray runArray;

    for (const TimedResult &result : results) {
        if (result.status == "success")
            ++successes;
        else
            ++failures;

        QJsonObject run;
        run["operation"] = result.operation;
        run["repetition"] = static_cast<int>(result.repetition);
        run["status"] = result.status;
        run["milliseconds"] = result.milliseconds;
        run["progress_notifications"] =
            static_cast<qint64>(result.progressNotifications);
        run["details"] = result.details;
        runArray.append(run);
    }

    QJsonObject root;
    root["format_version"] = 1;
    root["created_utc"] =
        QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    root["preset"] =
        options.preset == DatasetPreset::Smoke ? "smoke" : "standard";
    root["seed_decimal"] = QString::number(options.seed);
    root["repetitions"] = static_cast<int>(options.repetitions);
    root["defender_status"] = options.defenderStatus;
    root["git_commit"] = currentGitCommit();
    root["git_working_tree"] = currentGitWorkingTreeStatus();
    root["compiler"] = compilerDescription();
    root["qt_version"] = QString::fromLatin1(qVersion());
    root["os"] = QSysInfo::prettyProductName();
    root["kernel"] = QSysInfo::kernelType() + " " + QSysInfo::kernelVersion();
    root["cpu_architecture"] = QSysInfo::currentCpuArchitecture();
#ifdef NDEBUG
    root["build_type"] = "release";
#else
    root["build_type"] = "debug_or_unspecified";
#endif
    root["manifest_sha256"] =
        QString::fromLatin1(
            QCryptographicHash::hash(
                manifestBytes, QCryptographicHash::Sha256).toHex());
    root["dataset_manifest"] = manifestDocument.object();
    root["successful_runs"] = static_cast<int>(successes);
    root["failed_runs"] = static_cast<int>(failures);
    root["all_operations_succeeded"] = failures == 0;
    root["runs"] = runArray;

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        errorMessage = "Cannot create metadata JSON: " + file.errorString();
        return false;
    }

    const QByteArray json =
        QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (file.write(json) != json.size()) {
        errorMessage = "Cannot write metadata JSON: " + file.errorString();
        file.cancelWriting();
        return false;
    }

    if (!file.commit()) {
        errorMessage = "Cannot finalize metadata JSON: " + file.errorString();
        return false;
    }

    return true;
}

bool validateManifest(const QString &datasetRoot,
                      const BenchmarkOptions &options,
                      const SourceInventory &inventory,
                      QString &errorMessage)
{
    QFile file(QDir(datasetRoot).filePath("manifest.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        errorMessage = "Cannot open dataset manifest: " + file.errorString();
        return false;
    }

    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        errorMessage = "Cannot read complete dataset manifest.";
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(bytes, &parseError);
    if (parseError.error != QJsonParseError::NoError ||
        !document.isObject()) {
        errorMessage = "Dataset manifest is not valid JSON.";
        return false;
    }

    const QJsonObject root = document.object();
    const QString expectedPreset =
        options.preset == DatasetPreset::Smoke ? "smoke" : "standard";

    if (root.value("format_version").toInt(-1) != 1 ||
        root.value("generator").toString() != "SplitMix64-v1" ||
        root.value("preset").toString() != expectedPreset) {
        errorMessage = "Dataset manifest version, generator, or preset is unexpected.";
        return false;
    }

    bool seedOk = false;
    const std::uint64_t manifestSeed =
        root.value("seed_hex").toString().toULongLong(&seedOk, 16);
    if (!seedOk || manifestSeed != options.seed) {
        errorMessage = "Dataset manifest seed does not match the requested seed.";
        return false;
    }

    bool totalOk = false;
    const std::uint64_t manifestBytes =
        root.value("total_bytes").toString().toULongLong(&totalOk, 10);
    if (!totalOk || manifestBytes != inventory.totalBytes) {
        errorMessage = "Dataset manifest total byte count does not match the files.";
        return false;
    }

    const QJsonArray files = root.value("files").toArray();
    if (files.size() != static_cast<qsizetype>(inventory.files.size())) {
        errorMessage = "Dataset manifest file count does not match the source.";
        return false;
    }

    std::map<QString, FileFingerprint> manifestInventory;
    for (const QJsonValue &value : files) {
        if (!value.isObject()) {
            errorMessage = "Dataset manifest contains a malformed file entry.";
            return false;
        }

        const QJsonObject entry = value.toObject();
        const QString path = entry.value("path").toString();
        bool sizeOk = false;
        const std::uint64_t size =
            entry.value("size").toString().toULongLong(&sizeOk, 10);
        const QString hash = entry.value("sha256").toString();

        bool hashIsHex = hash.size() == 64;
        for (const QChar character : hash) {
            const ushort value = character.unicode();
            const bool isDigit = value >= '0' && value <= '9';
            const bool isLowerHex = value >= 'a' && value <= 'f';
            const bool isUpperHex = value >= 'A' && value <= 'F';

            if (!isDigit && !isLowerHex && !isUpperHex) {
                hashIsHex = false;
                break;
            }
        }

        if (path.isEmpty() || !sizeOk || !hashIsHex ||
            manifestInventory.find(path) != manifestInventory.end()) {
            errorMessage = "Dataset manifest contains an invalid or duplicate file entry.";
            return false;
        }

        FileFingerprint fingerprint;
        fingerprint.size = size;
        fingerprint.sha256 = hash;
        manifestInventory.emplace(path, std::move(fingerprint));
    }

    if (manifestInventory.size() != inventory.files.size()) {
        errorMessage = "Dataset manifest paths do not match the source files.";
        return false;
    }

    auto expected = inventory.files.begin();
    auto actual = manifestInventory.begin();
    for (; expected != inventory.files.end(); ++expected, ++actual) {
        if (expected->first != actual->first ||
            expected->second.size != actual->second.size ||
            expected->second.sha256 != actual->second.sha256) {
            errorMessage = "Dataset manifest does not match source file: " +
                           expected->first;
            return false;
        }
    }

    return true;
}

bool createNewDirectory(const QString &path, QString &errorMessage)
{
    const QFileInfo info(path);
    if (info.exists() || info.isSymLink()) {
        errorMessage = "Refusing to reuse an existing benchmark workspace: " +
                       path;
        return false;
    }

    if (!QDir().mkpath(path)) {
        errorMessage = "Cannot create benchmark workspace: " + path;
        return false;
    }
    return true;
}

QString repetitionName(const QString &phase, unsigned int repetition)
{
    return QString("%1-%2").arg(phase).arg(repetition, 3, 10, QChar('0'));
}

bool checkDiskSpace(const QString &path, std::uint64_t requiredBytes,
                    QString &errorMessage)
{
    const QStorageInfo storage(path);
    if (!storage.isValid() || !storage.isReady()) {
        errorMessage = "Cannot determine available disk space for: " + path;
        return false;
    }

    if (storage.bytesAvailable() < 0 ||
        static_cast<std::uint64_t>(storage.bytesAvailable()) < requiredBytes) {
        errorMessage =
            QString("Insufficient free space: approximately %1 bytes required, "
                    "%2 bytes available.")
                .arg(requiredBytes)
                .arg(storage.bytesAvailable());
        return false;
    }
    return true;
}

bool runFreshBackupAndFollowups(
    const QString &sourcePath,
    const SourceInventory &inventory,
    unsigned int repetition,
    const QString &workspaceRoot,
    std::vector<TimedResult> &results,
    QString &errorMessage)
{
    const QString workspace =
        QDir(workspaceRoot).filePath(repetitionName("fresh", repetition));
    if (!createNewDirectory(workspace, errorMessage))
        return false;

    const QString vaultRoot = QDir(workspace).filePath("vault");
    const QString restorePath = QDir(workspace).filePath("restored");

    DatabaseManager database(vaultRoot);
    const Status opened = database.open();
    if (!opened.isOk()) {
        errorMessage = "Cannot open fresh-backup database: " + opened.message();
        return false;
    }

    ChunkStorage storage(vaultRoot);
    std::int64_t snapshotId = 0;
    std::uint64_t progressNotifications = 0;
    BackupSummary backupSummary;

    {
        ChunkIndex index(database);
        BackupEngine engine(vaultRoot, database, storage, index);

        BackupRequest request;
        request.sourcePath = sourcePath;
        request.snapshotName = repetitionName("fresh-snapshot", repetition);

        const auto start = Clock::now();
        const auto backup = engine.createBackup(
            request,
            [&progressNotifications](const BackupProgress &) {
                ++progressNotifications;
            });
        const auto finish = Clock::now();

        TimedResult timed;
        timed.operation = "fresh_backup";
        timed.repetition = repetition;
        timed.progressNotifications = progressNotifications;
        timed.milliseconds =
            std::chrono::duration<double, std::milli>(finish - start).count();

        if (!backup.isOk()) {
            timed.status = "failed";
            timed.details = backup.message();
            results.push_back(timed);
            errorMessage = "Fresh backup failed: " + backup.message();
            return false;
        }

        backupSummary = backup.value();
        snapshotId = backupSummary.snapshotId;

        QString validationError;
        if (snapshotId <= 0 ||
            backupSummary.filesBackedUp != inventory.files.size() ||
            backupSummary.directoriesBackedUp != inventory.directories.size() ||
            backupSummary.originalBytes != inventory.totalBytes ||
            !validateSnapshot(database, snapshotId, inventory, validationError)) {
            timed.status = "failed";
            timed.details = validationError.isEmpty()
                ? "Backup summary totals do not match the dataset."
                : validationError;
            results.push_back(timed);
            errorMessage = "Fresh backup correctness check failed: " +
                           timed.details;
            return false;
        }

        timed.status = "success";
        timed.details =
            QString("snapshot_id=%1; files=%2; directories=%3; bytes=%4; chunks=%5")
                .arg(snapshotId)
                .arg(backupSummary.filesBackedUp)
                .arg(backupSummary.directoriesBackedUp)
                .arg(backupSummary.originalBytes)
                .arg(backupSummary.chunksProcessed);
        results.push_back(timed);
    }

    {
        RestoreEngine engine(vaultRoot, database, storage);
        RestoreRequest request;
        request.snapshotId = snapshotId;
        request.destinationPath = restorePath;

        const auto start = Clock::now();
        const auto restored = engine.restore(request);
        const auto finish = Clock::now();

        TimedResult timed;
        timed.operation = "restore";
        timed.repetition = repetition;
        timed.milliseconds =
            std::chrono::duration<double, std::milli>(finish - start).count();

        if (!restored.isOk()) {
            timed.status = "failed";
            timed.details = restored.message();
            results.push_back(timed);
            errorMessage = "Restore failed: " + restored.message();
            return false;
        }

        SourceInventory restoredInventory;
        QString validationError;
        const bool inventoryOk =
            buildInventory(restorePath, restoredInventory, validationError) &&
            inventoriesMatch(inventory, restoredInventory, validationError);

        if (!inventoryOk ||
            restored.value().snapshotId != snapshotId ||
            restored.value().filesRestored != inventory.files.size() ||
            restored.value().directoriesRestored != inventory.directories.size() ||
            restored.value().bytesRestored != inventory.totalBytes) {
            timed.status = "failed";
            timed.details = validationError.isEmpty()
                ? "Restore summary totals do not match the dataset."
                : validationError;
            results.push_back(timed);
            errorMessage = "Restore correctness check failed: " + timed.details;
            return false;
        }

        timed.status = "success";
        timed.details =
            QString("snapshot_id=%1; files=%2; directories=%3; bytes=%4; chunks=%5")
                .arg(snapshotId)
                .arg(restored.value().filesRestored)
                .arg(restored.value().directoriesRestored)
                .arg(restored.value().bytesRestored)
                .arg(restored.value().chunksRead);
        results.push_back(timed);
    }

    {
        IntegrityVerifier verifier(vaultRoot, database, storage);

        const auto start = Clock::now();
        const auto verified = verifier.verifySnapshot(snapshotId);
        const auto finish = Clock::now();

        TimedResult timed;
        timed.operation = "integrity_verify";
        timed.repetition = repetition;
        timed.milliseconds =
            std::chrono::duration<double, std::milli>(finish - start).count();

        if (!verified.isOk()) {
            timed.status = "failed";
            timed.details = verified.message();
            results.push_back(timed);
            errorMessage = "Integrity verification could not run: " +
                           verified.message();
            return false;
        }

        const VerifySummary &summary = verified.value();
        if (!summary.isIntact() ||
            summary.snapshotId != snapshotId ||
            summary.filesChecked != inventory.files.size() ||
            summary.directoriesChecked != inventory.directories.size() ||
            summary.bytesVerified != inventory.totalBytes) {
            timed.status = "failed";
            timed.details =
                QString("intact=%1; problems=%2; files=%3; directories=%4; bytes=%5")
                    .arg(summary.isIntact() ? "true" : "false")
                    .arg(summary.problemCount)
                    .arg(summary.filesChecked)
                    .arg(summary.directoriesChecked)
                    .arg(summary.bytesVerified);
            results.push_back(timed);
            errorMessage = "Integrity verification correctness check failed: " +
                           timed.details;
            return false;
        }

        timed.status = "success";
        timed.details =
            QString("snapshot_id=%1; files=%2; directories=%3; chunks=%4; bytes=%5")
                .arg(snapshotId)
                .arg(summary.filesChecked)
                .arg(summary.directoriesChecked)
                .arg(summary.chunksRead)
                .arg(summary.bytesVerified);
        results.push_back(timed);
    }

    database.close();
    return true;
}

bool runUnchangedBackup(
    const QString &sourcePath,
    const SourceInventory &inventory,
    unsigned int repetition,
    const QString &workspaceRoot,
    std::vector<TimedResult> &results,
    QString &errorMessage)
{
    const auto recordSetupFailure =
        [&results, repetition](const QString &details) {
            TimedResult failed;
            failed.operation = "unchanged_backup";
            failed.repetition = repetition;
            failed.status = "failed";
            failed.milliseconds = 0.0;
            failed.details = details;
            results.push_back(failed);
        };

    const QString workspace =
        QDir(workspaceRoot).filePath(repetitionName("unchanged", repetition));
    if (!createNewDirectory(workspace, errorMessage)) {
        recordSetupFailure(errorMessage);
        return false;
    }

    const QString vaultRoot = QDir(workspace).filePath("vault");
    DatabaseManager database(vaultRoot);
    const Status opened = database.open();
    if (!opened.isOk()) {
        errorMessage = "Cannot open unchanged-backup database: " +
                       opened.message();
        recordSetupFailure(errorMessage);
        return false;
    }

    ChunkStorage storage(vaultRoot);
    std::uint64_t initialProgress = 0;
    std::int64_t firstSnapshotId = 0;

    {
        ChunkIndex index(database);
        BackupEngine engine(vaultRoot, database, storage, index);

        BackupRequest initialRequest;
        initialRequest.sourcePath = sourcePath;
        initialRequest.snapshotName =
            repetitionName("unchanged-initial", repetition);

        const auto initial = engine.createBackup(
            initialRequest,
            [&initialProgress](const BackupProgress &) {
                ++initialProgress;
            });

        if (!initial.isOk()) {
            errorMessage = "Initial backup for unchanged-data test failed: " +
                           initial.message();
            recordSetupFailure(errorMessage);
            return false;
        }

        firstSnapshotId = initial.value().snapshotId;
        QString validationError;
        if (firstSnapshotId <= 0 ||
            initial.value().filesBackedUp != inventory.files.size() ||
            initial.value().directoriesBackedUp != inventory.directories.size() ||
            initial.value().originalBytes != inventory.totalBytes ||
            !validateSnapshot(database, firstSnapshotId, inventory,
                              validationError)) {
            errorMessage = validationError.isEmpty()
                ? "Initial unchanged-data backup totals are incorrect."
                : validationError;
            recordSetupFailure(errorMessage);
            return false;
        }

        const auto beforeResult = storage.listStoredHashes();
        if (!beforeResult.isOk()) {
            errorMessage = "Cannot list chunks before unchanged backup: " +
                           beforeResult.message();
            recordSetupFailure(errorMessage);
            return false;
        }

        std::map<QString, FileFingerprint> chunkInventoryBefore;
        if (!buildStoredChunkInventory(
                storage, vaultRoot, chunkInventoryBefore, errorMessage)) {
            errorMessage = "Cannot inspect chunks before unchanged backup: " +
                           errorMessage;
            recordSetupFailure(errorMessage);
            return false;
        }

        std::uint64_t progressNotifications = 0;
        BackupRequest secondRequest;
        secondRequest.sourcePath = sourcePath;
        secondRequest.snapshotName =
            repetitionName("unchanged-second", repetition);

        const auto start = Clock::now();
        const auto second = engine.createBackup(
            secondRequest,
            [&progressNotifications](const BackupProgress &) {
                ++progressNotifications;
            });
        const auto finish = Clock::now();

        TimedResult timed;
        timed.operation = "unchanged_backup";
        timed.repetition = repetition;
        timed.progressNotifications = progressNotifications;
        timed.milliseconds =
            std::chrono::duration<double, std::milli>(finish - start).count();

        if (!second.isOk()) {
            timed.status = "failed";
            timed.details = second.message();
            results.push_back(timed);
            errorMessage = "Unchanged-data backup failed: " + second.message();
            return false;
        }

        const auto afterResult = storage.listStoredHashes();

        std::map<QString, FileFingerprint> chunkInventoryAfter;
        QString chunkInventoryError;
        const bool chunkInventoryBuilt =
            buildStoredChunkInventory(
                storage, vaultRoot, chunkInventoryAfter,
                chunkInventoryError);

        QString chunkComparisonError;
        const bool chunkContentsUnchanged =
            chunkInventoryBuilt &&
            storedChunkInventoriesMatch(
                chunkInventoryBefore, chunkInventoryAfter,
                chunkComparisonError);

        validationError.clear();
        const bool valid =
            second.value().snapshotId > 0 &&
            second.value().snapshotId != firstSnapshotId &&
            second.value().filesBackedUp == inventory.files.size() &&
            second.value().directoriesBackedUp == inventory.directories.size() &&
            second.value().originalBytes == inventory.totalBytes &&
            validateSnapshot(database, second.value().snapshotId,
                             inventory, validationError) &&
            afterResult.isOk() &&
            beforeResult.value() == afterResult.value() &&
            chunkContentsUnchanged;

        if (!valid) {
            timed.status = "failed";
            if (!validationError.isEmpty())
                timed.details = validationError;
            else if (!afterResult.isOk())
                timed.details = afterResult.message();
            else if (!chunkInventoryBuilt)
                timed.details = chunkInventoryError;
            else if (!chunkContentsUnchanged)
                timed.details = chunkComparisonError;
            else
                timed.details =
                    "Second snapshot was invalid or the stored chunk set changed.";
            results.push_back(timed);
            errorMessage = "Unchanged-data correctness check failed: " +
                           timed.details;
            return false;
        }

        timed.status = "success";
        timed.details =
            QString("first_snapshot_id=%1; second_snapshot_id=%2; "
                    "stored_chunk_count=%3; bytes=%4")
                .arg(firstSnapshotId)
                .arg(second.value().snapshotId)
                .arg(afterResult.value().size())
                .arg(inventory.totalBytes);
        results.push_back(timed);
    }

    database.close();
    return true;
}

} // namespace

bool runBenchmark(const BenchmarkOptions &options, QString &errorMessage)
{
    errorMessage.clear();

    if (options.repetitions < 5) {
        errorMessage = "Benchmark requires at least five repetitions.";
        return false;
    }

    if (options.datasetPath.trimmed().isEmpty() ||
        options.outputPath.trimmed().isEmpty()) {
        errorMessage = "Dataset and output paths are required.";
        return false;
    }

    const QFileInfo datasetInfo(options.datasetPath);
    if (!datasetInfo.exists() || !datasetInfo.isDir() ||
        datasetInfo.isSymLink()) {
        errorMessage = "Dataset path must be an existing regular directory.";
        return false;
    }

    const QString datasetRoot = datasetInfo.canonicalFilePath();
    if (datasetRoot.isEmpty()) {
        errorMessage = "Cannot resolve dataset directory.";
        return false;
    }

    const QString sourcePath = QDir(datasetRoot).filePath("source");
    SourceInventory inventory;
    if (!buildInventory(sourcePath, inventory, errorMessage))
        return false;
    if (!validateManifest(datasetRoot, options, inventory, errorMessage))
        return false;

    const QFileInfo outputInfo(options.outputPath);
    if (outputInfo.exists() || outputInfo.isSymLink()) {
        errorMessage = "Output directory already exists; refusing to overwrite: " +
                       options.outputPath;
        return false;
    }

    const QString outputParent =
        QFileInfo(options.outputPath).absolutePath();
    const QFileInfo parentInfo(outputParent);
    if (!parentInfo.exists() || !parentInfo.isDir()) {
        errorMessage = "Output parent directory must already exist: " +
                       outputParent;
        return false;
    }

    const QString canonicalParent = parentInfo.canonicalFilePath();
    if (canonicalParent.isEmpty()) {
        errorMessage = "Cannot resolve output parent directory.";
        return false;
    }

    const QString canonicalOutput =
        QDir::cleanPath(QDir(canonicalParent).filePath(outputInfo.fileName()));
    QString canonicalDataset = QDir::cleanPath(datasetRoot);
#ifdef Q_OS_WIN
    const QString outputForCompare = canonicalOutput.toCaseFolded();
    canonicalDataset = canonicalDataset.toCaseFolded();
#else
    const QString outputForCompare = canonicalOutput;
#endif

    QString datasetPrefix = canonicalDataset;
    if (!datasetPrefix.endsWith('/'))
        datasetPrefix += '/';

    if (outputForCompare == canonicalDataset ||
        outputForCompare.startsWith(datasetPrefix)) {
        errorMessage = "Benchmark output must not be inside the dataset directory.";
        return false;
    }

    if (options.repetitions >
        std::numeric_limits<std::uint64_t>::max() / 3 ||
        inventory.totalBytes >
        std::numeric_limits<std::uint64_t>::max() /
            (static_cast<std::uint64_t>(options.repetitions) * 3)) {
        errorMessage = "Required benchmark disk-space estimate overflowed.";
        return false;
    }

    // Conservative estimate for per-run vault and restored output, plus margin.
    const std::uint64_t requiredBytes =
        inventory.totalBytes *
        static_cast<std::uint64_t>(options.repetitions) * 3;

    if (!checkDiskSpace(canonicalParent, requiredBytes, errorMessage))
        return false;

    if (!QDir().mkdir(canonicalOutput)) {
        errorMessage = "Cannot create benchmark output directory: " +
                       canonicalOutput;
        return false;
    }

    const QString workspaceRoot =
        QDir(canonicalOutput).filePath("workspaces");
    if (!QDir().mkdir(workspaceRoot)) {
        errorMessage = "Cannot create benchmark workspace directory.";
        return false;
    }

    std::vector<TimedResult> results;
    results.reserve(static_cast<std::size_t>(options.repetitions) * 4);

    for (unsigned int repetition = 1;
         repetition <= options.repetitions;
         ++repetition) {
        if (!runFreshBackupAndFollowups(
                sourcePath, inventory, repetition,
                workspaceRoot, results, errorMessage)) {
            break;
        }

        if (!runUnchangedBackup(
                sourcePath, inventory, repetition,
                workspaceRoot, results, errorMessage)) {
            break;
        }
    }

    QString writeError;
    const bool resultsWritten = writeResultsCsv(
        QDir(canonicalOutput).filePath("results.csv"), results, writeError);

    QString summaryError;
    const bool summaryWritten = writeSummaryCsv(
        QDir(canonicalOutput).filePath("summary.csv"), results, summaryError);

    QString metadataError;
    const bool metadataWritten = writeMetadataJson(
        QDir(canonicalOutput).filePath("metadata.json"),
        options, datasetRoot, results, metadataError);

    if (!resultsWritten || !summaryWritten || !metadataWritten) {
        QStringList errors;
        if (!resultsWritten)
            errors << writeError;
        if (!summaryWritten)
            errors << summaryError;
        if (!metadataWritten)
            errors << metadataError;

        if (!errorMessage.isEmpty())
            errors.prepend(errorMessage);
        errorMessage = errors.join('\n');
        return false;
    }

    if (!errorMessage.isEmpty())
        return false;

    if (results.size() !=
        static_cast<std::size_t>(options.repetitions) * 4) {
        errorMessage =
            "Benchmark stopped before every operation completed; inspect results.csv.";
        return false;
    }

    return true;
}

} // namespace bv::bench
