// Read-only, bounds-checked parser for Skyrim Classic / LE saves (.ess) and MacBeth SKSE sidecars.
#include "skyrim_save_reader.h"
#include "skse_sidecar_format.h"
#include "skyrim_pex.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define ESS_MAGIC              "TESV_SAVEGAME"
#define ESS_MAGIC_LEN          13u
#define ESS_MAX_SHOT_DIM       8192u
#define ESS_MAX_HEADER_SIZE    (64u * 1024u)
#define ESS_MAX_PLUGIN_BYTES   (1024u * 1024u)
#define ESS_MAX_FILE_SIZE      (512u * 1024u * 1024u)
#define ESS_MAX_FORM_IDS       (16u * 1024u * 1024u)
#define ESS_MAX_SCRIPTS        200000u
#define ESS_MAX_INSTANCES      500000u
#define ESS_MAX_REFS           500000u
#define ESS_MAX_ARRAYS         500000u
#define ESS_MAX_ACTIVES        100000u
#define ESS_MAX_VARS_PER_OBJ   65536u
#define ESS_MAX_FRAMES         1024u
#define ESS_MAX_VAR_RT_ENTRIES 200000u

static void save_set_err(SkyrimSaveError *err, SkyrimSaveErrorCode code,
                         const char *section, uint64_t offset, int partial,
                         const char *fmt, ...) {
    if (!err) return;
    err->code = code;
    snprintf(err->section, sizeof err->section, "%s", section ? section : "");
    err->offset = offset;
    err->partial_usable = partial ? 1 : 0;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof err->message, fmt, ap);
    va_end(ap);
}

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int err;
} EssReader;

static int ess_need(const EssReader *r, size_t n) {
    return !r->err && n <= r->len - r->pos;
}

static uint8_t ess_u8(EssReader *r) {
    if (!ess_need(r, 1)) { r->err = 1; return 0; }
    return r->buf[r->pos++];
}

static uint16_t ess_u16le(EssReader *r) {
    if (!ess_need(r, 2)) { r->err = 1; return 0; }
    uint16_t v = (uint16_t)((uint16_t)r->buf[r->pos] | ((uint16_t)r->buf[r->pos + 1] << 8));
    r->pos += 2;
    return v;
}

static uint32_t ess_u32le(EssReader *r) {
    if (!ess_need(r, 4)) { r->err = 1; return 0; }
    uint32_t v = (uint32_t)r->buf[r->pos] |
                 ((uint32_t)r->buf[r->pos + 1] << 8) |
                 ((uint32_t)r->buf[r->pos + 2] << 16) |
                 ((uint32_t)r->buf[r->pos + 3] << 24);
    r->pos += 4;
    return v;
}

static uint64_t ess_u64le(EssReader *r) {
    uint64_t lo = ess_u32le(r);
    uint64_t hi = ess_u32le(r);
    return lo | (hi << 32);
}

static float ess_f32le(EssReader *r) {
    uint32_t bits = ess_u32le(r);
    float f = 0.0f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static void ess_skip(EssReader *r, size_t n) {
    if (!ess_need(r, n)) { r->err = 1; return; }
    r->pos += n;
}

// Convert Windows-1252 / Latin-1 / arbitrary bytes safely into valid UTF-8.
static char *ess_dup_sanitized_utf8(const uint8_t *src, size_t len) {
    // Fast check: if already valid UTF-8 without NUL bytes, copy as-is.
    int valid_utf8 = 1;
    for (size_t i = 0; i < len; ) {
        uint8_t c = src[i];
        if (c == 0) { valid_utf8 = 0; break; }
        if (c < 0x80) { i++; continue; }
        if ((c & 0xE0) == 0xC0 && i + 1 < len && (src[i + 1] & 0xC0) == 0x80 && c >= 0xC2) {
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len &&
                   (src[i + 1] & 0xC0) == 0x80 && (src[i + 2] & 0xC0) == 0x80) {
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len && c <= 0xF4 &&
                   (src[i + 1] & 0xC0) == 0x80 && (src[i + 2] & 0xC0) == 0x80 &&
                   (src[i + 3] & 0xC0) == 0x80) {
            i += 4;
        } else {
            valid_utf8 = 0;
            break;
        }
    }
    if (valid_utf8) {
        char *out = malloc(len + 1);
        if (!out) return NULL;
        if (len) memcpy(out, src, len);
        out[len] = '\0';
        return out;
    }
    // Transcode Latin-1 bytes to UTF-8 (max 2 bytes per byte), replacing NUL with space.
    char *out = malloc(len * 2 + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (c == 0) {
            out[j++] = ' ';
        } else if (c < 0x80) {
            out[j++] = (char)c;
        } else {
            out[j++] = (char)(0xC0u | (c >> 6));
            out[j++] = (char)(0x80u | (c & 0x3Fu));
        }
    }
    out[j] = '\0';
    return out;
}

static char *ess_read_wstr(EssReader *r) {
    uint16_t n = ess_u16le(r);
    if (!ess_need(r, n)) { r->err = 1; return NULL; }
    char *s = ess_dup_sanitized_utf8(r->buf + r->pos, n);
    r->pos += n;
    if (!s) r->err = 1;
    return s;
}

static int parse_header_from_reader(EssReader *r, uint64_t file_size,
                                    SkyrimSaveHeader *out, size_t *out_after_plugins,
                                    SkyrimSaveError *err) {
    memset(out, 0, sizeof *out);
    out->file_size = file_size;

    if (!ess_need(r, ESS_MAGIC_LEN + 4)) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "header", 0, 0,
                     "File is too short to be a Skyrim save (< 17 bytes).");
        return 0;
    }
    if (memcmp(r->buf, ESS_MAGIC, ESS_MAGIC_LEN) != 0) {
        save_set_err(err, SKYRIM_SAVE_ERR_INVALID_MAGIC, "header", 0, 0,
                     "Invalid save signature (expected TESV_SAVEGAME).");
        return 0;
    }
    r->pos = ESS_MAGIC_LEN;

    uint32_t header_size = ess_u32le(r);
    size_t hdr_start = r->pos;
    if (header_size == 0 || header_size > ESS_MAX_HEADER_SIZE) {
        save_set_err(err, SKYRIM_SAVE_ERR_INVALID_FORMAT, "header", 13, 0,
                     "Invalid header size (%u bytes).", header_size);
        return 0;
    }
    if (!ess_need(r, header_size)) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "header", hdr_start, 0,
                     "Header extends beyond end of file (need %u bytes).", header_size);
        return 0;
    }
    size_t hdr_end = hdr_start + header_size;

    out->save_version = ess_u32le(r);
    if (out->save_version != 9u) {
        if (out->save_version == 12u) {
            save_set_err(err, SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION, "header", hdr_start, 0,
                         "Skyrim Special Edition / Anniversary Edition (save version 12) is not supported; "
                         "only Skyrim Classic / Legendary Edition (version 9) is supported.");
        } else {
            save_set_err(err, SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION, "header", hdr_start, 0,
                         "Unsupported Skyrim save version %u (expected 9 for Classic / LE).",
                         out->save_version);
        }
        return 0;
    }

    out->save_number = ess_u32le(r);
    out->player_name = ess_read_wstr(r);
    out->player_level = ess_u32le(r);
    out->player_location = ess_read_wstr(r);
    out->game_date = ess_read_wstr(r);
    out->player_race = ess_read_wstr(r);
    out->player_sex = ess_u16le(r);
    out->current_exp = ess_f32le(r);
    out->required_exp = ess_f32le(r);
    out->filetime = ess_u64le(r);
    out->screenshot_width = ess_u32le(r);
    out->screenshot_height = ess_u32le(r);

    if (r->err || r->pos > hdr_end) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "header", r->pos, 0,
                     "Truncated or malformed save header fields.");
        skyrim_save_free_header(out);
        return 0;
    }

    // Validate screenshot dimensions and bounds with overflow checks.
    if (out->screenshot_width > ESS_MAX_SHOT_DIM || out->screenshot_height > ESS_MAX_SHOT_DIM) {
        save_set_err(err, SKYRIM_SAVE_ERR_INVALID_FORMAT, "screenshot", hdr_end, 1,
                     "Invalid screenshot dimensions (%ux%u).",
                     out->screenshot_width, out->screenshot_height);
        skyrim_save_free_header(out);
        return 0;
    }
    uint64_t shot_px = 0, shot_bytes = 0;
    if (__builtin_mul_overflow((uint64_t)out->screenshot_width,
                               (uint64_t)out->screenshot_height, &shot_px) ||
        __builtin_mul_overflow(shot_px, (uint64_t)3u, &shot_bytes)) {
        save_set_err(err, SKYRIM_SAVE_ERR_OVERFLOW, "screenshot", hdr_end, 0,
                     "Screenshot size calculation overflowed.");
        skyrim_save_free_header(out);
        return 0;
    }
    if ((uint64_t)hdr_end + shot_bytes > file_size) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "screenshot", hdr_end, 0,
                     "Screenshot data extends beyond end of file (%llu bytes at 0x%llx).",
                     (unsigned long long)shot_bytes, (unsigned long long)hdr_end);
        skyrim_save_free_header(out);
        return 0;
    }

    out->screenshot_offset = (uint64_t)hdr_end;
    out->screenshot_size = shot_bytes;

    // For header-only reads using a partial buffer, stop here if buffer ends before plugin section.
    size_t after_shot = hdr_end + (size_t)shot_bytes;
    if (after_shot > r->len) {
        if (out_after_plugins) *out_after_plugins = after_shot;
        return 1;
    }
    r->pos = after_shot;

    if (!ess_need(r, 5)) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "pluginInfo", r->pos, 1,
                     "Truncated before form version and plugin info section.");
        return 0;
    }
    out->form_version = ess_u8(r);
    uint32_t plugin_info_size = ess_u32le(r);
    size_t p_start = r->pos;
    if (plugin_info_size == 0 || plugin_info_size > ESS_MAX_PLUGIN_BYTES || !ess_need(r, plugin_info_size)) {
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "pluginInfo", p_start, 1,
                     "Plugin info section size (%u) is invalid or truncated.", plugin_info_size);
        return 0;
    }
    size_t p_end = p_start + plugin_info_size;
    uint8_t pcount = ess_u8(r);
    out->plugin_count = pcount;
    if (pcount > 0) {
        out->plugins = calloc(pcount, sizeof(char *));
        if (!out->plugins) {
            save_set_err(err, SKYRIM_SAVE_ERR_OOM, "pluginInfo", r->pos, 0, "Out of memory.");
            skyrim_save_free_header(out);
            return 0;
        }
        for (uint8_t i = 0; i < pcount; i++) {
            uint16_t plen = ess_u16le(r);
            if (r->err || r->pos + plen > p_end) {
                save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "pluginInfo", r->pos, 1,
                             "Truncated plugin entry %u in plugin list.", (unsigned)i);
                return 0;
            }
            out->plugins[i] = ess_dup_sanitized_utf8(r->buf + r->pos, plen);
            r->pos += plen;
            if (!out->plugins[i]) {
                save_set_err(err, SKYRIM_SAVE_ERR_OOM, "pluginInfo", r->pos, 0, "Out of memory.");
                skyrim_save_free_header(out);
                return 0;
            }
        }
    }
    r->pos = p_end;
    if (out_after_plugins) *out_after_plugins = p_end;
    return 1;
}

