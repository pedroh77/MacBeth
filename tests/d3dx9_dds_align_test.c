// Compressed DDS levels are stored in 4x4 blocks, so a 253x86 DXT5 surface really holds 64x22
// blocks. dds_load_bytes must create the texture at the padded extent (256x88) and fill each level
// row by row when the padded pitch differs from the file's, without reading past the file or writing
// past the destination level. The `d3d9_*` entry points are stubbed here with the same level layout
// a real compressed texture has, plus a sentinel after every level.
#include "FNVGuestMemory.h"
#include <assert.h>
#include <stdlib.h>
#ifndef FNV_D3D_SOURCE
#define FNV_D3D_SOURCE "../../upstream/recomp/host/d3dx9.c"
#endif
#include FNV_D3D_SOURCE

uint8_t *MEM;
void rt_trap(CPU *c, int n, uint32_t a) { (void)c; fprintf(stderr, "trap %d at %#x\n", n, a); abort(); }

// Host-side stubs the host build links from d3d9.c/gheap.c/com.c.
uint32_t com_vtable(const char *iface, const ComMethod *m, int n) { (void)iface; (void)m; (void)n; return 0; }
uint32_t com_new(uint32_t vtable, uint32_t extra) { (void)vtable; (void)extra; return 0; }
void com_AddRef(CPU *c) { (void)c; }
void com_Release(CPU *c) { (void)c; }
static uint32_t heap_at = 0x800000;
uint32_t gmalloc(uint32_t size) { uint32_t p = heap_at; heap_at += (size + 15u) & ~15u; return p; }
void gfree(uint32_t p) { (void)p; }
void host_path(const char *win, char *out, size_t n) { snprintf(out, n, "%s", win); }

// ---- stub texture objects ------------------------------------------------------------------------
#define ARENA 0x100000u
#define ARENA_SZ 0x80000u
#define GUARD 64u
#define MAXLVL 96
#define TEX_ID 0x1000u

static uint32_t lvl_addr[MAXLVL], lvl_pitch[MAXLVL], lvl_size[MAXLVL], lvl_face[MAXLVL], lvl_level[MAXLVL];
static int lvl_used;
static uint32_t arena_at;
static uint32_t creates, created_w, created_h, created_fmt, created_levels;
static int created_cube, fail_create, level_calls, dirty_calls;

static int fmt_block_local(uint32_t f) {
    if (f == FCC('D', 'X', 'T', '1') || f == FCC('A', 'T', 'I', '1')) return 8;
    if (f == FCC('D', 'X', 'T', '2') || f == FCC('D', 'X', 'T', '3') || f == FCC('D', 'X', 'T', '4') ||
        f == FCC('D', 'X', 'T', '5') || f == FCC('A', 'T', 'I', '2')) return 16;
    return 0;
}
int d3d_fmt_block(uint32_t f) { return fmt_block_local(f); }   // d3d9.c's real one
static uint32_t bpp_local(uint32_t f) { return f == 20 ? 3 : 4; }

static void reset_stub(void) {
    memset(MEM + ARENA, 0xa5, ARENA_SZ);
    arena_at = ARENA;
    lvl_used = 0;
    creates = created_w = created_h = created_fmt = created_levels = 0;
    created_cube = level_calls = dirty_calls = 0;
}

