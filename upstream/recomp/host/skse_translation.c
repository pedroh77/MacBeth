// Skyrim Classic 1.9.32.0.8: load SkyUI's UTF-16LE localization table.
// All guest objects and pointers below use 32-bit guest addresses.
#ifdef WITH_SKSE
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "script_bridge.h"

extern int skse_trace;

enum {
    SKSE_TR_INI_SETTINGS = 0x01B97F14u,   // SettingCollectionList **
    SKSE_TR_PREF_SETTINGS = 0x01B8FAF8u,  // SettingCollectionList **
    SKSE_TR_SETTING_GET = 0x005263E0u,    // SettingCollectionList::Get_Internal
    SKSE_TR_CACHED_WIDE = 0x00A51800u,    // BSScaleformTranslator::GetCachedString
    SKSE_TR_STREAM_CTOR = 0x00AC6790u,    // BSResourceNiBinaryStream::Construct
    SKSE_TR_STREAM_VALID = 0x00AC6400u,   // BSResourceNiBinaryStream::IsValid
    SKSE_TR_STREAM_READ = 0x00AC6410u,    // BSResourceNiBinaryStream::Read
    SKSE_TR_STREAM_DTOR = 0x00AC69B0u,    // BSResourceNiBinaryStream::Destroy
    SKSE_TR_FORM_HEAP = 0x01B418B0u,      // Heap object used by the translation table
    SKSE_TR_HEAP_ALLOC = 0x00A48D60u,     // Heap::Allocate
    SKSE_TR_HEAP_FREE = 0x00A487B0u,      // Heap::Free
    SKSE_TR_CRC4 = 0x00A4A570u,           // CRC32_Calc4

    SKSE_TR_LOADER_STATE_BAG = 0x04u,
    SKSE_TR_STATE_TRANSLATOR = 3u,
    SKSE_TR_TRANSLATOR_TABLE = 0x14u,

    SKSE_TR_STREAM_BYTES = 0x20u,
    SKSE_TR_ENTRY_BYTES = 12u,
    SKSE_TR_READ_CHUNK = 4096u,
    SKSE_TR_MAX_FILE = 16u * 1024u * 1024u,

    SKSE_TR_INSERT_DUP = -1,
    SKSE_TR_INSERT_FULL = 0,
    SKSE_TR_INSERT_OK = 1,

    SKSE_TR_DATA_HANDLER_PTR = 0x012E2CB8u,
    SKSE_TR_DATA_HANDLER_MOD_COUNT = 0x69Cu,
    SKSE_TR_DATA_HANDLER_MODS = 0x6A0u,
    SKSE_TR_MODINFO_NAME = 0x20u,
    SKSE_TR_MAX_PLUGINS = 255u,
    SKSE_TR_MAX_PLUGIN_NAME = 260u
};

static uint32_t g_tr_translator;
static int g_tr_mods_loaded;

// Optional dispatcher query: tests and the production runtime can publish a guest function
// table without placing executable bytes at the guest address.
extern int rt_has_fn(uint32_t a) __attribute__((weak));
void host_vfs_resolve_read(const char *rel_data_path, char *out, size_t n);

static int tr_fn_ready(uint32_t fn) {
    if (!fn) return 0;
    if (MEM[fn] != 0) return 1;
    return rt_has_fn ? rt_has_fn(fn) : 0;
}

static int tr_guest_ok(uint32_t addr, uint32_t size) {
    return addr >= 0x1000u && size != 0u &&
           (uint64_t)addr + (uint64_t)size <= 0xfff00000ULL;
}

static int tr_guest_cstr_copy(uint32_t addr, char *dst, size_t cap) {
    if (!MEM || !addr || !dst || cap == 0u || !tr_guest_ok(addr, 1u)) return 0;
    for (size_t i = 0; i < cap; ++i) {
        uint32_t p = addr + (uint32_t)i;
        if (!tr_guest_ok(p, 1u)) return 0;
        char ch = (char)MEM[p];
        dst[i] = ch;
        if (ch == '\0') return 1;
    }
    dst[cap - 1u] = '\0';
    return 0;
}

