#include "storage/SnapshotDeleter.h"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>

#include <utility>

namespace bv {

namespace {

// Deletes the files of chunks whose database rows are already gone.
// A failure is recorded as a warning; it never undoes the database change.
void deleteChunkFiles(
    const ChunkStorage &storage,
    const std::vector<QString> &hashes,
    std::uint64_t &chunksDeleted,
    std::uint64_t &bytesFreed,
    std::vector<QString> &warnings)
{
    for (const QString &hash : hashes) {
        const auto removed = storage.remove(hash);

        if (!removed.isOk()) {
            warnings.push_back(
                QStringLiteral("Chunk file %1 was not deleted: %2")
                    .arg(hash, removed.message()));
            continue;
        }

        // 0 bytes means the file was already gone; nothing was deleted.
        if (removed.value() > 0) {
            ++chunksDeleted;
            bytesFreed += removed.value();
        }
    }
}

}  // namespace

SnapshotDeleter::SnapshotDeleter(
    const QString &vaultRoot,
    DatabaseManager &database,
    ChunkStorage &storage)
    : m_vaultRoot(QDir::cleanPath(vaultRoot)),
      m_database(database),
      m_storage(storage)
{
}

Result<QString> SnapshotDeleter::lockFilePath() const
{
    const QFileInfo vaultInfo(m_vaultRoot);

    if (!vaultInfo.exists() || !vaultInfo.isDir())
        return Result<QString>::failure("Vault root is missing or is not a directory.");

    return Result<QString>::success(
        QDir(vaultInfo.canonicalFilePath()).filePath("backupvault.lock"));
}

Result<DeleteSummary> SnapshotDeleter::deleteSnapshot(std::int64_t snapshotId)
{
    if (!m_database.isOpen()) {
        return Result<DeleteSummary>::failure(
            "Database must be open before deleting a snapshot.");
    }

    if (snapshotId <= 0)
        return Result<DeleteSummary>::failure("Snapshot ID must be positive.");

    const auto lockPath = lockFilePath();

    if (!lockPath.isOk())
        return Result<DeleteSummary>::failure(lockPath.message());

    QLockFile lock(lockPath.value());
    // Same policy as BackupEngine and RestoreEngine: no time-based expiry, so a
    // long operation never loses the lock. Qt still detects a dead owner process.
    lock.setStaleLockTime(0);

    if (!lock.tryLock(0))
        return Result<DeleteSummary>::failure("The vault is locked by another operation.");

    // Step 1: all database changes, together or not at all.
    Status started = m_database.beginTransaction();

    if (!started.isOk())
        return Result<DeleteSummary>::failure(started.message());

    auto failAndRollback = [this](const QString &message) {
        const Status rolledBack = m_database.rollback();

        if (!rolledBack.isOk()) {
            return Result<DeleteSummary>::failure(
                message + " Database rollback also failed: " + rolledBack.message());
        }

        return Result<DeleteSummary>::failure(message);
    };

    const auto deleted = m_database.deleteSnapshot(snapshotId);

    if (!deleted.isOk())
        return failAndRollback(deleted.message());

    const auto unused = m_database.removeUnreferencedChunks();

    if (!unused.isOk())
        return failAndRollback(unused.message());

    const Status committed = m_database.commit();

    if (!committed.isOk())
        return failAndRollback("Snapshot deletion could not be committed: " + committed.message());

    // Step 2: the database no longer lists these chunks, so their files are
    // garbage. Under the lock nothing can start using them again.
    DeleteSummary summary;
    summary.snapshotId = snapshotId;
    summary.entriesRemoved = deleted.value();

    std::vector<QString> hashes;

    for (const ChunkRecord &record : unused.value())
        hashes.push_back(record.hash);

    deleteChunkFiles(m_storage, hashes, summary.chunksDeleted, summary.bytesFreed,
                     summary.warnings);

    return Result<DeleteSummary>::success(std::move(summary));
}

Result<CleanupSummary> SnapshotDeleter::cleanUpUnusedChunks()
{
    if (!m_database.isOpen()) {
        return Result<CleanupSummary>::failure(
            "Database must be open before cleaning up chunks.");
    }

    const auto lockPath = lockFilePath();

    if (!lockPath.isOk())
        return Result<CleanupSummary>::failure(lockPath.message());

    QLockFile lock(lockPath.value());
    // Same policy as BackupEngine and RestoreEngine: no time-based expiry, so a
    // long operation never loses the lock. Qt still detects a dead owner process.
    lock.setStaleLockTime(0);

    if (!lock.tryLock(0))
        return Result<CleanupSummary>::failure("The vault is locked by another operation.");

    CleanupSummary summary;

    // Part 1: chunk rows that nothing uses. Delete the rows first (committed),
    // then the files.
    Status started = m_database.beginTransaction();

    if (!started.isOk())
        return Result<CleanupSummary>::failure(started.message());

    const auto unused = m_database.removeUnreferencedChunks();

    if (!unused.isOk()) {
        m_database.rollback();
        return Result<CleanupSummary>::failure(unused.message());
    }

    const Status committed = m_database.commit();

    if (!committed.isOk()) {
        m_database.rollback();
        return Result<CleanupSummary>::failure(
            "Chunk cleanup could not be committed: " + committed.message());
    }

    std::vector<QString> unusedHashes;

    for (const ChunkRecord &record : unused.value())
        unusedHashes.push_back(record.hash);

    deleteChunkFiles(m_storage, unusedHashes, summary.chunksDeleted, summary.bytesFreed,
                     summary.warnings);

    // Part 2: chunk files with no database row at all. A file whose row
    // exists is never deleted here, even if it looks unused: part 1 decides
    // that, using the database.
    const auto stored = m_storage.listStoredHashes();

    if (!stored.isOk())
        return Result<CleanupSummary>::failure(stored.message());

    std::vector<QString> orphanHashes;

    for (const QString &hash : stored.value()) {
        const auto known = m_database.chunkExists(hash);

        if (!known.isOk())
            return Result<CleanupSummary>::failure(known.message());

        if (!known.value())
            orphanHashes.push_back(hash);
    }

    deleteChunkFiles(m_storage, orphanHashes, summary.chunksDeleted, summary.bytesFreed,
                     summary.warnings);

    return Result<CleanupSummary>::success(std::move(summary));
}

}  // namespace bv
