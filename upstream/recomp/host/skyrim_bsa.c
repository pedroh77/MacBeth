// Directory-only Skyrim Classic BSA (v103/v104) indexer and selective extractor.
#include "skyrim_bsa.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

static void bsa_set_err(char *err, size_t cap, const char *fmt, ...) {
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static uint32_t bsa_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static char *bsa_dup_norm_lower(const char *s, size_t n, int normalize_slashes) {
    char *out = malloc(n + 1);
    if (!out) return NULL;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (normalize_slashes && c == '\\') c = '/';
        out[i] = (char)tolower(c);
    }
    out[n] = '\0';
    return out;
}

static int bsa_has_suffix_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), sufl = strlen(suf);
    return sl >= sufl && strcasecmp(s + sl - sufl, suf) == 0;
}

static int bsa_cmp_script_ref(const void *a, const void *b) {
    const SkyrimBsaScriptRef *sa = (const SkyrimBsaScriptRef *)a;
    const SkyrimBsaScriptRef *sb = (const SkyrimBsaScriptRef *)b;
    return strcmp(sa->stem, sb->stem);
}

static int bsa_cmp_key_script_ref(const void *key, const void *elem) {
    const char *k = (const char *)key;
    const SkyrimBsaScriptRef *s = (const SkyrimBsaScriptRef *)elem;
    return strcmp(k, s->stem);
}

void skyrim_bsa_close(SkyrimBsaIndex *idx) {
    if (!idx) return;
    free(idx->path);
    if (idx->entries) {
        for (size_t i = 0; i < idx->entry_count; i++) {
            free(idx->entries[i].folder);
            free(idx->entries[i].name);
        }
        free(idx->entries);
    }
    if (idx->scripts) {
        for (size_t i = 0; i < idx->script_count; i++) {
            free(idx->scripts[i].stem);
        }
        free(idx->scripts);
    }
    memset(idx, 0, sizeof *idx);
}

