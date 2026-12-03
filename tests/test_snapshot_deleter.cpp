#include "core/BackupEngine.h"
#include "core/ChunkIndex.h"
#include "core/RestoreEngine.h"
#include "storage/IntegrityVerifier.h"
#include "storage/SnapshotDeleter.h"
#include <filesystem>
#include <system_error>

#include <QCoreApplication>
#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QVariant>

#include <iostream>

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

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(data) == data.size() && file.flush();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QByteArray();
    return file.readAll();
}

// Deterministic bytes that Huffman cannot shrink.
QByteArray noise(int size, unsigned seed)
{
    QByteArray data(size, '\0');
    unsigned state = seed;
    for (int i = 0; i < size; ++i) {
        state = state * 1664525u + 1013904223u;
        data[i] = static_cast<char>(state >> 24);
    }
    return data;
}

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// Runs one statement on the vault database through a separate connection,
// to simulate a damaged database. needRows: require at least one changed row.
bool runSql(const QString &databasePath, const QString &statement,
            const QVariantList &values, bool needRows = true)
{
    const QString connectionName =
        QStringLiteral("delete_test_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    bool done = false;
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase("QSQLITE", connectionName);
        sql.setDatabaseName(databasePath);
        if (sql.open()) {
            QSqlQuery query(sql);
            query.prepare(statement);
            for (const QVariant &value : values)
                query.addBindValue(value);
            done = query.exec() && (!needRows || query.numRowsAffected() >= 1);
            query.finish();
            sql.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);
    return done;
}

// A vault with two snapshots that share one chunk.
//
//   snapshot 1 (src1): shared.bin = S + only1,  a.txt = "alpha",  empty.txt,  dir/ (empty)
//                      entries: ".", "dir", shared.bin, a.txt, empty.txt  (5)
//   snapshot 2 (src2): shared.bin = S + only2,  b.txt = "beta",   twice.bin = T + T
//                      entries: ".", shared.bin, b.txt, twice.bin          (4)
//
// Chunk S is used by both snapshots (ref_count 2); T is used twice by one file (ref_count 2).
class Fixture {
public:
    Fixture()
        : vault(temp.filePath("vault")),
          database(vault),
          storage(vault),
          index(database)
    {
        S = noise(static_cast<int>(kChunkSize), 1);
        only1 = noise(static_cast<int>(kChunkSize), 2);
        only2 = noise(static_cast<int>(kChunkSize), 3);
        T = noise(static_cast<int>(kChunkSize), 4);

        hS = sha256Hex(S);
        hOnly1 = sha256Hex(only1);
        hOnly2 = sha256Hex(only2);
        hT = sha256Hex(T);
        hAlpha = sha256Hex("alpha");
        hBeta = sha256Hex("beta");

        src1 = temp.filePath("src1");
        src2 = temp.filePath("src2");

        ok = temp.isValid() && QDir().mkpath(src1 + "/dir") && QDir().mkpath(src2) &&
             writeFile(src1 + "/shared.bin", S + only1) &&
             writeFile(src1 + "/a.txt", "alpha") &&
             writeFile(src1 + "/empty.txt", QByteArray()) &&
             writeFile(src2 + "/shared.bin", S + only2) &&
             writeFile(src2 + "/b.txt", "beta") &&
             writeFile(src2 + "/twice.bin", T + T) &&
             database.open().isOk();
        if (!ok)
            return;

        snap1 = backup(src1, "one");
        snap2 = backup(src2, "two");
        ok = snap1 > 0 && snap2 > 0;
    }

    std::int64_t backup(const QString &source, const QString &name)
    {
        BackupEngine engine(vault, database, storage, index);
        BackupRequest request;
        request.sourcePath = source;
        request.snapshotName = name;
        auto result = engine.createBackup(request);
        return result.isOk() ? result.value().snapshotId : 0;
    }

    QString chunkPath(const QString &hash) const { return vault + "/chunks/" + hash; }
    bool chunkFileExists(const QString &hash) const { return QFileInfo(chunkPath(hash)).isFile(); }
    std::uint64_t chunkFileSize(const QString &hash) const
    {
        return static_cast<std::uint64_t>(QFileInfo(chunkPath(hash)).size());
    }
    bool chunkRowExists(const QString &hash) { return database.getChunk(hash).isOk(); }
    std::int64_t refCount(const QString &hash)
    {
        auto chunk = database.getChunk(hash);
        return chunk.isOk() ? chunk.value().refCount : -1;
    }
    bool snapshotExists(std::int64_t id) { return database.getSnapshot(id).isOk(); }

    bool intact(std::int64_t id)
    {
        IntegrityVerifier verifier(vault, database, storage);
        auto result = verifier.verifySnapshot(id);
        return result.isOk() && result.value().isIntact();
    }

    int chunkFileCount() const
    {
        return QDir(vault + "/chunks").entryList(QDir::Files | QDir::NoDotAndDotDot).size();
    }

    Result<DeleteSummary> deleteSnapshot(std::int64_t id)
    {
        SnapshotDeleter deleter(vault, database, storage);
        return deleter.deleteSnapshot(id);
    }

    Result<CleanupSummary> cleanUp()
    {
        SnapshotDeleter deleter(vault, database, storage);
        return deleter.cleanUpUnusedChunks();
    }

    QTemporaryDir temp;
    QString vault;
    DatabaseManager database;
    ChunkStorage storage;
    ChunkIndex index;
    QString src1, src2;
    QByteArray S, only1, only2, T;
    QString hS, hOnly1, hOnly2, hT, hAlpha, hBeta;
    std::int64_t snap1 = 0;
    std::int64_t snap2 = 0;
    bool ok = false;
};

void testFixtureIsAsDescribed()
{
    Fixture fx;
    check(fx.ok, "Create vault with two snapshots");
    if (!fx.ok)
        return;

    check(fx.refCount(fx.hS) == 2, "Shared chunk is used by both snapshots");
    check(fx.refCount(fx.hT) == 2, "A chunk used twice in one file has ref_count 2");
    check(fx.refCount(fx.hOnly1) == 1 && fx.refCount(fx.hOnly2) == 1, "Unique chunks have ref_count 1");
    check(fx.chunkFileCount() == 6, "Vault holds six chunk files");
}

void testDeleteKeepsSharedAndRemovesUnique()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for delete test"); return; }

    const std::uint64_t expectedFreed = fx.chunkFileSize(fx.hOnly1) + fx.chunkFileSize(fx.hAlpha);

    auto result = fx.deleteSnapshot(fx.snap1);
    check(result.isOk(), "Delete snapshot 1");
    if (!result.isOk()) {
        std::cout << "Error: " << result.message().toStdString() << '\n';
        return;
    }

    const DeleteSummary &summary = result.value();
    check(summary.snapshotId == fx.snap1, "Summary names the deleted snapshot");
    check(summary.entriesRemoved == 5, "Summary counts files and directories removed");
    check(summary.chunksDeleted == 2, "Delete the two chunks only snapshot 1 used");
    check(summary.bytesFreed == expectedFreed, "Report the exact bytes freed");
    check(summary.warnings.empty(), "No warnings on a clean deletion");

    check(!fx.snapshotExists(fx.snap1), "Snapshot 1 is gone from the database");
    check(!fx.chunkFileExists(fx.hOnly1) && !fx.chunkFileExists(fx.hAlpha), "Unique chunk files are deleted");
    check(!fx.chunkRowExists(fx.hOnly1) && !fx.chunkRowExists(fx.hAlpha), "Unique chunk rows are deleted");

    check(fx.chunkFileExists(fx.hS) && fx.refCount(fx.hS) == 1, "Shared chunk is kept with ref_count lowered to 1");
    check(fx.chunkFileExists(fx.hOnly2) && fx.chunkFileExists(fx.hBeta) && fx.chunkFileExists(fx.hT),
          "Chunks of snapshot 2 are untouched");

    check(fx.intact(fx.snap2), "Snapshot 2 still verifies as intact");

    RestoreEngine restore(fx.vault, fx.database, fx.storage);
    RestoreRequest request;
    request.snapshotId = fx.snap2;
    request.destinationPath = fx.temp.filePath("restored2");
    auto restored = restore.restore(request);
    check(restored.isOk(), "Snapshot 2 can still be restored");
    check(readFile(request.destinationPath + "/shared.bin") == fx.S + fx.only2 &&
              readFile(request.destinationPath + "/twice.bin") == fx.T + fx.T &&
              readFile(request.destinationPath + "/b.txt") == QByteArray("beta"),
          "Restored files of snapshot 2 are byte-for-byte correct");

    check(!QFileInfo::exists(fx.vault + "/backupvault.lock"), "Vault lock is released afterwards");
}

