#ifdef WITH_SKSE
// Offline SKSE/Papyrus compatibility scanner for Skyrim Classic plugins.
// Scans a plugin's matching BSA archive(s) and (when inside a mod folder) loose Scripts/*.pex
// plus SKSE/Plugins/*.dll, comparing SKSE native Papyrus calls against skse_papyrus.c.
#include "fme_macbeth_shim.h"
#include "skse.h"
#include "skse_compat_table.h"

#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>

// ---- case-insensitive lookup in SKSE 1.7.3 native table ------------------------------------------
static int cmp_spec(const char *owner, const char *name, const SkseNativeSpec *s) {
    int c = strcasecmp(owner, s->owner);
    return c ? c : strcasecmp(name, s->name);
}

static const SkseNativeSpec *find_skse_spec(const char *owner, const char *name, int is_global) {
    if (!owner || !owner[0] || !name || !name[0]) return NULL;
    size_t lo = 0, hi = SKSE_NATIVE_SPEC_COUNT;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = cmp_spec(owner, name, &kSkseNativeSpecs[mid]);
        if (c == 0) {
            if (is_global >= 0 && kSkseNativeSpecs[mid].is_global != (unsigned char)is_global)
                return NULL;
            return &kSkseNativeSpecs[mid];
        }
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

// ---- vanilla Skyrim Papyrus class hierarchy ------------------------------------------------------
static const char *vanilla_parent_class(const char *cls) {
    static const struct { const char *child, *parent; } kParents[] = {
        {"Actor", "ObjectReference"},
        {"ObjectReference", "Form"},
        {"Quest", "Form"},
        {"ReferenceAlias", "Alias"},
        {"LocationAlias", "Alias"},
        {"Armor", "Form"},
        {"ArmorAddon", "Form"},
        {"Weapon", "Form"},
        {"Spell", "Form"},
        {"Potion", "Form"},
        {"Ingredient", "Form"},
        {"Scroll", "Form"},
        {"Book", "Form"},
        {"Ammo", "Form"},
        {"Enchantment", "Form"},
        {"MagicEffect", "Form"},
        {"Perk", "Form"},
        {"Faction", "Form"},
        {"Race", "Form"},
        {"Shout", "Form"},
        {"Weather", "Form"},
        {"Cell", "Form"},
        {"Keyword", "Form"},
        {"FormList", "Form"},
        {"LeveledItem", "Form"},
        {"LeveledActor", "Form"},
        {"LeveledSpell", "Form"},
        {"HeadPart", "Form"},
        {"Art", "Form"},
        {"Outfit", "Form"},
        {"SoulGem", "Form"},
        {"Sound", "Form"},
        {"SoundDescriptor", "Form"},
        {"TextureSet", "Form"},
        {"TreeObject", "Form"},
        {"Flora", "Form"},
        {"Apparatus", "Form"},
        {"CombatStyle", "Form"},
        {"ConstructibleObject", "Form"},
        {"ColorForm", "Form"},
        {"EquipSlot", "Form"},
        {"ActorBase", "Form"},
        {"ActorValueInfo", "Form"},
        {"DefaultObjectManager", "Form"},
        {"Activator", "Form"},
        {"Container", "Form"},
        {"Door", "Form"},
        {"Furniture", "Form"},
        {"Light", "Form"},
        {"MiscObject", "Form"},
        {"Static", "Form"},
        {"Key", "MiscObject"},
        {"Location", "Form"},
        {"WorldSpace", "Form"},
        {"GlobalVariable", "Form"},
        {"Message", "Form"},
        {"Package", "Form"},
        {"Scene", "Form"},
        {"Topic", "Form"},
        {"TopicInfo", "Form"},
        {"VoiceType", "Form"},
        {"WordOfPower", "Form"},
        {"Idle", "Form"},
        {"ImageSpaceModifier", "Form"},
        {"ImpactDataSet", "Form"},
        {"Hazard", "Form"},
        {"Projectile", "Form"},
        {"Explosion", "Form"},
        {"VisualEffect", "Form"},
        {"MusicType", "Form"},
        {"EncounterZone", "Form"},
        {"Class", "Form"},
        {"AssociationType", "Form"},
        {"EffectShader", "Form"},
        {"TalkingActivator", "Activator"},
    };
    if (!cls || !cls[0]) return NULL;
    for (size_t i = 0; i < sizeof kParents / sizeof kParents[0]; i++) {
        if (!strcasecmp(cls, kParents[i].child)) return kParents[i].parent;
    }
    return NULL;
}

// ---- per-scan accumulator ------------------------------------------------------------------------
typedef struct {
    char *child;
    char *parent;
} ModParentEntry;

typedef struct {
    const SkseNativeSpec *spec;
    int calls;
    int implemented;
} CallHit;

typedef struct {
    uint8_t *data;
    size_t len;
} PexBlob;

typedef struct {
    PexBlob *blobs;
    size_t blob_count, blob_cap;

    ModParentEntry *parents;
    size_t parent_count, parent_cap;

    CallHit *hits;
    size_t hit_count, hit_cap;

    char **dlls;
    size_t dll_count, dll_cap;
} ScanCtx;

static void ctx_free(ScanCtx *ctx) {
    for (size_t i = 0; i < ctx->blob_count; i++) free(ctx->blobs[i].data);
    free(ctx->blobs);
    for (size_t i = 0; i < ctx->parent_count; i++) {
        free(ctx->parents[i].child);
        free(ctx->parents[i].parent);
    }
    free(ctx->parents);
    free(ctx->hits);
    for (size_t i = 0; i < ctx->dll_count; i++) free(ctx->dlls[i]);
    free(ctx->dlls);
    memset(ctx, 0, sizeof *ctx);
}

static void ctx_add_blob(ScanCtx *ctx, uint8_t *data, size_t len) {
    if (!data || len < 16) { free(data); return; }
    if (ctx->blob_count >= 4096) { free(data); return; }
    if (ctx->blob_count == ctx->blob_cap) {
        size_t cap = ctx->blob_cap ? ctx->blob_cap * 2 : 32;
        PexBlob *nb = realloc(ctx->blobs, cap * sizeof *nb);
        if (!nb) { free(data); return; }
        ctx->blobs = nb;
        ctx->blob_cap = cap;
    }
    ctx->blobs[ctx->blob_count].data = data;
    ctx->blobs[ctx->blob_count].len = len;
    ctx->blob_count++;
}

static void ctx_add_parent(ScanCtx *ctx, const char *child, const char *parent) {
    if (!child || !child[0] || !parent || !parent[0]) return;
    for (size_t i = 0; i < ctx->parent_count; i++) {
        if (!strcasecmp(ctx->parents[i].child, child)) return;
    }
    if (ctx->parent_count == ctx->parent_cap) {
        size_t cap = ctx->parent_cap ? ctx->parent_cap * 2 : 32;
        ModParentEntry *np = realloc(ctx->parents, cap * sizeof *np);
        if (!np) return;
        ctx->parents = np;
        ctx->parent_cap = cap;
    }
    ctx->parents[ctx->parent_count].child = strdup(child);
    ctx->parents[ctx->parent_count].parent = strdup(parent);
    if (ctx->parents[ctx->parent_count].child && ctx->parents[ctx->parent_count].parent) {
        ctx->parent_count++;
    } else {
        free(ctx->parents[ctx->parent_count].child);
        free(ctx->parents[ctx->parent_count].parent);
    }
}

static const char *ctx_parent_of(const ScanCtx *ctx, const char *cls) {
    if (!cls || !cls[0]) return NULL;
    for (size_t i = 0; i < ctx->parent_count; i++) {
        if (!strcasecmp(ctx->parents[i].child, cls)) return ctx->parents[i].parent;
    }
    return vanilla_parent_class(cls);
}

static void ctx_record_hit(ScanCtx *ctx, const SkseNativeSpec *spec) {
    if (!spec) return;
    for (size_t i = 0; i < ctx->hit_count; i++) {
        if (ctx->hits[i].spec == spec) {
            ctx->hits[i].calls++;
            return;
        }
    }
    if (ctx->hit_count == ctx->hit_cap) {
        size_t cap = ctx->hit_cap ? ctx->hit_cap * 2 : 32;
        CallHit *nh = realloc(ctx->hits, cap * sizeof *nh);
        if (!nh) return;
        ctx->hits = nh;
        ctx->hit_cap = cap;
    }
    ctx->hits[ctx->hit_count].spec = spec;
    ctx->hits[ctx->hit_count].calls = 1;
    ctx->hits[ctx->hit_count].implemented = skse_papyrus_is_implemented(spec->owner, spec->name);
    ctx->hit_count++;
}

static void ctx_add_dll(ScanCtx *ctx, const char *name) {
    if (!name || !name[0] || ctx->dll_count >= 64) return;
    for (size_t i = 0; i < ctx->dll_count; i++) {
        if (!strcasecmp(ctx->dlls[i], name)) return;
    }
    if (ctx->dll_count == ctx->dll_cap) {
        size_t cap = ctx->dll_cap ? ctx->dll_cap * 2 : 8;
        char **nd = realloc(ctx->dlls, cap * sizeof *nd);
        if (!nd) return;
        ctx->dlls = nd;
        ctx->dll_cap = cap;
    }
    char *copy = strdup(name);
    if (copy) ctx->dlls[ctx->dll_count++] = copy;
}

// Resolve a method call on `cls` by walking the mod + vanilla inheritance chain.
static const SkseNativeSpec *resolve_method(const ScanCtx *ctx, const char *cls, const char *fn) {
    const char *cur = cls;
    for (int depth = 0; depth < 16 && cur && cur[0]; depth++) {
        const SkseNativeSpec *spec = find_skse_spec(cur, fn, 0);
        if (spec) return spec;
        cur = ctx_parent_of(ctx, cur);
    }
    return NULL;
}

// ---- big-endian PEX reader -----------------------------------------------------------------------
typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int err;
} Reader;