int skyrim_bsa_open(const char *path, SkyrimBsaIndex *out, char *err, size_t err_cap) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!path || !path[0]) {
        bsa_set_err(err, err_cap, "Empty BSA path.");
        return 0;
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        bsa_set_err(err, err_cap, "Unable to open BSA archive.");
        return 0;
    }

    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size < 36) {
        fclose(fp);
        bsa_set_err(err, err_cap, "BSA archive is missing or truncated (< 36 bytes).");
        return 0;
    }
    uint64_t fsize = (uint64_t)st.st_size;

    uint8_t hdr[36];
    if (fread(hdr, 1, 36, fp) != 36) {
        fclose(fp);
        bsa_set_err(err, err_cap, "Failed to read BSA header.");
        return 0;
    }
    if (memcmp(hdr, "BSA\0", 4) != 0) {
        fclose(fp);
        bsa_set_err(err, err_cap, "Invalid BSA magic signature.");
        return 0;
    }

    uint32_t ver = bsa_u32le(hdr + 4);
    uint32_t off = bsa_u32le(hdr + 8);
    uint32_t arch_flags = bsa_u32le(hdr + 12);
    uint32_t folder_cnt = bsa_u32le(hdr + 16);
    uint32_t file_cnt = bsa_u32le(hdr + 20);
    uint32_t total_folder_len = bsa_u32le(hdr + 24);
    uint32_t total_file_len = bsa_u32le(hdr + 28);

    if (ver != 103 && ver != 104) {
        fclose(fp);
        bsa_set_err(err, err_cap, "Unsupported BSA version %u (expected 103 or 104).", ver);
        return 0;
    }
    if (off != 36 || folder_cnt > 100000u || file_cnt > 500000u) {
        fclose(fp);
        bsa_set_err(err, err_cap, "BSA header offset or table counts out of bounds.");
        return 0;
    }

    out->path = strdup(path);
    out->file_size = fsize;
    out->version = ver;
    out->archive_flags = arch_flags;
    if (!out->path) {
        fclose(fp);
        skyrim_bsa_close(out);
        bsa_set_err(err, err_cap, "Out of memory.");
        return 0;
    }

    if (folder_cnt == 0 || file_cnt == 0) {
        fclose(fp);
        return 1;
    }

    // Overflow-safe computation of directory metadata block size.
    size_t folder_rec_bytes = 0, file_recs_bytes = 0, file_blocks_bytes = 0, meta_bytes = 0, total_end = 0;
    if (__builtin_mul_overflow((size_t)folder_cnt, (size_t)16, &folder_rec_bytes) ||
        __builtin_mul_overflow((size_t)file_cnt, (size_t)16, &file_recs_bytes) ||
        __builtin_add_overflow((size_t)folder_cnt, (size_t)total_folder_len, &file_blocks_bytes) ||
        __builtin_add_overflow(file_blocks_bytes, file_recs_bytes, &file_blocks_bytes) ||
        __builtin_add_overflow(folder_rec_bytes, file_blocks_bytes, &meta_bytes) ||
        __builtin_add_overflow(meta_bytes, (size_t)total_file_len, &meta_bytes) ||
        __builtin_add_overflow((size_t)off, meta_bytes, &total_end) ||
        meta_bytes > 64u * 1024u * 1024u || (uint64_t)total_end > fsize) {
        fclose(fp);
        skyrim_bsa_close(out);
        bsa_set_err(err, err_cap, "BSA directory table exceeds bounds or file size.");
        return 0;
    }

    uint8_t *meta = malloc(meta_bytes);
    if (!meta) {
        fclose(fp);
        skyrim_bsa_close(out);
        bsa_set_err(err, err_cap, "Out of memory reading BSA directory.");
        return 0;
    }
    if (fread(meta, 1, meta_bytes, fp) != meta_bytes) {
        free(meta);
        fclose(fp);
        skyrim_bsa_close(out);
        bsa_set_err(err, err_cap, "Truncated BSA directory table.");
        return 0;
    }
    fclose(fp);

    SkyrimBsaEntry *entries = calloc((size_t)file_cnt, sizeof *entries);
    if (!entries) {
        free(meta);
        skyrim_bsa_close(out);
        bsa_set_err(err, err_cap, "Out of memory allocating BSA entries.");
        return 0;
    }
    out->entries = entries;
    out->entry_count = 0;

    int default_comp = (arch_flags & 0x4u) != 0;
    size_t fidx = 0;
    size_t last_end = folder_rec_bytes;

    for (uint32_t fi = 0; fi < folder_cnt; fi++) {
        const uint8_t *frec = meta + (size_t)fi * 16;
        uint32_t cnt = bsa_u32le(frec + 8);
        uint32_t foff = bsa_u32le(frec + 12);
        size_t min_foff = 0;
        if (__builtin_add_overflow((size_t)total_file_len, (size_t)off, &min_foff) || foff < min_foff) {
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "Invalid BSA folder record offset.");
            return 0;
        }
        size_t p = (size_t)foff - min_foff;
        char *folder_str = NULL;
        if (arch_flags & 0x1u) {
            if (p >= meta_bytes) {
                free(meta);
                skyrim_bsa_close(out);
                bsa_set_err(err, err_cap, "Truncated BSA folder name.");
                return 0;
            }
            uint8_t nlen = meta[p];
            if (nlen == 0 || (size_t)nlen > meta_bytes - p - 1) {
                free(meta);
                skyrim_bsa_close(out);
                bsa_set_err(err, err_cap, "Invalid BSA folder name length.");
                return 0;
            }
            size_t trimmed = nlen;
            while (trimmed > 0 && meta[p + 1 + trimmed - 1] == '\0') trimmed--;
            folder_str = bsa_dup_norm_lower((const char *)(meta + p + 1), trimmed, 1);
            p += 1u + nlen;
        } else {
            folder_str = strdup("");
        }
        if (!folder_str) {
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "Out of memory.");
            return 0;
        }

        size_t cnt_bytes = 0;
        if (__builtin_mul_overflow((size_t)cnt, (size_t)16, &cnt_bytes) ||
            cnt_bytes > meta_bytes - p || cnt > (size_t)file_cnt - fidx) {
            free(folder_str);
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "BSA folder file table exceeds bounds.");
            return 0;
        }

        for (uint32_t j = 0; j < cnt; j++, fidx++) {
            const uint8_t *er = meta + p + (size_t)j * 16;
            uint32_t sz = bsa_u32le(er + 8);
            uint32_t doff = bsa_u32le(er + 12);
            entries[fidx].folder = strdup(folder_str);
            if (!entries[fidx].folder) {
                free(folder_str);
                free(meta);
                skyrim_bsa_close(out);
                bsa_set_err(err, err_cap, "Out of memory.");
                return 0;
            }
            entries[fidx].compressed = (uint8_t)(default_comp ^ ((sz & (1u << 30)) != 0));
            entries[fidx].raw_size = sz & 0x3FFFFFFFu;
            entries[fidx].data_offset = doff;
            out->entry_count = fidx + 1;
        }
        free(folder_str);
        p += cnt_bytes;
        if (p > last_end) last_end = p;
    }

    // Parse the null-terminated filename block starting at last_end.
    size_t np = last_end;
    size_t name_end = last_end + (size_t)total_file_len;
    if (name_end > meta_bytes) name_end = meta_bytes;

    size_t script_cap = 0;
    for (size_t i = 0; i < out->entry_count; i++) {
        if (np >= name_end) {
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "Truncated BSA filename block.");
            return 0;
        }
        const char *fname = (const char *)(meta + np);
        size_t rem = name_end - np;
        size_t slen = strnlen(fname, rem);
        if (slen == rem) {
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "Unterminated BSA filename.");
            return 0;
        }
        np += slen + 1;
        entries[i].name = bsa_dup_norm_lower(fname, slen, 0);
        if (!entries[i].name) {
            free(meta);
            skyrim_bsa_close(out);
            bsa_set_err(err, err_cap, "Out of memory.");
            return 0;
        }
        // Index scripts/*.pex entries for fast lookup.
        if (strcmp(entries[i].folder, "scripts") == 0 && bsa_has_suffix_ci(entries[i].name, ".pex")) {
            if (out->script_count == script_cap) {
                size_t ncap = script_cap ? script_cap * 2 : 64;
                SkyrimBsaScriptRef *ns = realloc(out->scripts, ncap * sizeof *ns);
                if (!ns) {
                    free(meta);
                    skyrim_bsa_close(out);
                    bsa_set_err(err, err_cap, "Out of memory.");
                    return 0;
                }
                out->scripts = ns;
                script_cap = ncap;
            }
            size_t stem_len = strlen(entries[i].name) - 4;
            char *stem = malloc(stem_len + 1);
            if (!stem) {
                free(meta);
                skyrim_bsa_close(out);
                bsa_set_err(err, err_cap, "Out of memory.");
                return 0;
            }
            memcpy(stem, entries[i].name, stem_len);
            stem[stem_len] = '\0';
            out->scripts[out->script_count].stem = stem;
            out->scripts[out->script_count].entry_index = i;
            out->script_count++;
        }
    }

    free(meta);
    if (out->script_count > 1) {
        qsort(out->scripts, out->script_count, sizeof out->scripts[0], bsa_cmp_script_ref);
    }
    return 1;
}

