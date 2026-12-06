#include "BenchmarkDataset.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace bv::bench {
namespace {

constexpr std::uint64_t kChunkSize = 65536;
constexpr std::uint64_t kStandardDataSize = 64ULL * 1024ULL * 1024ULL;
constexpr std::uint64_t kStandardSmallFileCount = 2000;

// SplitMix64: fixed algorithm and byte extraction order.
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed)
        : state_(seed) {}

    std::uint64_t next()
    {
        std::uint64_t value = (state_ += 0x9E3779B97F4A7C15ULL);
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
        return value ^ (value >> 31);
    }

    void fill(char *destination, std::size_t count)
    {
        std::size_t position = 0;

        while (position < count) {
            const std::uint64_t value = next();

            for (unsigned int byte = 0; byte < 8 && position < count; ++byte) {
                destination[position++] =
                    static_cast<char>((value >> (byte * 8)) & 0xFF);
            }
        }
    }

private:
    std::uint64_t state_;
};

enum class ContentType {
    Random,
    Compressible,
    Repeated
};

bool writeFile(
    const QString &rootPath,
    const QString &relativePath,
    std::uint64_t fileSize,
    ContentType contentType,
    std::uint64_t seed,
    DatasetManifest &manifest,
    QString &errorMessage)
{
    if (manifest.totalBytes >
        std::numeric_limits<std::uint64_t>::max() - fileSize) {
        errorMessage = "Dataset total byte count would overflow.";
        return false;
    }

    const QString absolutePath = QDir(rootPath).filePath(relativePath);
    const QFileInfo fileInfo(absolutePath);
    const QString parentPath = fileInfo.absolutePath();

    if (!QDir().mkpath(parentPath)) {
        errorMessage = "Could not create directory: " + parentPath;
        return false;
    }

    QFile file(absolutePath);

    if (!file.open(QIODevice::WriteOnly)) {
        errorMessage =
            "Could not create file: " + absolutePath +
            " (" + file.errorString() + ")";
        return false;
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    SplitMix64 random(seed);

    std::array<char, 256> repeatedPattern{};
    SplitMix64 repeatedRandom(seed ^ 0xA5A5A5A5A5A5A5A5ULL);
    repeatedRandom.fill(repeatedPattern.data(), repeatedPattern.size());

    std::array<char, 256> compressiblePattern{};

    std::uint64_t offset = 0;

    while (offset < fileSize) {
        const std::size_t amount = static_cast<std::size_t>(
            std::min<std::uint64_t>(kChunkSize, fileSize - offset));

        QByteArray buffer(static_cast<qsizetype>(amount), Qt::Uninitialized);
        char *data = buffer.data();

        if (contentType == ContentType::Random) {
            random.fill(data, amount);
        } else {
            const std::uint64_t blockIndex = offset / kChunkSize;

            if (contentType == ContentType::Compressible) {
                SplitMix64 blockRandom(
                    seed ^ (blockIndex * 0x9E3779B97F4A7C15ULL));

                blockRandom.fill(
                    compressiblePattern.data(),
                    compressiblePattern.size());
            }

            const auto &pattern =
                contentType == ContentType::Repeated
                    ? repeatedPattern
                    : compressiblePattern;

            for (std::size_t i = 0; i < amount; ++i) {
                data[i] = pattern[i % pattern.size()];
            }
        }

        qint64 written = 0;

        while (written < buffer.size()) {
            const qint64 result = file.write(
                buffer.constData() + written,
                buffer.size() - written);

            if (result <= 0) {
                errorMessage =
                    "Write failed for " + absolutePath +
                    " (" + file.errorString() + ")";
                file.close();
                return false;
            }

            written += result;
        }

        hash.addData(buffer);
        offset += amount;
    }

    if (!file.flush()) {
        errorMessage =
            "Could not flush file: " + absolutePath +
            " (" + file.errorString() + ")";
        file.close();
        return false;
    }

    file.close();

    if (file.error() != QFileDevice::NoError) {
        errorMessage = "File close failed: " + absolutePath;
        return false;
    }

    DatasetFile entry;
    entry.relativePath = relativePath;
    entry.size = fileSize;
    entry.sha256 = QString::fromLatin1(hash.result().toHex());

    manifest.totalBytes += fileSize;
    manifest.files.push_back(entry);

    return true;
}

bool writeManifest(
    const QString &rootPath,
    const DatasetManifest &manifest,
    QString &errorMessage)
{
    QJsonObject root;
    root["format_version"] = 1;
    root["generator"] = "SplitMix64-v1";
    root["preset"] = manifest.presetName;
    root["seed_hex"] =
        QString::number(manifest.seed, 16).rightJustified(16, '0');
    root["total_bytes"] = QString::number(manifest.totalBytes);

    QJsonArray files;

    for (const DatasetFile &entry : manifest.files) {
        QJsonObject file;
        file["path"] = entry.relativePath;
        file["size"] = QString::number(entry.size);
        file["sha256"] = entry.sha256;
        files.append(file);
    }

    root["files"] = files;

    const QByteArray json =
        QJsonDocument(root).toJson(QJsonDocument::Indented);

    QSaveFile output(QDir(rootPath).filePath("manifest.json"));

    if (!output.open(QIODevice::WriteOnly)) {
        errorMessage =
            "Could not create manifest: " + output.errorString();
        return false;
    }

    if (output.write(json) != json.size()) {
        errorMessage =
            "Could not write manifest: " + output.errorString();
        output.cancelWriting();
        return false;
    }

    if (!output.commit()) {
        errorMessage =
            "Could not finalize manifest: " + output.errorString();
        return false;
    }

    return true;
}

}  // namespace

