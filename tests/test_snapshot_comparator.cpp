#include "core/BackupEngine.h"
#include "core/ChunkIndex.h"
#include "core/SnapshotComparator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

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

class Fixture {
public:
    Fixture()
        : vault(temp.filePath("vault")),
          source(temp.filePath("source")),
          database(vault),
          storage(vault),
          index(database)
    {
        ok = temp.isValid() &&
             QDir().mkpath(source + "/old-dir");

        if (!ok)
            return;

        // Create the initial file that will later become a directory.
        ok = QDir(source).exists() &&
             writeFile(source + "/change.txt", "original") &&
             writeFile(source + "/keep.txt", "unchanged") &&
             writeFile(source + "/removed.txt", "will be deleted") &&
             writeFile(source + "/type-change", "initial file");

        if (!ok)
            return;

        ok = database.open().isOk();
        if (!ok)
            return;

        olderSnapshotId = createSnapshot("Older snapshot");
        ok = olderSnapshotId > 0;

        if (!ok)
            return;

        // Modify an existing file.
        ok = writeFile(source + "/change.txt", "modified content");

        // Delete an existing file.
        ok = ok && QFile::remove(source + "/removed.txt");

        // Add a new file.
        ok = ok && writeFile(source + "/new.txt", "new file");

        // Delete an old directory and add a new empty directory.
        ok = ok && QDir(source + "/old-dir").removeRecursively();
        ok = ok && QDir().mkpath(source + "/new-dir");

        // Change a file into a directory at the same path.
        ok = ok && QFile::remove(source + "/type-change");
        ok = ok && QDir().mkpath(source + "/type-change");

        if (!ok)
            return;

        newerSnapshotId = createSnapshot("Newer snapshot");
        ok = newerSnapshotId > 0;
    }

    std::int64_t createSnapshot(const QString &name)
    {
        BackupEngine backup(vault, database, storage, index);

        BackupRequest request;
        request.sourcePath = source;
        request.snapshotName = name;

        auto result = backup.createBackup(request);

        return result.isOk() ? result.value().snapshotId : 0;
    }

    QTemporaryDir temp;
    QString vault;
    QString source;

    DatabaseManager database;
    ChunkStorage storage;
    ChunkIndex index;

    std::int64_t olderSnapshotId = 0;
    std::int64_t newerSnapshotId = 0;

    bool ok = false;
};

bool hasChange(
    const SnapshotComparison &comparison,
    const QString &path,
    SnapshotChangeType expectedType
)
{
    for (const SnapshotChange &change : comparison.changes) {
        if (change.relativePath == path &&
            change.type == expectedType) {
            return true;
        }
    }

    return false;
}

void testSnapshotComparison()
{
    Fixture fixture;

    check(fixture.ok, "Create two snapshots with different contents");

    if (!fixture.ok)
        return;

    SnapshotComparator comparator(fixture.database);

    auto result = comparator.compare(
        fixture.olderSnapshotId,
        fixture.newerSnapshotId
    );

    check(result.isOk(), "Compare two complete snapshots");

    if (!result.isOk()) {
        std::cout << "Error: " << result.message().toStdString() << '\n';
        return;
    }

    const SnapshotComparison &comparison = result.value();

    check(
        comparison.olderSnapshot.id == fixture.olderSnapshotId &&
        comparison.newerSnapshot.id == fixture.newerSnapshotId,
        "Result contains both snapshot records"
    );

    check(
        hasChange(comparison, "new.txt", SnapshotChangeType::Added),
        "Detect an added file"
    );

    check(
        hasChange(comparison, "removed.txt", SnapshotChangeType::Deleted),
        "Detect a deleted file"
    );

    check(
        hasChange(comparison, "change.txt", SnapshotChangeType::Modified),
        "Detect modified file contents"
    );

    check(
        hasChange(comparison, "new-dir", SnapshotChangeType::Added),
        "Detect an added empty directory"
    );

    check(
        hasChange(comparison, "old-dir", SnapshotChangeType::Deleted),
        "Detect a deleted directory"
    );

    check(
        hasChange(comparison, "type-change", SnapshotChangeType::Modified),
        "Detect a file-to-directory type change"
    );

    check(
        hasChange(comparison, "keep.txt", SnapshotChangeType::Unchanged),
        "Detect an unchanged file"
    );

    check(
        comparison.addedCount == 2,
        "Count two added entries"
    );

    check(
        comparison.deletedCount == 2,
        "Count two deleted entries"
    );

    check(
        comparison.modifiedCount == 2,
        "Count two modified entries"
    );

    check(
        comparison.unchangedCount == 2,
        "Count unchanged entries"
    );

    const std::size_t total =
        comparison.addedCount +
        comparison.deletedCount +
        comparison.modifiedCount +
        comparison.unchangedCount;

    check(
        total == comparison.changes.size(),
        "Summary counts match the number of changes"
    );

    auto sameSnapshot = comparator.compare(
        fixture.olderSnapshotId,
        fixture.olderSnapshotId
    );

    check(
        !sameSnapshot.isOk(),
        "Reject comparison of a snapshot with itself"
    );

    auto invalidSnapshot = comparator.compare(
        0,
        fixture.newerSnapshotId
    );

    check(
        !invalidSnapshot.isOk(),
        "Reject an invalid snapshot ID"
    );

    auto missingSnapshot = comparator.compare(
        fixture.olderSnapshotId,
        999999999
    );

    check(
        !missingSnapshot.isOk(),
        "Reject a nonexistent snapshot"
    );
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    testSnapshotComparison();

    std::cout << "\nPassed: " << passed
              << " | Failed: " << failed << '\n';

    return failed == 0 ? 0 : 1;
}