void skyrim_save_free_header(SkyrimSaveHeader *hdr) {
    if (!hdr) return;
    free(hdr->player_name);
    free(hdr->player_location);
    free(hdr->game_date);
    free(hdr->player_race);
    if (hdr->plugins) {
        for (uint32_t i = 0; i < hdr->plugin_count; i++) free(hdr->plugins[i]);
        free(hdr->plugins);
    }
    memset(hdr, 0, sizeof *hdr);
}

int skyrim_save_read_header(const char *path, SkyrimSaveHeader *out, SkyrimSaveError *err) {
    if (err) memset(err, 0, sizeof *err);
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!path || !path[0]) {
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Empty save path.");
        return 0;
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Unable to open save file.");
        return 0;
    }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size < 0) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Unable to stat save file.");
        return 0;
    }
    uint64_t fsize = (uint64_t)st.st_size;
    if (fsize < ESS_MAGIC_LEN + 4) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "header", 0, 0,
                     "File is too small to be a valid Skyrim save (%llu bytes).",
                     (unsigned long long)fsize);
        return 0;
    }

    // Read only the first chunk for fast save-list discovery (header + screenshot check).
    uint8_t prefix[65536];
    size_t want = fsize < sizeof prefix ? (size_t)fsize : sizeof prefix;
    size_t got = fread(prefix, 1, want, fp);
    if (got < ESS_MAGIC_LEN + 4) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "header", 0, 0, "Failed to read save header.");
        return 0;
    }

    EssReader r = {prefix, got, 0, 0};
    size_t after_shot = 0;
    int ok = parse_header_from_reader(&r, fsize, out, &after_shot, err);
    if (!ok) {
        fclose(fp);
        return 0;
    }

    // If plugin info was beyond the initial 64 KiB prefix (typical because of the RGB screenshot),
    // seek directly to it and read just the plugin section.
    if (out->plugin_count == 0 && out->screenshot_offset + out->screenshot_size + 5 <= fsize &&
        out->screenshot_offset + out->screenshot_size + 5 > got) {
        uint64_t p_off = out->screenshot_offset + out->screenshot_size;
        if (fseeko(fp, (off_t)p_off, SEEK_SET) == 0) {
            uint8_t phdr[5];
            if (fread(phdr, 1, 5, fp) == 5) {
                out->form_version = phdr[0];
                uint32_t psz = (uint32_t)phdr[1] | ((uint32_t)phdr[2] << 8) |
                               ((uint32_t)phdr[3] << 16) | ((uint32_t)phdr[4] << 24);
                if (psz > 0 && psz <= ESS_MAX_PLUGIN_BYTES && p_off + 5 + psz <= fsize) {
                    uint8_t *pbuf = malloc(psz);
                    if (pbuf && fread(pbuf, 1, psz, fp) == psz) {
                        EssReader pr = {pbuf, psz, 0, 0};
                        uint8_t pcount = ess_u8(&pr);
                        out->plugin_count = pcount;
                        if (pcount > 0) {
                            out->plugins = calloc(pcount, sizeof(char *));
                            if (out->plugins) {
                                for (uint8_t i = 0; i < pcount && !pr.err; i++) {
                                    uint16_t plen = ess_u16le(&pr);
                                    if (!ess_need(&pr, plen)) { pr.err = 1; break; }
                                    out->plugins[i] = ess_dup_sanitized_utf8(pr.buf + pr.pos, plen);
                                    pr.pos += plen;
                                }
                                if (pr.err) {
                                    save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "pluginInfo",
                                                 p_off + 5 + pr.pos, 1,
                                                 "Truncated plugin list in save file.");
                                    free(pbuf);
                                    fclose(fp);
                                    return 0;
                                }
                            }
                        }
                    }
                    free(pbuf);
                } else {
                    save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "pluginInfo", p_off + 1, 1,
                                 "Invalid or truncated pluginInfo size (%u).", psz);
                    fclose(fp);
                    return 0;
                }
            }
        }
    }

    fclose(fp);
    return 1;
}

