#include "storage/BackupSizeCalculator.h"

#include <limits>
#include <utility>

namespace bv {

namespace {

// Totals are kept at or below the largest signed 64-bit value so that
// SizeInfo::savedBytes() can never overflow.
constexpr std::uint64_t kMaxTotal =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

// Adds `value` to `total`. Returns false (and changes nothing) if the result
// would be too large.
bool addToTotal(std::uint64_t &total, std::uint64_t value)
{
    if (value > kMaxTotal || total > kMaxTotal - value)
        return false;

    total += value;
    return true;
}

}  // namespace

BackupSizeCalculator::BackupSizeCalculator(DatabaseManager &database)
    : m_database(database)
{
}

Status BackupSizeCalculator::addSnapshot(
    std::int64_t snapshotId,
    SizeInfo &info,
    QSet<QString> &seenChunks
) const
{
    // Also rejects unknown and incomplete snapshots, and checks the metadata.
    auto entries = m_database.getSnapshotFiles(snapshotId);
    if (!entries.isOk())
        return Status::failure(entries.message());

    for (const FileEntryRecord &entry : entries.value()) {
        if (entry.entryType == QStringLiteral("directory")) {
            ++info.directoryCount;
            continue;
        }

        ++info.fileCount;
        if (!addToTotal(info.originalSize, entry.fileSize))
            return Status::failure("Original size is too large to calculate.");

        auto hashes = m_database.getFileChunkHashes(entry.id);
        if (!hashes.isOk()) {
            return Status::failure(
                "Cannot read the chunks of '" + entry.relativePath + "': " +
                hashes.message()
            );
        }

        for (const QString &hash : hashes.value()) {
            if (seenChunks.contains(hash))
                continue;

            auto chunk = m_database.getChunk(hash);
            if (!chunk.isOk()) {
                return Status::failure(
                    "Cannot read a chunk of '" + entry.relativePath + "': " +
                    chunk.message()
                );
            }

            if (!addToTotal(info.storedSize, chunk.value().storedSize))
                return Status::failure("Stored size is too large to calculate.");

            seenChunks.insert(hash);
            ++info.chunkCount;
        }
    }

    return Status::success();
}

Result<SnapshotSize> BackupSizeCalculator::calculateSnapshot(
    std::int64_t snapshotId
) const
{
    auto snapshot = m_database.getSnapshot(snapshotId);
    if (!snapshot.isOk())
        return Result<SnapshotSize>::failure(snapshot.message());

    SnapshotSize result;
    result.snapshotId = snapshot.value().id;
    result.name = snapshot.value().name;

    // A fresh set: this snapshot is measured on its own.
    QSet<QString> seenChunks;
    Status added = addSnapshot(snapshotId, result.size, seenChunks);
    if (!added.isOk())
        return Result<SnapshotSize>::failure(added.message());

    return Result<SnapshotSize>::success(std::move(result));
}

Result<std::vector<SnapshotSize>> BackupSizeCalculator::calculateAllSnapshots() const
{
    auto snapshots = m_database.getSnapshots();
    if (!snapshots.isOk()) {
        return Result<std::vector<SnapshotSize>>::failure(snapshots.message());
    }

    std::vector<SnapshotSize> results;

    for (const SnapshotRecord &snapshot : snapshots.value()) {
        SnapshotSize item;
        item.snapshotId = snapshot.id;
        item.name = snapshot.name;

        QSet<QString> seenChunks;  // fresh for every snapshot
        Status added = addSnapshot(snapshot.id, item.size, seenChunks);
        if (!added.isOk()) {
            return Result<std::vector<SnapshotSize>>::failure(
                "Snapshot " + QString::number(snapshot.id) + ": " + added.message()
            );
        }

        results.push_back(std::move(item));
    }

    return Result<std::vector<SnapshotSize>>::success(std::move(results));
}

Result<VaultSize> BackupSizeCalculator::calculateVault() const
{
    auto snapshots = m_database.getSnapshots();
    if (!snapshots.isOk())
        return Result<VaultSize>::failure(snapshots.message());

    VaultSize result;

    // One set for the whole vault: a chunk shared by several snapshots is
    // counted once.
    QSet<QString> seenChunks;

    for (const SnapshotRecord &snapshot : snapshots.value()) {
        Status added = addSnapshot(snapshot.id, result.size, seenChunks);
        if (!added.isOk()) {
            return Result<VaultSize>::failure(
                "Snapshot " + QString::number(snapshot.id) + ": " + added.message()
            );
        }

        ++result.snapshotCount;
    }

    return Result<VaultSize>::success(std::move(result));
}

}  // namespace bv