uint32_t d3d9_create_texture(uint32_t dev, int cube, uint32_t w, uint32_t h, uint32_t levels, uint32_t usage, uint32_t fmt, uint32_t pool) {
    (void)dev; (void)usage; (void)pool;
    creates++;
    created_w = w; created_h = h; created_fmt = fmt; created_levels = levels; created_cube = cube;
    if (fail_create) return 0;
    uint32_t faces = cube ? 6 : 1;
    if (!levels) levels = 1;
    for (uint32_t f = 0; f < faces && lvl_used < MAXLVL; f++)
        for (uint32_t l = 0; l < levels && l < 16 && lvl_used < MAXLVL; l++) {
            uint32_t lw = w >> l, lh = h >> l, pitch, rows;
            if (!lw) lw = 1;
            if (!lh) lh = 1;
            int blk = fmt_block_local(fmt);
            if (blk) { pitch = ((lw + 3u) / 4u) * (uint32_t)blk; rows = (lh + 3u) / 4u; }
            else { pitch = lw * bpp_local(fmt); rows = lh; }
            lvl_addr[lvl_used] = arena_at; lvl_pitch[lvl_used] = pitch; lvl_size[lvl_used] = pitch * rows;
            lvl_face[lvl_used] = f; lvl_level[lvl_used] = l; lvl_used++;
            arena_at += pitch * rows + GUARD;
            assert(arena_at < ARENA + ARENA_SZ);
        }
    return TEX_ID;
}
uint32_t d3d9_texture_level_data(uint32_t tex, uint32_t face, uint32_t level, uint32_t *pitch, uint32_t *size) {
    (void)tex;
    level_calls++;
    for (int i = 0; i < lvl_used; i++)
        if (lvl_face[i] == face && lvl_level[i] == level) {
            *pitch = lvl_pitch[i]; *size = lvl_size[i];
            return lvl_addr[i];
        }
    return 0;
}
void d3d9_texture_dirty(uint32_t tex) { (void)tex; dirty_calls++; }
void d3d9_texture_check(uint32_t tex, uint32_t caller, const char *stage) { (void)tex; (void)caller; (void)stage; }
static uint32_t last_surf_load_fmt, last_surf_load_w, last_surf_load_h;
int d3d9_surface_load(uint32_t s, const uint8_t *src, uint32_t src_fmt, uint32_t src_pitch, uint32_t w, uint32_t h) {
    (void)s; (void)src; (void)src_pitch;
    last_surf_load_fmt = src_fmt; last_surf_load_w = w; last_surf_load_h = h;
    return 1;
}
int d3d9_load_surface_from_surface(uint32_t dst, uint32_t drect, uint32_t src, uint32_t srect, uint32_t filter, uint32_t caller) {
    (void)dst; (void)drect; (void)src; (void)srect; (void)filter; (void)caller;
    return 0;
}

// Every byte of the level matches `want`, and the sentinel right after it is untouched.
static void expect_level(int li, const uint8_t *want) {
    assert(li < lvl_used);
    for (uint32_t k = 0; k < lvl_size[li]; k++)
        if (MEM[lvl_addr[li] + k] != want[k]) {
            fprintf(stderr, "level %d (pitch %u size %u): byte %u is %#x, expected %#x\n", li, lvl_pitch[li],
                    lvl_size[li], k, MEM[lvl_addr[li] + k], want[k]);
            abort();
        }
    for (uint32_t k = 0; k < GUARD; k++) assert(MEM[lvl_addr[li] + lvl_size[li] + k] == 0xa5);
}

// ---- DDS building --------------------------------------------------------------------------------
// The file is placed so its last byte is the last byte of a mapped page: an overread traps.
#define SRC_ARENA 0x30000000u
#define SRC_SZ 0x40000u
static uint32_t place_source(const uint8_t *b, uint32_t n) {
    assert(n < SRC_SZ);
    mprotect(MEM + SRC_ARENA + SRC_SZ, 0x1000, PROT_NONE);
    uint32_t at = SRC_ARENA + SRC_SZ - n;
    memcpy(MEM + at, b, n);
    return at;
}
static uint32_t pf_flags = 0x40 | 0x1, pf_fourcc, pf_bits = 32, pf_rm = 0xff0000, pf_gm = 0xff00, pf_bm = 0xff, pf_am = 0xff000000;
static uint32_t build_dds(uint8_t *out, uint32_t w, uint32_t h, uint32_t mips, const uint8_t *data, uint32_t data_n) {
    memset(out, 0, 128);
    memcpy(out, "DDS ", 4);
    uint8_t *h4 = out + 4;
    *(uint32_t *)(h4 + 4) = 124;
    *(uint32_t *)(h4 + 8) = h;
    *(uint32_t *)(h4 + 12) = w;
    *(uint32_t *)(h4 + 20) = 1;
    *(uint32_t *)(h4 + 24) = mips;
    uint8_t *pf = h4 + 72;
    *(uint32_t *)(pf + 4) = pf_flags;
    *(uint32_t *)(pf + 8) = pf_fourcc;
    *(uint32_t *)(pf + 12) = pf_bits;
    *(uint32_t *)(pf + 16) = pf_rm;
    *(uint32_t *)(pf + 20) = pf_gm;
    *(uint32_t *)(pf + 24) = pf_bm;
    *(uint32_t *)(pf + 28) = pf_am;
    if (data_n) memcpy(out + 128, data, data_n);
    return 128 + data_n;
}
static const uint32_t DXT5 = FCC('D', 'X', 'T', '5');
static void pattern(uint8_t *p, uint32_t n, uint32_t seed) { for (uint32_t i = 0; i < n; i++) p[i] = (uint8_t)(seed + i * 7u); }

