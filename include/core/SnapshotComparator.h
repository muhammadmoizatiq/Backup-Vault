#pragma once

#include "common/Result.h"
#include "database/DatabaseManager.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace bv {

enum class SnapshotChangeType {
    Added,
    Deleted,
    Modified,
    Unchanged
};

struct SnapshotChange {
    SnapshotChangeType type = SnapshotChangeType::Unchanged;
    QString relativePath;

    std::optional<FileEntryRecord> oldEntry;
    std::optional<FileEntryRecord> newEntry;
};

struct SnapshotComparison {
    SnapshotRecord olderSnapshot;
    SnapshotRecord newerSnapshot;

    std::vector<SnapshotChange> changes;

    std::size_t addedCount = 0;
    std::size_t deletedCount = 0;
    std::size_t modifiedCount = 0;
    std::size_t unchangedCount = 0;
};

class SnapshotComparator {
public:
    explicit SnapshotComparator(DatabaseManager &database);

    Result<SnapshotComparison> compare(
        std::int64_t olderSnapshotId,
        std::int64_t newerSnapshotId
    ) const;

private:
    DatabaseManager &m_database;
};

}  // namespace bv
