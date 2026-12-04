#include "core/BackupEngine.h"
#include "core/ChunkIndex.h"
#include "storage/BackupSizeCalculator.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cmath>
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

// Deterministic bytes that Huffman cannot shrink.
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

QString sha256Hex(const QByteArray &data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// An empty vault that can take backups.
class TestVault {
public:
    TestVault()
        : root(temp.filePath("vault")),
          database(root),
          storage(root),
          index(database)
    {
        ok = temp.isValid() && database.open().isOk();
    }

    std::int64_t backup(const QString &source, const QString &name)
    {
        BackupEngine engine(root, database, storage, index);
        BackupRequest request;
        request.sourcePath = source;
        request.snapshotName = name;
        auto result = engine.createBackup(request);
        return result.isOk() ? result.value().snapshotId : 0;
    }

    // Size of the chunk file on disk. The calculator reads the database, so
    // this is an independent way to get the expected "stored size".
    std::uint64_t chunkFileSize(const QByteArray &rawChunk) const
    {
        return static_cast<std::uint64_t>(
            QFileInfo(root + "/chunks/" + sha256Hex(rawChunk)).size());
    }

    std::uint64_t allChunkFilesSize() const
    {
        std::uint64_t total = 0;
        const QFileInfoList files =
            QDir(root + "/chunks").entryInfoList(QDir::Files | QDir::NoDotAndDotDot);
        for (const QFileInfo &file : files)
            total += static_cast<std::uint64_t>(file.size());
        return total;
    }

    QString path(const QString &name) const { return temp.filePath(name); }

    QTemporaryDir temp;
    QString root;
    DatabaseManager database;
    ChunkStorage storage;
    ChunkIndex index;
    bool ok = false;
};

// Two snapshots that share one chunk:
//
//   snapshot 1: shared.bin = S + only1, a.txt = "alpha", empty.txt, dir/ (empty)
//               files 3, directories 2 (".", "dir")
//               original = 131072 + 5 + 0
//               chunks   = S, only1, alpha
//   snapshot 2: shared.bin = S + only2, b.txt = "beta", twice.bin = T + T
//               files 3, directories 1 (".")
//               original = 131072 + 4 + 131072
//               chunks   = S, only2, beta, T   (T is used twice, counted once)
//   vault:      6 different chunks: S, only1, only2, T, alpha, beta
void testSnapshotAndVaultSizes()
{
    TestVault v;
    check(v.ok, "Create an empty vault");
    if (!v.ok)
        return;

    const QByteArray S = noise(static_cast<int>(kChunkSize), 1);
    const QByteArray only1 = noise(static_cast<int>(kChunkSize), 2);
    const QByteArray only2 = noise(static_cast<int>(kChunkSize), 3);
    const QByteArray T = noise(static_cast<int>(kChunkSize), 4);
    const QByteArray alpha = "alpha";
    const QByteArray beta = "beta";

    const QString src1 = v.path("src1");
    const QString src2 = v.path("src2");
    const bool made = QDir().mkpath(src1 + "/dir") && QDir().mkpath(src2) &&
                      writeFile(src1 + "/shared.bin", S + only1) &&
                      writeFile(src1 + "/a.txt", alpha) &&
                      writeFile(src1 + "/empty.txt", QByteArray()) &&
                      writeFile(src2 + "/shared.bin", S + only2) &&
                      writeFile(src2 + "/b.txt", beta) &&
                      writeFile(src2 + "/twice.bin", T + T);
    const std::int64_t snap1 = made ? v.backup(src1, "one") : 0;
    const std::int64_t snap2 = made ? v.backup(src2, "two") : 0;
    check(snap1 > 0 && snap2 > 0, "Create two snapshots that share a chunk");
    if (snap1 <= 0 || snap2 <= 0)
        return;

    BackupSizeCalculator calculator(v.database);

    const std::uint64_t original1 = 2 * kChunkSize + 5;
    const std::uint64_t stored1 =
        v.chunkFileSize(S) + v.chunkFileSize(only1) + v.chunkFileSize(alpha);

    auto first = calculator.calculateSnapshot(snap1);
    check(first.isOk(), "Calculate snapshot 1");
    if (first.isOk()) {
        const SizeInfo &s = first.value().size;
        check(first.value().snapshotId == snap1 && first.value().name == "one",
              "Snapshot 1 id and name are returned");
        check(s.fileCount == 3 && s.directoryCount == 2, "Snapshot 1 file and directory counts");
        check(s.originalSize == original1, "Snapshot 1 original size is the sum of file sizes");
        check(s.chunkCount == 3, "Snapshot 1 uses 3 different chunks");
        check(s.storedSize == stored1, "Snapshot 1 stored size matches the chunk files on disk");
    }

    const std::uint64_t original2 = 4 * kChunkSize + 4;
    const std::uint64_t stored2 = v.chunkFileSize(S) + v.chunkFileSize(only2) +
                                  v.chunkFileSize(beta) + v.chunkFileSize(T);

    auto second = calculator.calculateSnapshot(snap2);
    check(second.isOk(), "Calculate snapshot 2");
    if (second.isOk()) {
        const SizeInfo &s = second.value().size;
        check(s.fileCount == 3 && s.directoryCount == 1, "Snapshot 2 file and directory counts");
        check(s.originalSize == original2, "Snapshot 2 original size");
        check(s.chunkCount == 4, "A chunk used twice in one file is counted once");
        check(s.storedSize == stored2, "Snapshot 2 stored size matches the chunk files on disk");
    }

    auto vault = calculator.calculateVault();
    check(vault.isOk(), "Calculate the vault");
    if (vault.isOk()) {
        const VaultSize &total = vault.value();
        check(total.snapshotCount == 2, "Vault has 2 snapshots");
        check(total.size.fileCount == 6 && total.size.directoryCount == 3, "Vault file and directory counts");
        check(total.size.originalSize == original1 + original2,
              "Vault original size is the sum over all snapshots");
        check(total.size.chunkCount == 6, "Vault has 6 different chunks (the shared one is counted once)");
        check(total.size.storedSize == v.allChunkFilesSize(),
              "Vault stored size equals all chunk files on disk");
        check(total.size.storedSize == stored1 + stored2 - v.chunkFileSize(S),
              "Shared chunk is not counted twice in the vault");
    }

    auto all = calculator.calculateAllSnapshots();
    check(all.isOk() && all.value().size() == 2, "List sizes of all snapshots");
    if (all.isOk() && all.value().size() == 2) {
        check(all.value()[0].snapshotId == snap2 && all.value()[1].snapshotId == snap1,
              "Snapshots are listed newest first");
        check(all.value()[0].size.storedSize == stored2 && all.value()[1].size.storedSize == stored1,
              "Listed sizes match the single-snapshot results");
    }
}

// The same data backed up twice is stored once.
void testSameDataTwiceIsStoredOnce()
{
    TestVault v;
    check(v.ok, "Create a vault for the repeat-backup case");
    if (!v.ok)
        return;

    const QString src = v.path("src");
    const bool made = QDir().mkpath(src) &&
                      writeFile(src + "/data.bin", noise(static_cast<int>(kChunkSize) + 100, 9));
    const std::int64_t first = made ? v.backup(src, "first") : 0;
    const std::int64_t second = made ? v.backup(src, "second") : 0;
    check(first > 0 && second > 0, "Back up the same folder twice");
    if (first <= 0 || second <= 0)
        return;

    BackupSizeCalculator calculator(v.database);
    auto one = calculator.calculateSnapshot(first);
    auto vault = calculator.calculateVault();
    check(one.isOk() && vault.isOk(), "Calculate snapshot and vault");
    if (!one.isOk() || !vault.isOk())
        return;

    check(vault.value().size.originalSize == 2 * one.value().size.originalSize,
          "Original size doubles with the second snapshot");
    check(vault.value().size.storedSize == one.value().size.storedSize,
          "Stored size does not grow when the same data is backed up again");
}

// Data that Huffman shrinks gives stored < original.
void testCompressibleDataSavesSpace()
{
    TestVault v;
    check(v.ok, "Create a vault for the compression case");
    if (!v.ok)
        return;

    const QString src = v.path("src");
    const bool made = QDir().mkpath(src) &&
                      writeFile(src + "/zeros.bin", QByteArray(static_cast<int>(kChunkSize), '\0'));
    const std::int64_t snap = made ? v.backup(src, "zeros") : 0;
    check(snap > 0, "Back up a highly compressible file");
    if (snap <= 0)
        return;

    BackupSizeCalculator calculator(v.database);
    auto result = calculator.calculateSnapshot(snap);
    check(result.isOk(), "Calculate the snapshot");
    if (!result.isOk())
        return;

    const SizeInfo &s = result.value().size;
    check(s.originalSize == kChunkSize, "Original size is the file size");
    check(s.storedSize < s.originalSize, "Compressed chunk is smaller than the original");
    check(s.savedBytes() > 0 && s.savedPercent() > 0.0, "Saved bytes and percent are positive");
}

void testTinyFileCostsMoreThanItsSize()
{
    TestVault v;
    check(v.ok, "Create a vault for the tiny-file case");
    if (!v.ok)
        return;

    const QString src = v.path("src");
    const bool made = QDir().mkpath(src) && writeFile(src + "/one.txt", "x");
    const std::int64_t snap = made ? v.backup(src, "tiny") : 0;
    check(snap > 0, "Back up a 1-byte file");
    if (snap <= 0)
        return;

    BackupSizeCalculator calculator(v.database);
    auto result = calculator.calculateSnapshot(snap);
    check(result.isOk(), "Calculate the snapshot");
    if (!result.isOk())
        return;

    const SizeInfo &s = result.value().size;
    check(s.originalSize == 1 && s.storedSize > 1, "The chunk header makes a tiny file larger when stored");
    check(s.savedBytes() < 0 && s.savedPercent() < 0.0, "Saved bytes and percent are negative, not clamped");
}

void testEmptyVaultAndErrors()
{
    TestVault v;
    check(v.ok, "Create a vault for the empty/error cases");
    if (!v.ok)
        return;

    BackupSizeCalculator calculator(v.database);

    auto vault = calculator.calculateVault();
    check(vault.isOk() && vault.value().snapshotCount == 0 &&
              vault.value().size.originalSize == 0 && vault.value().size.storedSize == 0 &&
              vault.value().size.chunkCount == 0,
          "An empty vault is all zeros, not an error");

    auto all = calculator.calculateAllSnapshots();
    check(all.isOk() && all.value().empty(), "An empty vault has no snapshot sizes");

    check(!calculator.calculateSnapshot(9999).isOk(), "Unknown snapshot fails");
    check(!calculator.calculateSnapshot(0).isOk(), "Invalid snapshot id fails");

    v.database.close();
    check(!calculator.calculateVault().isOk(), "Closed database fails (vault)");
    check(!calculator.calculateAllSnapshots().isOk(), "Closed database fails (snapshot list)");
    check(!calculator.calculateSnapshot(1).isOk(), "Closed database fails (one snapshot)");
}

void testSavedHelpers()
{
    SizeInfo info;
    check(info.savedBytes() == 0 && std::fabs(info.savedPercent()) < 1e-9,
          "No data: nothing saved, no division by zero");

    info.originalSize = 1000;
    info.storedSize = 250;
    check(info.savedBytes() == 750, "savedBytes = original - stored");
    check(std::fabs(info.savedPercent() - 75.0) < 1e-9, "savedPercent is 75 when stored is a quarter");

    info.storedSize = 1100;
    check(info.savedBytes() == -100, "savedBytes is negative when stored is larger");
    check(info.savedPercent() < 0.0, "savedPercent is negative when stored is larger");
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testSnapshotAndVaultSizes();
    testSameDataTwiceIsStoredOnce();
    testCompressibleDataSavesSpace();
    testTinyFileCostsMoreThanItsSize();
    testEmptyVaultAndErrors();
    testSavedHelpers();

    std::cout << "\nPassed: " << passed << "  Failed: " << failed << '\n';
    return failed == 0 ? 0 : 1;
}