int skyrim_save_read_screenshot(const char *path, const SkyrimSaveHeader *hdr,
                                uint8_t **out_rgb, size_t *out_len, SkyrimSaveError *err) {
    if (out_rgb) *out_rgb = NULL;
    if (out_len) *out_len = 0;
    if (!path || !hdr || !out_rgb || !out_len) return 0;
    if (hdr->screenshot_width == 0 || hdr->screenshot_height == 0 || hdr->screenshot_size == 0) {
        return 0;
    }
    if (hdr->screenshot_width > ESS_MAX_SHOT_DIM || hdr->screenshot_height > ESS_MAX_SHOT_DIM ||
        hdr->screenshot_size > (size_t)ESS_MAX_SHOT_DIM * ESS_MAX_SHOT_DIM * 3u) {
        save_set_err(err, SKYRIM_SAVE_ERR_INVALID_FORMAT, "screenshot", hdr->screenshot_offset, 0,
                     "Screenshot size exceeds safety limit.");
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "screenshot", hdr->screenshot_offset, 0,
                     "Unable to open save file for screenshot.");
        return 0;
    }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 ||
        hdr->screenshot_offset + hdr->screenshot_size > (uint64_t)st.st_size) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "screenshot", hdr->screenshot_offset, 0,
                     "Screenshot extends beyond end of file.");
        return 0;
    }
    if (fseeko(fp, (off_t)hdr->screenshot_offset, SEEK_SET) != 0) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_IO, "screenshot", hdr->screenshot_offset, 0,
                     "Seek failed reading screenshot.");
        return 0;
    }
    uint8_t *buf = malloc((size_t)hdr->screenshot_size);
    if (!buf) {
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_OOM, "screenshot", hdr->screenshot_offset, 0,
                     "Out of memory allocating screenshot buffer.");
        return 0;
    }
    if (fread(buf, 1, (size_t)hdr->screenshot_size, fp) != (size_t)hdr->screenshot_size) {
        free(buf);
        fclose(fp);
        save_set_err(err, SKYRIM_SAVE_ERR_TRUNCATED, "screenshot", hdr->screenshot_offset, 0,
                     "Short read extracting screenshot.");
        return 0;
    }
    fclose(fp);
    *out_rgb = buf;
    *out_len = (size_t)hdr->screenshot_size;
    return 1;
}

static int skip_vm_var(EssReader *r, uint16_t *out_obj_type_idx, uint32_t *out_id) {
    if (out_obj_type_idx) *out_obj_type_idx = 0;
    if (out_id) *out_id = 0;
    uint8_t vt = ess_u8(r);
    if (r->err) return 0;
    switch (vt) {
    case 0: /* Null */
        ess_skip(r, 4);
        break;
    case 1: { /* Object */
        uint16_t t = ess_u16le(r);
        uint32_t id = ess_u32le(r);
        if (out_obj_type_idx) *out_obj_type_idx = t;
        if (out_id) *out_id = id;
        break;
    }
    case 2: /* String */
        ess_skip(r, 2);
        break;
    case 3: /* Int */
    case 4: /* Float */
    case 5: /* Bool */
        ess_skip(r, 4);
        break;
    case 11: { /* Object array */
        uint16_t t = ess_u16le(r);
        uint32_t id = ess_u32le(r);
        if (out_obj_type_idx) *out_obj_type_idx = t;
        if (out_id) *out_id = id;
        break;
    }
    case 12: /* String array */
    case 13: /* Int array */
    case 14: /* Float array */
    case 15: /* Bool array */
        ess_skip(r, 4);
        break;
    default:
        r->err = 1;
        return 0;
    }
    return !r->err;
}

static int read_op_arg(EssReader *r, uint8_t *out_type, uint32_t *out_val) {
    uint8_t t = ess_u8(r);
    if (r->err) return 0;
    uint32_t v = 0;
    switch (t) {
    case 0: break;
    case 1: case 2: v = ess_u16le(r); break;
    case 3: case 4: v = ess_u32le(r); break;
    case 5: v = ess_u8(r); break;
    default: r->err = 1; return 0;
    }
    *out_type = t;
    *out_val = v;
    return !r->err;
}

static uint64_t ess_hash_arg(uint64_t h, const SkyrimSaveData *data, uint8_t t, uint32_t v) {
    h = skyrim_papyrus_fnv1a_u8(h, t);
    if (t == 1 || t == 2) {
        h = skyrim_papyrus_fnv1a_lower_str(h, skyrim_save_string(data, v));
    } else if (t == 3 || t == 4) {
        h = skyrim_papyrus_fnv1a_u32(h, v);
    } else if (t == 5) {
        h = skyrim_papyrus_fnv1a_u8(h, v ? 1u : 0u);
    }
    return h;
}

static void record_var_runtime(SkyrimSaveData *data, uint32_t script_def_idx, uint32_t var_idx,
                               uint8_t vtype, uint16_t obj_type_idx, uint32_t obj_id) {
    if (vtype != 1 && vtype != 11) return;
    if (obj_id == 0 && obj_type_idx == 0) return;

    // Linear scan capped on recent entries is cheap because most vars are null;
    // keep a small bounded table to prevent unbounded memory growth.
    SkyrimSaveVarRuntimeInfo *slot = NULL;
    for (uint32_t i = 0; i < data->var_runtime_count; i++) {
        if (data->var_runtime[i].script_def_idx == script_def_idx &&
            data->var_runtime[i].var_idx == var_idx) {
            slot = &data->var_runtime[i];
            break;
        }
    }
    if (!slot) {
        if (data->var_runtime_count >= ESS_MAX_VAR_RT_ENTRIES) return;
        if (data->var_runtime_count == data->var_runtime_cap) {
            uint32_t ncap = data->var_runtime_cap ? data->var_runtime_cap * 2 : 256;
            if (ncap > ESS_MAX_VAR_RT_ENTRIES) ncap = ESS_MAX_VAR_RT_ENTRIES;
            SkyrimSaveVarRuntimeInfo *nv = realloc(data->var_runtime, ncap * sizeof *nv);
            if (!nv) return;
            data->var_runtime = nv;
            data->var_runtime_cap = ncap;
        }
        slot = &data->var_runtime[data->var_runtime_count++];
        memset(slot, 0, sizeof *slot);
        slot->script_def_idx = script_def_idx;
        slot->var_idx = var_idx;
    }

    if (vtype == 1) slot->non_null_object_count++;
    else slot->array_ref_count++;

    if (obj_type_idx != 0) {
        for (uint8_t k = 0; k < slot->runtime_type_count; k++) {
            if (slot->runtime_type_idxs[k] == obj_type_idx) return;
        }
        if (slot->runtime_type_count < 8) {
            slot->runtime_type_idxs[slot->runtime_type_count++] = obj_type_idx;
        }
    }
}

