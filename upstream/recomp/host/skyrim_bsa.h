#pragma once
// Directory-only reader and selective extractor for Skyrim Classic BSA archives (v103/v104).
// Pure C (stdlib + zlib only); safe for large archives (e.g. 590 MB USLEEP BSA) without
// mapping or reading the archive body into RAM.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *folder;          // lowercased, forward-slash normalized (e.g. "scripts")
    char *name;            // lowercased filename (e.g. "critterspawn.pex")
    uint32_t data_offset;
    uint32_t raw_size;
    uint8_t compressed;
} SkyrimBsaEntry;

typedef struct {
    char *stem;            // lowercased script name without ".pex"
    size_t entry_index;    // index into SkyrimBsaIndex.entries
} SkyrimBsaScriptRef;

typedef struct {
    char *path;
    uint64_t file_size;
    uint32_t version;
    uint32_t archive_flags;
    SkyrimBsaEntry *entries;
    size_t entry_count;
    SkyrimBsaScriptRef *scripts; // sorted by stem for O(log N) lookup
    size_t script_count;
} SkyrimBsaIndex;

#define SKYRIM_BSA_DEFAULT_MAX_UNCOMPRESSED (16u * 1024u * 1024u)

// Reads only the BSA directory tables into `out`. Returns 1 on success, 0 on error.
int skyrim_bsa_open(const char *path, SkyrimBsaIndex *out, char *err, size_t err_cap);

// Case-insensitive lookup for `scripts/<script_name>.pex` (accepts with or without ".pex").
// Returns the entry index (>= 0) into `idx->entries`, or -1 if absent.
int skyrim_bsa_find_script(const SkyrimBsaIndex *idx, const char *script_name);

// Reads and (if compressed) inflates a single entry with strict decompression bounds.
// Caller frees `*out_buf`. Returns 1 on success, 0 on error.
int skyrim_bsa_extract_entry(const SkyrimBsaIndex *idx, size_t entry_idx,
                             uint8_t **out_buf, size_t *out_len,
                             size_t max_uncompressed, char *err, size_t err_cap);

void skyrim_bsa_close(SkyrimBsaIndex *idx);

#ifdef __cplusplus
}
#endif
