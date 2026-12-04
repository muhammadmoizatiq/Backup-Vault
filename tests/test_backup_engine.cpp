
#include "core/BackupEngine.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

#include <iostream>
#include <thread>

using namespace bv;

namespace {

int passed = 0;
int failed = 0;

void check(bool condition, const char *name)
{
    if (condition) {
        std::cout << "[PASS] " << name << '\n';
        ++passed;
    } else {
        std::cout << "[FAIL] " << name << '\n';
        ++failed;
    }
}

void skip(const char *name)
{
    std::cout << "[SKIP] " << name << '\n';
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);

    if (!file.open(QIODevice::WriteOnly))
        return false;

    return file.write(data) == data.size() && file.flush();
}

bool makeDirectory(const QString &path)
{
    return QDir().mkpath(path);
}

QString hashOf(const QByteArray &data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(
            data,
            QCryptographicHash::Sha256
        ).toHex()
    );
}

bool executeSql(const QString &databasePath, const QString &sql)
{
    const QString connectionName =
        "backup_test_" + QUuid::createUuid().toString();

    bool success = false;

    {
        QSqlDatabase db =
            QSqlDatabase::addDatabase("QSQLITE", connectionName);

        db.setDatabaseName(databasePath);

        if (db.open()) {
            QSqlQuery query(db);
            success = query.exec(sql);
            db.close();
        }
    }

    QSqlDatabase::removeDatabase(connectionName);
    return success;
}

QVariant scalar(
    const QString &databasePath,
    const QString &sql
) {
    const QString connectionName =
        "backup_scalar_" + QUuid::createUuid().toString();

    QVariant result;

    {
        QSqlDatabase db =
            QSqlDatabase::addDatabase("QSQLITE", connectionName);

        db.setDatabaseName(databasePath);

        if (db.open()) {
            QSqlQuery query(db);

            if (query.exec(sql) && query.next())
                result = query.value(0);

            db.close();
        }
    }

    QSqlDatabase::removeDatabase(connectionName);
    return result;
}

void testBackupAndDeduplication()
{
    QTemporaryDir temp;

    check(temp.isValid(), "Backup test temporary directory");

    if (!temp.isValid())
        return;

    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");

    makeDirectory(source + "/sub");

    // Two identical full-size chunks in each of two files.
    QByteArray chunk(static_cast<int>(kChunkSize), 'A');
    QByteArray contents = chunk + chunk;

    const bool filesCreated =
        writeFile(source + "/sub/a.bin", contents) &&
        writeFile(source + "/sub/b.bin", contents) &&
        writeFile(source + "/empty.bin", QByteArray());

    check(filesCreated, "Create backup test files");

    if (!filesCreated)
        return;

    DatabaseManager database(vault);

    check(database.open().isOk(), "Open backup database");

    if (!database.isOpen())
        return;

    ChunkStorage storage(vault);
    ChunkIndex index(database);

    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Test snapshot";

    auto result = engine.createBackup(request);

    check(result.isOk(), "Create backup successfully");

    if (!result.isOk()) {
        std::cout << "Backup error: "
                  << result.message().toStdString() << '\n';
        return;
    }

    const BackupSummary &summary = result.value();

    check(summary.filesBackedUp == 3,
          "Backup records all three files");

    check(summary.directoriesBackedUp == 2,
          "Backup records root and subdirectory");

    check(summary.chunksProcessed == 4,
          "Backup processes four chunk occurrences");

    check(summary.originalBytes == 4ULL * kChunkSize,
          "Backup reports original file bytes");

    const QString dbPath = database.databasePath();

    check(scalar(dbPath, "SELECT COUNT(*) FROM snapshots").toInt() == 1,
          "One snapshot is persisted");

    check(scalar(dbPath, "SELECT COUNT(*) FROM files").toInt() == 5,
          "Five file and directory entries are persisted");

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 1,
          "Identical chunks are deduplicated");

    check(scalar(dbPath, "SELECT COUNT(*) FROM file_chunks").toInt() == 4,
          "All four chunk occurrences are linked");

    check(scalar(dbPath,
                 "SELECT ref_count FROM chunks").toInt() == 4,
          "Chunk reference count matches link count");

    check(scalar(
              dbPath,
              "SELECT content_hash FROM files "
              "WHERE relative_path = 'empty.bin'"
          ).toString() == hashOf(QByteArray()),
          "Empty file has the correct SHA-256 hash");

    check(scalar(
              dbPath,
              "SELECT COUNT(*) FROM files WHERE relative_path = '.'"
          ).toInt() == 1,
          "Source root is stored as relative path '.'");
}

