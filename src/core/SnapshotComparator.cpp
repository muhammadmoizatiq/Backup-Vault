#include "core/SnapshotComparator.h"

#include <QByteArray>

#include <utility>

namespace bv {

SnapshotComparator::SnapshotComparator(DatabaseManager &database)
    : m_database(database)
{
}

Result<SnapshotComparison> SnapshotComparator::compare(
    std::int64_t olderSnapshotId,
    std::int64_t newerSnapshotId
) const
{
    if (olderSnapshotId <= 0 || newerSnapshotId <= 0) {
        return Result<SnapshotComparison>::failure(
            "Invalid snapshot ID."
        );
    }

    if (olderSnapshotId == newerSnapshotId) {
        return Result<SnapshotComparison>::failure(
            "Cannot compare a snapshot with itself."
        );
    }

    auto olderResult = m_database.getSnapshot(olderSnapshotId);
    if (!olderResult.isOk()) {
        return Result<SnapshotComparison>::failure(
            "Cannot retrieve older snapshot: " + olderResult.message()
        );
    }

    auto newerResult = m_database.getSnapshot(newerSnapshotId);
    if (!newerResult.isOk()) {
        return Result<SnapshotComparison>::failure(
            "Cannot retrieve newer snapshot: " + newerResult.message()
        );
    }

    auto olderFilesResult = m_database.getSnapshotFiles(olderSnapshotId);
    if (!olderFilesResult.isOk()) {
        return Result<SnapshotComparison>::failure(
            "Cannot retrieve older snapshot entries: " +
            olderFilesResult.message()
        );
    }

    auto newerFilesResult = m_database.getSnapshotFiles(newerSnapshotId);
    if (!newerFilesResult.isOk()) {
        return Result<SnapshotComparison>::failure(
            "Cannot retrieve newer snapshot entries: " +
            newerFilesResult.message()
        );
    }

    const auto &olderFiles = olderFilesResult.value();
    const auto &newerFiles = newerFilesResult.value();

    SnapshotComparison comparison;
    comparison.olderSnapshot = olderResult.value();
    comparison.newerSnapshot = newerResult.value();

    std::size_t oldIndex = 0;
    std::size_t newIndex = 0;

    while (oldIndex < olderFiles.size() ||
           newIndex < newerFiles.size()) {

        if (oldIndex >= olderFiles.size()) {
            const FileEntryRecord &entry = newerFiles[newIndex];

            SnapshotChange change;
            change.type = SnapshotChangeType::Added;
            change.relativePath = entry.relativePath;
            change.newEntry = entry;

            comparison.changes.push_back(std::move(change));
            ++comparison.addedCount;
            ++newIndex;
            continue;
        }

        if (newIndex >= newerFiles.size()) {
            const FileEntryRecord &entry = olderFiles[oldIndex];

            SnapshotChange change;
            change.type = SnapshotChangeType::Deleted;
            change.relativePath = entry.relativePath;
            change.oldEntry = entry;

            comparison.changes.push_back(std::move(change));
            ++comparison.deletedCount;
            ++oldIndex;
            continue;
        }

        const FileEntryRecord &oldEntry = olderFiles[oldIndex];
        const FileEntryRecord &newEntry = newerFiles[newIndex];

        // SQLite BINARY ordering is based on UTF-8 bytes.
        // Use the same ordering for this merge comparison.
        const QByteArray oldPath = oldEntry.relativePath.toUtf8();
        const QByteArray newPath = newEntry.relativePath.toUtf8();

        if (oldPath < newPath) {
            SnapshotChange change;
            change.type = SnapshotChangeType::Deleted;
            change.relativePath = oldEntry.relativePath;
            change.oldEntry = oldEntry;

            comparison.changes.push_back(std::move(change));
            ++comparison.deletedCount;
            ++oldIndex;
            continue;
        }

        if (newPath < oldPath) {
            SnapshotChange change;
            change.type = SnapshotChangeType::Added;
            change.relativePath = newEntry.relativePath;
            change.newEntry = newEntry;

            comparison.changes.push_back(std::move(change));
            ++comparison.addedCount;
            ++newIndex;
            continue;
        }

        SnapshotChange change;
        change.relativePath = oldEntry.relativePath;
        change.oldEntry = oldEntry;
        change.newEntry = newEntry;

        const bool typeChanged =
            oldEntry.entryType != newEntry.entryType;

        const bool fileChanged =
            oldEntry.entryType == QStringLiteral("file") &&
            newEntry.entryType == QStringLiteral("file") &&
            (oldEntry.fileSize != newEntry.fileSize ||
             oldEntry.contentHash != newEntry.contentHash);

        if (typeChanged || fileChanged) {
            change.type = SnapshotChangeType::Modified;
            ++comparison.modifiedCount;
        } else {
            change.type = SnapshotChangeType::Unchanged;
            ++comparison.unchangedCount;
        }

        comparison.changes.push_back(std::move(change));

        ++oldIndex;
        ++newIndex;
    }

    return Result<SnapshotComparison>::success(
        std::move(comparison)
    );
}

}  // namespace bv