bool generateDataset(
    const QString &rootPath,
    DatasetPreset preset,
    std::uint64_t seed,
    DatasetManifest &manifest,
    QString &errorMessage)
{
    manifest = DatasetManifest{};
    errorMessage.clear();

    if (rootPath.trimmed().isEmpty()) {
        errorMessage = "Dataset path cannot be empty.";
        return false;
    }

    const QFileInfo rootInfo(rootPath);

    if (rootInfo.exists() && !rootInfo.isDir()) {
        errorMessage = "Dataset path exists but is not a directory.";
        return false;
    }

    if (rootInfo.exists()) {
        const QDir existing(rootPath);
        const QStringList entries = existing.entryList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);

        if (!entries.isEmpty()) {
            errorMessage =
                "Dataset directory is not empty; refusing to overwrite it.";
            return false;
        }
    } else if (!QDir().mkpath(rootPath)) {
        errorMessage = "Could not create dataset directory.";
        return false;
    }

    const QString sourceRoot = QDir(rootPath).filePath("source");

    if (!QDir().mkpath(sourceRoot)) {
        errorMessage = "Could not create dataset source directory.";
        return false;
    }

    manifest.seed = seed;
    manifest.presetName =
        preset == DatasetPreset::Smoke ? "smoke" : "standard";

    const auto add = [&](const QString &path,
                         std::uint64_t size,
                         ContentType type,
                         std::uint64_t fileSeed) {
        return writeFile(
            sourceRoot, path, size, type, fileSeed,
            manifest, errorMessage);
    };

    if (preset == DatasetPreset::Smoke) {
        if (!add("empty.bin", 0, ContentType::Random, seed) ||
            !add("small.txt", 37, ContentType::Random, seed + 1) ||
            !add("boundary-65536.bin", 65536, ContentType::Random, seed + 2) ||
            !add("boundary-65537.bin", 65537, ContentType::Random, seed + 3) ||
            !add("repeated-a.bin", 65536, ContentType::Repeated, seed + 4) ||
            !add("repeated-b.bin", 65536, ContentType::Repeated, seed + 4) ||
            !add("compressible.bin", 131072, ContentType::Compressible, seed + 5) ||
            !add("nested/deeper/incompressible.bin",
                 98317, ContentType::Random, seed + 6)) {
            return false;
        }
    } else {
        if (!add("unique-data.bin",
                 kStandardDataSize, ContentType::Random, seed + 10) ||
            !add("compressible-data.bin",
                 kStandardDataSize, ContentType::Compressible, seed + 20) ||
            !add("repeated-a.bin",
                 kChunkSize * 4, ContentType::Repeated, seed + 30) ||
            !add("repeated-b.bin",
                 kChunkSize * 4, ContentType::Repeated, seed + 30)) {
            return false;
        }

        for (std::uint64_t i = 0; i < kStandardSmallFileCount; ++i) {
            const QString path =
                QString("small-files/file-%1.bin")
                    .arg(i, 4, 10, QChar('0'));

            const std::uint64_t size = 128 + (i % 897);

            if (!add(path, size, ContentType::Random, seed + 1000 + i)) {
                return false;
            }
        }
    }

    if (!writeManifest(rootPath, manifest, errorMessage)) {
        return false;
    }

    return true;
}

}  // namespace bv::bench