void testVaultExclusion()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Vault exclusion temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString vault = source + "/my-vault";

    makeDirectory(source);
    makeDirectory(vault);

    const bool created =
        writeFile(source + "/keep.txt", QByteArray("keep")) &&
        writeFile(vault + "/should-not-backup.txt",
                  QByteArray("vault data"));

    check(created, "Create vault exclusion test files");

    if (!created)
        return;

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open nested vault database");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Vault exclusion";

    auto result = engine.createBackup(request);

    check(result.isOk(), "Backup source containing nested vault");

    if (!result.isOk()) {
        std::cout << "Vault exclusion error: "
                  << result.message().toStdString() << '\n';
        return;
    }

    check(result.value().filesBackedUp == 1,
          "Only the source file is backed up");

    check(result.value().directoriesBackedUp == 1,
          "Nested vault directory is excluded");

    check(scalar(
              database.databasePath(),
              "SELECT COUNT(*) FROM files "
              "WHERE relative_path LIKE '%my-vault%'"
          ).toInt() == 0,
          "No vault entries are recorded in the snapshot");
}

void testSourceInsideVaultRejected()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Source-inside-vault temporary directory");
        return;
    }

    const QString vault = temp.filePath("vault");
    const QString source = vault + "/source";

    makeDirectory(source);
    writeFile(source + "/data.txt", QByteArray("data"));

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open database for source-inside-vault test");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Should be rejected";

    auto result = engine.createBackup(request);

    check(!result.isOk(),
          "Reject source directory located inside vault");

    check(scalar(
              database.databasePath(),
              "SELECT COUNT(*) FROM snapshots"
          ).toInt() == 0,
          "Rejected backup creates no snapshot");
}

void testSourceSymlinkRejected()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Source symlink temporary directory");
        return;
    }

    const QString realSource = temp.filePath("real-source");
    const QString linkedSource = temp.filePath("linked-source");
    const QString vault = temp.filePath("vault");

    makeDirectory(realSource);

    if (!writeFile(realSource + "/data.txt", QByteArray("data"))) {
        check(false, "Create source symlink test file");
        return;
    }

    // QFile::link creates a filesystem link where supported.
    if (!QFile::link(realSource, linkedSource) ||
        !QFileInfo(linkedSource).isSymLink()) {
        skip("Source symlink test: filesystem symlinks unavailable");
        return;
    }

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open database for source symlink test");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = linkedSource;
    request.snapshotName = "Symlink source";

    auto result = engine.createBackup(request);

    check(!result.isOk(),
          "Reject source directory supplied through a symbolic link");

    check(scalar(
              database.databasePath(),
              "SELECT COUNT(*) FROM snapshots"
          ).toInt() == 0,
          "Rejected symlink source creates no snapshot");
}

void testUnreadableSubdirectoryRejected()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Unreadable directory temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString unreadable = source + "/restricted";
    const QString vault = temp.filePath("vault");

    if (!makeDirectory(unreadable) ||
        !writeFile(source + "/normal.txt", QByteArray("normal")) ||
        !writeFile(unreadable + "/hidden.txt", QByteArray("restricted"))) {
        check(false, "Create unreadable directory test files");
        return;
    }

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open database for unreadable directory test");
        return;
    }

    // Remove directory read and execute permissions. The backup engine
    // must reject an incomplete scan instead of saving a partial snapshot.
    const QFile::Permissions originalPermissions =
        QFileInfo(unreadable).permissions();

    const bool permissionsChanged = QFile::setPermissions(
        unreadable,
        QFile::Permissions(QFile::WriteOwner)
    );

    if (!permissionsChanged ||
        QFileInfo(unreadable).isReadable()) {
        // Restore permissions before leaving the test.
        QFile::setPermissions(unreadable, originalPermissions);
        skip("Unreadable directory test: permissions cannot be enforced");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Unreadable directory";

    auto result = engine.createBackup(request);

    // Restore permissions so temporary-directory cleanup can succeed.
    const bool permissionsRestored =
        QFile::setPermissions(unreadable, originalPermissions);

    check(permissionsRestored,
          "Restore unreadable directory permissions");

    check(!result.isOk(),
          "Reject backup containing an unreadable subdirectory");

    check(scalar(
              database.databasePath(),
              "SELECT COUNT(*) FROM snapshots"
          ).toInt() == 0,
          "Unreadable source directory creates no snapshot");
}