void testDeletingEverythingEmptiesTheVault()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for delete-all test"); return; }

    check(fx.deleteSnapshot(fx.snap1).isOk(), "Delete snapshot 1");
    auto second = fx.deleteSnapshot(fx.snap2);
    check(second.isOk(), "Delete snapshot 2");
    if (!second.isOk())
        return;

    check(second.value().chunksDeleted == 4, "Last snapshot frees S, only2, beta and T");
    check(fx.chunkFileCount() == 0, "No chunk files are left");
    check(!fx.chunkRowExists(fx.hS) && !fx.chunkRowExists(fx.hT) && !fx.chunkRowExists(fx.hBeta) &&
              !fx.chunkRowExists(fx.hOnly2),
          "No chunk rows are left (a chunk used twice reached zero cleanly)");

    check(!fx.deleteSnapshot(fx.snap2).isOk(), "Deleting the same snapshot again fails");
}

void testFailedDeletionChangesNothing()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for atomicity test"); return; }

    // The last database step (deleting the snapshot row) is made to fail,
    // after the chunk links and counters were already changed.
    check(runSql(fx.database.databasePath(),
                 "CREATE TRIGGER block_delete BEFORE DELETE ON snapshots "
                 "BEGIN SELECT RAISE(ABORT, 'blocked'); END",
                 {}, false),
          "Install a trigger that makes the snapshot delete fail");

    auto result = fx.deleteSnapshot(fx.snap1);
    check(!result.isOk(), "Deletion reports failure");

    check(fx.snapshotExists(fx.snap1), "Snapshot 1 is still there");
    check(fx.refCount(fx.hS) == 2 && fx.refCount(fx.hOnly1) == 1 && fx.refCount(fx.hAlpha) == 1,
          "Reference counts are back to their old values");
    check(fx.chunkFileCount() == 6, "No chunk file was deleted");
    check(fx.intact(fx.snap1) && fx.intact(fx.snap2), "Both snapshots still verify as intact");
    check(!QFileInfo::exists(fx.vault + "/backupvault.lock"), "Vault lock is released after failure");

    check(runSql(fx.database.databasePath(), "DROP TRIGGER block_delete", {}, false), "Remove the trigger");
    check(fx.deleteSnapshot(fx.snap1).isOk(), "Deleting works once the cause is gone");
}

