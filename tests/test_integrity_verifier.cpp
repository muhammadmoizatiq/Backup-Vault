#include "core/BackupEngine.h"
#include "core/ChunkIndex.h"
#include "storage/IntegrityVerifier.h"

#include <QCoreApplication>
#include <QDateTime>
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

// Deterministic bytes that Huffman cannot shrink, so these chunks are stored raw.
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

// Runs one UPDATE/DELETE on the vault database through a separate connection
// to simulate a damaged database.
bool runSql(const QString &databasePath, const QString &statement, const QVariantList &values)
{
    const QString connectionName =
        QStringLiteral("verify_test_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    bool done = false;
    {
        QSqlDatabase sql = QSqlDatabase::addDatabase("QSQLITE", connectionName);
        sql.setDatabaseName(databasePath);
        if (sql.open()) {
            QSqlQuery query(sql);
            query.prepare(statement);
            for (const QVariant &value : values)
                query.addBindValue(value);
            done = query.exec() && query.numRowsAffected() >= 1;
            query.finish();
            sql.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);
    return done;
}

// A vault that holds one backed-up snapshot:
//   data.bin           3 raw chunks (64 KiB, 64 KiB, 5000 bytes)
//   repeated.bin       chunk A (raw), chunk B (Huffman), chunk A again
//   small.txt          one tiny chunk
//   empty.txt          no chunks
//   dir/empty-dir/     empty directory
// When bigRepeat is set, the snapshot is instead one file of many identical chunks.
class Fixture {
public:
    explicit Fixture(int bigRepeatChunks = 0)
        : vault(temp.filePath("vault")),
          database(vault),
          storage(vault),
          index(database)
    {
        const QString source = temp.filePath("source");
        ok = temp.isValid() && QDir().mkpath(source + "/dir/empty-dir");

        if (bigRepeatChunks > 0) {
            const QByteArray one(static_cast<int>(kChunkSize), 'Q');
            QFile big(source + "/big.bin");
            ok = ok && big.open(QIODevice::WriteOnly);
            for (int i = 0; ok && i < bigRepeatChunks; ++i)
                ok = big.write(one) == one.size();
            big.close();
        } else {
            chunkA = noise(static_cast<int>(kChunkSize), 7);
            chunkB = QByteArray(static_cast<int>(kChunkSize), 'Z');
            dataBin = noise(static_cast<int>(kChunkSize) * 2 + 5000, 99);
            ok = ok &&
                 writeFile(source + "/data.bin", dataBin) &&
                 writeFile(source + "/repeated.bin", chunkA + chunkB + chunkA) &&
                 writeFile(source + "/small.txt", QByteArray("hello")) &&
                 writeFile(source + "/empty.txt", QByteArray());
        }

        ok = ok && database.open().isOk();
        if (!ok)
            return;

        BackupEngine backup(vault, database, storage, index);
        BackupRequest request;
        request.sourcePath = source;
        request.snapshotName = "Verify test";
        auto result = backup.createBackup(request);
        ok = result.isOk();
        if (ok)
            snapshotId = result.value().snapshotId;
    }

    // Chunk hashes of one file, in order. Empty if anything goes wrong.
    std::vector<QString> chunksOf(const QString &relativePath)
    {
        auto entries = database.getSnapshotFiles(snapshotId);
        if (!entries.isOk())
            return {};
        for (const FileEntryRecord &entry : entries.value()) {
            if (entry.relativePath == relativePath) {
                auto hashes = database.getFileChunkHashes(entry.id);
                return hashes.isOk() ? hashes.value() : std::vector<QString>();
            }
        }
        return {};
    }

    std::int64_t fileIdOf(const QString &relativePath)
    {
        auto entries = database.getSnapshotFiles(snapshotId);
        if (entries.isOk()) {
            for (const FileEntryRecord &entry : entries.value()) {
                if (entry.relativePath == relativePath)
                    return entry.id;
            }
        }
        return 0;
    }

    QString chunkPath(const QString &hash) const { return vault + "/chunks/" + hash; }

    Result<VerifySummary> verify()
    {
        IntegrityVerifier verifier(vault, database, storage);
        return verifier.verifySnapshot(snapshotId);
    }

    QTemporaryDir temp;
    QString vault;
    DatabaseManager database;
    ChunkStorage storage;
    ChunkIndex index;
    std::int64_t snapshotId = 0;
    bool ok = false;

    QByteArray chunkA;
    QByteArray chunkB;
    QByteArray dataBin;
};

// True if the summary lists a problem of this type for this file
// (and for this chunk, when chunkHash is not empty).
bool hasProblem(const VerifySummary &summary, IntegrityProblemType type,
                const QString &path, const QString &chunkHash = QString())
{
    for (const IntegrityProblem &problem : summary.problems) {
        if (problem.type == type && problem.path == path &&
            (chunkHash.isEmpty() || problem.chunkHash == chunkHash)) {
            return true;
        }
    }
    return false;
}

void testIntactSnapshot()
{
    Fixture fx;
    check(fx.ok, "Create vault with one snapshot");
    if (!fx.ok)
        return;

    auto result = fx.verify();
    check(result.isOk(), "Verify an undamaged snapshot");
    if (!result.isOk()) {
        std::cout << "Error: " << result.message().toStdString() << '\n';
        return;
    }

    const VerifySummary &summary = result.value();
    check(summary.isIntact() && summary.problems.empty(), "Undamaged snapshot reports no problems");
    check(summary.snapshotId == fx.snapshotId, "Summary names the verified snapshot");
    check(summary.filesChecked == 4, "Count all four files (including the empty file)");
    check(summary.directoriesChecked == 3, "Count root, dir and the empty directory");
    check(summary.chunksRead == 7, "Count every chunk read, repeated chunk included");

    const std::uint64_t expectedBytes =
        static_cast<std::uint64_t>(fx.dataBin.size()) + kChunkSize * 3 + 5;
    check(summary.bytesVerified == expectedBytes, "Count exact verified bytes");

    // Verification must not leave the vault locked.
    check(!QFileInfo::exists(fx.vault + "/backupvault.lock"), "Release the vault lock afterwards");

    // The Huffman-compressed chunk is part of the intact run above.
    const auto repeated = fx.chunksOf("repeated.bin");
    check(repeated.size() == 3 && repeated[0] == repeated[2] && repeated[0] != repeated[1],
          "Fixture really contains a repeated chunk");
    check(readFile(fx.chunkPath(repeated[1])).size() < static_cast<int>(kChunkSize),
          "Fixture really contains a Huffman-compressed chunk");
}

void testCorruptChunkIsFound()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for corruption test"); return; }

    const auto hashes = fx.chunksOf("data.bin");
    check(hashes.size() == 3, "data.bin has three chunks");
    if (hashes.size() != 3)
        return;

    // Flip one payload byte of the middle chunk (offset 14 is the first payload byte).
    QByteArray bytes = readFile(fx.chunkPath(hashes[1]));
    bytes[14 + 100] = static_cast<char>(bytes[14 + 100] ^ 0x01);
    check(writeFile(fx.chunkPath(hashes[1]), bytes), "Damage one byte inside a chunk file");

    auto result = fx.verify();
    check(result.isOk(), "Verification still completes when a chunk is damaged");
    if (!result.isOk())
        return;

    const VerifySummary &summary = result.value();
    check(!summary.isIntact(), "Damaged chunk makes the snapshot not intact");
    check(summary.problemCount == 1, "Exactly one problem for one damaged chunk");
    check(hasProblem(summary, IntegrityProblemType::CorruptChunk, "data.bin", hashes[1]),
          "Report CorruptChunk with the file path and chunk hash");
    check(summary.chunksRead == 6, "Chunk reads exclude the damaged chunk");
}

void testCorruptHuffmanChunkIsFound()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for Huffman corruption test"); return; }

    const auto hashes = fx.chunksOf("repeated.bin");
    if (hashes.size() != 3) { check(false, "repeated.bin has three chunks"); return; }

    QByteArray bytes = readFile(fx.chunkPath(hashes[1]));
    bytes[bytes.size() - 1] = static_cast<char>(bytes[bytes.size() - 1] ^ 0xFF);
    check(writeFile(fx.chunkPath(hashes[1]), bytes), "Damage the end of a Huffman chunk file");

    auto result = fx.verify();
    check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::CorruptChunk,
                                       "repeated.bin", hashes[1]),
          "Report a damaged Huffman chunk as CorruptChunk");
}