void testTransactionRollback()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Rollback temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");

    makeDirectory(source);

    QByteArray contents("rollback verification data");
    writeFile(source + "/data.bin", contents);

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open database for rollback test");
        return;
    }

    // Force a database failure after the chunk and file rows have
    // been created, but before their relationship can be inserted.
    const bool triggerCreated = executeSql(
        database.databasePath(),
        "CREATE TRIGGER reject_test_chunk_link "
        "BEFORE INSERT ON file_chunks "
        "BEGIN "
        "SELECT RAISE(ABORT, 'forced test failure'); "
        "END"
    );

    check(triggerCreated, "Install rollback test trigger");

    if (!triggerCreated)
        return;

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Must roll back";

    auto result = engine.createBackup(request);

    check(!result.isOk(),
          "Backup fails when chunk link insertion fails");

    const QString dbPath = database.databasePath();

    check(scalar(dbPath, "SELECT COUNT(*) FROM snapshots").toInt() == 0,
          "Failed backup leaves no snapshot row");

    check(scalar(dbPath, "SELECT COUNT(*) FROM files").toInt() == 0,
          "Failed backup leaves no file rows");

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 0,
          "Failed backup leaves no chunk metadata rows");

    check(scalar(dbPath, "SELECT COUNT(*) FROM file_chunks").toInt() == 0,
          "Failed backup leaves no chunk links");

    // Physical chunks written before the transaction rollback are
    // intentionally retained. They are safe orphan data for later GC.
    const QString expectedHash = hashOf(contents);

    check(storage.exists(expectedHash),
          "Physical chunk is retained safely after rollback");
}


void testMultipleFileAndFolderSelectionWithProgress()
{
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "Multiple-source temporary directory");
        return;
    }

    const QString folder = temp.filePath("picked-folder");
    const QString nested = folder + "/nested";
    const QString vault = temp.filePath("vault");
    const QString looseFile = temp.filePath("loose.txt");

    if (!makeDirectory(nested) ||
        !makeDirectory(folder + "/empty-dir") ||
        !writeFile(nested + "/inside.txt", QByteArray("inside-data")) ||
        !writeFile(looseFile, QByteArray("loose-data"))) {
        check(false, "Create multiple-source fixtures");
        return;
    }

    DatabaseManager database(vault);
    if (!database.open().isOk()) {
        check(false, "Open database for multiple-source test");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePaths = {folder, looseFile};
    request.snapshotName = "Multiple selections";

    std::vector<BackupProgress> updates;
    auto result = engine.createBackup(
        request,
        [&](const BackupProgress &value) { updates.push_back(value); }
    );

    check(result.isOk(), "Back up selected folder and individual file");
    if (!result.isOk()) {
        std::cout << "Multiple-source error: "
                  << result.message().toStdString() << '\n';
        return;
    }

    const BackupSummary &summary = result.value();
    check(summary.filesBackedUp == 2,
          "Multiple-source backup records both files");
    check(summary.directoriesBackedUp == 4,
          "Multiple-source backup records synthetic root, selected folder and two subdirectories");
    check(summary.originalBytes == 21,
          "Multiple-source backup reports total source bytes");

    const QString dbPath = database.databasePath();
    check(scalar(dbPath,
                 "SELECT COUNT(*) FROM files WHERE relative_path = 'picked-folder/nested/inside.txt'")
              .toInt() == 1,
          "Selected folder contents are stored under its base name");
    check(scalar(dbPath,
                 "SELECT COUNT(*) FROM files WHERE relative_path = 'loose.txt'")
              .toInt() == 1,
          "Selected individual file is stored under its base name");
    check(scalar(dbPath,
                 "SELECT COUNT(*) FROM files WHERE relative_path = 'picked-folder/empty-dir' "
                 "AND entry_type = 'directory'")
              .toInt() == 1,
          "Empty selected subdirectory is preserved");

    check(!updates.empty(), "Progress callback receives updates");
    if (!updates.empty()) {
        const BackupProgress &last = updates.back();
        check(last.filesCompleted == 2,
              "Progress reports completed file count");
        check(last.totalFiles == 2,
              "Progress reports total file count");
        check(last.bytesProcessed == 21 && last.totalBytes == 21,
              "Progress reports processed and total bytes");
    }
}

