#pragma once

#include "BenchmarkDataset.h"

#include <cstdint>
#include <QString>

namespace bv::bench {

struct BenchmarkOptions {
    QString datasetPath;
    QString outputPath;
    DatasetPreset preset = DatasetPreset::Smoke;
    std::uint64_t seed = 0xBADC0FFEEULL;
    unsigned int repetitions = 5;
    QString defenderStatus = "not_collected";
};

// Runs backup, unchanged-data backup, restore and integrity benchmarks.
// Correctness checks are performed outside timed sections.
bool runBenchmark(
    const BenchmarkOptions &options,
    QString &errorMessage
);

}  // namespace bv::bench