int skyrim_bsa_find_script(const SkyrimBsaIndex *idx, const char *script_name) {
    if (!idx || !idx->scripts || idx->script_count == 0 || !script_name || !script_name[0]) {
        return -1;
    }
    size_t len = strlen(script_name);
    if (len >= 512) return -1;
    if (len > 4 && strcasecmp(script_name + len - 4, ".pex") == 0) {
        len -= 4;
    }
    char key[512];
    for (size_t i = 0; i < len; i++) key[i] = (char)tolower((unsigned char)script_name[i]);
    key[len] = '\0';

    const SkyrimBsaScriptRef *hit = bsearch(key, idx->scripts, idx->script_count,
                                            sizeof idx->scripts[0], bsa_cmp_key_script_ref);
    return hit ? (int)hit->entry_index : -1;
}

int skyrim_bsa_extract_entry(const SkyrimBsaIndex *idx, size_t entry_idx,
                             uint8_t **out_buf, size_t *out_len,
                             size_t max_uncompressed, char *err, size_t err_cap) {
    if (out_buf) *out_buf = NULL;
    if (out_len) *out_len = 0;
    if (!idx || !idx->path || !out_buf || !out_len || entry_idx >= idx->entry_count) {
        bsa_set_err(err, err_cap, "Invalid BSA extraction arguments.");
        return 0;
    }
    if (max_uncompressed == 0) max_uncompressed = SKYRIM_BSA_DEFAULT_MAX_UNCOMPRESSED;

    const SkyrimBsaEntry *e = &idx->entries[entry_idx];
    uint64_t end = (uint64_t)e->data_offset + (uint64_t)e->raw_size;
    if (e->raw_size == 0 || end > idx->file_size || (size_t)e->raw_size > max_uncompressed * 2u) {
        bsa_set_err(err, err_cap, "BSA entry size or offset out of bounds.");
        return 0;
    }

    FILE *fp = fopen(idx->path, "rb");
    if (!fp) {
        bsa_set_err(err, err_cap, "Unable to reopen BSA archive for extraction.");
        return 0;
    }
    if (fseeko(fp, (off_t)e->data_offset, SEEK_SET) != 0) {
        fclose(fp);
        bsa_set_err(err, err_cap, "Seek failed for BSA entry.");
        return 0;
    }
    uint8_t *raw = malloc(e->raw_size);
    if (!raw) {
        fclose(fp);
        bsa_set_err(err, err_cap, "Out of memory allocating BSA read buffer.");
        return 0;
    }
    if (fread(raw, 1, e->raw_size, fp) != e->raw_size) {
        free(raw);
        fclose(fp);
        bsa_set_err(err, err_cap, "Short read extracting BSA entry.");
        return 0;
    }
    fclose(fp);

    uint8_t *payload = raw;
    size_t plen = e->raw_size;
    if (idx->archive_flags & 0x100u) {
        uint8_t elen = payload[0];
        if ((size_t)1 + elen >= plen) {
            free(raw);
            bsa_set_err(err, err_cap, "Malformed embedded filename in BSA entry.");
            return 0;
        }
        payload += 1 + elen;
        plen -= 1 + elen;
    }

    if (!e->compressed) {
        if (plen > max_uncompressed) {
            free(raw);
            bsa_set_err(err, err_cap, "Uncompressed BSA entry exceeds limit.");
            return 0;
        }
        if (payload != raw) memmove(raw, payload, plen);
        *out_buf = raw;
        *out_len = plen;
        return 1;
    }

    if (plen < 5) {
        free(raw);
        bsa_set_err(err, err_cap, "Truncated compressed BSA entry.");
        return 0;
    }
    uint32_t expected_size = bsa_u32le(payload);
    if (expected_size == 0 || expected_size > max_uncompressed) {
        free(raw);
        bsa_set_err(err, err_cap, "BSA entry uncompressed size %u exceeds limit %zu.",
                    expected_size, max_uncompressed);
        return 0;
    }

    uint8_t *out = malloc(expected_size);
    if (!out) {
        free(raw);
        bsa_set_err(err, err_cap, "Out of memory allocating decompression buffer.");
        return 0;
    }

    z_stream zs;
    memset(&zs, 0, sizeof zs);
    zs.next_in = payload + 4;
    zs.avail_in = (uInt)(plen - 4);
    zs.next_out = out;
    zs.avail_out = expected_size;

    if (inflateInit(&zs) != Z_OK) {
        free(out);
        free(raw);
        bsa_set_err(err, err_cap, "zlib inflateInit failed.");
        return 0;
    }
    int zret = inflate(&zs, Z_FINISH);
    size_t produced = (size_t)zs.total_out;
    inflateEnd(&zs);
    free(raw);

    if (zret != Z_STREAM_END) {
        free(out);
        bsa_set_err(err, err_cap, "zlib inflate failed (code %d) or exceeded declared size.", zret);
        return 0;
    }
    *out_buf = out;
    *out_len = produced;
    return 1;
}