void testTruncatedChunkIsFound()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for truncation test"); return; }

    const auto hashes = fx.chunksOf("data.bin");
    if (hashes.size() != 3) { check(false, "data.bin has three chunks"); return; }

    const QByteArray bytes = readFile(fx.chunkPath(hashes[2]));
    check(writeFile(fx.chunkPath(hashes[2]), bytes.left(bytes.size() - 10)),
          "Cut ten bytes off the end of a chunk file");

    auto result = fx.verify();
    check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::CorruptChunk,
                                       "data.bin", hashes[2]),
          "Report a truncated chunk file as CorruptChunk");
}

void testSwappedChunkFilesAreFound()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for swapped-chunk test"); return; }

    const auto hashes = fx.chunksOf("data.bin");
    if (hashes.size() != 3) { check(false, "data.bin has three chunks"); return; }

    // Put the (perfectly valid) contents of chunk 1 under the name of chunk 0.
    // The file is well formed, only its SHA-256 no longer matches its name.
    const QByteArray other = readFile(fx.chunkPath(hashes[1]));
    check(writeFile(fx.chunkPath(hashes[0]), other), "Store another chunk's data under this chunk's name");

    auto result = fx.verify();
    check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::CorruptChunk,
                                       "data.bin", hashes[0]),
          "Detect a well-formed chunk whose hash does not match its name");
}