void testChunkFileThatCannotBeDeletedIsAWarning()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for warning test"); return; }

    // A folder where a chunk file should be: ChunkStorage::remove refuses it.
    const QString path = fx.chunkPath(fx.hOnly1);
    check(QFile::remove(path) && QDir().mkpath(path), "Put a folder in place of a chunk file");

    auto result = fx.deleteSnapshot(fx.snap1);
    check(result.isOk(), "Deletion succeeds even though one file cannot be deleted");
    if (!result.isOk())
        return;

    check(result.value().warnings.size() == 1 && result.value().warnings[0].contains(fx.hOnly1),
          "One warning names the chunk that was not deleted");
    check(result.value().chunksDeleted == 1, "The other unique chunk was deleted");
    check(!fx.snapshotExists(fx.snap1) && !fx.chunkRowExists(fx.hOnly1),
          "Snapshot and chunk row are gone from the database");
    check(QFileInfo(path).isDir(), "The folder was not touched");

    // After the cause is removed, a later cleanup reclaims the leftover.
    check(QDir().rmdir(path) && writeFile(path, "leftover"), "Replace the folder with a plain leftover file");
    auto cleanup = fx.cleanUp();
    check(cleanup.isOk() && cleanup.value().chunksDeleted == 1 && !fx.chunkFileExists(fx.hOnly1),
          "Cleanup removes the leftover orphan file");
}

void testSymbolicLinkIsNeverFollowed()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for symlink test"); return; }

    const QString outside = fx.temp.filePath("outside.txt");
    check(writeFile(outside, "precious"), "Create a file outside the vault");

    const QString path = fx.chunkPath(fx.hOnly1);
    QFile::remove(path);
        std::error_code linkError;

    std::filesystem::create_symlink(
        std::filesystem::path(outside.toStdWString()),
        std::filesystem::path(path.toStdWString()),
        linkError
    );

    if (linkError) {
        std::cout << "[SKIP] Cannot create symbolic links on this system\n";
        return;
    }

    auto result = fx.deleteSnapshot(fx.snap1);
    check(result.isOk() && result.value().warnings.size() == 1,
          "A symbolic link in place of a chunk file gives a warning");
    check(readFile(outside) == QByteArray("precious"), "The link's target is untouched");
    check(QFileInfo(path).isSymLink(), "The link itself is not deleted either");
}