static uint8_t rd_u8(Reader *r) {
    if (r->err || r->pos + 1 > r->len) { r->err = 1; return 0; }
    return r->buf[r->pos++];
}
static uint16_t rd_u16be(Reader *r) {
    if (r->err || r->pos + 2 > r->len) { r->err = 1; return 0; }
    uint16_t v = ((uint16_t)r->buf[r->pos] << 8) | r->buf[r->pos + 1];
    r->pos += 2;
    return v;
}
static uint32_t rd_u32be(Reader *r) {
    if (r->err || r->pos + 4 > r->len) { r->err = 1; return 0; }
    uint32_t v = ((uint32_t)r->buf[r->pos] << 24) | ((uint32_t)r->buf[r->pos + 1] << 16) |
                 ((uint32_t)r->buf[r->pos + 2] << 8) | r->buf[r->pos + 3];
    r->pos += 4;
    return v;
}
static void rd_skip(Reader *r, size_t n) {
    if (r->err || n > r->len - r->pos) { r->err = 1; return; }
    r->pos += n;
}
static void rd_skip_wstring(Reader *r) {
    uint16_t l = rd_u16be(r);
    rd_skip(r, l);
}

typedef struct {
    uint8_t type;
    uint32_t val; // string table index for type 1/2, or uint32/float/bool for 3/4/5
} PexVar;

