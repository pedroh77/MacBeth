// Synthetic unit tests for skyrim_save_reader.c, skyrim_bsa.c, skyrim_pex.c.
// Compiled with ASan+UBSan in tests/skyrim_save_reader_test.py.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include "skse_sidecar_format.h"
#include "skyrim_bsa.h"
#include "skyrim_pex.h"
#include "skyrim_save_reader.h"

typedef struct {
    uint8_t *data;
    size_t len, cap;
} DynBuf;

static void db_reserve(DynBuf *b, size_t extra) {
    if (b->len + extra <= b->cap) return;
    size_t ncap = b->cap ? b->cap * 2 : 1024;
    while (ncap < b->len + extra) ncap *= 2;
    b->data = realloc(b->data, ncap);
    assert(b->data != NULL);
    b->cap = ncap;
}
static void db_bytes(DynBuf *b, const void *p, size_t n) { db_reserve(b, n); memcpy(b->data + b->len, p, n); b->len += n; }
static void db_u8(DynBuf *b, uint8_t v) { db_bytes(b, &v, 1); }
static void db_u16le(DynBuf *b, uint16_t v) { uint8_t x[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; db_bytes(b, x, 2); }
static void db_u32le(DynBuf *b, uint32_t v) { uint8_t x[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}; db_bytes(b, x, 4); }
static void db_u64le(DynBuf *b, uint64_t v) { db_u32le(b, (uint32_t)v); db_u32le(b, (uint32_t)(v >> 32)); }
static void db_wstr_le(DynBuf *b, const char *s) { uint16_t n = (uint16_t)strlen(s); db_u16le(b, n); db_bytes(b, s, n); }
static void db_u16be(DynBuf *b, uint16_t v) { uint8_t x[2] = {(uint8_t)(v >> 8), (uint8_t)v}; db_bytes(b, x, 2); }
static void db_u32be(DynBuf *b, uint32_t v) { uint8_t x[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}; db_bytes(b, x, 4); }
static void db_u64be(DynBuf *b, uint64_t v) { db_u32be(b, (uint32_t)(v >> 32)); db_u32be(b, (uint32_t)v); }
static void db_wstr_be(DynBuf *b, const char *s) { uint16_t n = (uint16_t)strlen(s); db_u16be(b, n); db_bytes(b, s, n); }
static void db_patch_u32le(DynBuf *b, size_t off, uint32_t v) {
    b->data[off] = (uint8_t)v; b->data[off + 1] = (uint8_t)(v >> 8);
    b->data[off + 2] = (uint8_t)(v >> 16); b->data[off + 3] = (uint8_t)(v >> 24);
}
static void db_patch_u32be(DynBuf *b, size_t off, uint32_t v) {
    b->data[off] = (uint8_t)(v >> 24); b->data[off + 1] = (uint8_t)(v >> 16);
    b->data[off + 2] = (uint8_t)(v >> 8); b->data[off + 3] = (uint8_t)v;
}

static void write_file(const char *path, const void *buf, size_t len) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    if (len) assert(fwrite(buf, 1, len, fp) == len);
    fclose(fp);
}