// 253x86 DXT5, one mip: 64x22 blocks = 1024-byte rows, 22528 bytes. CreateTexture is aligned to
// 256x88, whose level is exactly the file's layout, so the whole mip must land byte for byte.
static void test_single_mip_block_align(void) {
    pf_flags = 0x4; pf_fourcc = DXT5;
    const uint32_t w = 253, h = 86, pitch = 64 * 16, sz = pitch * 22;
    assert(sz == 22528);
    uint8_t *data = malloc(sz), *file = malloc(128 + sz);
    pattern(data, sz, 3);
    uint32_t n = build_dds(file, w, h, 1, data, sz);
    uint32_t src = place_source(file, n);

    reset_stub();
    uint32_t tex = dds_load_bytes(0, MEM + src, n, 0, 0, NULL);
    assert(tex == TEX_ID);
    assert(creates == 1 && created_w == 256 && created_h == 88 && created_levels == 1 && !created_cube);
    assert(lvl_used == 1 && lvl_pitch[0] == 1024 && lvl_size[0] == 22528);
    expect_level(0, data);
    assert(dirty_calls == 1);
    printf("PASS: 253x86 DXT5 -> CreateTexture 256x88, %u bytes copied\n", sz);
    free(data); free(file);
}

// 17x13 DXT5 with three mips. The aligned texture is 20x16, so mip 1 is 3 blocks wide (48-byte
// pitch) while the file holds 2 (32 bytes), and mip 2 is 2 blocks wide (32) while the file holds 1
// (16): those levels are copied row by row into a zeroed destination.
static void test_multi_mip_block_align(void) {
    pf_flags = 0x4; pf_fourcc = DXT5;
    const uint32_t sz0 = 80 * 4, sz1 = 32 * 2, sz2 = 16 * 1;
    uint8_t *data = malloc(sz0 + sz1 + sz2), *file = malloc(128 + sz0 + sz1 + sz2);
    uint8_t *s0 = data, *s1 = data + sz0, *s2 = s1 + sz1;
    pattern(s0, sz0, 1); pattern(s1, sz1, 91); pattern(s2, sz2, 173);
    uint32_t n = build_dds(file, 17, 13, 3, data, sz0 + sz1 + sz2);
    uint32_t src = place_source(file, n);

    reset_stub();
    uint32_t tex = dds_load_bytes(0, MEM + src, n, 0, 0, NULL);
    assert(tex == TEX_ID);
    assert(creates == 1 && created_w == 20 && created_h == 16 && created_levels == 3);
    assert(lvl_used == 3);
    assert(lvl_pitch[0] == 80 && lvl_size[0] == 320);   // 5x4 blocks, matches the file
    assert(lvl_pitch[1] == 48 && lvl_size[1] == 96);    // 3x2 blocks
    assert(lvl_pitch[2] == 32 && lvl_size[2] == 32);    // 2x1 blocks

    expect_level(0, s0);                                 // direct copy: pitch and size agree

    uint8_t e1[96];
    memset(e1, 0, sizeof e1);
    for (uint32_t r = 0; r < 2; r++) memcpy(e1 + r * 48, s1 + r * 32, 32);   // row stride!
    expect_level(1, e1);

    uint8_t e2[32];
    memset(e2, 0, sizeof e2);
    memcpy(e2, s2, 16);
    expect_level(2, e2);
    assert(dirty_calls == 1);
    printf("PASS: 17x13x3 DXT5 -> CreateTexture 20x16, mip 1 and 2 copied row by row\n");
    free(data); free(file);
}