static PexVar rd_var(Reader *r) {
    PexVar v = {0, 0};
    v.type = rd_u8(r);
    if (r->err) return v;
    switch (v.type) {
    case 0: break;
    case 1: case 2: v.val = rd_u16be(r); break;
    case 3: case 4: v.val = rd_u32be(r); break;
    case 5: v.val = rd_u8(r); break;
    default: r->err = 1; break;
    }
    return v;
}

typedef struct {
    char **items;
    size_t count;
} StrTable;

static void strtable_free(StrTable *st) {
    for (size_t i = 0; i < st->count; i++) free(st->items[i]);
    free(st->items);
    st->items = NULL;
    st->count = 0;
}

static const char *strtable_get(const StrTable *st, uint32_t idx) {
    return (idx < st->count && st->items[idx]) ? st->items[idx] : "";
}

static int pex_read_header(Reader *r, StrTable *st) {
    uint32_t magic = rd_u32be(r);
    if (r->err || magic != 0xFA57C0DEu) return 0;
    rd_skip(r, 12); // major, minor, gameID, compilationTime
    rd_skip_wstring(r); // source
    rd_skip_wstring(r); // user
    rd_skip_wstring(r); // machine
    uint16_t scnt = rd_u16be(r);
    if (r->err) return 0;
    st->items = calloc(scnt ? scnt : 1, sizeof(char *));
    if (!st->items) return 0;
    st->count = scnt;
    for (uint16_t i = 0; i < scnt; i++) {
        uint16_t l = rd_u16be(r);
        if (r->err || l > r->len - r->pos) { r->err = 1; return 0; }
        char *s = malloc((size_t)l + 1);
        if (!s) { r->err = 1; return 0; }
        memcpy(s, r->buf + r->pos, l);
        s[l] = 0;
        r->pos += l;
        st->items[i] = s;
    }
    uint8_t has_dbg = rd_u8(r);
    if (has_dbg) {
        rd_skip(r, 8); // modTime
        uint16_t fcnt = rd_u16be(r);
        for (uint16_t i = 0; i < fcnt && !r->err; i++) {
            rd_skip(r, 7);
            uint16_t icnt = rd_u16be(r);
            rd_skip(r, (size_t)icnt * 2);
        }
    }
    uint16_t ufcnt = rd_u16be(r);
    rd_skip(r, (size_t)ufcnt * 3);
    return !r->err;
}

// Pass 1: record (object -> parent) class relationships across all .pex files in the mod.
static void pex_collect_parents(ScanCtx *ctx, const uint8_t *data, size_t len) {
    Reader r = {data, len, 0, 0};
    StrTable st = {0};
    if (!pex_read_header(&r, &st)) { strtable_free(&st); return; }
    uint16_t obj_cnt = rd_u16be(&r);
    for (uint16_t o = 0; o < obj_cnt && !r.err; o++) {
        uint16_t name_idx = rd_u16be(&r);
        uint32_t size = rd_u32be(&r);
        if (r.err || size < 4 || size - 4 > r.len - r.pos) { r.err = 1; break; }
        size_t obj_end = r.pos + (size - 4);
        uint16_t parent_idx = rd_u16be(&r);
        if (!r.err) ctx_add_parent(ctx, strtable_get(&st, name_idx), strtable_get(&st, parent_idx));
        r.pos = obj_end;
    }
    strtable_free(&st);
}

