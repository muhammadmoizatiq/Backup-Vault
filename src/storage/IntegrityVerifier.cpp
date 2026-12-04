#include "storage/IntegrityVerifier.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>

namespace bv {

namespace {

void addProblem(
    VerifySummary &summary,
    IntegrityProblemType type,
    const QString &path,
    const QString &chunkHash,
    const QString &message)
{
    ++summary.problemCount;

    qWarning() << "Integrity verification problem:"
               << "| Path:" << path
               << "| Chunk:" << chunkHash
               << "| Details:" << message;

    if (summary.problems.size() >= kMaxReportedProblems)
        return;

    IntegrityProblem problem;
    problem.type = type;
    problem.path = path;
    problem.chunkHash = chunkHash;
    problem.message = message;
    summary.problems.push_back(problem);
}

void setProblem(
    IntegrityProblem &problem,
    IntegrityProblemType type,
    const QString &hash,
    const QString &message)
{
    problem.type = type;
    problem.chunkHash = hash;
    problem.message = message;
}

}  // namespace

IntegrityVerifier::IntegrityVerifier(
    const QString &vaultRoot,
    DatabaseManager &database,
    ChunkStorage &storage)
    : m_vaultRoot(QDir::cleanPath(vaultRoot)),
      m_database(database),
      m_storage(storage)
{
}

bool IntegrityVerifier::checkChunk(
    const QString &hash,
    Bytes &bytes,
    IntegrityProblem &problem) const
{
    // Every file_chunks row must point to a chunk row, so a missing row
    // means the database itself is inconsistent.
    const auto recordResult = m_database.getChunk(hash);

    if (!recordResult.isOk()) {
        setProblem(problem, IntegrityProblemType::BadMetadata, hash,
                   recordResult.message());
        return false;
    }

    const ChunkRecord &record = recordResult.value();

    if (record.hash != hash ||
        record.storagePath != QStringLiteral("chunks/") + hash ||
        record.originalSize == 0 ||
        record.originalSize > kChunkSize) {
        setProblem(problem, IntegrityProblemType::BadMetadata, hash,
                   QStringLiteral("The database record of this chunk is invalid."));
        return false;
    }

    // A chunk that files use but whose count is zero would be treated as
    // unused by snapshot deletion (BV-13) and its file deleted.
    if (record.refCount <= 0) {
        setProblem(problem, IntegrityProblemType::BadMetadata, hash,
                   QStringLiteral("The chunk is used by a file but its reference count is zero."));
        return false;
    }

    if (!m_storage.exists(hash)) {
        setProblem(problem, IntegrityProblemType::MissingChunk, hash,
                   QStringLiteral("The chunk file is missing."));
        return false;
    }

    // load() checks the header, decodes Huffman data and compares the
    // SHA-256 of the result with the file name. This is the chunk-hash check.
    const auto loaded = m_storage.load(hash);

    if (!loaded.isOk()) {
        setProblem(problem, IntegrityProblemType::CorruptChunk, hash,
                   loaded.message());
        return false;
    }

    if (loaded.value().size() != record.originalSize) {
        setProblem(problem, IntegrityProblemType::BadMetadata, hash,
                   QStringLiteral("The chunk size differs from its database record."));
        return false;
    }

    const QFileInfo chunkFile(QDir(m_vaultRoot).filePath(record.storagePath));

    if (chunkFile.size() < 0 ||
        static_cast<std::uint64_t>(chunkFile.size()) != record.storedSize) {
        setProblem(problem, IntegrityProblemType::BadMetadata, hash,
                   QStringLiteral("The chunk file size differs from its database record."));
        return false;
    }

    bytes = loaded.value();
    return true;
}

void IntegrityVerifier::checkFile(
    const FileEntryRecord &entry,
    VerifySummary &summary) const
{
    ++summary.filesChecked;

    const auto hashes = m_database.getFileChunkHashes(entry.id);

    if (!hashes.isOk()) {
        addProblem(summary, IntegrityProblemType::BadMetadata, entry.relativePath,
                   QString(), hashes.message());
        return;
    }

    // An empty file has no chunks; every other file has at least one.
    if ((entry.fileSize == 0) != hashes.value().empty()) {
        addProblem(summary, IntegrityProblemType::BadMetadata, entry.relativePath,
                   QString(), QStringLiteral("The chunk list does not match the file size."));
        return;
    }

    QCryptographicHash fileHasher(QCryptographicHash::Sha256);
    std::uint64_t totalBytes = 0;
    bool allChunksOk = true;

    for (const QString &hash : hashes.value()) {
        Bytes bytes;
        IntegrityProblem problem;

        if (!checkChunk(hash, bytes, problem)) {
            addProblem(summary, problem.type, entry.relativePath,
                       problem.chunkHash, problem.message);
            allChunksOk = false;
            continue;
        }

        fileHasher.addData(QByteArray::fromRawData(
            reinterpret_cast<const char *>(bytes.data()),
            static_cast<qsizetype>(bytes.size())));

        totalBytes += bytes.size();
        summary.bytesVerified += bytes.size();
        ++summary.chunksRead;
    }

    // With a bad chunk the file cannot be rebuilt, and the chunk problem
    // already explains why this file is affected.
    if (!allChunksOk)
        return;

    if (totalBytes != entry.fileSize) {
        addProblem(summary, IntegrityProblemType::FileMismatch, entry.relativePath,
                   QString(), QStringLiteral("The chunks add up to a different size than the file."));
        return;
    }

    const QString actualHash = QString::fromLatin1(fileHasher.result().toHex());

    if (actualHash != entry.contentHash) {
        addProblem(summary, IntegrityProblemType::FileMismatch, entry.relativePath,
                   QString(), QStringLiteral("The rebuilt file's SHA-256 differs from the recorded hash."));
    }
}

Result<VerifySummary> IntegrityVerifier::verifySnapshot(std::int64_t snapshotId)
{
    qInfo() << "Starting integrity verification. Snapshot ID:"
            << snapshotId;

    if (!m_database.isOpen()) {
        qWarning() << "Integrity verification failed: database is not open.";

        return Result<VerifySummary>::failure(
            "Database must be open before verifying a snapshot.");
    }

    if (snapshotId <= 0) {
        qWarning() << "Integrity verification failed: invalid snapshot ID:"
                   << snapshotId;

        return Result<VerifySummary>::failure(
            "Snapshot ID must be positive.");
    }

    const QFileInfo vaultInfo(m_vaultRoot);

    if (!vaultInfo.exists() || !vaultInfo.isDir()) {
        qWarning() << "Integrity verification failed: vault root is missing or invalid:"
                   << m_vaultRoot;

        return Result<VerifySummary>::failure(
            "Vault root is missing or is not a directory.");
    }

    // Same lock file as BackupEngine and RestoreEngine.
    QLockFile lock(
        QDir(vaultInfo.canonicalFilePath()).filePath("backupvault.lock")
    );

    // No time-based expiry: a long backup/restore must never lose the lock.
    lock.setStaleLockTime(0);

    if (!lock.tryLock(0)) {
        qWarning() << "Integrity verification could not acquire vault lock:"
                   << lock.error();

        return Result<VerifySummary>::failure(
            "The vault is locked by another operation.");
    }

    const auto snapshot = m_database.getSnapshot(snapshotId);

    if (!snapshot.isOk()) {
        qWarning() << "Cannot retrieve snapshot for integrity verification:"
                   << snapshot.message();

        return Result<VerifySummary>::failure(snapshot.message());
    }

    const auto entries = m_database.getSnapshotFiles(snapshotId);

    if (!entries.isOk()) {
        qWarning() << "Cannot retrieve snapshot files for integrity verification:"
                   << entries.message();

        return Result<VerifySummary>::failure(entries.message());
    }

    VerifySummary summary;
    summary.snapshotId = snapshotId;

    for (const FileEntryRecord &entry : entries.value()) {
        if (entry.entryType == QStringLiteral("directory"))
            ++summary.directoriesChecked;
        else
            checkFile(entry, summary);
    }

    qInfo() << "Integrity verification completed."
            << "| Snapshot ID:" << summary.snapshotId
            << "| Files checked:" << summary.filesChecked
            << "| Directories checked:" << summary.directoriesChecked
            << "| Chunks read:" << summary.chunksRead
            << "| Problems:" << summary.problemCount;

    return Result<VerifySummary>::success(std::move(summary));
}

 // namespace bv
}