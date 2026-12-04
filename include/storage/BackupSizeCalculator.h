#pragma once

#include <cstdint>
#include <vector>

#include <QSet>
#include <QString>

#include "common/Result.h"
#include "database/DatabaseManager.h"

namespace bv {

// Original size versus stored size of some backup data (BV-19).
//
//   originalSize = the sum of the sizes of the files as they were on disk
//                  (what the data would need without chunking, deduplication
//                  or compression).
//   storedSize   = the sum of `stored_size` of the DIFFERENT chunks those
//                  files use. A chunk used many times is counted once, and
//                  `stored_size` already includes the chunk file header.
struct SizeInfo {
    std::uint64_t fileCount = 0;
    std::uint64_t directoryCount = 0;  // includes the "." entry of the source root
    std::uint64_t chunkCount = 0;      // different chunks
    std::uint64_t originalSize = 0;
    std::uint64_t storedSize = 0;

    // originalSize - storedSize. Negative when the stored data is larger,
    // which can happen for very small files (each chunk file has a header).
    std::int64_t savedBytes() const
    {
        return static_cast<std::int64_t>(originalSize) -
               static_cast<std::int64_t>(storedSize);
    }

    // Share of the original size that was saved, e.g. 75.0 means "stored size
    // is a quarter of the original". 0.0 when there is no original data.
    double savedPercent() const
    {
        if (originalSize == 0)
            return 0.0;
        return (1.0 - static_cast<double>(storedSize) /
                          static_cast<double>(originalSize)) * 100.0;
    }
};

struct SnapshotSize {
    std::int64_t snapshotId = 0;
    QString name;
    SizeInfo size;
};

struct VaultSize {
    std::uint64_t snapshotCount = 0;  // complete snapshots only
    SizeInfo size;
};

// Calculates sizes from the database only. It never reads chunk files and
// never changes anything in the vault. Only COMPLETE snapshots are counted.
//
// Snapshot sizes and the vault size answer different questions:
//   - calculateSnapshot(): what this one snapshot needs on its own. A chunk
//     that another snapshot also uses is still counted here, so the stored
//     sizes of several snapshots do NOT add up to the vault's stored size.
//   - calculateVault(): what all complete snapshots together need. A chunk
//     shared by several snapshots is counted once, so this is the real
//     space used, and the original size is the sum over all snapshots.
//
// Use it in the thread that owns `database` (docs/Architecture.md section 10).
class BackupSizeCalculator {
public:
    explicit BackupSizeCalculator(DatabaseManager &database);

    // Fails if the snapshot does not exist or is not complete, or if its
    // metadata is damaged (unreadable file list, missing chunk record).
    Result<SnapshotSize> calculateSnapshot(std::int64_t snapshotId) const;

    // One entry per complete snapshot, newest first (same order as
    // DatabaseManager::getSnapshots()).
    Result<std::vector<SnapshotSize>> calculateAllSnapshots() const;

    // An empty vault is not an error: everything is 0.
    Result<VaultSize> calculateVault() const;

private:
    // Adds one snapshot's files and chunks to `info`. A chunk whose hash is
    // already in `seenChunks` is not counted again; new hashes are added to it.
    Status addSnapshot(
        std::int64_t snapshotId,
        SizeInfo &info,
        QSet<QString> &seenChunks
    ) const;

    DatabaseManager &m_database;
};

}  // namespace bv