typedef struct {
    const char *name;
    const char *type;
} VarBinding;

static const char *lookup_var_type(const VarBinding *vars, size_t count, const char *name) {
    if (!name || !name[0]) return NULL;
    for (size_t i = count; i > 0; i--) {
        if (!strcasecmp(vars[i - 1].name, name)) return vars[i - 1].type;
    }
    return NULL;
}

static const uint8_t kOpFixedArgs[36] = {
    0, 3, 3, 3, 3, 3, 3, 3, 3, 3, // 0x00..0x09
    2, 2, 2, 2, 2, 3, 3, 3, 3, 3, // 0x0A..0x13
    1, 2, 2, 3, 2, 3, 1, 3, 3, 3, // 0x14..0x1D
    2, 2, 3, 3, 4, 4,             // 0x1E..0x23
};

static void pex_scan_func(ScanCtx *ctx, Reader *r, const StrTable *st,
                          const char *obj_name, const char *parent_name,
                          const VarBinding *obj_vars, size_t obj_var_count) {
    rd_skip(r, 9); // returnType(2), docstring(2), userFlags(4), flags(1)
    uint16_t pcnt = rd_u16be(r);
    if (r->err) return;

    // Build local symbol table (object vars + self + params + locals).
    size_t base_cap = obj_var_count + 1 + pcnt;
    VarBinding *vars = malloc((base_cap + 64) * sizeof *vars);
    size_t vcap = base_cap + 64;
    size_t vcnt = 0;
    if (!vars) { r->err = 1; return; }
    if (obj_var_count) {
        memcpy(vars, obj_vars, obj_var_count * sizeof *vars);
        vcnt = obj_var_count;
    }
    vars[vcnt++] = (VarBinding){"self", obj_name};

    for (uint16_t i = 0; i < pcnt && !r->err; i++) {
        uint16_t ni = rd_u16be(r), ti = rd_u16be(r);
        vars[vcnt++] = (VarBinding){strtable_get(st, ni), strtable_get(st, ti)};
    }
    uint16_t lcnt = rd_u16be(r);
    if (r->err) { free(vars); return; }
    if (vcnt + lcnt > vcap) {
        vcap = vcnt + lcnt;
        VarBinding *nv = realloc(vars, vcap * sizeof *nv);
        if (!nv) { free(vars); r->err = 1; return; }
        vars = nv;
    }
    for (uint16_t i = 0; i < lcnt && !r->err; i++) {
        uint16_t ni = rd_u16be(r), ti = rd_u16be(r);
        vars[vcnt++] = (VarBinding){strtable_get(st, ni), strtable_get(st, ti)};
    }

    uint16_t icnt = rd_u16be(r);
    for (uint16_t i = 0; i < icnt && !r->err; i++) {
        uint8_t op = rd_u8(r);
        if (r->err || op >= sizeof kOpFixedArgs) { r->err = 1; break; }
        uint8_t nargs = kOpFixedArgs[op];
        PexVar args[4] = {{0}};
        for (uint8_t a = 0; a < nargs; a++) args[a] = rd_var(r);
        if (op == 0x17 || op == 0x18 || op == 0x19) {
            PexVar vlen = rd_var(r);
            if (r->err || vlen.type != 3 || vlen.val > 1024) { r->err = 1; break; }
            for (uint32_t a = 0; a < vlen.val; a++) (void)rd_var(r);
        }
        if (r->err) break;
        if (op == 0x19) { // CALLSTATIC(typeName, funcName, dest)
            if (args[0].type == 1 && args[1].type == 1) {
                const char *cls = strtable_get(st, args[0].val);
                const char *fn = strtable_get(st, args[1].val);
                ctx_record_hit(ctx, find_skse_spec(cls, fn, 1));
            }
        } else if (op == 0x17) { // CALLMETHOD(funcName, object, dest)
            if (args[0].type == 1 && args[1].type == 1) {
                const char *fn = strtable_get(st, args[0].val);
                const char *vname = strtable_get(st, args[1].val);
                const char *cls = lookup_var_type(vars, vcnt, vname);
                if (cls) ctx_record_hit(ctx, resolve_method(ctx, cls, fn));
            }
        } else if (op == 0x18) { // CALLPARENT(funcName, dest)
            if (args[0].type == 1 && parent_name && parent_name[0]) {
                const char *fn = strtable_get(st, args[0].val);
                ctx_record_hit(ctx, resolve_method(ctx, parent_name, fn));
            }
        }
    }
    free(vars);
}

