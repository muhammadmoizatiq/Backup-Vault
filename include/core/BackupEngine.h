
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <QString>
#include <QThread>

#include "common/Result.h"
#include "core/ChunkIndex.h"
#include "core/FileScanner.h"
#include "database/DatabaseManager.h"
#include "storage/ChunkStorage.h"

namespace bv {

struct BackupRequest {
    QString sourcePath;
    QStringList sourcePaths;
    QString snapshotName;
};

struct BackupProgress {
    QString currentPath;
    std::uint64_t filesCompleted = 0;
    std::uint64_t totalFiles = 0;
    std::uint64_t bytesProcessed = 0;
    std::uint64_t totalBytes = 0;
};

using BackupProgressCallback = std::function<void(const BackupProgress &)>;

struct BackupSummary {
    std::int64_t snapshotId = 0;
    std::uint64_t filesBackedUp = 0;
    std::uint64_t directoriesBackedUp = 0;
    std::uint64_t chunksProcessed = 0;
    std::uint64_t originalBytes = 0;
    std::vector<QString> warnings;
};

class BackupEngine {
public:
    BackupEngine(
        const QString &vaultRoot,
        DatabaseManager &database,
        ChunkStorage &storage,
        ChunkIndex &index
    );

    Result<BackupSummary> createBackup(
        const BackupRequest &request,
        const BackupProgressCallback &progress = {}
    );

private:
    QString m_vaultRoot;
    QThread *m_ownerThread;
    DatabaseManager &m_database;
    ChunkStorage &m_storage;
    ChunkIndex &m_index;
    FileScanner m_scanner;
};

} // namespace bv