void testMissingChunkIsFound()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for missing-chunk test"); return; }

    const auto repeated = fx.chunksOf("repeated.bin");
    if (repeated.size() != 3) { check(false, "repeated.bin has three chunks"); return; }

    // Chunk A is used twice in repeated.bin.
    check(QFile::remove(fx.chunkPath(repeated[0])), "Delete a chunk file");

    auto result = fx.verify();
    check(result.isOk(), "Verification completes when a chunk file is missing");
    if (!result.isOk())
        return;

    const VerifySummary &summary = result.value();
    check(hasProblem(summary, IntegrityProblemType::MissingChunk, "repeated.bin", repeated[0]),
          "Report MissingChunk with the file path and chunk hash");
    check(summary.problemCount == 2, "Report each use of the missing chunk");
    check(!hasProblem(summary, IntegrityProblemType::MissingChunk, "data.bin"),
          "Files that do not use the missing chunk are not blamed");
    check(!QFile::exists(fx.chunkPath(repeated[0])), "Verification does not recreate or repair chunks");
}

void testFileLevelDamageIsFound()
{
    // 1. Recorded file hash is wrong.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for file-hash test"); return; }
        const QString otherHash(64, QLatin1Char('a'));
        check(runSql(fx.database.databasePath(),
                     "UPDATE files SET content_hash = ? WHERE relative_path = ?",
                     {otherHash, "small.txt"}),
              "Change a recorded file hash");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::FileMismatch, "small.txt"),
              "Report FileMismatch when the file hash differs");
        check(result.isOk() && result.value().problemCount == 1,
              "Only the changed file is reported");
    }

    // 2. Recorded file size is wrong.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for file-size test"); return; }
        check(runSql(fx.database.databasePath(),
                     "UPDATE files SET file_size = file_size + 1 WHERE relative_path = ?",
                     {"data.bin"}),
              "Change a recorded file size");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::FileMismatch, "data.bin"),
              "Report FileMismatch when the file size differs");
    }

    // 3. Chunks are individually fine but linked in the wrong order.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for chunk-order test"); return; }
        const std::int64_t fileId = fx.fileIdOf("data.bin");
        const QString db = fx.database.databasePath();
        const bool swapped =
            runSql(db, "UPDATE file_chunks SET chunk_index = 10 WHERE file_id = ? AND chunk_index = 0", {qlonglong(fileId)}) &&
            runSql(db, "UPDATE file_chunks SET chunk_index = 0 WHERE file_id = ? AND chunk_index = 1", {qlonglong(fileId)}) &&
            runSql(db, "UPDATE file_chunks SET chunk_index = 1 WHERE file_id = ? AND chunk_index = 10", {qlonglong(fileId)});
        check(swapped, "Swap the order of two chunk links");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::FileMismatch, "data.bin") &&
                  result.value().problemCount == 1,
              "Detect wrong chunk order with the whole-file hash");
    }
}