// Pass 2: scan all functions in a .pex blob for SKSE native calls.
static void pex_scan_calls(ScanCtx *ctx, const uint8_t *data, size_t len) {
    Reader r = {data, len, 0, 0};
    StrTable st = {0};
    if (!pex_read_header(&r, &st)) { strtable_free(&st); return; }
    uint16_t obj_cnt = rd_u16be(&r);
    for (uint16_t o = 0; o < obj_cnt && !r.err; o++) {
        uint16_t name_idx = rd_u16be(&r);
        uint32_t size = rd_u32be(&r);
        if (r.err || size < 4 || size - 4 > r.len - r.pos) { r.err = 1; break; }
        size_t obj_end = r.pos + (size - 4);
        uint16_t parent_idx = rd_u16be(&r);
        rd_skip(&r, 8); // docstring(2), userFlags(4), autoState(2)
        const char *obj_name = strtable_get(&st, name_idx);
        const char *parent_name = strtable_get(&st, parent_idx);

        uint16_t vcnt = rd_u16be(&r);
        size_t ov_cap = (size_t)vcnt + 16;
        VarBinding *ovars = malloc(ov_cap * sizeof *ovars);
        size_t ov_cnt = 0;
        if (!ovars) { r.err = 1; break; }
        for (uint16_t v = 0; v < vcnt && !r.err; v++) {
            uint16_t ni = rd_u16be(&r), ti = rd_u16be(&r);
            rd_skip(&r, 4); // userFlags
            (void)rd_var(&r);
            ovars[ov_cnt++] = (VarBinding){strtable_get(&st, ni), strtable_get(&st, ti)};
        }

        uint16_t prcnt = rd_u16be(&r);
        if (!r.err && ov_cnt + prcnt > ov_cap) {
            ov_cap = ov_cnt + prcnt;
            VarBinding *nv = realloc(ovars, ov_cap * sizeof *nv);
            if (!nv) { free(ovars); r.err = 1; break; }
            ovars = nv;
        }
        for (uint16_t p = 0; p < prcnt && !r.err; p++) {
            uint16_t ni = rd_u16be(&r), ti = rd_u16be(&r);
            rd_skip(&r, 6); // docstring(2), userFlags(4)
            uint8_t pflags = rd_u8(&r);
            ovars[ov_cnt++] = (VarBinding){strtable_get(&st, ni), strtable_get(&st, ti)};
            if (pflags & 4) {
                rd_skip(&r, 2); // autoVarName
            } else {
                if (pflags & 1) pex_scan_func(ctx, &r, &st, obj_name, parent_name, ovars, ov_cnt);
                if (pflags & 2) pex_scan_func(ctx, &r, &st, obj_name, parent_name, ovars, ov_cnt);
            }
        }

        uint16_t scnt = rd_u16be(&r);
        for (uint16_t s = 0; s < scnt && !r.err; s++) {
            rd_skip(&r, 2); // stateName
            uint16_t fcnt = rd_u16be(&r);
            for (uint16_t f = 0; f < fcnt && !r.err; f++) {
                rd_skip(&r, 2); // funcName
                pex_scan_func(ctx, &r, &st, obj_name, parent_name, ovars, ov_cnt);
            }
        }
        free(ovars);
        r.pos = obj_end;
    }
    strtable_free(&st);
}

// ---- Skyrim Classic BSA (v104) reader ------------------------------------------------------------
static uint32_t rd_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int has_suffix_ci(const char *s, const char *suf) {
    size_t sl = strlen(s), sufl = strlen(suf);
    return sl >= sufl && strcasecmp(s + sl - sufl, suf) == 0;
}

