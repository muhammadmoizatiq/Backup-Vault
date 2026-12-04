#include "config/VaultSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>

namespace bv {

namespace {

const char *const kVaultRootKey = "vault/root";

DestinationCheck fail(const QString &message)
{
    DestinationCheck check;
    check.ok = false;
    check.message = message;
    return check;
}

Qt::CaseSensitivity pathCase()
{
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

bool samePath(const QString &a, const QString &b)
{
    return QString::compare(a, b, pathCase()) == 0;
}

// True when child is strictly inside parent (both already cleaned).
bool isInside(const QString &child, const QString &parent)
{
    QString prefix = parent;
    if (!prefix.endsWith('/')) {
        prefix += '/';
    }
    return child.startsWith(prefix, pathCase());
}

// Nearest existing folder at or above <path>.
QString nearestExistingFolder(const QString &path)
{
    QString current = QDir::cleanPath(path);

    while (!QFileInfo::exists(current)) {
        const QString parent = QFileInfo(current).absolutePath();
        if (parent.isEmpty() || samePath(parent, current)) {
            break;
        }
        current = parent;
    }

    return current;
}

}

QString VaultSettings::defaultVaultRoot() const
{
    const QString base = QStandardPaths::writableLocation(
        QStandardPaths::AppLocalDataLocation
    );

    return QDir::cleanPath(QDir(base).filePath("Vault"));
}

QString VaultSettings::vaultRoot() const
{
    QSettings settings;

    const QString path = settings.value(kVaultRootKey).toString();

    if (path.trimmed().isEmpty()) {
        return defaultVaultRoot();
    }

    return QDir::cleanPath(path);
}

bool VaultSettings::isCustomRoot() const
{
    QSettings settings;

    return !settings.value(kVaultRootKey).toString().trimmed().isEmpty();
}

DestinationCheck VaultSettings::validateDestination(const QString &path) const
{
    const QString trimmed = path.trimmed();

    if (trimmed.isEmpty()) {
        return fail("The backup destination cannot be empty.");
    }

    if (QDir::isRelativePath(trimmed)) {
        return fail("The backup destination must be a full (absolute) path.");
    }

    const QString clean = QDir::cleanPath(trimmed);

    if (QDir(clean).isRoot()) {
        return fail(
            "Please choose a folder, not the root of a drive. "
            "Create a dedicated folder such as \"BackupVault\" instead."
        );
    }

    const QFileInfo info(clean);

    if (info.isSymLink()) {
        return fail("The backup destination cannot be a symbolic link.");
    }

    if (info.exists() && !info.isDir()) {
        return fail("The selected destination exists but is not a folder.");
    }

    // The folder may not exist yet; it must be creatable under a real folder.
    const QString existing = nearestExistingFolder(clean);
    const QFileInfo existingInfo(existing);

    if (!existingInfo.exists() || !existingInfo.isDir()) {
        return fail(
            "The backup destination cannot be created because \""
            + existing + "\" is not a folder."
        );
    }

    // Real write test: permission flags alone are not reliable on every
    // platform or file system (read-only media, network shares, ...).
    {
        QTemporaryFile probe(
            QDir(existing).filePath("backupvault-write-test-XXXXXX")
        );

        if (!probe.open()) {
            return fail(
                "BackupVault cannot write to \"" + existing
                + "\". Please choose a location you have permission to write to."
            );
        }
    }

    // A vault inside another vault (or the other way round) would let one
    // vault's data be scanned or overwritten as part of the other.
    const QString current = vaultRoot();

    if (!samePath(clean, current)
        && (isInside(clean, current) || isInside(current, clean))) {
        return fail(
            "The new destination cannot be inside the current vault folder, "
            "and the current vault folder cannot be inside the new one."
        );
    }

    DestinationCheck check;
    check.ok = true;
    return check;
}

bool VaultSettings::setVaultRoot(const QString &path)
{
    m_lastError.clear();

    const DestinationCheck check = validateDestination(path);

    if (!check.ok) {
        m_lastError = check.message;
        return false;
    }

    QSettings settings;
    settings.setValue(kVaultRootKey, QDir::cleanPath(path.trimmed()));
    settings.sync();

    if (settings.status() != QSettings::NoError) {
        m_lastError = "The backup destination could not be saved.";
        return false;
    }

    return true;
}

bool VaultSettings::resetToDefault()
{
    m_lastError.clear();

    QSettings settings;
    settings.remove(kVaultRootKey);
    settings.sync();

    if (settings.status() != QSettings::NoError) {
        m_lastError = "The default backup destination could not be restored.";
        return false;
    }

    return true;
}

QString VaultSettings::lastError() const
{
    return m_lastError;
}

bool VaultSettings::containsVault(const QString &path)
{
    return QFileInfo(
        QDir(path).filePath("storage/backups/vault.db")
    ).isFile();
}

bool VaultSettings::isEmptyOrMissing(const QString &path)
{
    const QDir dir(path);

    if (!dir.exists()) {
        return true;
    }

    return dir.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
}

qint64 VaultSettings::freeSpaceBytes(const QString &path)
{
    const QString existing = nearestExistingFolder(path);

    if (!QFileInfo(existing).isDir()) {
        return -1;
    }

    const QStorageInfo storage(existing);

    if (!storage.isValid() || !storage.isReady()) {
        return -1;
    }

    return storage.bytesAvailable();
}

}