void testMetadataDamageIsFound()
{
    // Reference count of a used chunk is zero.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for ref-count test"); return; }
        const auto hashes = fx.chunksOf("small.txt");
        if (hashes.size() != 1) { check(false, "small.txt has one chunk"); return; }
        check(runSql(fx.database.databasePath(), "UPDATE chunks SET ref_count = 0 WHERE hash = ?", {hashes[0]}),
              "Set a used chunk's reference count to zero");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::BadMetadata, "small.txt", hashes[0]),
              "Report BadMetadata for a zero reference count");
    }

    // Stored size in the database does not match the chunk file.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for stored-size test"); return; }
        const auto hashes = fx.chunksOf("small.txt");
        if (hashes.size() != 1) { check(false, "small.txt has one chunk"); return; }
        check(runSql(fx.database.databasePath(), "UPDATE chunks SET stored_size = stored_size + 1 WHERE hash = ?", {hashes[0]}),
              "Change a chunk's recorded stored size");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::BadMetadata, "small.txt", hashes[0]),
              "Report BadMetadata for a wrong stored size");
    }

    // Original size in the database does not match the decoded chunk.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for original-size test"); return; }
        const auto hashes = fx.chunksOf("small.txt");
        if (hashes.size() != 1) { check(false, "small.txt has one chunk"); return; }
        check(runSql(fx.database.databasePath(), "UPDATE chunks SET original_size = original_size + 1 WHERE hash = ?", {hashes[0]}),
              "Change a chunk's recorded original size");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::BadMetadata, "small.txt", hashes[0]),
              "Report BadMetadata for a wrong original size");
    }

    // A non-empty file whose chunk links are gone.
    {
        Fixture fx;
        if (!fx.ok) { check(false, "Create vault for lost-links test"); return; }
        const std::int64_t fileId = fx.fileIdOf("small.txt");
        check(runSql(fx.database.databasePath(), "DELETE FROM file_chunks WHERE file_id = ?", {qlonglong(fileId)}),
              "Delete all chunk links of a non-empty file");
        auto result = fx.verify();
        check(result.isOk() && hasProblem(result.value(), IntegrityProblemType::BadMetadata, "small.txt"),
              "Report BadMetadata when a non-empty file has no chunks");
    }
}

void testSeveralProblemsAreAllReported()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for multi-damage test"); return; }

    const auto data = fx.chunksOf("data.bin");
    const auto small = fx.chunksOf("small.txt");
    if (data.size() != 3 || small.size() != 1) { check(false, "Find chunks to damage"); return; }

    QFile::remove(fx.chunkPath(data[0]));
    QByteArray bytes = readFile(fx.chunkPath(small[0]));
    bytes[14] = static_cast<char>(bytes[14] ^ 0x01);
    writeFile(fx.chunkPath(small[0]), bytes);

    auto result = fx.verify();
    check(result.isOk() && result.value().problemCount == 2 &&
              hasProblem(result.value(), IntegrityProblemType::MissingChunk, "data.bin", data[0]) &&
              hasProblem(result.value(), IntegrityProblemType::CorruptChunk, "small.txt", small[0]),
          "Report damage in several files in one run");
}

void testProblemListIsLimited()
{
    // One file made of many copies of one chunk: a single missing chunk file
    // gives one problem per use.
    const int uses = static_cast<int>(kMaxReportedProblems) + 50;
    Fixture fx(uses);
    if (!fx.ok) { check(false, "Create vault with a highly repetitive file"); return; }

    const auto hashes = fx.chunksOf("big.bin");
    check(hashes.size() == static_cast<std::size_t>(uses), "Big file has one chunk reference per copy");
    if (hashes.empty())
        return;

    QFile::remove(fx.chunkPath(hashes[0]));

    auto result = fx.verify();
    check(result.isOk(), "Verify a vault with very many problems");
    if (!result.isOk())
        return;

    check(result.value().problemCount == static_cast<std::uint64_t>(uses), "Count every problem exactly");
    check(result.value().problems.size() == kMaxReportedProblems, "Keep details of only the first problems");
}