void testAlreadyMissingChunkFileIsNotAnError()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for missing-file test"); return; }

    check(QFile::remove(fx.chunkPath(fx.hOnly1)), "Delete a chunk file behind the vault's back");

    auto result = fx.deleteSnapshot(fx.snap1);
    check(result.isOk() && result.value().warnings.empty(), "Deletion succeeds without a warning");
    check(result.isOk() && result.value().chunksDeleted == 1, "Only files that really existed are counted");
    check(!fx.snapshotExists(fx.snap1) && !fx.chunkRowExists(fx.hOnly1), "The chunk's database row is still removed");
}

void testCleanUpReclaimsUnusedChunksAndOrphans()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for cleanup test"); return; }

    // As if the program stopped right after the database part of a deletion
    // of snapshot 1: chunk rows with ref_count 0 and their files remain.
    check(fx.database.deleteSnapshot(fx.snap1).isOk(), "Delete snapshot 1 in the database only");
    check(fx.refCount(fx.hOnly1) == 0 && fx.chunkFileExists(fx.hOnly1), "Its chunks are left with ref_count 0");

    // As if the program stopped after the chunk rows were deleted but before their files.
    check(fx.database.deleteSnapshot(fx.snap2).isOk(), "Delete snapshot 2 in the database only");
    auto rows = fx.database.removeUnreferencedChunks();
    check(rows.isOk() && rows.value().size() == 6, "Remove the unused chunk rows (six of them)");
    check(!fx.chunkRowExists(fx.hOnly2) && fx.chunkFileExists(fx.hOnly2), "Their files are now orphans");

    // Things cleanup must leave alone.
    const QString stray(64, QLatin1Char('b'));
    check(writeFile(fx.chunkPath(stray), "junk"), "Add a stray file named like a chunk hash");
    check(writeFile(fx.vault + "/chunks/notes.tmp", "keep me") && QDir().mkpath(fx.vault + "/chunks/sub"),
          "Add a file and a folder with unrelated names");

    const std::uint64_t expectedFreed = fx.chunkFileSize(fx.hS) + fx.chunkFileSize(fx.hOnly1) +
        fx.chunkFileSize(fx.hOnly2) + fx.chunkFileSize(fx.hT) + fx.chunkFileSize(fx.hAlpha) +
        fx.chunkFileSize(fx.hBeta) + fx.chunkFileSize(stray);

    auto cleanup = fx.cleanUp();
    check(cleanup.isOk(), "Clean up the vault");
    if (!cleanup.isOk()) {
        std::cout << "Error: " << cleanup.message().toStdString() << '\n';
        return;
    }

    check(cleanup.value().chunksDeleted == 7, "All six orphans and the stray file are deleted");
    check(cleanup.value().bytesFreed == expectedFreed, "Report the exact bytes freed");
    check(cleanup.value().warnings.empty(), "No warnings");
    check(fx.chunkFileCount() == 1 && QFile::exists(fx.vault + "/chunks/notes.tmp"),
          "Only the unrelated file is left in chunks/");
    check(QFileInfo(fx.vault + "/chunks/sub").isDir(), "The unrelated folder is untouched");

    auto again = fx.cleanUp();
    check(again.isOk() && again.value().chunksDeleted == 0 && again.value().bytesFreed == 0,
          "Running cleanup again deletes nothing (repeatable)");
}

void testCleanUpDeletesUnusedRowsAndTheirFiles()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for unused-row test"); return; }

    check(fx.database.deleteSnapshot(fx.snap1).isOk(), "Delete snapshot 1 in the database only");

    auto cleanup = fx.cleanUp();
    check(cleanup.isOk() && cleanup.value().chunksDeleted == 2, "Cleanup deletes the two chunks with ref_count 0");
    check(!fx.chunkRowExists(fx.hOnly1) && !fx.chunkFileExists(fx.hOnly1), "Their rows and files are gone");
    check(fx.chunkFileExists(fx.hS) && fx.refCount(fx.hS) == 1, "The chunk snapshot 2 uses is kept");
    check(fx.intact(fx.snap2), "Snapshot 2 still verifies as intact");
}