// An uncompressed format has no 4x4 blocks: 253x86 must stay 253x86 and the whole level copies.
static void test_uncompressed_not_aligned(void) {
    pf_flags = 0x40 | 0x1; pf_fourcc = 0; pf_bits = 32; pf_rm = 0xff0000; pf_gm = 0xff00; pf_bm = 0xff; pf_am = 0xff000000;
    const uint32_t w = 253, h = 86, size = w * 4 * h;
    uint8_t *data = malloc(size), *file = malloc(128 + size);
    pattern(data, size, 29);
    uint32_t n = build_dds(file, w, h, 1, data, size);
    uint32_t src = place_source(file, n);

    reset_stub();
    uint32_t tex = dds_load_bytes(0, MEM + src, n, 0, 0, NULL);
    assert(tex == TEX_ID);
    assert(creates == 1 && created_w == 253 && created_h == 86 && created_fmt == 21);
    assert(lvl_used == 1 && lvl_size[0] == size);
    expect_level(0, data);
    assert(dirty_calls == 1);
    printf("PASS: uncompressed 253x86 -> CreateTexture stays 253x86, %u bytes copied\n", size);
    free(data); free(file);
}

// A managed texture the device refuses must not reach the level or dirty entry points.
static void test_failed_create_is_clean(void) {
    pf_flags = 0x4; pf_fourcc = DXT5;
    const uint32_t sz = 64 * 16;
    uint8_t *file = malloc(128 + sz);
    uint32_t n = build_dds(file, 256, 64, 1, NULL, 0);
    uint32_t src = place_source(file, n);

    reset_stub();
    fail_create = 1;
    assert(dds_load_bytes(0, MEM + src, n, 0, 0, NULL) == 0);
    assert(creates == 1 && created_w == 256 && created_h == 64);
    assert(level_calls == 0 && dirty_calls == 0);
    printf("PASS: failed CreateTexture -> dds_load_bytes returns 0 without touching the texture\n");
    fail_create = 0;
    free(file);
}

static void test_load_surface_from_memory_forwards_src_format(void) {
    uint32_t stack = gmalloc(256);
    uint32_t srcrect = gmalloc(16);
    uint32_t pixels = gmalloc(256 * 4);
    P32(srcrect + 0, 0); P32(srcrect + 4, 0); P32(srcrect + 8, 256); P32(srcrect + 12, 1);
    CPU c = {0};
    SETREG(&c, R_ESP, stack);
    P32(stack + 0, 0x12345678u);
    P32(stack + 4 + 4 * 0, 0x2000u);   // pDestSurface
    P32(stack + 4 + 4 * 1, 0);         // pDestPalette
    P32(stack + 4 + 4 * 2, 0);         // pDestRect
    P32(stack + 4 + 4 * 3, pixels);    // pSrcMemory
    P32(stack + 4 + 4 * 4, 32u);       // SrcFormat = D3DFMT_A8B8G8R8
    P32(stack + 4 + 4 * 5, 256u * 4u); // SrcPitch
    P32(stack + 4 + 4 * 6, 0);         // pSrcPalette
    P32(stack + 4 + 4 * 7, srcrect);   // pSrcRect
    P32(stack + 4 + 4 * 8, 1u);        // Filter
    P32(stack + 4 + 4 * 9, 0);         // ColorKey
    last_surf_load_fmt = last_surf_load_w = last_surf_load_h = 0;
    D3DXLoadSurfaceFromMemory_(&c);
    assert(REG(&c, R_EAX) == 0);
    assert(REG(&c, R_ESP) == stack + 4 + 4 * 10);
    assert(last_surf_load_fmt == 32u && last_surf_load_w == 256u && last_surf_load_h == 1u);
    printf("PASS: D3DXLoadSurfaceFromMemory forwards SrcFormat=%u (%ux%u)\n",
           last_surf_load_fmt, last_surf_load_w, last_surf_load_h);
}

int main(void) {
    MEM = fnv_reserve_guest();
    assert(MEM != MAP_FAILED);
    mprotect(MEM + SRC_ARENA, SRC_SZ, PROT_READ | PROT_WRITE);
    test_single_mip_block_align();
    test_multi_mip_block_align();
    test_uncompressed_not_aligned();
    test_failed_create_is_clean();
    test_load_surface_from_memory_forwards_src_format();
    return 0;
}