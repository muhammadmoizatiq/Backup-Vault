#pragma once

#include <cstdint>
#include <vector>

#include <QString>

#include "common/Result.h"
#include "database/DatabaseManager.h"
#include "storage/ChunkStorage.h"

namespace bv {

struct DeleteSummary {
    std::int64_t snapshotId = 0;
    std::uint64_t entriesRemoved = 0;  // files and directories of the snapshot
    std::uint64_t chunksDeleted = 0;   // chunk files removed from the vault
    std::uint64_t bytesFreed = 0;      // size on disk of those chunk files
    std::vector<QString> warnings;     // chunk files that could not be deleted
};

struct CleanupSummary {
    std::uint64_t chunksDeleted = 0;
    std::uint64_t bytesFreed = 0;
    std::vector<QString> warnings;
};

// Deletes snapshots and reclaims the chunks nothing uses any more.
//
// Safety rules (docs/Architecture.md section 9, docs/CodingStandards.md):
//   - Everything runs under the vault-wide lock, like backup and restore.
//   - The database changes of one deletion (snapshot rows, chunk links,
//     reference counts, unused chunk rows) are ONE transaction. If anything
//     fails, nothing has changed.
//   - A chunk file is deleted only AFTER that transaction has committed, and
//     only for a chunk the database no longer lists. A chunk that any
//     snapshot still uses is never touched.
//   - If a chunk file cannot be deleted, the snapshot is still deleted and
//     the problem is returned as a warning. The leftover file has no database
//     row (an "orphan", see docs/BackupRecovery.md) and the next
//     cleanUpUnusedChunks() removes it. A crash at that point leaves the
//     same harmless orphans.
//
// Use it in the thread that owns `database` (docs/Architecture.md section 10).
class SnapshotDeleter {
public:
    SnapshotDeleter(
        const QString &vaultRoot,
        DatabaseManager &database,
        ChunkStorage &storage
    );

    // Deletes one snapshot of any status and every chunk that only it used.
    // Chunks shared with other snapshots are kept. Fails, and changes
    // nothing, if the snapshot does not exist, the vault is locked, or the
    // database step fails. Success with warnings means the snapshot is gone
    // but some chunk files remain as orphans.
    Result<DeleteSummary> deleteSnapshot(std::int64_t snapshotId);

    // Safe to repeat at any time. Removes
    //   1. chunk rows that nothing uses, and their files;
    //   2. chunk files that have no database row (left by a crash, a failed
    //      backup, or a file that could not be deleted earlier).
    // Files in chunks/ that are not named like a chunk hash are left alone.
    // A chunk with a database row that is still linked to a file is never
    // deleted, whatever its reference counter says.
    Result<CleanupSummary> cleanUpUnusedChunks();

private:
    // Checks the vault folder and returns the path of its lock file.
    Result<QString> lockFilePath() const;

    QString m_vaultRoot;
    DatabaseManager &m_database;
    ChunkStorage &m_storage;
};

}  // namespace bv