static uint32_t find_script_def_by_name_idx(const SkyrimSaveData *data, uint16_t name_idx) {
    for (uint32_t i = 0; i < data->script_count; i++) {
        if (data->scripts[i].name_idx == name_idx) return i;
    }
    return UINT32_MAX;
}

static int parse_papyrus_section(EssReader *r, SkyrimSaveData *out) {
    size_t pap_start = r->pos;
    if (!ess_need(r, 4)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus", r->pos, 1,
                     "Papyrus section header is truncated.");
        return 0;
    }
    out->papyrus_version = ess_u16le(r);
    if (out->papyrus_version != 4u) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_UNSUPPORTED_SECTION, "papyrus", pap_start, 1,
                     "Unsupported Papyrus section version %u (expected 4 for Skyrim LE).",
                     out->papyrus_version);
        snprintf(out->partial_note, sizeof out->partial_note,
                 "Papyrus section version %u is unsupported.", out->papyrus_version);
        return 0;
    }

    // String table (uint16 count, 0-based).
    uint16_t scnt = ess_u16le(r);
    out->string_count = scnt;
    if (scnt > 0) {
        out->strings = calloc(scnt, sizeof(char *));
        if (!out->strings) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.strings", r->pos, 1, "Out of memory.");
            return 0;
        }
        for (uint16_t i = 0; i < scnt; i++) {
            uint16_t slen = ess_u16le(r);
            if (!ess_need(r, slen)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.strings", r->pos, 1,
                             "Truncated Papyrus string %u of %u.", (unsigned)i, (unsigned)scnt);
                return 0;
            }
            out->strings[i] = ess_dup_sanitized_utf8(r->buf + r->pos, slen);
            r->pos += slen;
            if (!out->strings[i]) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.strings", r->pos, 1, "Out of memory.");
                return 0;
            }
        }
    }

    // [1] Script definitions.
    uint32_t script_cnt = ess_u32le(r);
    if (r->err || script_cnt > ESS_MAX_SCRIPTS || !ess_need(r, (size_t)script_cnt * 8u)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.scripts", r->pos, 1,
                     "Invalid or truncated script definition count (%u).", script_cnt);
        return 0;
    }
    if (script_cnt > 0) {
        out->scripts = calloc(script_cnt, sizeof *out->scripts);
        if (!out->scripts) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.scripts", r->pos, 1, "Out of memory.");
            return 0;
        }
        out->script_count = script_cnt;
        for (uint32_t i = 0; i < script_cnt; i++) {
            uint16_t sname = ess_u16le(r);
            uint16_t stype = ess_u16le(r);
            uint32_t vcnt = ess_u32le(r);
            if (r->err || sname >= out->string_count || stype >= out->string_count ||
                vcnt > ESS_MAX_VARS_PER_OBJ || !ess_need(r, (size_t)vcnt * 4u)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.scripts", r->pos, 1,
                             "Invalid script definition %u (name=%u type=%u vars=%u).",
                             i, sname, stype, vcnt);
                return 0;
            }
            out->scripts[i].name_idx = sname;
            out->scripts[i].type_idx = stype;
            if (vcnt > 0) {
                out->scripts[i].vars = calloc(vcnt, sizeof *out->scripts[i].vars);
                if (!out->scripts[i].vars) {
                    save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.scripts", r->pos, 1, "Out of memory.");
                    return 0;
                }
                out->scripts[i].var_count = vcnt;
                for (uint32_t v = 0; v < vcnt; v++) {
                    uint16_t vn = ess_u16le(r);
                    uint16_t vt = ess_u16le(r);
                    if (r->err || vn >= out->string_count || vt >= out->string_count) {
                        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.scripts",
                                     r->pos, 1, "Invalid script variable string index.");
                        return 0;
                    }
                    out->scripts[i].vars[v].name_idx = vn;
                    out->scripts[i].vars[v].type_idx = vt;
                }
            }
        }
    }

    // [2] Script instances (14 bytes each).
    uint32_t inst_cnt = ess_u32le(r);
    size_t inst_bytes = 0;
    if (r->err || inst_cnt > ESS_MAX_INSTANCES ||
        __builtin_mul_overflow((size_t)inst_cnt, (size_t)14u, &inst_bytes) ||
        !ess_need(r, inst_bytes)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.instances", r->pos, 1,
                     "Invalid or truncated script instance count (%u).", inst_cnt);
        return 0;
    }
    if (inst_cnt > 0) {
        out->instances = calloc(inst_cnt, sizeof *out->instances);
        if (!out->instances) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.instances", r->pos, 1, "Out of memory.");
            return 0;
        }
        out->instance_count = inst_cnt;
        for (uint32_t i = 0; i < inst_cnt; i++) {
            out->instances[i].id = ess_u32le(r);
            out->instances[i].script_name_idx = ess_u16le(r);
            out->instances[i].flags = ess_u16le(r);
            out->instances[i].alias_id = ess_u16le(r);
            out->instances[i].ref_id[0] = ess_u8(r);
            out->instances[i].ref_id[1] = ess_u8(r);
            out->instances[i].ref_id[2] = ess_u8(r);
            out->instances[i].unk_byte = ess_u8(r);
            uint32_t sd = find_script_def_by_name_idx(out, out->instances[i].script_name_idx);
            if (sd != UINT32_MAX) out->scripts[sd].instance_count++;
        }
    }

    // [3] References (6 bytes each).
    uint32_t ref_cnt = ess_u32le(r);
    size_t ref_bytes = 0;
    if (r->err || ref_cnt > ESS_MAX_REFS ||
        __builtin_mul_overflow((size_t)ref_cnt, (size_t)6u, &ref_bytes) ||
        !ess_need(r, ref_bytes)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.refs", r->pos, 1,
                     "Invalid or truncated script reference count (%u).", ref_cnt);
        return 0;
    }
    if (ref_cnt > 0) {
        out->refs = calloc(ref_cnt, sizeof *out->refs);
        if (!out->refs) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.refs", r->pos, 1, "Out of memory.");
            return 0;
        }
        out->ref_count = ref_cnt;
        for (uint32_t i = 0; i < ref_cnt; i++) {
            out->refs[i].id = ess_u32le(r);
            out->refs[i].type_name_idx = ess_u16le(r);
        }
    }

    // [4] Arrays.
    uint32_t arr_cnt = ess_u32le(r);
    if (r->err || arr_cnt > ESS_MAX_ARRAYS || !ess_need(r, (size_t)arr_cnt * 9u)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.arrays", r->pos, 1,
                     "Invalid or truncated Papyrus array count (%u).", arr_cnt);
        return 0;
    }
    if (arr_cnt > 0) {
        out->arrays = calloc(arr_cnt, sizeof *out->arrays);
        if (!out->arrays) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.arrays", r->pos, 1, "Out of memory.");
            return 0;
        }
        out->array_count = arr_cnt;
        for (uint32_t i = 0; i < arr_cnt; i++) {
            out->arrays[i].id = ess_u32le(r);
            out->arrays[i].elem_type = ess_u8(r);
            if (out->arrays[i].elem_type == 1 || out->arrays[i].elem_type == 11) {
                out->arrays[i].ref_type_idx = ess_u16le(r);
            }
            out->arrays[i].length = ess_u32le(r);
            if (r->err || out->arrays[i].length > 1000000u) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.arrays", r->pos, 1,
                             "Invalid array length (%u) at index %u.", out->arrays[i].length, i);
                return 0;
            }
        }
    }

    // [5] Runtime + ActiveScripts header table.
    out->papyrus_runtime = ess_u32le(r);
    uint32_t active_cnt = ess_u32le(r);
    size_t active_bytes = 0;
    if (r->err || active_cnt > ESS_MAX_ACTIVES ||
        __builtin_mul_overflow((size_t)active_cnt, (size_t)5u, &active_bytes) ||
        !ess_need(r, active_bytes)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.activeScripts", r->pos, 1,
                     "Invalid or truncated active script count (%u).", active_cnt);
        return 0;
    }
    if (active_cnt > 0) {
        out->active_stacks = calloc(active_cnt, sizeof *out->active_stacks);
        if (!out->active_stacks) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.activeScripts", r->pos, 1, "Out of memory.");
            return 0;
        }
        out->active_stack_count = active_cnt;
        for (uint32_t i = 0; i < active_cnt; i++) {
            out->active_stacks[i].id = ess_u32le(r);
            out->active_stacks[i].active_type = ess_u8(r);
        }
    }

    // Build a quick lookup map from instance id -> script_def_idx isn't needed since ScriptData
    // records arrive in exact instance table order.
    // [6] ScriptData.
    for (uint32_t i = 0; i < out->instance_count; i++) {
        (void)ess_u32le(r); // instance id
        uint8_t flag = ess_u8(r);
        (void)ess_u16le(r); // state name index
        (void)ess_u32le(r); // unk1
        if (flag & 0x04u) (void)ess_u32le(r); // unk2
        uint32_t mcnt = ess_u32le(r);
        if (r->err || mcnt > ESS_MAX_VARS_PER_OBJ) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.scriptData", r->pos, 1,
                         "Invalid ScriptData member count (%u) at instance %u.", mcnt, i);
            snprintf(out->partial_note, sizeof out->partial_note,
                     "Stopped in ScriptData at instance %u/%u; script definitions and instances are usable.",
                     i, out->instance_count);
            return 0;
        }
        uint32_t sd = find_script_def_by_name_idx(out, out->instances[i].script_name_idx);
        for (uint32_t m = 0; m < mcnt; m++) {
            if (!ess_need(r, 1)) { r->err = 1; break; }
            uint8_t vt = r->buf[r->pos];
            uint16_t ot = 0;
            uint32_t oid = 0;
            if (!skip_vm_var(r, &ot, &oid)) break;
            if (sd != UINT32_MAX && m < out->scripts[sd].var_count) {
                record_var_runtime(out, sd, m, vt, ot, oid);
            }
        }
        if (r->err) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.scriptData", r->pos, 1,
                         "Truncated ScriptData at instance %u.", i);
            snprintf(out->partial_note, sizeof out->partial_note,
                     "Truncated ScriptData at instance %u/%u.", i, out->instance_count);
            return 0;
        }
    }
    out->script_data_parsed = 1;

    // [7] RefData.
    for (uint32_t i = 0; i < out->ref_count; i++) {
        (void)ess_u32le(r);
        uint8_t flag = ess_u8(r);
        (void)ess_u16le(r);
        (void)ess_u32le(r);
        if (flag & 0x04u) (void)ess_u32le(r);
        uint32_t mcnt = ess_u32le(r);
        if (r->err || mcnt > ESS_MAX_VARS_PER_OBJ) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.refData", r->pos, 1,
                         "Invalid RefData member count (%u) at ref %u.", mcnt, i);
            return 0;
        }
        for (uint32_t m = 0; m < mcnt; m++) {
            if (!skip_vm_var(r, NULL, NULL)) break;
        }
        if (r->err) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.refData", r->pos, 1,
                         "Truncated RefData at ref %u.", i);
            return 0;
        }
    }
    out->ref_data_parsed = 1;

    // [8] ArrayData.
    for (uint32_t i = 0; i < out->array_count; i++) {
        (void)ess_u32le(r); // array id
        SkyrimSaveArray *arr = &out->arrays[i];
        for (uint32_t e = 0; e < arr->length; e++) {
            if (!ess_need(r, 1)) { r->err = 1; break; }
            uint8_t vt = r->buf[r->pos];
            uint16_t ot = 0;
            uint32_t oid = 0;
            if (!skip_vm_var(r, &ot, &oid)) break;
            if (vt == 1 && ot != 0 && oid != 0) {
                int seen = 0;
                for (uint8_t k = 0; k < arr->runtime_type_count; k++) {
                    if (arr->runtime_type_idxs[k] == ot) { seen = 1; break; }
                }
                if (!seen && arr->runtime_type_count < 16) {
                    arr->runtime_type_idxs[arr->runtime_type_count++] = ot;
                }
            }
        }
        if (r->err) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.arrayData", r->pos, 1,
                         "Truncated ArrayData at array %u.", i);
            return 0;
        }
    }
    out->array_data_parsed = 1;

    // [9] ActiveScriptData (saved script stacks & frames).
    for (uint32_t i = 0; i < out->active_stack_count; i++) {
        SkyrimSaveActiveStack *st = &out->active_stacks[i];
        (void)ess_u32le(r); // id
        st->flag = ess_u8(r);
        if (r->err) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.stacks", r->pos, 1,
                         "Truncated ActiveScriptData header at stack %u.", i);
            return 0;
        }
        if (st->flag == 0) continue;

        (void)ess_u8(r); // unk1
        if (!skip_vm_var(r, NULL, NULL)) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.stacks", r->pos, 1,
                         "Truncated ActiveScriptData owner variable at stack %u.", i);
            return 0;
        }
        st->stack_type = ess_u8(r);
        (void)ess_u8(r); // unk2
        (void)ess_u8(r); // unk3
        uint32_t fcnt = ess_u32le(r);
        if (r->err || fcnt > ESS_MAX_FRAMES) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.stacks", r->pos, 1,
                         "Invalid stack frame count (%u) at stack %u.", fcnt, i);
            return 0;
        }
        if (fcnt > 0) {
            st->frames = calloc(fcnt, sizeof *st->frames);
            if (!st->frames) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "papyrus.stacks", r->pos, 1, "Out of memory.");
                return 0;
            }
            st->frame_count = fcnt;
        }

        for (uint32_t f = 0; f < fcnt; f++) {
            SkyrimSaveStackFrame *fr = &st->frames[f];
            uint32_t vcnt = ess_u32le(r);
            fr->frame_flag = ess_u8(r);
            (void)ess_u8(r); // func_type
            fr->script_name_idx = ess_u16le(r);
            fr->base_name_idx = ess_u16le(r);
            fr->func_name_idx = ess_u16le(r);
            fr->state_name_idx = ((fr->frame_flag & 0x01u) == 0) ? ess_u16le(r) : 0;

            (void)ess_u8(r); // major
            (void)ess_u8(r); // minor
            fr->return_type_idx = ess_u16le(r);
            (void)ess_u16le(r); // docstring
            (void)ess_u32le(r); // userFlags
            fr->func_flags = ess_u8(r);
            uint16_t pcnt = ess_u16le(r);
            if (r->err || vcnt > ESS_MAX_VARS_PER_OBJ || !ess_need(r, (size_t)pcnt * 4u)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.stacks", r->pos, 1,
                             "Invalid stack frame header at stack %u frame %u.", i, f);
                return 0;
            }

            uint64_t sig_h = SKYRIM_FNV1A_64_OFFSET;
            sig_h = skyrim_papyrus_fnv1a_lower_str(sig_h, skyrim_save_string(out, fr->return_type_idx));
            sig_h = skyrim_papyrus_fnv1a_u8(sig_h, fr->func_flags);
            sig_h = skyrim_papyrus_fnv1a_u32(sig_h, pcnt);

            uint64_t code_h = SKYRIM_FNV1A_64_OFFSET;
            code_h = skyrim_papyrus_fnv1a_lower_str(code_h, skyrim_save_string(out, fr->return_type_idx));
            code_h = skyrim_papyrus_fnv1a_u8(code_h, fr->func_flags);
            code_h = skyrim_papyrus_fnv1a_u32(code_h, pcnt);

            if (pcnt > 0) {
                fr->params = calloc(pcnt, sizeof *fr->params);
                if (!fr->params) { r->err = 1; break; }
                fr->param_count = pcnt;
                for (uint16_t p = 0; p < pcnt; p++) {
                    uint16_t pn = ess_u16le(r);
                    uint16_t pt = ess_u16le(r);
                    fr->params[p].name_idx = pn;
                    fr->params[p].type_idx = pt;
                    sig_h = skyrim_papyrus_fnv1a_lower_str(sig_h, skyrim_save_string(out, pt));
                    code_h = skyrim_papyrus_fnv1a_lower_str(code_h, skyrim_save_string(out, pn));
                    code_h = skyrim_papyrus_fnv1a_lower_str(code_h, skyrim_save_string(out, pt));
                }
            }

            uint16_t lcnt = ess_u16le(r);
            if (r->err || !ess_need(r, (size_t)lcnt * 4u)) { r->err = 1; break; }
            code_h = skyrim_papyrus_fnv1a_u32(code_h, lcnt);
            if (lcnt > 0) {
                fr->locals = calloc(lcnt, sizeof *fr->locals);
                if (!fr->locals) { r->err = 1; break; }
                fr->local_count = lcnt;
                for (uint16_t l = 0; l < lcnt; l++) {
                    uint16_t ln = ess_u16le(r);
                    uint16_t lt = ess_u16le(r);
                    fr->locals[l].name_idx = ln;
                    fr->locals[l].type_idx = lt;
                    code_h = skyrim_papyrus_fnv1a_lower_str(code_h, skyrim_save_string(out, ln));
                    code_h = skyrim_papyrus_fnv1a_lower_str(code_h, skyrim_save_string(out, lt));
                }
            }

            uint16_t opcnt = ess_u16le(r);
            if (r->err) break;
            fr->opcode_count = opcnt;
            code_h = skyrim_papyrus_fnv1a_u32(code_h, opcnt);

            for (uint16_t o = 0; o < opcnt; o++) {
                uint8_t op = ess_u8(r);
                if (r->err || op >= sizeof kSkyrimPapyrusOpFixedArgs) { r->err = 1; break; }
                code_h = skyrim_papyrus_fnv1a_u8(code_h, op);
                uint8_t nargs = kSkyrimPapyrusOpFixedArgs[op];
                for (uint8_t a = 0; a < nargs; a++) {
                    uint8_t at = 0;
                    uint32_t av = 0;
                    if (!read_op_arg(r, &at, &av)) break;
                    code_h = ess_hash_arg(code_h, out, at, av);
                }
                if (r->err) break;
                if (op == 0x17 || op == 0x18 || op == 0x19) {
                    uint8_t vt = 0;
                    uint32_t vlen = 0;
                    if (!read_op_arg(r, &vt, &vlen) || vt != 3 || vlen > 1024u) { r->err = 1; break; }
                    code_h = skyrim_papyrus_fnv1a_u32(code_h, vlen);
                    for (uint32_t a = 0; a < vlen; a++) {
                        uint8_t at = 0;
                        uint32_t av = 0;
                        if (!read_op_arg(r, &at, &av)) break;
                        code_h = ess_hash_arg(code_h, out, at, av);
                    }
                    if (r->err) break;
                }
            }
            if (r->err) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "papyrus.stacks", r->pos, 1,
                             "Invalid opcode stream at stack %u frame %u.", i, f);
                return 0;
            }
            fr->opcodes_parsed = 1;
            fr->signature_hash = sig_h;
            fr->canonical_code_hash = code_h;

            fr->instruction_ptr = ess_u32le(r);
            uint16_t ot = 0;
            uint32_t oid = 0;
            (void)skip_vm_var(r, &ot, &oid);
            fr->owner_type_idx = ot;
            fr->owner_instance_id = oid;
            for (uint32_t v = 0; v < vcnt; v++) {
                if (!skip_vm_var(r, NULL, NULL)) break;
            }
            if (r->err) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "papyrus.stacks", r->pos, 1,
                             "Truncated stack frame locals at stack %u frame %u.", i, f);
                return 0;
            }
        }

        st->tail_flag = ess_u8(r);
        if (st->tail_flag != 0) {
            // Unexpected non-zero tail flag inside ActiveScriptData; mark partial and stop
            // decoding subsequent stacks safely so parsed frames remain usable.
            save_set_err(&out->error, SKYRIM_SAVE_ERR_UNSUPPORTED_SECTION, "papyrus.stacks", r->pos, 1,
                         "Unsupported ActiveScriptData tail flag 0x%02X at stack %u.",
                         st->tail_flag, i);
            snprintf(out->partial_note, sizeof out->partial_note,
                     "Encountered extended ActiveScriptData tail flag (0x%02X) at stack %u/%u.",
                     st->tail_flag, i, out->active_stack_count);
            return 0;
        }
    }
    out->active_stacks_parsed = 1;
    // Trailing Papyrus subsections (FunctionMessages / SuspendedStacks / QueuedUnbinds /
    // EventRegistrations) are optional diagnostic metadata; record whether bytes remain.
    out->trailing_parsed = 0;
    return 1;
}

