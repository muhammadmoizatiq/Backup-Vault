#include "BenchmarkDataset.h"
#include "BenchmarkRunner.h"

#include <cstdint>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName("BackupVault Benchmark");
    QCoreApplication::setApplicationVersion("1.0");

    QCommandLineParser parser;
    parser.setApplicationDescription(
        "Standalone BackupVault backup, restore and integrity benchmark.");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption presetOption(
        "preset",
        "Dataset preset: smoke or standard.",
        "preset",
        "smoke");

    QCommandLineOption datasetOption(
        "dataset",
        "Dataset directory to generate or use.",
        "path");

    QCommandLineOption outputOption(
        "output",
        "New benchmark output directory (must not already exist).",
        "path");

    QCommandLineOption seedOption(
        "seed",
        "Deterministic dataset seed (decimal or 0x-prefixed hexadecimal).",
        "seed",
        "50159747054");

    QCommandLineOption repetitionsOption(
        "repetitions",
        "Number of repetitions per operation (minimum 5).",
        "count",
        "5");

    QCommandLineOption defenderOption(
        "defender",
        "Manually recorded Defender real-time protection state: on, off or unknown.",
        "state",
        "not_collected");

    parser.addOption(presetOption);
    parser.addOption(datasetOption);
    parser.addOption(outputOption);
    parser.addOption(seedOption);
    parser.addOption(repetitionsOption);
    parser.addOption(defenderOption);

    parser.process(application);

    QTextStream out(stdout);
    QTextStream err(stderr);

    const QString presetName = parser.value(presetOption).trimmed().toLower();
    bv::bench::DatasetPreset preset;

    if (presetName == "smoke") {
        preset = bv::bench::DatasetPreset::Smoke;
    } else if (presetName == "standard") {
        preset = bv::bench::DatasetPreset::Standard;
    } else {
        err << "Invalid preset. Use 'smoke' or 'standard'.\n";
        return 2;
    }

    const QString datasetPath = parser.value(datasetOption).trimmed();
    const QString outputPath = parser.value(outputOption).trimmed();

    if (datasetPath.isEmpty() || outputPath.isEmpty()) {
        err << "Both --dataset and --output are required.\n\n";
        parser.showHelp(2);
    }

    bool seedOk = false;
    const std::uint64_t seed =
        parser.value(seedOption).toULongLong(&seedOk, 0);

    if (!seedOk) {
        err << "Invalid seed. Use a decimal number or 0x-prefixed hexadecimal.\n";
        return 2;
    }

    bool repetitionsOk = false;
    const uint repetitions =
        parser.value(repetitionsOption).toUInt(&repetitionsOk);

    if (!repetitionsOk || repetitions < 5) {
        err << "Repetitions must be an integer of at least 5.\n";
        return 2;
    }

    const bool defenderWasProvided = parser.isSet(defenderOption);
    const QString defenderStatus =
        parser.value(defenderOption).trimmed().toLower();

    if ((defenderWasProvided &&
         defenderStatus != "on" &&
         defenderStatus != "off" &&
         defenderStatus != "unknown") ||
        (!defenderWasProvided && defenderStatus != "not_collected")) {
        err << "Invalid --defender value. Use on, off or unknown.\n";
        return 2;
    }

    const QFileInfo outputInfo(outputPath);
    const QString outputParent = outputInfo.absolutePath();

    if (QFileInfo::exists(outputPath) ||
        QFileInfo(outputPath).isSymLink()) {
        err << "Output directory already exists; refusing to overwrite: "
            << outputPath << '\n';
        return 2;
    }

    if (!QDir().mkpath(outputParent)) {
        err << "Could not create output parent directory: "
            << outputParent << '\n';
        return 1;
    }

    bv::bench::DatasetManifest manifest;
    QString errorMessage;

    out << "Generating " << presetName << " dataset...\n";

    if (!bv::bench::generateDataset(
            datasetPath, preset, seed, manifest, errorMessage)) {
        err << "Dataset generation failed: " << errorMessage << '\n';
        return 1;
    }

    bv::bench::BenchmarkOptions options;
    options.datasetPath = datasetPath;
    options.outputPath = outputPath;
    options.preset = preset;
    options.seed = seed;
    options.repetitions = repetitions;
    options.defenderStatus = defenderStatus;

    out << "Dataset files: " << manifest.files.size() << '\n';
    out << "Dataset bytes: " << manifest.totalBytes << '\n';
    out << "Running benchmark with " << repetitions << " repetitions...\n";

    if (!bv::bench::runBenchmark(options, errorMessage)) {
        err << "Benchmark failed: " << errorMessage << '\n';
        err << "Inspect the output directory for per-run results, if created.\n";
        return 1;
    }

    out << "Benchmark completed successfully.\n";
    out << "Output directory: " << outputPath << '\n';
    return 0;
}