void testChunkStillInUseIsNeverDeleted()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for damaged-counter test"); return; }

    // Damage: the shared chunk's counter says 0 although two snapshots link to it.
    check(runSql(fx.database.databasePath(), "UPDATE chunks SET ref_count = 0 WHERE hash = ?", {fx.hS}),
          "Set the shared chunk's ref_count to 0 by hand");

    auto unused = fx.database.removeUnreferencedChunks();
    check(unused.isOk() && unused.value().empty(), "A linked chunk is not reported as unused");

    auto cleanup = fx.cleanUp();
    check(cleanup.isOk() && cleanup.value().chunksDeleted == 0, "Cleanup deletes nothing");
    check(fx.chunkRowExists(fx.hS) && fx.chunkFileExists(fx.hS), "The chunk's row and file are still there");

    // Deleting a snapshot would push the counter below zero, which the
    // database refuses; the deletion must fail as a whole.
    auto result = fx.deleteSnapshot(fx.snap1);
    check(!result.isOk(), "Deleting a snapshot with a damaged counter fails");
    check(fx.snapshotExists(fx.snap1) && fx.chunkFileCount() == 6,
          "Nothing was deleted by the failed attempt");
}

void testDeleteThenBackupAgain()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for re-backup test"); return; }

    check(fx.deleteSnapshot(fx.snap1).isOk(), "Delete snapshot 1");
    check(!fx.chunkFileExists(fx.hOnly1), "A chunk file is gone");

    const std::int64_t again = fx.backup(fx.src1, "one again");
    check(again > 0, "Back up the same folder again");
    check(again > 0 && fx.chunkFileExists(fx.hOnly1) && fx.refCount(fx.hS) == 2,
          "Chunks are stored again and the shared chunk is counted again");
    check(again > 0 && fx.intact(again) && fx.intact(fx.snap2), "New and old snapshots verify as intact");
}

void testCannotRunCases()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for error-case tests"); return; }

    SnapshotDeleter deleter(fx.vault, fx.database, fx.storage);

    check(!deleter.deleteSnapshot(0).isOk(), "Reject snapshot ID 0");
    check(!deleter.deleteSnapshot(-3).isOk(), "Reject a negative snapshot ID");

    auto unknown = deleter.deleteSnapshot(fx.snap2 + 1000);
    check(!unknown.isOk(), "Fail for a snapshot that does not exist");
    check(fx.snapshotExists(fx.snap1) && fx.snapshotExists(fx.snap2) && fx.chunkFileCount() == 6,
          "Failing for an unknown snapshot changes nothing");

    DatabaseManager closedDatabase(fx.vault);
    SnapshotDeleter closed(fx.vault, closedDatabase, fx.storage);
    check(!closed.deleteSnapshot(fx.snap1).isOk(), "Delete fails when the database is not open");
    check(!closed.cleanUpUnusedChunks().isOk(), "Cleanup fails when the database is not open");

    SnapshotDeleter noVault(fx.temp.filePath("no-such-vault"), fx.database, fx.storage);
    check(!noVault.deleteSnapshot(fx.snap1).isOk(), "Delete fails when the vault folder is missing");
    check(!noVault.cleanUpUnusedChunks().isOk(), "Cleanup fails when the vault folder is missing");

    {
        QLockFile other(fx.vault + "/backupvault.lock");
        check(other.tryLock(0), "Take the vault lock as another operation");

        auto locked = deleter.deleteSnapshot(fx.snap1);
        check(!locked.isOk() && locked.message().contains("locked"), "Refuse to delete while the vault is locked");
        check(!deleter.cleanUpUnusedChunks().isOk(), "Refuse to clean up while the vault is locked");
        check(fx.snapshotExists(fx.snap1) && fx.chunkFileCount() == 6, "A refused deletion changes nothing");
    }

    check(deleter.deleteSnapshot(fx.snap1).isOk(), "Delete works once the lock is released");
}

void testLockIsNotStolenByAge()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for lock-age test"); return; }

    // Another operation (backup/restore) holds the lock for a long time:
    // age the lock file to two minutes ago. A time-based expiry would let
    // the deleter take it over; the shared policy (stale time 0) must not.
    QLockFile other(fx.vault + "/backupvault.lock");
    other.setStaleLockTime(0);
    check(other.tryLock(0), "Take the vault lock as a long-running operation");

    QFile lockFile(fx.vault + "/backupvault.lock");

    const bool opened = lockFile.open(QIODevice::ReadWrite);
    const bool aged = opened &&
        lockFile.setFileTime(QDateTime::currentDateTime().addSecs(-120),
                             QFileDevice::FileModificationTime);

    lockFile.close();

    if (aged) {
        std::cout << "[PASS] Make the lock file look two minutes old\n";
    } else {
        std::cout << "[SKIP] Cannot change the timestamp while the lock is held\n";
    }

    auto deleted = fx.deleteSnapshot(fx.snap1);
    check(!deleted.isOk() && deleted.message().contains("locked"), "Delete refuses an old lock held by a live process");
    auto cleaned = fx.cleanUp();
    check(!cleaned.isOk() && cleaned.message().contains("locked"), "Cleanup refuses an old lock held by a live process");
    check(fx.snapshotExists(fx.snap1) && fx.chunkFileCount() == 6, "Nothing was deleted while the lock was held");

    other.unlock();
    check(fx.deleteSnapshot(fx.snap1).isOk(), "Delete works after the lock is released");
}