int skyrim_save_read_full(const char *path, SkyrimSaveData *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!path || !path[0]) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Empty save path.");
        return 0;
    }

    FILE *fp = fopen(path, "rb");
    if (!fp) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Unable to open save file.");
        return 0;
    }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size < 0) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Unable to stat save file.");
        return 0;
    }
    uint64_t fsize = (uint64_t)st.st_size;
    if (fsize > ESS_MAX_FILE_SIZE) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "file", 0, 0,
                     "Save file exceeds %u MiB safety limit.", ESS_MAX_FILE_SIZE / (1024u * 1024u));
        return 0;
    }
    if (fsize < ESS_MAGIC_LEN + 4) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "header", 0, 0,
                     "File is too small to be a valid Skyrim save.");
        return 0;
    }

    uint8_t *buf = malloc((size_t)fsize);
    if (!buf) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "file", 0, 0, "Out of memory loading save file.");
        return 0;
    }
    if (fread(buf, 1, (size_t)fsize, fp) != (size_t)fsize) {
        free(buf);
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "file", 0, 0, "Short read loading save file.");
        return 0;
    }
    fclose(fp);

    EssReader r = {buf, (size_t)fsize, 0, 0};
    size_t after_plugins = 0;
    if (!parse_header_from_reader(&r, fsize, &out->header, &after_plugins, &out->error)) {
        free(buf);
        return 0;
    }

    // File Location Table (10 x uint32 little-endian).
    r.pos = after_plugins;
    if (!ess_need(&r, 40)) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "fileLocationTable", r.pos, 1,
                     "Truncated File Location Table.");
        free(buf);
        return 0;
    }
    for (int i = 0; i < 10; i++) out->flt[i] = ess_u32le(&r);

    // Validate critical FLT offsets.
    uint32_t form_id_off = out->flt[0];
    uint32_t g3_off = out->flt[5];
    uint32_t g3_cnt = out->flt[8];
    if (form_id_off >= fsize || g3_off >= fsize) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_OFFSET, "fileLocationTable", after_plugins, 1,
                     "File Location Table offsets exceed file size (formID=0x%x, g3=0x%x, size=0x%llx).",
                     form_id_off, g3_off, (unsigned long long)fsize);
        free(buf);
        return 0;
    }

    // FormID Array at flt[0].
    r.pos = form_id_off;
    if (ess_need(&r, 4)) {
        uint32_t fcnt = ess_u32le(&r);
        size_t fbytes = 0;
        if (fcnt <= ESS_MAX_FORM_IDS &&
            !__builtin_mul_overflow((size_t)fcnt, (size_t)4u, &fbytes) &&
            ess_need(&r, fbytes)) {
            if (fcnt > 0) {
                out->form_ids = malloc(fbytes);
                if (out->form_ids) {
                    out->form_id_count = fcnt;
                    for (uint32_t i = 0; i < fcnt; i++) out->form_ids[i] = ess_u32le(&r);
                }
            }
        } else {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "formIDArray", form_id_off, 1,
                         "Invalid or truncated FormID array count (%u).", fcnt);
            snprintf(out->partial_note, sizeof out->partial_note,
                     "FormID array could not be read; continuing with Papyrus analysis.");
        }
    }

    // Scan Global Data Table 3 for type 1001 (Papyrus).
    r.pos = g3_off;
    uint32_t found_pap = 0;
    uint64_t pap_start = 0, pap_size = 0;
    for (uint32_t i = 0; i < g3_cnt && !r.err; i++) {
        if (!ess_need(&r, 8)) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "globalDataTable3", r.pos, 1,
                         "Truncated Global Data Table 3 entry %u.", i);
            break;
        }
        uint32_t ty = ess_u32le(&r);
        uint32_t sz = ess_u32le(&r);
        if (!ess_need(&r, sz)) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_TRUNCATED, "globalDataTable3", r.pos, 1,
                         "Global Data Table 3 entry %u (type %u, size %u) exceeds file bounds.",
                         i, ty, sz);
            break;
        }
        if (ty == 1001u) {
            found_pap = 1;
            pap_start = (uint64_t)r.pos;
            pap_size = (uint64_t)sz;
            break;
        }
        r.pos += sz;
    }

    if (!found_pap) {
        if (out->error.code == SKYRIM_SAVE_OK) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "globalDataTable3", g3_off, 1,
                         "Papyrus global data block (type 1001) not found in save.");
        }
        free(buf);
        return 0;
    }

    out->has_papyrus = 1;
    out->papyrus_offset = pap_start;
    out->papyrus_size = pap_size;

    EssReader pr = {buf + pap_start, (size_t)pap_size, 0, 0};
    int pap_ok = parse_papyrus_section(&pr, out);
    free(buf);

    if (pap_ok) {
        out->complete = 1;
        out->error.code = SKYRIM_SAVE_OK;
        return 1;
    }
    return 0;
}