static DynBuf build_synth_pex(const char *script, const char *parent, const char *fn_name, int include_nop) {
    DynBuf b = {0};
    const char *strs[] = {"", script, parent, "None", fn_name, "::MyProp_var", "ObjectReference"};
    db_u32be(&b, 0xFA57C0DEu);
    db_u8(&b, 3); db_u8(&b, 2); db_u16be(&b, 1); db_u64be(&b, 123456);
    db_wstr_be(&b, "s.psc"); db_wstr_be(&b, "u"); db_wstr_be(&b, "m");
    db_u16be(&b, 7);
    for (int i = 0; i < 7; i++) db_wstr_be(&b, strs[i]);
    db_u8(&b, 0); db_u16be(&b, 0); db_u16be(&b, 1);
    db_u16be(&b, 1); // name
    size_t sz_off = b.len; db_u32be(&b, 0);
    db_u16be(&b, 2); // parent
    db_u16be(&b, 0); db_u32be(&b, 0); db_u16be(&b, 0);
    db_u16be(&b, 1); // 1 var
    db_u16be(&b, 5); db_u16be(&b, 6); db_u32be(&b, 0); db_u8(&b, 0);
    db_u16be(&b, 0); // 0 props
    db_u16be(&b, 1); // 1 state ("")
    db_u16be(&b, 0); db_u16be(&b, 1); // 1 func
    db_u16be(&b, 4); // fn_name
    db_u16be(&b, 3); db_u16be(&b, 0); db_u32be(&b, 0); db_u8(&b, 0);
    db_u16be(&b, 0); db_u16be(&b, 0);
    db_u16be(&b, include_nop ? 1 : 0);
    if (include_nop) db_u8(&b, 0x00); // NOP
    db_patch_u32be(&b, sz_off, (uint32_t)(b.len - sz_off));
    return b;
}

static DynBuf build_synth_ess(uint32_t save_ver, uint32_t shot_w, uint32_t shot_h, int with_papyrus) {
    DynBuf b = {0};
    db_bytes(&b, "TESV_SAVEGAME", 13);
    size_t hsz_off = b.len; db_u32le(&b, 0);
    size_t hstart = b.len;
    db_u32le(&b, save_ver);
    db_u32le(&b, 42);
    db_wstr_le(&b, "Dovahkiin");
    db_u32le(&b, 12);
    db_wstr_le(&b, "Whiterun");
    db_wstr_le(&b, "010.22.33");
    db_wstr_le(&b, "NordRace");
    db_u16le(&b, 0);
    uint32_t zero = 0;
    db_bytes(&b, &zero, 4); db_bytes(&b, &zero, 4);
    db_u64le(&b, 99999);
    db_u32le(&b, shot_w);
    db_u32le(&b, shot_h);
    db_patch_u32le(&b, hsz_off, (uint32_t)(b.len - hstart));

    // Tiny screenshot RGB bytes
    if (shot_w <= 64 && shot_h <= 64) {
        for (uint32_t i = 0; i < shot_w * shot_h * 3; i++) db_u8(&b, (uint8_t)(i & 0xFF));
    }
    db_u8(&b, 74); // form_version
    size_t psz_off = b.len; db_u32le(&b, 0);
    size_t pstart = b.len;
    db_u8(&b, 2);
    db_wstr_le(&b, "Skyrim.esm");
    db_wstr_le(&b, "TestMod.esp");
    db_patch_u32le(&b, psz_off, (uint32_t)(b.len - pstart));

    size_t flt_off = b.len;
    for (int i = 0; i < 10; i++) db_u32le(&b, 0);

    // G3 with Papyrus block type 1001
    uint32_t g3_off = (uint32_t)b.len;
    if (with_papyrus) {
        db_u32le(&b, 1001);
        size_t papsz_off = b.len; db_u32le(&b, 0);
        size_t pap_start = b.len;
        db_u16le(&b, 4); // pap_version
        // String table (different ordering from PEX to test canonical hash!)
        const char *strs[] = {"", "ObjectReference", "::MyProp_var", "TestScript", "OnLoad", "None"};
        db_u16le(&b, 6);
        for (int i = 0; i < 6; i++) db_wstr_le(&b, strs[i]);
        // [1] 1 script
        db_u32le(&b, 1);
        db_u16le(&b, 3); db_u16le(&b, 1); db_u32le(&b, 1);
        db_u16le(&b, 2); db_u16le(&b, 1);
        // [2] 1 instance
        db_u32le(&b, 1);
        db_u32le(&b, 0x100); db_u16le(&b, 3); db_u16le(&b, 0); db_u16le(&b, 0);
        db_u8(&b, 0x40); db_u8(&b, 0x00); db_u8(&b, 0x14); db_u8(&b, 1); // RefID type 1 = 0x000014
        // [3] 0 refs
        db_u32le(&b, 0);
        // [4] 0 arrays
        db_u32le(&b, 0);
        // [5] runtime + 1 active stack
        db_u32le(&b, 1); db_u32le(&b, 1);
        db_u32le(&b, 77); db_u8(&b, 1);
        // [6] ScriptData for instance 0
        db_u32le(&b, 0x100); db_u8(&b, 0); db_u16le(&b, 0); db_u32le(&b, 0); db_u32le(&b, 1);
        db_u8(&b, 3); db_u32le(&b, 123); // int var
        // [7] RefData (0), [8] ArrayData (0)
        // [9] ActiveScriptData for stack 77
        db_u32le(&b, 77); db_u8(&b, 3); db_u8(&b, 1);
        db_u8(&b, 5); db_u32le(&b, 0); // unk var
        db_u8(&b, 2); db_u8(&b, 0); db_u8(&b, 0);
        db_u32le(&b, 1); // 1 frame
        db_u32le(&b, 0); db_u8(&b, 2); db_u8(&b, 0);
        db_u16le(&b, 3); db_u16le(&b, 3); db_u16le(&b, 4); db_u16le(&b, 0); // script, base, fn, state
        db_u8(&b, 3); db_u8(&b, 2);
        db_u16le(&b, 5); db_u16le(&b, 0); db_u32le(&b, 0); db_u8(&b, 0);
        db_u16le(&b, 0); db_u16le(&b, 0); // 0 params, 0 locals
        db_u16le(&b, 1); db_u8(&b, 0x00); // 1 NOP opcode
        db_u32le(&b, 0); // ip = 0
        db_u8(&b, 0); db_u32le(&b, 0); // owner null
        db_u8(&b, 0); // tail_flag = 0
        db_patch_u32le(&b, papsz_off, (uint32_t)(b.len - pap_start));
    }

    uint32_t fid_off = (uint32_t)b.len;
    db_u32le(&b, 1);
    db_u32le(&b, 0x01001234u);

    db_patch_u32le(&b, flt_off + 0, fid_off);
    db_patch_u32le(&b, flt_off + 20, g3_off);
    db_patch_u32le(&b, flt_off + 32, with_papyrus ? 1 : 0);
    return b;
}