void testCannotRunCases()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for error-case tests"); return; }

    IntegrityVerifier verifier(fx.vault, fx.database, fx.storage);

    check(!verifier.verifySnapshot(0).isOk(), "Reject snapshot ID 0");
    check(!verifier.verifySnapshot(-5).isOk(), "Reject a negative snapshot ID");
    check(!verifier.verifySnapshot(fx.snapshotId + 1000).isOk(), "Fail for a snapshot that does not exist");

    DatabaseManager closedDatabase(fx.vault);
    IntegrityVerifier closedVerifier(fx.vault, closedDatabase, fx.storage);
    check(!closedVerifier.verifySnapshot(fx.snapshotId).isOk(), "Fail when the database is not open");

    IntegrityVerifier missingVault(fx.temp.filePath("no-such-vault"), fx.database, fx.storage);
    check(!missingVault.verifySnapshot(fx.snapshotId).isOk(), "Fail when the vault folder does not exist");

    // Another operation holds the vault lock.
    {
        QLockFile other(fx.vault + "/backupvault.lock");
        check(other.tryLock(0), "Take the vault lock as another operation");
        auto locked = verifier.verifySnapshot(fx.snapshotId);
        check(!locked.isOk() && locked.message().contains("locked"),
              "Refuse to verify while the vault is locked");
    }
    check(verifier.verifySnapshot(fx.snapshotId).isOk(), "Verify again once the lock is released");
}

void testVerificationDoesNotChangeTheVault()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for read-only test"); return; }

    const auto hashes = fx.chunksOf("data.bin");
    if (hashes.size() != 3) { check(false, "data.bin has three chunks"); return; }

    // Leave one chunk damaged so verification has something to be tempted to "fix".
    QByteArray damaged = readFile(fx.chunkPath(hashes[0]));
    damaged[14 + 5] = static_cast<char>(damaged[14 + 5] ^ 0x80);
    writeFile(fx.chunkPath(hashes[0]), damaged);

    const QStringList namesBefore = QDir(fx.vault + "/chunks").entryList(QDir::Files, QDir::Name);
    const QByteArray damagedBefore = readFile(fx.chunkPath(hashes[0]));
    const QByteArray goodBefore = readFile(fx.chunkPath(hashes[1]));

    auto result = fx.verify();

    check(result.isOk() && !result.value().isIntact(), "Verification finds the damaged chunk");
    check(QDir(fx.vault + "/chunks").entryList(QDir::Files, QDir::Name) == namesBefore,
          "Verification adds and removes no chunk files");
    check(readFile(fx.chunkPath(hashes[0])) == damagedBefore, "Verification does not rewrite a damaged chunk");
    check(readFile(fx.chunkPath(hashes[1])) == goodBefore, "Verification does not rewrite a good chunk");
    check(fx.database.getChunk(hashes[0]).isOk() && fx.database.getChunk(hashes[0]).value().refCount == 1,
          "Verification does not change database reference counts");
}

void testLockIsNotStolenByAge()
{
    Fixture fx;
    if (!fx.ok) { check(false, "Create vault for lock-age test"); return; }

    // A long-running backup/restore holds the lock. Age the lock file to two
    // minutes ago: a time-based expiry would let the verifier take it over;
    // the shared policy (stale time 0) must not.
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

    auto result = fx.verify();
    check(!result.isOk() && result.message().contains("locked"),
          "Verify refuses an old lock held by a live process");

    other.unlock();
    check(fx.verify().isOk(), "Verify works after the lock is released");
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testIntactSnapshot();
    testCorruptChunkIsFound();
    testCorruptHuffmanChunkIsFound();
    testTruncatedChunkIsFound();
    testSwappedChunkFilesAreFound();
    testMissingChunkIsFound();
    testFileLevelDamageIsFound();
    testMetadataDamageIsFound();
    testSeveralProblemsAreAllReported();
    testProblemListIsLimited();
    testCannotRunCases();
    testVerificationDoesNotChangeTheVault();
    testLockIsNotStolenByAge();

    std::cout << "\nPassed: " << passed << "  Failed: " << failed << '\n';
    return failed == 0 ? 0 : 1;
}