void skyrim_save_free(SkyrimSaveData *data) {
    if (!data) return;
    skyrim_save_free_header(&data->header);
    free(data->form_ids);
    if (data->strings) {
        for (uint32_t i = 0; i < data->string_count; i++) free(data->strings[i]);
        free(data->strings);
    }
    if (data->scripts) {
        for (uint32_t i = 0; i < data->script_count; i++) free(data->scripts[i].vars);
        free(data->scripts);
    }
    free(data->instances);
    free(data->refs);
    free(data->arrays);
    free(data->var_runtime);
    if (data->active_stacks) {
        for (uint32_t i = 0; i < data->active_stack_count; i++) {
            if (data->active_stacks[i].frames) {
                for (uint32_t f = 0; f < data->active_stacks[i].frame_count; f++) {
                    free(data->active_stacks[i].frames[f].params);
                    free(data->active_stacks[i].frames[f].locals);
                }
                free(data->active_stacks[i].frames);
            }
        }
        free(data->active_stacks);
    }
    memset(data, 0, sizeof *data);
}

const char *skyrim_save_string(const SkyrimSaveData *data, uint32_t idx) {
    if (!data || !data->strings || idx >= data->string_count || !data->strings[idx]) {
        return "";
    }
    return data->strings[idx];
}

int skyrim_save_resolve_refid(const SkyrimSaveData *data, const uint8_t ref[3],
                              uint32_t *out_form_id) {
    if (!data || !ref || !out_form_id) return 0;
    uint8_t type = (uint8_t)(ref[0] >> 6);
    uint32_t val = ((uint32_t)(ref[0] & 0x3Fu) << 16) | ((uint32_t)ref[1] << 8) | (uint32_t)ref[2];
    if (type == 0) {
        if (val == 0) { *out_form_id = 0; return 1; }
        if (val - 1u < data->form_id_count) {
            *out_form_id = data->form_ids[val - 1u];
            return 1;
        }
        return 0;
    }
    if (type == 1) {
        *out_form_id = val;
        return 1;
    }
    if (type == 2) {
        *out_form_id = 0xFF000000u | val;
        return 1;
    }
    return 0;
}