static void write_synth_bsa(const char *path, const char *folder, const char *file,
                            const uint8_t *payload, size_t plen, int compress) {
    DynBuf body = {0};
    if (compress) {
        uLongf ccap = compressBound((uLong)plen);
        uint8_t *cbuf = malloc(ccap);
        assert(compress2(cbuf, &ccap, payload, (uLong)plen, Z_DEFAULT_COMPRESSION) == Z_OK);
        db_u32le(&body, (uint32_t)plen);
        db_bytes(&body, cbuf, ccap);
        free(cbuf);
    } else {
        db_bytes(&body, payload, plen);
    }

    uint8_t flen = (uint8_t)(strlen(folder) + 1);
    uint32_t total_folder_len = flen;
    uint32_t total_file_len = (uint32_t)(strlen(file) + 1);
    uint32_t off = 36;
    uint32_t file_block_off = off + 16 + total_file_len;
    uint32_t data_off = off + 16 + 1 + total_folder_len + 16 + total_file_len;

    DynBuf b = {0};
    db_bytes(&b, "BSA\0", 4);
    db_u32le(&b, 104); db_u32le(&b, off);
    db_u32le(&b, 0x03u | (compress ? 0x04u : 0x00u));
    db_u32le(&b, 1); db_u32le(&b, 1);
    db_u32le(&b, total_folder_len); db_u32le(&b, total_file_len);
    db_u32le(&b, 0); // file flags
    // Folder record
    db_u64le(&b, 0); db_u32le(&b, 1); db_u32le(&b, file_block_off);
    // Folder name + file record
    db_u8(&b, flen); db_bytes(&b, folder, flen);
    db_u64le(&b, 0); db_u32le(&b, (uint32_t)body.len); db_u32le(&b, data_off);
    // File name block
    db_bytes(&b, file, total_file_len);
    // Body
    db_bytes(&b, body.data, body.len);
    write_file(path, b.data, b.len);
    free(body.data);
    free(b.data);
}