void testSnapshotNamingAndDuplicateNames()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Snapshot naming temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");

    makeDirectory(source);

    if (!writeFile(source + "/data.txt", QByteArray("snapshot data"))) {
        check(false, "Create snapshot naming test file");
        return;
    }

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open database for snapshot naming test");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest firstRequest;
    firstRequest.sourcePath = source;
    firstRequest.snapshotName = "  Monthly backup  ";

    auto firstResult = engine.createBackup(firstRequest);

    check(firstResult.isOk(),
          "Create snapshot with surrounding whitespace in its name");

    if (!firstResult.isOk())
        return;

    auto firstSnapshots = database.getSnapshots();

    check(firstSnapshots.isOk() &&
          firstSnapshots.value().size() == 1 &&
          firstSnapshots.value()[0].name == "Monthly backup",
          "Snapshot name is trimmed before storage");

    if (!firstSnapshots.isOk() || firstSnapshots.value().size() != 1)
        return;

    const std::int64_t firstId = firstSnapshots.value()[0].id;

    BackupRequest secondRequest;
    secondRequest.sourcePath = source;
    secondRequest.snapshotName = "Monthly backup";

    auto secondResult = engine.createBackup(secondRequest);

    check(secondResult.isOk(),
          "Allow another snapshot with the same name");

    if (!secondResult.isOk())
        return;

    auto snapshots = database.getSnapshots();

    check(snapshots.isOk(),
          "Retrieve snapshots with duplicate names");

    if (!snapshots.isOk())
        return;

    check(snapshots.value().size() == 2,
          "Keep both snapshots in snapshot history");

    if (snapshots.value().size() == 2) {
        check(snapshots.value()[0].id != snapshots.value()[1].id,
              "Snapshots with identical names have different IDs");

        check(snapshots.value()[0].name == "Monthly backup" &&
              snapshots.value()[1].name == "Monthly backup",
              "Both snapshots retain the same display name");

        check(!snapshots.value()[0].createdAt.isEmpty() &&
              !snapshots.value()[1].createdAt.isEmpty(),
              "Both snapshots retain their creation timestamps");

        check(snapshots.value()[0].id != firstId &&
              snapshots.value()[1].id == firstId,
              "Newest duplicate snapshot appears first");
    }
}

void testMultipleSourceCollisionsRejected()
{
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "Source-collision temporary directory");
        return;
    }

    const QString first = temp.filePath("one/same.txt");
    const QString second = temp.filePath("two/SAME.txt");
    const QString vault = temp.filePath("vault");
    makeDirectory(QFileInfo(first).absolutePath());
    makeDirectory(QFileInfo(second).absolutePath());
    writeFile(first, QByteArray("one"));
    writeFile(second, QByteArray("two"));

    DatabaseManager database(vault);
    if (!database.open().isOk()) {
        check(false, "Open database for source-collision test");
        return;
    }
    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePaths = {first, second};
    request.snapshotName = "Colliding selections";
    auto result = engine.createBackup(request);

    check(!result.isOk(), "Reject selected sources with colliding base names");
    check(scalar(database.databasePath(),
                 "SELECT COUNT(*) FROM snapshots").toInt() == 0,
          "Colliding selections create no snapshot");

    const QString parent = temp.filePath("overlap");
    const QString child = parent + "/inside.txt";
    makeDirectory(parent);
    writeFile(child, QByteArray("nested"));
    request.sourcePaths = {parent, child};
    request.snapshotName = "Overlapping selections";
    auto overlapResult = engine.createBackup(request);
    check(!overlapResult.isOk(),
          "Reject a selected source nested inside another selected folder");

    request.sourcePaths = {first};
    request.snapshotName = "   ";
    auto emptyNameResult = engine.createBackup(request);
    check(!emptyNameResult.isOk(),
          "Reject an empty or whitespace-only snapshot name");
    check(scalar(database.databasePath(),
                 "SELECT COUNT(*) FROM snapshots").toInt() == 0,
          "Invalid selection and snapshot name create no snapshot");
}