static uint32_t tr_guest_bytes(const char *s) {
    size_t n = s ? strlen(s) + 1u : 1u;
    uint32_t p = gmalloc((uint32_t)n);
    if (p && n) memset(MEM + p, 0, n);
    if (p && s) memcpy(MEM + p, s, n - 1u);
    return p;
}

static uint32_t tr_guest_wide(const uint16_t *s, size_t count) {
    uint64_t bytes64 = ((uint64_t)count + 1u) * 2u;
    if (bytes64 > UINT32_MAX) return 0;
    uint32_t p = gmalloc((uint32_t)bytes64);
    if (!p) return 0;
    for (size_t i = 0; i < count; ++i) {
        MEM[p + 2u * i] = (uint8_t)(s[i] & 0xFFu);
        MEM[p + 2u * i + 1u] = (uint8_t)(s[i] >> 8);
    }
    MEM[p + 2u * count] = 0;
    MEM[p + 2u * count + 1u] = 0;
    return p;
}

static uint32_t tr_setting_lookup(CPU *c, uint32_t holder, const char *name) {
    if (!tr_fn_ready(SKSE_TR_SETTING_GET)) return 0;
    uint32_t collection = G32(holder);
    if (!collection) return 0;
    uint32_t name_ptr = tr_guest_bytes(name);
    uint32_t out_ptr = gmalloc(4);
    if (!name_ptr || !out_ptr) {
        if (name_ptr) gfree(name_ptr);
        if (out_ptr) gfree(out_ptr);
        return 0;
    }
    P32(out_ptr, 0);
    uint32_t args[2] = { name_ptr, out_ptr };
    uint32_t ok = guest_call_thiscall(c, SKSE_TR_SETTING_GET, collection, 2, args);
    uint32_t setting = (ok & 0xFFu) ? G32(out_ptr) : 0;
    gfree(out_ptr);
    gfree(name_ptr);
    return setting;
}

static int tr_language(CPU *c, char *out, size_t cap) {
    uint32_t setting = tr_setting_lookup(c, SKSE_TR_INI_SETTINGS, "sLanguage:General");
    if (!setting) setting = tr_setting_lookup(c, SKSE_TR_PREF_SETTINGS, "sLanguage:General");
    const char *lang = "ENGLISH";
    if (setting) {
        uint32_t name_ptr = G32(setting + 8u);
        uint32_t data_ptr = G32(setting + 4u);
        const char *name = name_ptr ? GSTR(name_ptr) : NULL;
        if (data_ptr && (!name || name[0] == 's' || name[0] == 'S'))
            lang = GSTR(data_ptr);
    }
    if (!lang || !lang[0]) lang = "ENGLISH";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)lang; *p; ++p) {
        if (!(isalnum(*p) || *p == '_' || *p == '-')) return 0;
        if (n + 1u >= cap || n >= 48u) return 0;
        out[n++] = (char)*p;
    }
    if (!n) return 0;
    out[n] = 0;
    return 1;
}

static uint32_t tr_stream_read_all(CPU *c, uint32_t stream, size_t max_bytes,
                                   uint8_t **out, size_t *out_len) {
    if (!tr_fn_ready(SKSE_TR_STREAM_READ)) return 0;
    uint32_t buf = gmalloc(SKSE_TR_READ_CHUNK);
    if (!buf) return 0;
    uint8_t *data = NULL;
    size_t len = 0, cap = 0;
    int ok = 0;
    for (;;) {
        uint32_t args[2] = { buf, SKSE_TR_READ_CHUNK };
        uint32_t got = guest_call_thiscall(c, SKSE_TR_STREAM_READ, stream, 2, args);
        if (got == 0) { ok = len != 0; break; }
        if (got > SKSE_TR_READ_CHUNK || got > max_bytes - len) break;
        if (len + got > cap) {
            size_t next = cap ? cap * 2u : 8192u;
            if (next < len + got) next = len + got;
            if (next > max_bytes) next = max_bytes;
            uint8_t *grown = (uint8_t *)realloc(data, next);
            if (!grown) break;
            data = grown;
            cap = next;
        }
        memcpy(data + len, MEM + buf, got);
        len += got;
        if (len == max_bytes) { ok = 1; break; }
    }
    gfree(buf);
    if (!ok || !data || !len) {
        free(data);
        return 0;
    }
    *out = data;
    *out_len = len;
    return 1;
}