static void collect_bsa_pex(ScanCtx *ctx, const char *bsa_path) {
    FILE *fp = fopen(bsa_path, "rb");
    if (!fp) return;
    struct stat st;
    if (fstat(fileno(fp), &st) != 0 || st.st_size < 36) { fclose(fp); return; }
    size_t fsize = (size_t)st.st_size;

    uint8_t hdr[36];
    if (fread(hdr, 1, 36, fp) != 36) { fclose(fp); return; }
    if (memcmp(hdr, "BSA\0", 4) != 0) { fclose(fp); return; }
    uint32_t ver = rd_u32le(hdr + 4);
    uint32_t off = rd_u32le(hdr + 8);
    uint32_t arch_flags = rd_u32le(hdr + 12);
    uint32_t folder_cnt = rd_u32le(hdr + 16);
    uint32_t file_cnt = rd_u32le(hdr + 20);
    uint32_t total_folder_len = rd_u32le(hdr + 24);
    uint32_t total_file_len = rd_u32le(hdr + 28);
    if ((ver != 103 && ver != 104) || off != 36 || folder_cnt == 0 || file_cnt == 0 ||
        folder_cnt > 100000 || file_cnt > 500000) {
        fclose(fp);
        return;
    }

    // Read only the directory/header tables (not the entire BSA body — USLEEP is 600 MB!).
    size_t folder_rec_bytes = (size_t)folder_cnt * 16;
    size_t file_blocks_bytes = (size_t)folder_cnt + (size_t)total_folder_len + (size_t)file_cnt * 16;
    size_t meta_bytes = folder_rec_bytes + file_blocks_bytes + (size_t)total_file_len;
    if (off + meta_bytes > fsize || meta_bytes > 64u * 1024u * 1024u) {
        fclose(fp);
        return;
    }
    uint8_t *meta = malloc(meta_bytes);
    if (!meta) { fclose(fp); return; }
    if (fread(meta, 1, meta_bytes, fp) != meta_bytes) { free(meta); fclose(fp); return; }

    typedef struct { uint32_t raw_size, data_off; int comp; } BsaEntry;
    BsaEntry *entries = malloc((size_t)file_cnt * sizeof *entries);
    if (!entries) { free(meta); fclose(fp); return; }

    size_t fidx = 0;
    size_t last_end = folder_rec_bytes;
    int default_comp = (arch_flags & 0x4u) != 0;
    for (uint32_t fi = 0; fi < folder_cnt; fi++) {
        const uint8_t *frec = meta + (size_t)fi * 16;
        uint32_t cnt = rd_u32le(frec + 8);
        uint32_t foff = rd_u32le(frec + 12);
        if (foff < total_file_len + off) { free(entries); free(meta); fclose(fp); return; }
        size_t p = (size_t)(foff - total_file_len - off);
        if (arch_flags & 0x1u) {
            if (p >= meta_bytes) { free(entries); free(meta); fclose(fp); return; }
            uint8_t nlen = meta[p];
            p += 1u + nlen;
        }
        if (p + (size_t)cnt * 16 > meta_bytes) { free(entries); free(meta); fclose(fp); return; }
        for (uint32_t j = 0; j < cnt && fidx < file_cnt; j++, fidx++) {
            const uint8_t *er = meta + p + (size_t)j * 16;
            uint32_t sz = rd_u32le(er + 8);
            uint32_t doff = rd_u32le(er + 12);
            entries[fidx].comp = default_comp ^ ((sz & (1u << 30)) != 0);
            entries[fidx].raw_size = sz & 0x3FFFFFFFu;
            entries[fidx].data_off = doff;
        }
        p += (size_t)cnt * 16;
        if (p > last_end) last_end = p;
    }

    // Walk the null-terminated filename block starting at last_end.
    size_t np = last_end;
    size_t name_end = last_end + total_file_len;
    if (name_end > meta_bytes) name_end = meta_bytes;
    for (size_t i = 0; i < fidx && np < name_end; i++) {
        const char *fname = (const char *)(meta + np);
        size_t rem = name_end - np;
        size_t slen = strnlen(fname, rem);
        np += slen + (slen < rem ? 1 : 0);
        if (!has_suffix_ci(fname, ".pex")) continue;

        uint32_t doff = entries[i].data_off;
        uint32_t rsz = entries[i].raw_size;
        if (rsz == 0 || rsz > 16u * 1024u * 1024u || (size_t)doff + rsz > fsize) continue;
        if (fseeko(fp, (off_t)doff, SEEK_SET) != 0) continue;
        uint8_t *raw = malloc(rsz);
        if (!raw) continue;
        if (fread(raw, 1, rsz, fp) != rsz) { free(raw); continue; }

        uint8_t *payload = raw;
        size_t plen = rsz;
        if (arch_flags & 0x100u) { // embedded filename prefix in data block
            uint8_t elen = payload[0];
            if ((size_t)1 + elen >= plen) { free(raw); continue; }
            payload += 1 + elen;
            plen -= 1 + elen;
        }
        if (entries[i].comp) {
            if (plen < 5) { free(raw); continue; }
            uint32_t uncomp = rd_u32le(payload);
            if (uncomp == 0 || uncomp > 16u * 1024u * 1024u) { free(raw); continue; }
            uint8_t *out = malloc(uncomp);
            if (!out) { free(raw); continue; }
            uLongf destLen = uncomp;
            if (uncompress(out, &destLen, payload + 4, (uLong)(plen - 4)) == Z_OK) {
                ctx_add_blob(ctx, out, (size_t)destLen);
            } else {
                free(out);
            }
            free(raw);
        } else {
            if (payload != raw) {
                memmove(raw, payload, plen);
            }
            ctx_add_blob(ctx, raw, plen);
        }
    }

    free(entries);
    free(meta);
    fclose(fp);
}

static void collect_loose_pex_dir(ScanCtx *ctx, const char *dir_path) {
    DIR *d = opendir(dir_path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!has_suffix_ci(e->d_name, ".pex")) continue;
        char full[1400];
        snprintf(full, sizeof full, "%s/%s", dir_path, e->d_name);
        FILE *fp = fopen(full, "rb");
        if (!fp) continue;
        struct stat st;
        if (fstat(fileno(fp), &st) == 0 && st.st_size >= 16 && st.st_size <= 16 * 1024 * 1024) {
            uint8_t *buf = malloc((size_t)st.st_size);
            if (buf) {
                if (fread(buf, 1, (size_t)st.st_size, fp) == (size_t)st.st_size)
                    ctx_add_blob(ctx, buf, (size_t)st.st_size);
                else
                    free(buf);
            }
        }
        fclose(fp);
    }
    closedir(d);
}

