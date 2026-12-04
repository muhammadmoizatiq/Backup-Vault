#ifndef VAULTSETTINGS_H
#define VAULTSETTINGS_H

#include <QString>
#include <QtGlobal>

namespace bv {

// Result of checking a proposed backup destination (vault root).
struct DestinationCheck
{
    bool ok = false;
    QString message;   // Human-readable reason when ok == false.
};

// Stores and validates the backup destination (vault root) - BV-18.
//
// The destination is saved with QSettings under "vault/root". When nothing
// has been saved, defaultVaultRoot() (outside the source repository) is used.
class VaultSettings
{
public:
    // Currently configured vault root (saved value, or the default).
    QString vaultRoot() const;

    // Default vault root: <AppLocalDataLocation>/Vault.
    QString defaultVaultRoot() const;

    // True when the user saved their own destination.
    bool isCustomRoot() const;

    // Validates the path and saves it. Returns false (and keeps the old
    // value) when the path is invalid or cannot be saved. The reason is
    // available from lastError().
    bool setVaultRoot(const QString &path);

    // Removes the saved destination so the default is used again.
    bool resetToDefault();

    // Checks a proposed destination without saving it. The folder does not
    // have to exist yet, but it must be creatable and writable.
    DestinationCheck validateDestination(const QString &path) const;

    // Reason for the most recent failure of setVaultRoot()/resetToDefault().
    QString lastError() const;

    // True when <path>/storage/backups/vault.db exists (an existing vault).
    static bool containsVault(const QString &path);

    // True when the folder does not exist or has no entries.
    static bool isEmptyOrMissing(const QString &path);

    // Free bytes on the drive that holds <path> (uses the nearest existing
    // parent folder). Returns -1 if it cannot be determined.
    static qint64 freeSpaceBytes(const QString &path);

private:
    QString m_lastError;
};

}

#endif
