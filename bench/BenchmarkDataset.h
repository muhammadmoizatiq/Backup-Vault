#pragma once

#include <cstdint>

#include <QString>
#include <QVector>

namespace bv::bench {

enum class DatasetPreset {
    Smoke,
    Standard
};

struct DatasetFile {
    QString relativePath;
    std::uint64_t size = 0;
    QString sha256;
};

struct DatasetManifest {
    QString presetName;
    std::uint64_t seed = 0;
    std::uint64_t totalBytes = 0;
    QVector<DatasetFile> files;
};

// Generates payload files in rootPath/source and a manifest in rootPath.
// The directory must not already contain benchmark data.
// Returns false and sets errorMessage if generation fails.
bool generateDataset(
    const QString &rootPath,
    DatasetPreset preset,
    std::uint64_t seed,
    DatasetManifest &manifest,
    QString &errorMessage
);

}  // namespace bv::bench