static void collect_skse_dlls(ScanCtx *ctx, const char *mod_dir) {
    // Case-insensitive lookup for <mod_dir>/SKSE/Plugins/*.dll
    DIR *d = opendir(mod_dir);
    if (!d) return;
    char skse_dir[1400] = {0};
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcasecmp(e->d_name, "SKSE")) {
            snprintf(skse_dir, sizeof skse_dir, "%s/%s", mod_dir, e->d_name);
            break;
        }
    }
    closedir(d);
    if (!skse_dir[0]) return;

    d = opendir(skse_dir);
    if (!d) return;
    char plugins_dir[1400] = {0};
    while ((e = readdir(d))) {
        if (!strcasecmp(e->d_name, "Plugins")) {
            snprintf(plugins_dir, sizeof plugins_dir, "%s/%s", skse_dir, e->d_name);
            break;
        }
    }
    closedir(d);
    if (!plugins_dir[0]) return;

    d = opendir(plugins_dir);
    if (!d) return;
    while ((e = readdir(d))) {
        if (has_suffix_ci(e->d_name, ".dll")) ctx_add_dll(ctx, e->d_name);
    }
    closedir(d);
}

static int is_official_skyrim_plugin(const char *leaf) {
    static const char *const kOfficial[] = {
        "Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm",
        "HighResTexturePack01.esp", "HighResTexturePack02.esp", "HighResTexturePack03.esp",
    };
    for (size_t i = 0; i < sizeof kOfficial / sizeof kOfficial[0]; i++) {
        if (!strcasecmp(leaf, kOfficial[i])) return 1;
    }
    return 0;
}

static int cmp_hit_desc(const void *a, const void *b) {
    const CallHit *ha = a, *hb = b;
    if (ha->implemented != hb->implemented) return ha->implemented - hb->implemented; // missing first
    if (hb->calls != ha->calls) return hb->calls - ha->calls;
    int c = strcasecmp(ha->spec->owner, hb->spec->owner);
    return c ? c : strcasecmp(ha->spec->name, hb->spec->name);
}

