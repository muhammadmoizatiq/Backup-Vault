#pragma once

#include <QString>

#include <cstdint>
#include <vector>

#include "common/Result.h"
#include "common/Types.h"

namespace bv {

// What the database needs to record after a chunk is stored.
struct StoredChunk {
    QString storagePath;       // relative to the vault root, e.g. "chunks/ab12..."
    std::uint64_t storedSize;  // bytes on disk, including the header
};

// Saves and loads chunk files under <vaultRoot>/chunks/.
// File name = 64-char lowercase hex SHA-256 of the raw chunk bytes.
// Format: see docs/ChunkFormat.md. remove() only deletes a file; deciding
// WHEN a chunk may go (reference count zero, committed) is SnapshotDeleter's job (BV-13).
class ChunkStorage {
public:
    explicit ChunkStorage(const QString &vaultRoot);

    // Saves a chunk. If a valid file already exists, nothing is rewritten.
    // Fails if the hash is malformed or does not match the raw bytes.
    Result<StoredChunk> store(const QString &hashHex, const Bytes &raw) const;

    // Reads a chunk and returns the original raw bytes.
    // Fails if the file is missing, corrupt, truncated or has the wrong hash.
    Result<Bytes> load(const QString &hashHex) const;

    // True if a file for this hash exists (does not check that it is valid).
    bool exists(const QString &hashHex) const;

    // Deletes one chunk file and returns the bytes it occupied.
    // A file that is already gone is not an error (returns 0), so deletion
    // can be repeated. Fails, deleting nothing, for a malformed hash, an
    // unsafe chunks folder, a symbolic link, or anything that is not a
    // regular file (a link is never followed and never removed).
    Result<std::uint64_t> remove(const QString &hashHex) const;

    // Hashes of the regular files in chunks/ whose names are exactly 64
    // lowercase hex characters, sorted. Other names, folders and symbolic
    // links are ignored. A missing chunks/ folder gives an empty list.
    Result<std::vector<QString>> listStoredHashes() const;

private:
    QString chunkFilePath(const QString &hashHex) const;
    QString chunksDir() const;

    QString m_vaultRoot;
};

}  // namespace bv