// ---- MacBeth native SKSE sidecar reader (.macbeth-skse) --------------------------------------

static int sc_read_str(EssReader *r, char *dst, size_t max_buf) {
    uint16_t n = ess_u16le(r);
    if (r->err || n == 0 || (size_t)n >= max_buf || !ess_need(r, n)) {
        r->err = 1;
        return 0;
    }
    const uint8_t *raw = r->buf + r->pos;
    if (memchr(raw, '\0', n) != NULL) {
        r->err = 1;
        return 0;
    }
    // Validate UTF-8 strictly to match skse_qa_harness.py::parse_sidecar.
    for (size_t i = 0; i < n; ) {
        uint8_t c = raw[i];
        if (c < 0x80) { i++; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < n && c >= 0xC2 && (raw[i + 1] & 0xC0) == 0x80) { i += 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < n && (raw[i + 1] & 0xC0) == 0x80 && (raw[i + 2] & 0xC0) == 0x80) { i += 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < n && c <= 0xF4 && (raw[i + 1] & 0xC0) == 0x80 &&
                 (raw[i + 2] & 0xC0) == 0x80 && (raw[i + 3] & 0xC0) == 0x80) { i += 4; }
        else { r->err = 1; return 0; }
    }
    memcpy(dst, raw, n);
    dst[n] = '\0';
    r->pos += n;
    return 1;
}