static void write_sidecar(const char *path, uint32_t ver, int corrupt_trailer, int trailing_byte) {
    DynBuf b = {0};
    db_u32le(&b, SKSE_SIDECAR_MAGIC);
    db_u32le(&b, ver);
    if (ver == 2) {
        db_u32le(&b, 2);
        db_u8(&b, 0); db_wstr_le(&b, "Skyrim.esm");
        db_u8(&b, 1); db_wstr_le(&b, "SkyUI.esp");
    }
    db_u32le(&b, 1); db_u64le(&b, 0x01001234ULL); db_wstr_le(&b, "InventoryMenu");
    db_u32le(&b, 1); db_u64le(&b, 0x01001234ULL); db_u32le(&b, 64);
    db_u32le(&b, 0); // controls
    db_u32le(&b, 0); // mods
    db_u32le(&b, corrupt_trailer ? 0xDEADBEEFu : SKSE_SIDECAR_TRAILER);
    if (trailing_byte) db_u8(&b, 0xAA);
    write_file(path, b.data, b.len);
    free(b.data);
}

int main(void) {
    char root[] = "/tmp/skyrim_save_reader_test_XXXXXX";
    assert(mkdtemp(root) != NULL);
    char path[512];

    // 1. Valid LE save + canonical hash match with PEX
    DynBuf pex = build_synth_pex("TestScript", "ObjectReference", "OnLoad", 1);
    SkyrimPexMeta pm;
    char err[256] = {0};
    assert(skyrim_pex_parse(pex.data, pex.len, &pm, err, sizeof err) == 1);
    assert(pm.var_count == 1 && pm.vars[0].is_compiler_var == 1);
    const SkyrimPexFunc *pf = skyrim_pex_find_func(&pm, "", "OnLoad");
    assert(pf != NULL);

    snprintf(path, sizeof path, "%s/valid.ess", root);
    DynBuf ess = build_synth_ess(9, 4, 4, 1);
    write_file(path, ess.data, ess.len);
    SkyrimSaveData sd;
    assert(skyrim_save_read_full(path, &sd) == 1);
    assert(sd.complete == 1 && sd.header.plugin_count == 2 && sd.script_count == 1 && sd.instance_count == 1);
    assert(sd.active_stack_count == 1 && sd.active_stacks[0].frame_count == 1);
    assert(sd.active_stacks[0].frames[0].canonical_code_hash == pf->canonical_code_hash);
    assert(sd.active_stacks[0].frames[0].signature_hash == pf->signature_hash);
    uint32_t fid = 0;
    assert(skyrim_save_resolve_refid(&sd, sd.instances[0].ref_id, &fid) == 1 && fid == 0x000014u);
    skyrim_save_free(&sd);
    free(ess.data);

    // 2. Lazy screenshot extraction
    SkyrimSaveHeader hdr;
    SkyrimSaveError serr;
    assert(skyrim_save_read_header(path, &hdr, &serr) == 1);
    uint8_t *rgb = NULL; size_t rgb_len = 0;
    assert(skyrim_save_read_screenshot(path, &hdr, &rgb, &rgb_len, &serr) == 1 && rgb_len == 48);
    free(rgb);
    skyrim_save_free_header(&hdr);

    // 3. Unsupported SE v12
    snprintf(path, sizeof path, "%s/se.ess", root);
    DynBuf se = build_synth_ess(12, 0, 0, 0);
    write_file(path, se.data, se.len);
    assert(skyrim_save_read_full(path, &sd) == 0);
    assert(sd.error.code == SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION);
    skyrim_save_free(&sd);
    free(se.data);

    // 4. Invalid magic & truncated header & oversized screenshot
    snprintf(path, sizeof path, "%s/bad.ess", root);
    write_file(path, "NOT_A_SKYRIM_SAVE_AT_ALL", 24);
    assert(skyrim_save_read_full(path, &sd) == 0 && sd.error.code == SKYRIM_SAVE_ERR_INVALID_MAGIC);
    skyrim_save_free(&sd);

    write_file(path, "TESV_SAVEGAME", 13);
    assert(skyrim_save_read_full(path, &sd) == 0 && sd.error.code == SKYRIM_SAVE_ERR_TRUNCATED);
    skyrim_save_free(&sd);

    DynBuf bigshot = build_synth_ess(9, 20000, 20000, 0);
    write_file(path, bigshot.data, bigshot.len);
    assert(skyrim_save_read_full(path, &sd) == 0 && sd.error.code == SKYRIM_SAVE_ERR_INVALID_FORMAT);
    skyrim_save_free(&sd);
    free(bigshot.data);

    // 5. BSA uncompressed + compressed + bad magic
    snprintf(path, sizeof path, "%s/raw.bsa", root);
    write_synth_bsa(path, "Scripts", "TestScript.pex", pex.data, pex.len, 0);
    SkyrimBsaIndex bsa;
    assert(skyrim_bsa_open(path, &bsa, err, sizeof err) == 1);
    int eidx = skyrim_bsa_find_script(&bsa, "testscript");
    assert(eidx >= 0);
    uint8_t *outb = NULL; size_t outl = 0;
    assert(skyrim_bsa_extract_entry(&bsa, (size_t)eidx, &outb, &outl, 0, err, sizeof err) == 1);
    assert(outl == pex.len && memcmp(outb, pex.data, pex.len) == 0);
    free(outb);
    skyrim_bsa_close(&bsa);

    snprintf(path, sizeof path, "%s/comp.bsa", root);
    write_synth_bsa(path, "Scripts", "TestScript.pex", pex.data, pex.len, 1);
    assert(skyrim_bsa_open(path, &bsa, err, sizeof err) == 1);
    eidx = skyrim_bsa_find_script(&bsa, "TESTSCRIPT.PEX");
    assert(eidx >= 0);
    assert(skyrim_bsa_extract_entry(&bsa, (size_t)eidx, &outb, &outl, 0, err, sizeof err) == 1);
    assert(outl == pex.len && memcmp(outb, pex.data, pex.len) == 0);
    free(outb);
    // Max uncompressed cap enforced
    assert(skyrim_bsa_extract_entry(&bsa, (size_t)eidx, &outb, &outl, 8, err, sizeof err) == 0);
    skyrim_bsa_close(&bsa);

    // 6. Corrupted PEX
    SkyrimPexMeta badpm;
    assert(skyrim_pex_parse((const uint8_t *)"BAD_PEX_DATA_1234", 17, &badpm, err, sizeof err) == 0);
    skyrim_pex_free(&pm);
    free(pex.data);

    // 7. SKSE sidecar v1, v2, bad trailer, trailing bytes
    SkyrimSidecarData sc;
    snprintf(path, sizeof path, "%s/v1.macbeth-skse", root);
    write_sidecar(path, 1, 0, 0);
    assert(skyrim_sidecar_read(path, &sc) == 1 && sc.version == 1 && sc.menu_count == 1 && sc.key_count == 1);
    skyrim_sidecar_free(&sc);

    snprintf(path, sizeof path, "%s/v2.macbeth-skse", root);
    write_sidecar(path, 2, 0, 0);
    assert(skyrim_sidecar_read(path, &sc) == 1 && sc.version == 2 && sc.plugin_count == 2);
    skyrim_sidecar_free(&sc);

    snprintf(path, sizeof path, "%s/badtr.macbeth-skse", root);
    write_sidecar(path, 2, 1, 0);
    assert(skyrim_sidecar_read(path, &sc) == 0);
    skyrim_sidecar_free(&sc);

    snprintf(path, sizeof path, "%s/trail.macbeth-skse", root);
    write_sidecar(path, 2, 0, 1);
    assert(skyrim_sidecar_read(path, &sc) == 0);
    skyrim_sidecar_free(&sc);

    printf("PASS: skyrim_save_reader_test (ESS, BSA, PEX, Sidecar + ASan/UBSan)\n");
    return 0;
}
