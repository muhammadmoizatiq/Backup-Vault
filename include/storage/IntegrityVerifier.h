#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <QString>

#include "common/Result.h"
#include "database/DatabaseManager.h"
#include "storage/ChunkStorage.h"

namespace bv {

// Details of one damaged chunk or file are kept only up to this limit so a
// badly damaged vault cannot use unlimited memory. problemCount is always exact.
constexpr std::size_t kMaxReportedProblems = 1000;

enum class IntegrityProblemType {
    MissingChunk,  // the chunk file is not in the vault
    CorruptChunk,  // the chunk file cannot be read/decoded, or its SHA-256 differs from its name
    BadMetadata,   // database records disagree with each other or with the chunk file
    FileMismatch   // every chunk is fine, but the rebuilt file differs from its recorded size or hash
};

struct IntegrityProblem {
    IntegrityProblemType type = IntegrityProblemType::BadMetadata;
    QString path;       // relative path of the affected file inside the snapshot
    QString chunkHash;  // empty when the problem is about the whole file
    QString message;
};

struct VerifySummary {
    std::int64_t snapshotId = 0;
    std::uint64_t filesChecked = 0;
    std::uint64_t directoriesChecked = 0;
    std::uint64_t chunksRead = 0;      // a chunk used twice is read (and counted) twice
    std::uint64_t bytesVerified = 0;   // raw bytes of chunks that passed their hash check
    std::uint64_t problemCount = 0;    // every problem found
    std::vector<IntegrityProblem> problems;  // the first kMaxReportedProblems of them

    bool isIntact() const { return problemCount == 0; }
};

// Checks that a snapshot can still be restored, without restoring it and
// without changing anything in the vault.
//
// For every file in the snapshot it reads each chunk in order and checks:
//   1. the chunk's database record is consistent (size, path, ref_count);
//   2. the chunk file exists and ChunkStorage::load() accepts it, which
//      includes comparing the SHA-256 of the decoded bytes with the chunk's
//      file name;
//   3. the chunks joined together match the file's recorded size and SHA-256.
//
// Two different kinds of failure are reported on purpose:
//   - Result failure: the check could not be carried out (database closed,
//     unknown snapshot, vault locked, unreadable snapshot metadata).
//   - Result success with problems: the check ran to the end and found damage.
//     Look at VerifySummary::isIntact().
//
// Takes the same vault-wide lock as BackupEngine and RestoreEngine.
// Use it in the thread that owns `database` (see docs/Architecture.md section 10).
class IntegrityVerifier {
public:
    IntegrityVerifier(
        const QString &vaultRoot,
        DatabaseManager &database,
        ChunkStorage &storage
    );

    Result<VerifySummary> verifySnapshot(std::int64_t snapshotId);

private:
    // Reads one chunk and checks it. On failure returns false and describes
    // the problem in `problem` (the caller adds the file path).
    bool checkChunk(const QString &hash, Bytes &bytes, IntegrityProblem &problem) const;

    // Checks one file entry and adds anything wrong to `summary`.
    void checkFile(const FileEntryRecord &entry, VerifySummary &summary) const;

    QString m_vaultRoot;
    DatabaseManager &m_database;
    ChunkStorage &m_storage;
};

}  // namespace bv
