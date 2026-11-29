# Backup Integrity Verification (BV-12)

`IntegrityVerifier` (`include/storage/IntegrityVerifier.h`) checks that a snapshot can still be
restored, without restoring it. It is read-only: it never repairs, rewrites, creates or deletes
a chunk file or a database row.

```cpp
DatabaseManager database(vaultRoot);
database.open();
ChunkStorage storage(vaultRoot);

IntegrityVerifier verifier(vaultRoot, database, storage);
auto result = verifier.verifySnapshot(snapshotId);

if (!result.isOk()) {
    // The check could not be carried out: result.message() says why.
} else if (result.value().isIntact()) {
    // Every chunk and every file matched its recorded hash.
} else {
    // The check finished and found damage: see result.value().problems.
}
```

## Two kinds of failure

| Outcome | Meaning |
|---|---|
| `Result` failure | Verification could not run: database not open, bad or unknown snapshot ID, vault folder missing, vault locked by another operation, or the snapshot's own metadata is unreadable. Nothing can be said about the data. |
| `Result` success, `isIntact() == false` | Verification ran to the end and found damage. `problems` lists it. |

A caller must check both. A successful `Result` alone does **not** mean the backup is healthy.

## What is checked

For every file entry in the snapshot, each chunk is read in the file's chunk order:

1. **Database record of the chunk** — the row exists; its hash and `storage_path` (`chunks/<hash>`)
   are consistent; `original_size` is between 1 and `kChunkSize`; `ref_count` is above zero.
   A used chunk with `ref_count` 0 would be treated as unused by snapshot deletion (BV-13).
2. **Chunk file** — `ChunkStorage::load()` accepts it. That covers a regular file in the right
   place, a valid header, Huffman decoding, and **SHA-256 of the decoded bytes equal to the file
   name** (the chunk-hash check).
3. **Chunk file against its record** — decoded size equals `original_size`; file size on disk
   equals `stored_size`.

After all chunks of a file pass, the chunks are joined and compared with the file's recorded
size and SHA-256 (`files.content_hash`). This catches what per-chunk checks cannot: chunks that are
each valid but linked in the wrong order or to the wrong file.

If any chunk of a file fails, the file hash is not compared. The chunk problem already explains
why that file is affected.

A chunk used by many files (or many times in one file) is read again at each use, exactly as a
restore would read it, and a bad chunk is reported once per use together with the file path.
This tells the user which files are affected.

## Problem types

| Type | Typical cause |
|---|---|
| `MissingChunk` | Chunk file deleted or moved. |
| `CorruptChunk` | Bit rot, truncation, bad header, failed decode, or content that no longer matches the chunk's hash name. |
| `BadMetadata` | Database rows disagree with each other or with the chunk file (missing chunk row, wrong sizes, zero `ref_count`, non-empty file with no chunks, broken chunk order). |
| `FileMismatch` | Every chunk is fine but the rebuilt file's size or SHA-256 differs from the snapshot record. |

Each `IntegrityProblem` carries the file's relative path, the chunk hash (empty for whole-file
problems) and a message.

## Limits and behaviour

- `VerifySummary::problemCount` is always exact. `problems` keeps only the first
  `kMaxReportedProblems` (1000) entries so a destroyed vault cannot use unlimited memory.
- `chunksRead` counts every chunk read, including repeated use of the same chunk.
  `bytesVerified` is the raw size of chunks that passed their hash check.
- Verification takes the same vault lock (`backupvault.lock`) as `BackupEngine` and
  `RestoreEngine`, so it never runs while a backup is adding chunks.
- Use the verifier in the thread that owns the `DatabaseManager`
  (see `docs/Architecture.md`, section 10). Verifying a large vault takes as long as reading it,
  so a GUI must run it in a worker thread.
- Only the chosen snapshot is checked. Chunk files that no snapshot uses (orphans, see
  `BackupRecovery.md`) are not examined, and `ref_count` is only checked for "zero while used",
  not recomputed. Full reference-count reconciliation belongs to BV-13.

## Tests

`tests/test_integrity_verifier.cpp` builds real vaults with `BackupEngine`, damages them in one
specific way per case (flipped byte, truncated file, swapped chunk data, deleted chunk, edited
database rows, reordered chunk links) and checks the exact problem type, file and chunk hash
that is reported. It also checks that verification changes nothing in the vault.