void testEngineRejectsCrossThreadUse()
{
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "Thread-affinity temporary directory");
        return;
    }
    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");
    makeDirectory(source);
    writeFile(source + "/data.txt", QByteArray("thread"));

    DatabaseManager database(vault);
    if (!database.open().isOk()) {
        check(false, "Open database for thread-affinity test");
        return;
    }
    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest request;
    request.sourcePath = source;
    request.snapshotName = "Wrong thread";

    bool succeededOnWrongThread = true;
    bool databaseReportedOpenOnWrongThread = true;
    bool databaseOpenedOnWrongThread = true;
    QString error;
    std::thread worker([&]() {
        auto result = engine.createBackup(request);
        succeededOnWrongThread = result.isOk();
        if (!result.isOk())
            error = result.message();
        databaseReportedOpenOnWrongThread = database.isOpen();
        databaseOpenedOnWrongThread = database.open().isOk();
    });
    worker.join();

    check(!succeededOnWrongThread,
          "Reject BackupEngine use from a different thread");
    check(error.contains("constructed"),
          "Cross-thread rejection explains worker construction requirement");
    check(!databaseReportedOpenOnWrongThread &&
          !databaseOpenedOnWrongThread,
          "DatabaseManager rejects cross-thread access and opening");
}


void testRollbackPreservesPreviouslyReferencedChunks()
{
    QTemporaryDir temp;
    if (!temp.isValid()) {
        check(false, "Shared-chunk rollback temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");
    const QByteArray contents("shared immutable chunk");
    makeDirectory(source);
    writeFile(source + "/data.bin", contents);

    DatabaseManager database(vault);
    if (!database.open().isOk()) {
        check(false, "Open database for shared-chunk rollback test");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    BackupRequest initial;
    initial.sourcePath = source;
    initial.snapshotName = "Initial complete snapshot";
    auto initialResult = engine.createBackup(initial);
    check(initialResult.isOk(), "Create initial snapshot referencing chunk");
    if (!initialResult.isOk())
        return;

    const QString expectedHash = hashOf(contents);
    check(storage.exists(expectedHash),
          "Shared chunk exists after initial snapshot");

    const bool triggerCreated = executeSql(
        database.databasePath(),
        "CREATE TRIGGER reject_shared_test_chunk_link "
        "BEFORE INSERT ON file_chunks "
        "BEGIN SELECT RAISE(ABORT, 'forced shared rollback'); END"
    );
    check(triggerCreated, "Install shared-chunk rollback trigger");
    if (!triggerCreated)
        return;

    BackupRequest failed;
    failed.sourcePath = source;
    failed.snapshotName = "Failed second snapshot";
    auto failedResult = engine.createBackup(failed);
    check(!failedResult.isOk(), "Second backup fails and rolls back");

    check(scalar(database.databasePath(),
                 "SELECT COUNT(*) FROM snapshots").toInt() == 1,
          "Failed second backup leaves original snapshot intact");
    check(scalar(database.databasePath(),
                 "SELECT ref_count FROM chunks WHERE hash = '" +
                     expectedHash + "'").toInt() == 1,
          "Rollback preserves existing chunk reference count");
    check(storage.load(expectedHash).isOk(),
          "Rollback preserves the physical chunk used by the first snapshot");
}

void testIncrementalBackupsReuseChunksAndRepairStorage()
{
    QTemporaryDir temp;

    if (!temp.isValid()) {
        check(false, "Incremental backup temporary directory");
        return;
    }

    const QString source = temp.filePath("source");
    const QString vault = temp.filePath("vault");

    if (!makeDirectory(source)) {
        check(false, "Create incremental backup source");
        return;
    }

    const QByteArray chunkA(static_cast<int>(kChunkSize), 'A');
    const QByteArray chunkB(static_cast<int>(kChunkSize), 'B');
    const QByteArray chunkC(static_cast<int>(kChunkSize), 'C');

    const QString filePath = source + "/data.bin";

    if (!writeFile(filePath, chunkA + chunkB)) {
        check(false, "Create initial incremental backup file");
        return;
    }

    DatabaseManager database(vault);

    if (!database.open().isOk()) {
        check(false, "Open incremental backup database");
        return;
    }

    ChunkStorage storage(vault);
    ChunkIndex index(database);
    BackupEngine engine(vault, database, storage, index);

    const QString dbPath = database.databasePath();
    const QString hashA = hashOf(chunkA);
    const QString hashB = hashOf(chunkB);
    const QString hashC = hashOf(chunkC);

    auto backup = [&](const QString &name) {
        BackupRequest request;
        request.sourcePath = source;
        request.snapshotName = name;
        return engine.createBackup(request);
    };

    // First backup: store two unique chunks.
    auto first = backup("Incremental snapshot 1");

    check(first.isOk(), "Create initial incremental snapshot");

    if (!first.isOk()) {
        std::cout << first.message().toStdString() << '\n';
        return;
    }

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 2,
          "Initial backup stores two unique chunks");

    // Second backup: identical content must reuse existing chunks.
    auto second = backup("Incremental snapshot 2");

    check(second.isOk(), "Create unchanged second snapshot");

    if (!second.isOk()) {
        std::cout << second.message().toStdString() << '\n';
        return;
    }

    check(scalar(dbPath, "SELECT COUNT(*) FROM snapshots").toInt() == 2,
          "Both snapshots are persisted");

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 2,
          "Unchanged backup creates no duplicate chunk records");

    check(scalar(dbPath, "SELECT COUNT(*) FROM file_chunks").toInt() == 4,
          "Both snapshots retain their chunk associations");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashA + "'"
          ).toInt() == 2,
          "Reused first chunk has correct reference count");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashB + "'"
          ).toInt() == 2,
          "Reused second chunk has correct reference count");

    // Third backup: retain A and replace B with C.
    if (!writeFile(filePath, chunkA + chunkC)) {
        check(false, "Modify source for incremental backup");
        return;
    }

    auto third = backup("Incremental snapshot 3");

    check(third.isOk(), "Create snapshot after modifying source");

    if (!third.isOk()) {
        std::cout << third.message().toStdString() << '\n';
        return;
    }

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 3,
          "Modified backup stores only one additional unique chunk");

    check(scalar(dbPath, "SELECT COUNT(*) FROM file_chunks").toInt() == 6,
          "Modified backup preserves all snapshot chunk associations");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashA + "'"
          ).toInt() == 3,
          "Unchanged chunk is shared across all three snapshots");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashB + "'"
          ).toInt() == 2,
          "Replaced chunk retains its earlier references");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashC + "'"
          ).toInt() == 1,
          "New chunk receives its correct reference count");

    // Damage a previously stored chunk. The next backup must repair it.
    if (!writeFile(vault + "/chunks/" + hashA, QByteArray("corrupt chunk"))) {
        check(false, "Corrupt existing chunk for repair test");
        return;
    }

    auto fourth = backup("Incremental snapshot 4");

    check(fourth.isOk(), "Backup succeeds after detecting a corrupt chunk");

    if (!fourth.isOk()) {
        std::cout << fourth.message().toStdString() << '\n';
        return;
    }

    Bytes expectedA(chunkA.begin(), chunkA.end());
    auto repaired = storage.load(hashA);

    check(repaired.isOk() && repaired.value() == expectedA,
          "Corrupt physical chunk is repaired with original content");

    check(scalar(dbPath, "SELECT COUNT(*) FROM chunks").toInt() == 3,
          "Chunk repair does not create duplicate metadata");

    check(scalar(dbPath, "SELECT COUNT(*) FROM file_chunks").toInt() == 8,
          "Repaired chunk remains linked in every snapshot");

    check(scalar(
              dbPath,
              "SELECT ref_count FROM chunks WHERE hash = '" + hashA + "'"
          ).toInt() == 4,
          "Reference count remains correct after physical repair");
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testBackupAndDeduplication();
    testVaultExclusion();
    testSourceInsideVaultRejected();
    testSourceSymlinkRejected();
    testUnreadableSubdirectoryRejected();
    testTransactionRollback();
    testMultipleFileAndFolderSelectionWithProgress();
    testSnapshotNamingAndDuplicateNames();
    testMultipleSourceCollisionsRejected();
    testEngineRejectsCrossThreadUse();
    testRollbackPreservesPreviouslyReferencedChunks();
    testIncrementalBackupsReuseChunksAndRepairStorage();

    std::cout << "\n========== BACKUP ENGINE TEST SUMMARY ==========\n";
    std::cout << "Passed: " << passed << '\n';
    std::cout << "Failed: " << failed << '\n';
    std::cout << "=================================================\n";

    return failed == 0 ? 0 : 1;

}
