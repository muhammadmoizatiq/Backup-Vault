
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>

#include <iostream>

#include "config/VaultSettings.h"

using namespace bv;

static int failures = 0;

static void check(bool condition, const char *message)
{
    if (!condition) {
        std::cout << "FAIL: " << message << std::endl;
        ++failures;
    }
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    app.setOrganizationName("BackupVaultTests");
    app.setApplicationName("VaultSettingsTest");

    // Use a temporary settings location for testing.
    QTemporaryDir settingsDir;

    if (!settingsDir.isValid()) {
        std::cout << "Cannot create temporary directory." << std::endl;
        return 1;
    }

    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(
        QSettings::IniFormat,
        QSettings::UserScope,
        settingsDir.path()
    );

    VaultSettings settings;

    // Test 1: Default vault location.
    check(
        !settings.vaultRoot().isEmpty(),
        "Default vault location should not be empty."
    );

    // Test 2: Save a custom vault location.
    QString testPath = QDir(settingsDir.path())
                           .filePath("MyTestVault");

    check(
        settings.setVaultRoot(testPath),
        "Should save the custom vault location."
    );

    // Test 3: Retrieve the saved location using a new object.
    VaultSettings anotherSettings;

    check(
        anotherSettings.vaultRoot() == QDir::cleanPath(testPath),
        "Should retrieve the previously saved location."
    );

    // Test 4: Reject an empty location.
    check(
        !settings.setVaultRoot("   "),
        "Should reject an empty location."
    );

    // Test 5: A rejected path must not change the saved location.
    const QString savedBefore = settings.vaultRoot();
    check(
        !settings.setVaultRoot("relative/path"),
        "Should reject a relative path."
    );
    check(
        !settings.lastError().isEmpty(),
        "Should explain why the path was rejected."
    );
    check(
        settings.vaultRoot() == savedBefore,
        "A rejected path should not change the saved location."
    );

    // Test 6: Reject a path that is a file, not a folder.
    const QString filePath = QDir(settingsDir.path()).filePath("not_a_folder.txt");
    {
        QFile file(filePath);
        check(file.open(QIODevice::WriteOnly), "Should create a test file.");
    }
    check(
        !settings.validateDestination(filePath).ok,
        "Should reject a destination that is a file."
    );

    // Test 7: Reject the root of a drive.
    check(
        !settings.validateDestination(QDir::rootPath()).ok,
        "Should reject the root of a drive."
    );

    // Test 8: A new folder inside a writable folder is accepted (not created).
    const QString futurePath = QDir(settingsDir.path())
                                   .filePath("parent_does_not_exist_yet/NewVault");
    check(
        settings.validateDestination(futurePath).ok,
        "Should accept a folder that can be created."
    );
    check(
        !QFileInfo::exists(futurePath),
        "Validation should not create the folder."
    );

    // Test 9: Reject a destination nested inside the current vault.
    const QString nestedPath = QDir(settings.vaultRoot()).filePath("inner");
    check(
        !settings.validateDestination(nestedPath).ok,
        "Should reject a destination inside the current vault."
    );

    // Test 10: Reject a destination that contains the current vault.
    check(
        !settings.validateDestination(settingsDir.path()).ok,
        "Should reject a destination that contains the current vault."
    );

    // Test 11: Re-selecting the current vault is accepted.
    check(
        settings.validateDestination(settings.vaultRoot()).ok,
        "Should accept the current vault location."
    );

#ifndef Q_OS_WIN
    // Test 12: Reject a symbolic link.
    const QString realDir = QDir(settingsDir.path()).filePath("RealFolder");
    QDir().mkpath(realDir);
    const QString linkPath = QDir(settingsDir.path()).filePath("LinkedFolder");
    if (QFile::link(realDir, linkPath)) {
        check(
            !settings.validateDestination(linkPath).ok,
            "Should reject a symbolic link."
        );
    }
#endif

    // Test 13: Detect an existing vault and empty/missing folders.
    const QString existingVault = QDir(settingsDir.path()).filePath("ExistingVault");
    check(
        VaultSettings::isEmptyOrMissing(existingVault),
        "A missing folder counts as empty."
    );
    check(
        !VaultSettings::containsVault(existingVault),
        "A missing folder is not a vault."
    );
    QDir().mkpath(QDir(existingVault).filePath("storage/backups"));
    {
        QFile db(QDir(existingVault).filePath("storage/backups/vault.db"));
        check(db.open(QIODevice::WriteOnly), "Should create a fake vault.db.");
    }
    check(
        VaultSettings::containsVault(existingVault),
        "Should detect an existing vault."
    );
    check(
        !VaultSettings::isEmptyOrMissing(existingVault),
        "A vault folder is not empty."
    );

    // Test 14: Free space can be read for a path that does not exist yet.
    check(
        VaultSettings::freeSpaceBytes(futurePath) >= 0,
        "Should report free space for the nearest existing folder."
    );

    // Test 15: Reset to the default location.
    check(settings.isCustomRoot(), "A custom location should be reported.");
    check(settings.resetToDefault(), "Should reset to the default location.");
    check(
        !settings.isCustomRoot(),
        "No custom location should remain after reset."
    );
    check(
        settings.vaultRoot() == settings.defaultVaultRoot(),
        "After reset the default location should be used."
    );

    // Final result.
    if (failures == 0) {
        std::cout << "All VaultSettings tests passed!" << std::endl;
        return 0;
    }

    std::cout << failures << " test(s) failed." << std::endl;
    return 1;
}