int skyrim_sidecar_read(const char *path, SkyrimSidecarData *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!path || !path[0]) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "sidecar", 0, 0, "Empty sidecar path.");
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "sidecar", 0, 0, "Unable to open sidecar file.");
        return 0;
    }
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size < 0) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "sidecar", 0, 0, "Unable to stat sidecar file.");
        return 0;
    }
    uint64_t fsize = (uint64_t)st.st_size;
    out->file_size = fsize;
    if (fsize < 12 || fsize > 16u * 1024u * 1024u) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar", 0, 0,
                     "Sidecar size (%llu bytes) is invalid or truncated.", (unsigned long long)fsize);
        return 0;
    }
    uint8_t *buf = malloc((size_t)fsize);
    if (!buf) {
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar", 0, 0, "Out of memory.");
        return 0;
    }
    if (fread(buf, 1, (size_t)fsize, fp) != (size_t)fsize) {
        free(buf);
        fclose(fp);
        save_set_err(&out->error, SKYRIM_SAVE_ERR_IO, "sidecar", 0, 0, "Short read reading sidecar.");
        return 0;
    }
    fclose(fp);

    EssReader r = {buf, (size_t)fsize, 0, 0};
    uint32_t magic = ess_u32le(&r);
    uint32_t ver = ess_u32le(&r);
    if (r.err || magic != SKSE_SIDECAR_MAGIC) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_MAGIC, "sidecar.header", 0, 0,
                     "Invalid sidecar magic (got 0x%08X, expected 0x%08X).", magic, SKSE_SIDECAR_MAGIC);
        free(buf);
        return 0;
    }
    if (ver != SKSE_SIDECAR_VERSION_V1 && ver != SKSE_SIDECAR_VERSION_V2) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION, "sidecar.header", 4, 0,
                     "Unsupported sidecar version %u (expected 1 or 2).", ver);
        free(buf);
        return 0;
    }
    out->version = ver;

    if (ver == SKSE_SIDECAR_VERSION_V2) {
        uint32_t pcnt = ess_u32le(&r);
        if (r.err || pcnt > SKSE_SIDECAR_MAX_PLUGINS) {
            save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.plugins", r.pos, 0,
                         "Invalid sidecar plugin count (%u).", pcnt);
            free(buf);
            return 0;
        }
        uint8_t seen[256];
        memset(seen, 0, sizeof seen);
        if (pcnt > 0) {
            out->plugins = calloc(pcnt, sizeof *out->plugins);
            if (!out->plugins) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar.plugins", r.pos, 0, "Out of memory.");
                free(buf);
                return 0;
            }
            out->plugin_count = pcnt;
            for (uint32_t i = 0; i < pcnt; i++) {
                uint8_t idx = ess_u8(&r);
                if (r.err || idx >= SKSE_SIDECAR_MAX_PLUGINS || seen[idx]) {
                    save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.plugins", r.pos, 0,
                                 "Invalid or duplicate sidecar plugin index %u.", (unsigned)idx);
                    free(buf);
                    skyrim_sidecar_free(out);
                    return 0;
                }
                seen[idx] = 1;
                out->plugins[i].mod_index = idx;
                if (!sc_read_str(&r, out->plugins[i].name, sizeof out->plugins[i].name)) {
                    save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.plugins", r.pos, 0,
                                 "Invalid sidecar plugin name at entry %u.", i);
                    free(buf);
                    skyrim_sidecar_free(out);
                    return 0;
                }
            }
        }
    }

    // Menus
    uint32_t n = ess_u32le(&r);
    if (r.err || n > SKSE_SIDECAR_MAX_MENUS) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.menus", r.pos, 0,
                     "Invalid sidecar menu registration count (%u).", n);
        goto fail;
    }
    if (n > 0) {
        out->menus = calloc(n, sizeof *out->menus);
        if (!out->menus) { save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar.menus", r.pos, 0, "Out of memory."); goto fail; }
        out->menu_count = n;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t h = ess_u64le(&r);
            if (r.err || h == 0 || !sc_read_str(&r, out->menus[i].name, sizeof out->menus[i].name)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.menus", r.pos, 0,
                             "Invalid menu registration at entry %u.", i);
                goto fail;
            }
            out->menus[i].handle = h;
        }
    }

    // Keys
    n = ess_u32le(&r);
    if (r.err || n > SKSE_SIDECAR_MAX_KEYS) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.keys", r.pos, 0,
                     "Invalid sidecar key registration count (%u).", n);
        goto fail;
    }
    if (n > 0) {
        out->keys = calloc(n, sizeof *out->keys);
        if (!out->keys) { save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar.keys", r.pos, 0, "Out of memory."); goto fail; }
        out->key_count = n;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t h = ess_u64le(&r);
            uint32_t k = ess_u32le(&r);
            if (r.err || h == 0) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.keys", r.pos, 0,
                             "Invalid key registration at entry %u.", i);
                goto fail;
            }
            out->keys[i].handle = h;
            out->keys[i].key_code = k;
        }
    }

    // Controls
    n = ess_u32le(&r);
    if (r.err || n > SKSE_SIDECAR_MAX_CONTROLS) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.controls", r.pos, 0,
                     "Invalid sidecar control registration count (%u).", n);
        goto fail;
    }
    if (n > 0) {
        out->controls = calloc(n, sizeof *out->controls);
        if (!out->controls) { save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar.controls", r.pos, 0, "Out of memory."); goto fail; }
        out->control_count = n;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t h = ess_u64le(&r);
            if (r.err || h == 0 || !sc_read_str(&r, out->controls[i].name, sizeof out->controls[i].name)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.controls", r.pos, 0,
                             "Invalid control registration at entry %u.", i);
                goto fail;
            }
            out->controls[i].handle = h;
        }
    }

    // Mod events
    n = ess_u32le(&r);
    if (r.err || n > SKSE_SIDECAR_MAX_MODS) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.mods", r.pos, 0,
                     "Invalid sidecar mod-event registration count (%u).", n);
        goto fail;
    }
    if (n > 0) {
        out->mods = calloc(n, sizeof *out->mods);
        if (!out->mods) { save_set_err(&out->error, SKYRIM_SAVE_ERR_OOM, "sidecar.mods", r.pos, 0, "Out of memory."); goto fail; }
        out->mod_count = n;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t h = ess_u64le(&r);
            if (r.err || h == 0 ||
                !sc_read_str(&r, out->mods[i].event, sizeof out->mods[i].event) ||
                !sc_read_str(&r, out->mods[i].callback, sizeof out->mods[i].callback)) {
                save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.mods", r.pos, 0,
                             "Invalid mod-event registration at entry %u.", i);
                goto fail;
            }
            out->mods[i].handle = h;
        }
    }

    uint32_t trailer = ess_u32le(&r);
    if (r.err || trailer != SKSE_SIDECAR_TRAILER) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.trailer", r.pos, 0,
                     "Invalid sidecar trailer (got 0x%08X, expected 0x%08X).",
                     trailer, SKSE_SIDECAR_TRAILER);
        goto fail;
    }
    if (r.pos != r.len) {
        save_set_err(&out->error, SKYRIM_SAVE_ERR_INVALID_FORMAT, "sidecar.trailer", r.pos, 0,
                     "Unexpected trailing data (%zu bytes) after sidecar trailer.", r.len - r.pos);
        goto fail;
    }

    free(buf);
    return 1;

fail:
    free(buf);
    skyrim_sidecar_free(out);
    return 0;
}

void skyrim_sidecar_free(SkyrimSidecarData *data) {
    if (!data) return;
    free(data->plugins);
    free(data->menus);
    free(data->keys);
    free(data->controls);
    free(data->mods);
    memset(data, 0, sizeof *data);
}