static int tr_read_resource(CPU *c, const char *path, uint8_t **out, size_t *out_len) {
    if (!tr_fn_ready(SKSE_TR_STREAM_CTOR) || !tr_fn_ready(SKSE_TR_STREAM_VALID) ||
        !tr_fn_ready(SKSE_TR_STREAM_READ))
        return 0;

    uint32_t path_ptr = tr_guest_bytes(path);
    uint32_t stream = gmalloc(SKSE_TR_STREAM_BYTES);
    if (!path_ptr || !stream) {
        if (path_ptr) gfree(path_ptr);
        if (stream) gfree(stream);
        return 0;
    }
    memset(MEM + stream, 0, SKSE_TR_STREAM_BYTES);
    uint32_t ctor_args[3] = { path_ptr, 0, 0 };
    guest_call_thiscall(c, SKSE_TR_STREAM_CTOR, stream, 3, ctor_args);

    int valid = (guest_call_thiscall(c, SKSE_TR_STREAM_VALID, stream, 0, NULL) & 0xFFu) != 0;
    int loaded = 0;
    if (valid)
        loaded = (int)tr_stream_read_all(c, stream, SKSE_TR_MAX_FILE, out, out_len);

    if (tr_fn_ready(SKSE_TR_STREAM_DTOR))
        guest_call_thiscall(c, SKSE_TR_STREAM_DTOR, stream, 0, NULL);
    gfree(stream);
    gfree(path_ptr);
    return loaded;
}

static int tr_read_loose(const char *rel_path, uint8_t **out, size_t *out_len) {
    char host_path[2048];
    host_path[0] = 0;
    host_vfs_resolve_read(rel_path, host_path, sizeof host_path);
    if (!host_path[0]) return 0;
    FILE *fp = fopen(host_path, "rb");
    if (!fp) return 0;
    uint8_t *data = NULL;
    size_t len = 0;
    if (fseek(fp, 0, SEEK_END) == 0) {
        long end = ftell(fp);
        if (end > 0 && (unsigned long)end <= SKSE_TR_MAX_FILE && fseek(fp, 0, SEEK_SET) == 0) {
            data = (uint8_t *)malloc((size_t)end);
            if (data) {
                len = fread(data, 1, (size_t)end, fp);
                if (len != (size_t)end) {
                    free(data);
                    data = NULL;
                    len = 0;
                }
            }
        }
    } else {
        // Non-seekable fallback: read in bounded chunks.
        size_t cap = 0;
        for (;;) {
            size_t room = (cap < SKSE_TR_MAX_FILE) ? (cap ? cap * 2u : 4096u) : 0;
            if (room > SKSE_TR_MAX_FILE) room = SKSE_TR_MAX_FILE;
            if (room <= len) break;
            uint8_t *grown = (uint8_t *)realloc(data, room);
            if (!grown) break;
            data = grown;
            cap = room;
            size_t got = fread(data + len, 1, cap - len, fp);
            len += got;
            if (got == 0) break;
        }
    }
    fclose(fp);
    if (!data || !len) {
        free(data);
        return 0;
    }
    *out = data;
    *out_len = len;
    return 1;
}