int skse_compat_scan_plugin(const char *plugin_path, FmeMacbethCompat *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    out->status = FME_MACBETH_COMPAT_UNAVAILABLE;
    if (!plugin_path || !plugin_path[0]) return 0;

    struct stat pst;
    if (stat(plugin_path, &pst) != 0) return 0;

    const char *slash = strrchr(plugin_path, '/');
    const char *leaf = slash ? slash + 1 : plugin_path;
    char dir[1200];
    if (slash) {
        size_t dlen = (size_t)(slash - plugin_path);
        if (dlen >= sizeof dir) dlen = sizeof dir - 1;
        memcpy(dir, plugin_path, dlen);
        dir[dlen] = 0;
    } else {
        snprintf(dir, sizeof dir, ".");
    }

    if (is_official_skyrim_plugin(leaf)) {
        out->status = FME_MACBETH_COMPAT_PLAIN;
        snprintf(out->report, sizeof out->report, "Official Skyrim master/DLC — vanilla Papyrus scripts.");
        return 1;
    }

    // Plugin stem (without .esp/.esm)
    char stem[256];
    snprintf(stem, sizeof stem, "%s", leaf);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    size_t stem_len = strlen(stem);

    ScanCtx ctx = {0};

    // 1. Matching BSA archive(s) in the same directory (<stem>.bsa or <stem> - *.bsa)
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!has_suffix_ci(e->d_name, ".bsa")) continue;
            size_t elen = strlen(e->d_name);
            int match = 0;
            if (elen == stem_len + 4 && !strncasecmp(e->d_name, stem, stem_len)) {
                match = 1;
            } else if (elen > stem_len + 7 && !strncasecmp(e->d_name, stem, stem_len) &&
                       !strncasecmp(e->d_name + stem_len, " - ", 3)) {
                match = 1;
            }
            if (match) {
                char bsa_path[1400];
                snprintf(bsa_path, sizeof bsa_path, "%s/%s", dir, e->d_name);
                collect_bsa_pex(&ctx, bsa_path);
            }
        }
        closedir(d);
    }

    // 2. When the plugin lives in a dedicated mod directory (not shared GameData/Data),
    // also scan loose Scripts/*.pex and check SKSE/Plugins/*.dll.
    const char *dir_leaf = strrchr(dir, '/');
    dir_leaf = dir_leaf ? dir_leaf + 1 : dir;
    if (strcasecmp(dir_leaf, "Data") != 0) {
        d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!strcasecmp(e->d_name, "Scripts")) {
                    char sdir[1400];
                    snprintf(sdir, sizeof sdir, "%s/%s", dir, e->d_name);
                    collect_loose_pex_dir(&ctx, sdir);
                    break;
                }
            }
            closedir(d);
        }
        collect_skse_dlls(&ctx, dir);
    }

    // Pass 1: collect script inheritance chains; Pass 2: scan Papyrus calls.
    for (size_t i = 0; i < ctx.blob_count; i++) {
        pex_collect_parents(&ctx, ctx.blobs[i].data, ctx.blobs[i].len);
    }
    for (size_t i = 0; i < ctx.blob_count; i++) {
        pex_scan_calls(&ctx, ctx.blobs[i].data, ctx.blobs[i].len);
    }

    out->scripts = (int)ctx.blob_count;
    int total_cmds = 0, total_calls = 0, miss_cmds = 0, miss_calls = 0;
    for (size_t i = 0; i < ctx.hit_count; i++) {
        total_cmds++;
        total_calls += ctx.hits[i].calls;
        if (!ctx.hits[i].implemented) {
            miss_cmds++;
            miss_calls += ctx.hits[i].calls;
        }
    }
    out->commands = total_cmds;
    out->calls = total_calls;
    out->missing = miss_cmds;
    out->missing_calls = miss_calls;

    if (ctx.dll_count > 0 && total_cmds == 0) {
        out->status = FME_MACBETH_COMPAT_NO;
    } else if (total_cmds == 0) {
        out->status = FME_MACBETH_COMPAT_PLAIN;
    } else if (miss_cmds == 0 && ctx.dll_count == 0) {
        out->status = FME_MACBETH_COMPAT_OK;
    } else if (ctx.dll_count == 0 && miss_calls * 4 < total_calls) {
        out->status = FME_MACBETH_COMPAT_PARTIAL;
    } else {
        out->status = FME_MACBETH_COMPAT_NO;
    }

    // Format concise report (matching FME's style).
    char *p = out->report;
    size_t rem = sizeof out->report;
    int w = 0;
    if (ctx.blob_count == 0 && ctx.dll_count == 0) {
        w = snprintf(p, rem, "No Papyrus scripts (.pex) found in matching BSA or mod Scripts/.");
    } else if (total_cmds == 0 && ctx.dll_count == 0) {
        w = snprintf(p, rem, "%zu Papyrus script%s scanned; no SKSE native calls (vanilla).",
                     ctx.blob_count, ctx.blob_count == 1 ? "" : "s");
    } else {
        w = snprintf(p, rem, "%zu Papyrus script%s scanned; %d SKSE function%s (%d call%s)",
                     ctx.blob_count, ctx.blob_count == 1 ? "" : "s",
                     total_cmds, total_cmds == 1 ? "" : "s",
                     total_calls, total_calls == 1 ? "" : "s");
        if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
        if (miss_cmds == 0 && ctx.dll_count == 0) {
            w = snprintf(p, rem, " — all implemented.");
        } else {
            w = snprintf(p, rem, ", %d missing (%d call%s).",
                         miss_cmds, miss_calls, miss_calls == 1 ? "" : "s");
        }
    }
    if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }

    if (ctx.dll_count > 0 && rem > 1) {
        w = snprintf(p, rem, "\nUnsupported Windows SKSE DLL plugin%s:", ctx.dll_count == 1 ? "" : "s");
        if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
        for (size_t i = 0; i < ctx.dll_count && rem > 1; i++) {
            w = snprintf(p, rem, "\n  - SKSE/Plugins/%s (x86 DLL)", ctx.dlls[i]);
            if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
        }
    }

    if (ctx.hit_count > 0 && rem > 1) {
        qsort(ctx.hits, ctx.hit_count, sizeof ctx.hits[0], cmp_hit_desc);
        if (miss_cmds > 0) {
            w = snprintf(p, rem, "\n\nMissing SKSE functions:");
            if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
            for (size_t i = 0; i < ctx.hit_count && rem > 1; i++) {
                if (ctx.hits[i].implemented) break;
                w = snprintf(p, rem, "\n  - %s.%s (%dx)",
                             ctx.hits[i].spec->owner, ctx.hits[i].spec->name, ctx.hits[i].calls);
                if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
            }
        }
        int impl_cmds = total_cmds - miss_cmds;
        if (impl_cmds > 0 && rem > 1) {
            w = snprintf(p, rem, "\n\nImplemented SKSE functions (%d):", impl_cmds);
            if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
            for (size_t i = 0; i < ctx.hit_count && rem > 64; i++) {
                if (!ctx.hits[i].implemented) continue;
                w = snprintf(p, rem, "\n  + %s.%s (%dx)",
                             ctx.hits[i].spec->owner, ctx.hits[i].spec->name, ctx.hits[i].calls);
                if (w > 0 && (size_t)w < rem) { p += w; rem -= (size_t)w; }
            }
        }
    }

    ctx_free(&ctx);
    return 1;
}
#endif // WITH_SKSE