void testBackupAndCleanupDoNotOverlap()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for overlap test"); return; }

    // Garbage collection holds the vault lock: a backup must be refused.
    // (Held through a QLockFile so the test is deterministic.)
    {
        QLockFile gc(fx.vault + "/backupvault.lock");
        gc.setStaleLockTime(0);
        check(gc.tryLock(0), "Garbage collection holds the vault lock");
        check(fx.backup(fx.src1, "during gc") == 0, "Backup is refused while the vault is locked");
    }

    // And the reverse: while a backup/restore holds the lock, cleanup is refused
    // (covered by testCannotRunCases and testLockIsNotStolenByAge).
    check(fx.backup(fx.src1, "after gc") > 0, "Backup works once the lock is released");
}

void testChunkStorageRemoveAndList()
{
    QTemporaryDir temp;
    check(temp.isValid(), "Create temporary vault for ChunkStorage tests");
    if (!temp.isValid())
        return;

    ChunkStorage storage(temp.path());
    const QByteArray data = noise(1000, 5);
    const QString hash = sha256Hex(data);
    const Bytes raw(data.begin(), data.end());

    auto stored = storage.store(hash, raw);
    check(stored.isOk(), "Store a chunk");
    if (!stored.isOk())
        return;

    auto listed = storage.listStoredHashes();
    check(listed.isOk() && listed.value().size() == 1 && listed.value()[0] == hash, "List the stored chunk");

    const QString chunksDir = temp.path() + "/chunks";
    writeFile(chunksDir + "/notes.txt", "x");
    writeFile(chunksDir + "/" + QString(64, QLatin1Char('E')), "x");
    QDir().mkpath(chunksDir + "/" + QString(64, QLatin1Char('c')));
    const QString linkTarget = temp.filePath("target");
    writeFile(linkTarget, "x");
        const QString linkPath =
        chunksDir + "/" + QString(64, QLatin1Char('d'));

    std::error_code linkError;

    std::filesystem::create_symlink(
        std::filesystem::path(linkTarget.toStdWString()),
        std::filesystem::path(linkPath.toStdWString()),
        linkError
    );

    listed = storage.listStoredHashes();

    check(listed.isOk() && listed.value().size() == 1,
          "List ignores other names, upper-case names, folders and symbolic links");

    check(!storage.remove("not-a-hash").isOk(), "Remove rejects a malformed hash");

    auto folder = storage.remove(QString(64, QLatin1Char('c')));
    check(!folder.isOk() && QFileInfo(chunksDir + "/" + QString(64, QLatin1Char('c'))).isDir(),
          "Remove refuses a folder and leaves it alone");

    auto removed = storage.remove(hash);
    check(removed.isOk() && removed.value() == stored.value().storedSize, "Remove returns the size it freed");
    check(!storage.exists(hash), "The chunk file is gone");

    auto again = storage.remove(hash);
    check(again.isOk() && again.value() == 0, "Removing a chunk that is already gone is not an error");
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testFixtureIsAsDescribed();
    testDeleteKeepsSharedAndRemovesUnique();
    testDeletingEverythingEmptiesTheVault();
    testFailedDeletionChangesNothing();
    testChunkFileThatCannotBeDeletedIsAWarning();
    testSymbolicLinkIsNeverFollowed();
    testAlreadyMissingChunkFileIsNotAnError();
    testCleanUpReclaimsUnusedChunksAndOrphans();
    testCleanUpDeletesUnusedRowsAndTheirFiles();
    testChunkStillInUseIsNeverDeleted();
    testDeleteThenBackupAgain();
    testCannotRunCases();
    testLockIsNotStolenByAge();
    testBackupAndCleanupDoNotOverlap();
    testChunkStorageRemoveAndList();

    std::cout << "\nPassed: " << passed << "  Failed: " << failed << '\n';
    return failed == 0 ? 0 : 1;
}