static uint32_t tr_hash(CPU *c, uint32_t key_ptr, int use_game_crc) {
    if (use_game_crc) {
        uint32_t out = gmalloc(4);
        if (out) {
            P32(out, 0);
            uint32_t args[2] = { out, key_ptr };
            guest_call_cdecl(c, SKSE_TR_CRC4, 2, args);
            uint32_t h = G32(out);
            gfree(out);
            return h;
        }
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (int i = 0; i < 4; ++i) {
        crc ^= (key_ptr >> (8u * (uint32_t)i)) & 0xFFu;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static uint32_t tr_table_alloc(CPU *c, uint32_t size, int use_game_heap) {
    if (use_game_heap) {
        uint32_t args[3] = { size, 0, 0 };
        uint32_t p = guest_call_thiscall(c, SKSE_TR_HEAP_ALLOC, SKSE_TR_FORM_HEAP, 3, args);
        if (p) return p;
    }
    return gmalloc(size);
}

static void tr_table_free(CPU *c, uint32_t ptr, int use_game_heap) {
    if (!ptr) return;
    if (use_game_heap) {
        uint32_t args[2] = { ptr, 0 };
        guest_call_thiscall(c, SKSE_TR_HEAP_FREE, SKSE_TR_FORM_HEAP, 2, args);
    } else {
        gfree(ptr);
    }
}

static uint32_t tr_table_sentinel(uint32_t table) {
    uint32_t sentinel = G32(table + 0x10u);
    if (!sentinel) {
        sentinel = gmalloc(SKSE_TR_ENTRY_BYTES);
        if (sentinel) {
            memset(MEM + sentinel, 0, SKSE_TR_ENTRY_BYTES);
            P32(table + 0x10u, sentinel);
        }
    }
    return sentinel;
}

static uint32_t tr_next_free_slot(uint32_t table) {
    uint32_t free_count = G32(table + 0x08u);
    uint32_t size = G32(table + 0x04u);
    uint32_t entries = G32(table + 0x18u);
    if (!free_count || !size || !entries) return 0;
    uint32_t offset = G32(table + 0x0Cu);
    for (uint32_t probe = 0; probe < size; ++probe) {
        offset = (size - 1u) & (offset - 1u);
        uint32_t entry = entries + SKSE_TR_ENTRY_BYTES * offset;
        if (G32(entry + 0x08u) == 0) {
            P32(table + 0x0Cu, offset);
            P32(table + 0x08u, free_count - 1u);
            return entry;
        }
    }
    return 0;
}

static int tr_table_insert_once(CPU *c, uint32_t table, uint32_t key, uint32_t translation,
                                uint32_t sentinel, uint32_t hash, int use_game_heap,
                                int use_game_crc) {
    uint32_t entries = G32(table + 0x18u);
    uint32_t size = G32(table + 0x04u);
    if (!entries || !size) return SKSE_TR_INSERT_FULL;
    uint32_t target = entries + SKSE_TR_ENTRY_BYTES * (hash & (size - 1u));
    if (G32(target + 0x08u) == 0) {
        P32(target, key);
        P32(target + 0x04u, translation);
        P32(target + 0x08u, sentinel);
        P32(table + 0x08u, G32(table + 0x08u) - 1u);
        return SKSE_TR_INSERT_OK;
    }

    uint32_t scan = target;
    for (uint32_t guard = 0; guard <= size; ++guard) {
        if (G32(scan) == key) return SKSE_TR_INSERT_DUP;
        scan = G32(scan + 0x08u);
        if (scan == sentinel) break;
    }

    uint32_t free_entry = tr_next_free_slot(table);
    if (!free_entry) return SKSE_TR_INSERT_FULL;

    uint32_t resident_key = G32(target);
    uint32_t resident_hash = tr_hash(c, resident_key, use_game_crc);
    uint32_t owner = entries + SKSE_TR_ENTRY_BYTES * (resident_hash & (size - 1u));
    if (owner == target) {
        P32(free_entry, key);
        P32(free_entry + 0x04u, translation);
        P32(free_entry + 0x08u, G32(target + 0x08u));
        P32(target + 0x08u, free_entry);
        return SKSE_TR_INSERT_OK;
    }

    uint32_t prev = owner;
    uint32_t limit = size + 1u;
    while (G32(prev + 0x08u) != target && G32(prev + 0x08u) != sentinel && --limit)
        prev = G32(prev + 0x08u);
    if (G32(prev + 0x08u) != target) return SKSE_TR_INSERT_FULL;

    P32(free_entry, G32(target));
    P32(free_entry + 0x04u, G32(target + 0x04u));
    P32(free_entry + 0x08u, G32(target + 0x08u));
    P32(prev + 0x08u, free_entry);
    P32(target, key);
    P32(target + 0x04u, translation);
    P32(target + 0x08u, sentinel);
    return SKSE_TR_INSERT_OK;
}

static int tr_table_copy_entry(CPU *c, uint32_t table, uint32_t src,
                               int use_game_heap, int use_game_crc) {
    uint32_t entries = G32(table + 0x18u);
    uint32_t size = G32(table + 0x04u);
    uint32_t sentinel = G32(table + 0x10u);
    if (!entries || !size) return 0;
    uint32_t key = G32(src);
    uint32_t translation = G32(src + 0x04u);
    uint32_t hash = tr_hash(c, key, use_game_crc);
    uint32_t target = entries + SKSE_TR_ENTRY_BYTES * (hash & (size - 1u));
    if (G32(target + 0x08u) == 0) {
        P32(target, key);
        P32(target + 0x04u, translation);
        P32(target + 0x08u, sentinel);
        P32(table + 0x08u, G32(table + 0x08u) - 1u);
        return 1;
    }
    uint32_t free_entry = tr_next_free_slot(table);
    if (!free_entry) return 0;
    uint32_t resident_key = G32(target);
    uint32_t resident_hash = tr_hash(c, resident_key, use_game_crc);
    uint32_t owner = entries + SKSE_TR_ENTRY_BYTES * (resident_hash & (size - 1u));
    if (owner == target) {
        P32(free_entry, key);
        P32(free_entry + 0x04u, translation);
        P32(free_entry + 0x08u, G32(target + 0x08u));
        P32(target + 0x08u, free_entry);
        return 1;
    }
    uint32_t prev = owner;
    uint32_t limit = size + 1u;
    while (G32(prev + 0x08u) != target && G32(prev + 0x08u) != sentinel && --limit)
        prev = G32(prev + 0x08u);
    if (G32(prev + 0x08u) != target) return 0;
    P32(free_entry, G32(target));
    P32(free_entry + 0x04u, G32(target + 0x04u));
    P32(free_entry + 0x08u, G32(target + 0x08u));
    P32(prev + 0x08u, free_entry);
    P32(target, key);
    P32(target + 0x04u, translation);
    P32(target + 0x08u, sentinel);
    return 1;
}

static int tr_table_grow(CPU *c, uint32_t table, int use_game_heap, int use_game_crc) {
    uint32_t old_size = G32(table + 0x04u);
    uint32_t old_entries = G32(table + 0x18u);
    if (old_size > 0x100000u) return 0;
    uint32_t new_size = old_size ? old_size * 2u : 8u;
    if (new_size <= old_size) return 0;
    if ((uint64_t)new_size * SKSE_TR_ENTRY_BYTES > SKSE_TR_MAX_FILE) return 0;
    uint32_t new_entries = tr_table_alloc(c, new_size * SKSE_TR_ENTRY_BYTES, use_game_heap);
    if (!new_entries) return 0;
    memset(MEM + new_entries, 0, (size_t)new_size * SKSE_TR_ENTRY_BYTES);
    P32(table + 0x18u, new_entries);
    P32(table + 0x04u, new_size);
    P32(table + 0x08u, new_size);
    P32(table + 0x0Cu, new_size);
    tr_table_sentinel(table);
    if (old_size && old_entries) {
        for (uint32_t i = 0; i < old_size; ++i) {
            uint32_t src = old_entries + SKSE_TR_ENTRY_BYTES * i;
            if (G32(src + 0x08u) != 0)
                tr_table_copy_entry(c, table, src, use_game_heap, use_game_crc);
        }
        tr_table_free(c, old_entries, use_game_heap);
    }
    return 1;
}

static int tr_table_add(CPU *c, uint32_t table, uint32_t key, uint32_t translation,
                        int use_game_heap, int use_game_crc) {
    if (!tr_table_sentinel(table)) return 0;
    uint32_t hash = tr_hash(c, key, use_game_crc);
    for (int attempt = 0; attempt < 32; ++attempt) {
        uint32_t sentinel = G32(table + 0x10u);
        int result = tr_table_insert_once(c, table, key, translation, sentinel, hash,
                                          use_game_heap, use_game_crc);
        if (result == SKSE_TR_INSERT_OK) return 1;
        if (result == SKSE_TR_INSERT_DUP) return 0;
        if (!tr_table_grow(c, table, use_game_heap, use_game_crc)) return 0;
    }
    return 0;
}

static uint32_t tr_cache_wide(CPU *c, const uint16_t *text, size_t count) {
    if (!tr_fn_ready(SKSE_TR_CACHED_WIDE)) return 0;
    uint32_t in = tr_guest_wide(text, count);
    uint32_t out = gmalloc(4);
    if (!in || !out) {
        if (in) gfree(in);
        if (out) gfree(out);
        return 0;
    }
    P32(out, 0);
    uint32_t args[2] = { out, in };
    guest_call_cdecl(c, SKSE_TR_CACHED_WIDE, 2, args);
    uint32_t result = G32(out);
    gfree(out);
    if (!result) {
        gfree(in);
        return 0;
    }
    if (result != in) gfree(in);
    return result;
}

static int tr_parse_and_add(CPU *c, uint32_t translator, const uint8_t *data, size_t len) {
    if (len < 4u || data[0] != 0xFFu || data[1] != 0xFEu) return 0;
    size_t units = (len - 2u) / 2u;
    uint16_t *text = (uint16_t *)malloc(units * sizeof *text);
    if (!text) return 0;
    for (size_t i = 0; i < units; ++i)
        text[i] = (uint16_t)((uint16_t)data[2u + 2u * i] | ((uint16_t)data[3u + 2u * i] << 8));

    uint32_t table = translator + SKSE_TR_TRANSLATOR_TABLE;
    int use_game_heap = tr_fn_ready(SKSE_TR_HEAP_ALLOC) && tr_fn_ready(SKSE_TR_HEAP_FREE);
    int use_game_crc = tr_fn_ready(SKSE_TR_CRC4);
    int added = 0;
    size_t pos = 0;
    while (pos < units) {
        size_t start = pos;
        while (pos < units && text[pos] != 0x000Au) ++pos;
        size_t end = pos;
        if (pos < units) ++pos;
        if (end > start && text[end - 1u] == 0x000Du) --end;
        size_t count = end - start;
        if (count < 4u || text[start] != 0x0024u) continue; // '$'
        size_t key_end = SIZE_MAX;
        for (size_t i = start + 1u; i < end; ++i)
            if (text[i] == 0x0009u) { key_end = i; break; }
        if (key_end == SIZE_MAX || key_end < start + 2u) continue;
        size_t val_start = key_end;
        while (val_start < end && text[val_start] == 0x0009u) ++val_start;
        if (val_start >= end) continue;

        uint32_t key = tr_cache_wide(c, text + start, key_end - start);
        if (!key) continue;
        uint32_t translation = tr_cache_wide(c, text + val_start, end - val_start);
        if (!translation) continue;
        if (tr_table_add(c, table, key, translation, use_game_heap, use_game_crc)) ++added;
    }
    free(text);
    return added;
}

static int tr_valid_stem(const char *stem) {
    if (!stem) return 0;
    size_t len = strlen(stem);
    if (len == 0u || len >= 200u) return 0;
    for (size_t i = 0; i < len; ++i) {
        char ch = stem[i];
        if (ch == '/' || ch == '\\' || ch == ':') return 0;
    }
    if (strstr(stem, "..")) return 0;
    return 1;
}

static int tr_read_language(CPU *c, const char *stem, const char *language,
                            uint8_t **out, size_t *out_len) {
    char resource_path[256];
    char loose_path[256];
    int rn = snprintf(resource_path, sizeof resource_path,
                      "Interface\\Translations\\%s_%s.txt", stem, language);
    int ln = snprintf(loose_path, sizeof loose_path,
                      "Interface/Translations/%s_%s.txt", stem, language);
    if (rn <= 0 || (size_t)rn >= sizeof resource_path ||
        ln <= 0 || (size_t)ln >= sizeof loose_path)
        return 0;
    if (tr_read_resource(c, resource_path, out, out_len)) return 1;
    return tr_read_loose(loose_path, out, out_len);
}

static void tr_load_mod(CPU *c, uint32_t translator, const char *stem, const char *language) {
    if (!tr_valid_stem(stem) || !language || !language[0]) return;
    const char *loaded_language = language;
    uint8_t *data = NULL;
    size_t len = 0;
    int have = tr_read_language(c, stem, language, &data, &len);
    if (!have && strcasecmp(language, "ENGLISH") != 0) {
        have = tr_read_language(c, stem, "ENGLISH", &data, &len);
        if (have) loaded_language = "ENGLISH";
    }
    if (!have) return;
    int added = tr_parse_and_add(c, translator, data, len);
    free(data);
    if (skse_trace && added > 0)
        fprintf(stderr, "[skse] %s_%s: %d translations\n", stem, loaded_language, added);
}

static void tr_strip_plugin_ext(const char *name, char *stem, size_t cap) {
    if (!stem || cap == 0u) return;
    stem[0] = '\0';
    if (!name) return;
    size_t n = strlen(name);
    if (n >= cap) n = cap - 1u;
    memcpy(stem, name, n);
    stem[n] = '\0';
    if (n >= 4u) {
        const char *ext = stem + n - 4u;
        if (!strcasecmp(ext, ".esp") || !strcasecmp(ext, ".esm") || !strcasecmp(ext, ".esl"))
            stem[n - 4u] = '\0';
    }
}

static int tr_active_table_ready(uint32_t *mods, uint32_t *count) {
    if (!MEM) return 0;
    uint32_t dh = G32(SKSE_TR_DATA_HANDLER_PTR);
    if (!tr_guest_ok(dh, SKSE_TR_DATA_HANDLER_MOD_COUNT + 4u)) return 0;
    uint32_t n = G32(dh + SKSE_TR_DATA_HANDLER_MOD_COUNT);
    if (n == 0u || n > SKSE_TR_MAX_PLUGINS) return 0;
    uint32_t table = dh + SKSE_TR_DATA_HANDLER_MODS;
    if (!tr_guest_ok(table, n * 4u)) return 0;
    if (mods) *mods = table;
    if (count) *count = n;
    return 1;
}

static void tr_load_active_mods(CPU *c, uint32_t translator, const char *language) {
    uint32_t mods = 0, count = 0;
    if (tr_active_table_ready(&mods, &count)) {
        int saw_skyui = 0;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t mod = G32(mods + i * 4u);
            char name[SKSE_TR_MAX_PLUGIN_NAME];
            if (!tr_guest_ok(mod, SKSE_TR_MODINFO_NAME + 1u)) continue;
            if (!tr_guest_cstr_copy(mod + SKSE_TR_MODINFO_NAME, name, sizeof name) || !name[0])
                continue;
            char stem[SKSE_TR_MAX_PLUGIN_NAME];
            tr_strip_plugin_ext(name, stem, sizeof stem);
            if (!stem[0]) continue;
            tr_load_mod(c, translator, stem, language);
            if (!strcasecmp(stem, "SkyUI")) saw_skyui = 1;
        }
        if (!saw_skyui) tr_load_mod(c, translator, "SkyUI", language);
        g_tr_mods_loaded = 1;
    } else {
        tr_load_mod(c, translator, "SkyUI", language);
    }
}

void skse_translate(CPU *c, uint32_t loader) {
    if (!c || !loader) return;
    uint32_t state_bag = G32(loader + SKSE_TR_LOADER_STATE_BAG);
    if (!state_bag) return;
    uint32_t vtable = G32(state_bag);
    if (!vtable) return;
    uint32_t get_state = G32(vtable + 4u * 3u); // GFxStateBag::GetStateAddRef vtable slot
    if (!get_state) return;
    uint32_t type = SKSE_TR_STATE_TRANSLATOR;
    uint32_t translator = guest_call_thiscall(c, get_state, state_bag, 1, &type);
    if (!translator) return;
    if (!tr_fn_ready(SKSE_TR_CACHED_WIDE)) return;
    if (translator != g_tr_translator) {
        g_tr_translator = translator;
        g_tr_mods_loaded = 0;
    }
    char language[64];
    if (!tr_language(c, language, sizeof language)) return;
    tr_load_active_mods(c, translator, language);
}

void skse_translate_deferred(CPU *c) {
    if (!c || !g_tr_translator || g_tr_mods_loaded || !tr_fn_ready(SKSE_TR_CACHED_WIDE)) return;
    uint32_t mods = 0, count = 0;
    if (!tr_active_table_ready(&mods, &count)) return;
    char language[64];
    if (!tr_language(c, language, sizeof language)) return;
    tr_load_active_mods(c, g_tr_translator, language);
}
#endif
