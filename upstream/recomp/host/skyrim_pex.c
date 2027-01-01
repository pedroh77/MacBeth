// Skyrim Classic compiled Papyrus (.pex, big-endian 0xFA57C0DE) metadata parser.
#include "skyrim_pex.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const uint8_t kSkyrimPapyrusOpFixedArgs[36] = {
    0, 3, 3, 3, 3, 3, 3, 3, 3, 3, /* 0x00..0x09 */
    2, 2, 2, 2, 2, 3, 3, 3, 3, 3, /* 0x0A..0x13 */
    1, 2, 2, 3, 2, 3, 1, 3, 3, 3, /* 0x14..0x1D */
    2, 2, 3, 3, 4, 4,             /* 0x1E..0x23 */
};

uint64_t skyrim_papyrus_fnv1a_step(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= SKYRIM_FNV1A_64_PRIME;
    }
    return h;
}

uint64_t skyrim_papyrus_fnv1a_u8(uint64_t h, uint8_t v) {
    h ^= (uint64_t)v;
    h *= SKYRIM_FNV1A_64_PRIME;
    return h;
}

uint64_t skyrim_papyrus_fnv1a_u32(uint64_t h, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)(v & 0xFFu),
        (uint8_t)((v >> 8) & 0xFFu),
        (uint8_t)((v >> 16) & 0xFFu),
        (uint8_t)((v >> 24) & 0xFFu),
    };
    return skyrim_papyrus_fnv1a_step(h, b, 4);
}

uint64_t skyrim_papyrus_fnv1a_lower_str(uint64_t h, const char *s) {
    if (!s) s = "";
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)(unsigned char)tolower(*p);
        h *= SKYRIM_FNV1A_64_PRIME;
    }
    h ^= 0xFFu; // separator byte
    h *= SKYRIM_FNV1A_64_PRIME;
    return h;
}

static void pex_set_err(char *err, size_t cap, const char *fmt, ...) {
    if (!err || cap == 0) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int err;
} PexReader;

static uint8_t pex_u8(PexReader *r) {
    if (r->err || r->pos + 1 > r->len) { r->err = 1; return 0; }
    return r->buf[r->pos++];
}

static uint16_t pex_u16be(PexReader *r) {
    if (r->err || r->pos + 2 > r->len) { r->err = 1; return 0; }
    uint16_t v = (uint16_t)(((uint16_t)r->buf[r->pos] << 8) | r->buf[r->pos + 1]);
    r->pos += 2;
    return v;
}

static uint32_t pex_u32be(PexReader *r) {
    if (r->err || r->pos + 4 > r->len) { r->err = 1; return 0; }
    uint32_t v = ((uint32_t)r->buf[r->pos] << 24) | ((uint32_t)r->buf[r->pos + 1] << 16) |
                 ((uint32_t)r->buf[r->pos + 2] << 8) | r->buf[r->pos + 3];
    r->pos += 4;
    return v;
}

static uint64_t pex_u64be(PexReader *r) {
    uint64_t hi = pex_u32be(r);
    uint64_t lo = pex_u32be(r);
    return (hi << 32) | lo;
}

static void pex_skip(PexReader *r, size_t n) {
    if (r->err || n > r->len - r->pos) { r->err = 1; return; }
    r->pos += n;
}

static void pex_skip_wstr(PexReader *r) {
    uint16_t n = pex_u16be(r);
    pex_skip(r, n);
}

typedef struct {
    uint8_t type;
    uint32_t val;
} PexOpArg;

static PexOpArg pex_read_var_data(PexReader *r) {
    PexOpArg v = {0, 0};
    v.type = pex_u8(r);
    if (r->err) return v;
    switch (v.type) {
    case 0: break;
    case 1: case 2: v.val = pex_u16be(r); break;
    case 3: case 4: v.val = pex_u32be(r); break;
    case 5: v.val = pex_u8(r); break;
    default: r->err = 1; break;
    }
    return v;
}

typedef struct {
    char **items;
    size_t count;
} PexStrTable;

static void pex_strtab_free(PexStrTable *st) {
    if (st->items) {
        for (size_t i = 0; i < st->count; i++) free(st->items[i]);
        free(st->items);
    }
    st->items = NULL;
    st->count = 0;
}

static const char *pex_strtab_get(const PexStrTable *st, uint32_t idx) {
    return (idx < st->count && st->items[idx]) ? st->items[idx] : "";
}

static int pex_is_compiler_var(const char *name) {
    if (!name) return 0;
    size_t len = strlen(name);
    return len > 6 && name[0] == ':' && name[1] == ':' &&
           strcasecmp(name + len - 4, "_var") == 0;
}

static char *pex_dup(const char *s) {
    return strdup(s ? s : "");
}

static void pex_free_func(SkyrimPexFunc *f) {
    free(f->name);
    free(f->return_type);
    if (f->params) {
        for (uint16_t i = 0; i < f->param_count; i++) {
            free(f->params[i].name);
            free(f->params[i].type_name);
        }
        free(f->params);
    }
    if (f->locals) {
        for (uint16_t i = 0; i < f->local_count; i++) {
            free(f->locals[i].name);
            free(f->locals[i].type_name);
        }
        free(f->locals);
    }
    memset(f, 0, sizeof *f);
}

void skyrim_pex_free(SkyrimPexMeta *meta) {
    if (!meta) return;
    free(meta->script_name);
    free(meta->parent_name);
    free(meta->auto_state_name);
    if (meta->vars) {
        for (uint16_t i = 0; i < meta->var_count; i++) {
            free(meta->vars[i].name);
            free(meta->vars[i].type_name);
        }
        free(meta->vars);
    }
    if (meta->props) {
        for (uint16_t i = 0; i < meta->prop_count; i++) {
            free(meta->props[i].name);
            free(meta->props[i].type_name);
            free(meta->props[i].auto_var_name);
        }
        free(meta->props);
    }
    if (meta->states) {
        for (uint16_t i = 0; i < meta->state_count; i++) {
            free(meta->states[i].name);
            if (meta->states[i].funcs) {
                for (uint16_t j = 0; j < meta->states[i].func_count; j++) {
                    pex_free_func(&meta->states[i].funcs[j]);
                }
                free(meta->states[i].funcs);
            }
        }
        free(meta->states);
    }
    memset(meta, 0, sizeof *meta);
}

static uint64_t pex_hash_arg(uint64_t h, const PexStrTable *st, PexOpArg a) {
    h = skyrim_papyrus_fnv1a_u8(h, a.type);
    if (a.type == 1 || a.type == 2) {
        h = skyrim_papyrus_fnv1a_lower_str(h, pex_strtab_get(st, a.val));
    } else if (a.type == 3 || a.type == 4) {
        h = skyrim_papyrus_fnv1a_u32(h, a.val);
    } else if (a.type == 5) {
        h = skyrim_papyrus_fnv1a_u8(h, a.val ? 1u : 0u);
    }
    return h;
}

static int pex_parse_func(PexReader *r, const PexStrTable *st, const char *func_name,
                          SkyrimPexFunc *out) {
    memset(out, 0, sizeof *out);
    uint16_t ret_idx = pex_u16be(r);
    pex_skip(r, 2); // docstring
    pex_skip(r, 4); // userFlags
    uint8_t flags = pex_u8(r);
    uint16_t pcnt = pex_u16be(r);
    if (r->err) return 0;

    out->name = pex_dup(func_name);
    out->return_type = pex_dup(pex_strtab_get(st, ret_idx));
    out->flags = flags;
    if (!out->name || !out->return_type) return 0;

    uint64_t sig_h = SKYRIM_FNV1A_64_OFFSET;
    sig_h = skyrim_papyrus_fnv1a_lower_str(sig_h, out->return_type);
    sig_h = skyrim_papyrus_fnv1a_u8(sig_h, flags);
    sig_h = skyrim_papyrus_fnv1a_u32(sig_h, pcnt);

    uint64_t code_h = SKYRIM_FNV1A_64_OFFSET;
    code_h = skyrim_papyrus_fnv1a_lower_str(code_h, out->return_type);
    code_h = skyrim_papyrus_fnv1a_u8(code_h, flags);
    code_h = skyrim_papyrus_fnv1a_u32(code_h, pcnt);

    if (pcnt > 0) {
        out->params = calloc(pcnt, sizeof *out->params);
        if (!out->params) return 0;
        out->param_count = pcnt;
        for (uint16_t i = 0; i < pcnt; i++) {
            uint16_t ni = pex_u16be(r);
            uint16_t ti = pex_u16be(r);
            if (r->err) return 0;
            out->params[i].name = pex_dup(pex_strtab_get(st, ni));
            out->params[i].type_name = pex_dup(pex_strtab_get(st, ti));
            if (!out->params[i].name || !out->params[i].type_name) return 0;
            sig_h = skyrim_papyrus_fnv1a_lower_str(sig_h, out->params[i].type_name);
            code_h = skyrim_papyrus_fnv1a_lower_str(code_h, out->params[i].name);
            code_h = skyrim_papyrus_fnv1a_lower_str(code_h, out->params[i].type_name);
        }
    }

    uint16_t lcnt = pex_u16be(r);
    if (r->err) return 0;
    code_h = skyrim_papyrus_fnv1a_u32(code_h, lcnt);
    if (lcnt > 0) {
        out->locals = calloc(lcnt, sizeof *out->locals);
        if (!out->locals) return 0;
        out->local_count = lcnt;
        for (uint16_t i = 0; i < lcnt; i++) {
            uint16_t ni = pex_u16be(r);
            uint16_t ti = pex_u16be(r);
            if (r->err) return 0;
            out->locals[i].name = pex_dup(pex_strtab_get(st, ni));
            out->locals[i].type_name = pex_dup(pex_strtab_get(st, ti));
            if (!out->locals[i].name || !out->locals[i].type_name) return 0;
            code_h = skyrim_papyrus_fnv1a_lower_str(code_h, out->locals[i].name);
            code_h = skyrim_papyrus_fnv1a_lower_str(code_h, out->locals[i].type_name);
        }
    }

    uint16_t icnt = pex_u16be(r);
    if (r->err) return 0;
    out->opcode_count = icnt;
    code_h = skyrim_papyrus_fnv1a_u32(code_h, icnt);

    for (uint16_t i = 0; i < icnt; i++) {
        uint8_t op = pex_u8(r);
        if (r->err || op >= sizeof kSkyrimPapyrusOpFixedArgs) {
            r->err = 1;
            return 0;
        }
        code_h = skyrim_papyrus_fnv1a_u8(code_h, op);
        uint8_t nargs = kSkyrimPapyrusOpFixedArgs[op];
        for (uint8_t a = 0; a < nargs; a++) {
            PexOpArg arg = pex_read_var_data(r);
            if (r->err) return 0;
            code_h = pex_hash_arg(code_h, st, arg);
        }
        if (op == 0x17 || op == 0x18 || op == 0x19) {
            PexOpArg vlen = pex_read_var_data(r);
            if (r->err || vlen.type != 3 || vlen.val > 1024u) {
                r->err = 1;
                return 0;
            }
            code_h = skyrim_papyrus_fnv1a_u32(code_h, vlen.val);
            for (uint32_t a = 0; a < vlen.val; a++) {
                PexOpArg varg = pex_read_var_data(r);
                if (r->err) return 0;
                code_h = pex_hash_arg(code_h, st, varg);
            }
        }
    }

    out->signature_hash = sig_h;
    out->canonical_code_hash = code_h;
    return !r->err;
}

int skyrim_pex_parse(const uint8_t *data, size_t len, SkyrimPexMeta *out,
                     char *err, size_t err_cap) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (!data || len < 16) {
        pex_set_err(err, err_cap, "PEX data is empty or truncated (< 16 bytes).");
        return 0;
    }

    out->content_hash = skyrim_papyrus_fnv1a_step(SKYRIM_FNV1A_64_OFFSET, data, len);

    PexReader r = {data, len, 0, 0};
    uint32_t magic = pex_u32be(&r);
    if (r.err || magic != 0xFA57C0DEu) {
        pex_set_err(err, err_cap, "Invalid PEX magic (expected 0xFA57C0DE, got 0x%08X).", magic);
        return 0;
    }
    out->major_version = pex_u8(&r);
    out->minor_version = pex_u8(&r);
    out->game_id = pex_u16be(&r);
    out->compilation_time = pex_u64be(&r);
    pex_skip_wstr(&r); // source
    pex_skip_wstr(&r); // user
    pex_skip_wstr(&r); // machine

    uint16_t scnt = pex_u16be(&r);
    if (r.err) {
        pex_set_err(err, err_cap, "Truncated PEX header.");
        return 0;
    }

    PexStrTable st = {0};
    st.items = calloc(scnt ? scnt : 1, sizeof(char *));
    if (!st.items) {
        pex_set_err(err, err_cap, "Out of memory.");
        return 0;
    }
    st.count = scnt;
    for (uint16_t i = 0; i < scnt; i++) {
        uint16_t sl = pex_u16be(&r);
        if (r.err || sl > r.len - r.pos) {
            pex_strtab_free(&st);
            pex_set_err(err, err_cap, "Truncated PEX string table.");
            return 0;
        }
        char *s = malloc((size_t)sl + 1);
        if (!s) {
            pex_strtab_free(&st);
            pex_set_err(err, err_cap, "Out of memory.");
            return 0;
        }
        memcpy(s, r.buf + r.pos, sl);
        s[sl] = '\0';
        r.pos += sl;
        st.items[i] = s;
    }

    uint8_t has_dbg = pex_u8(&r);
    if (has_dbg) {
        pex_skip(&r, 8);
        uint16_t fcnt = pex_u16be(&r);
        for (uint16_t i = 0; i < fcnt && !r.err; i++) {
            pex_skip(&r, 7);
            uint16_t icnt = pex_u16be(&r);
            pex_skip(&r, (size_t)icnt * 2);
        }
    }
    uint16_t ufcnt = pex_u16be(&r);
    pex_skip(&r, (size_t)ufcnt * 3);
    if (r.err) {
        pex_strtab_free(&st);
        pex_set_err(err, err_cap, "Truncated PEX debug or user-flag section.");
        return 0;
    }

    uint16_t obj_cnt = pex_u16be(&r);
    if (r.err || obj_cnt == 0) {
        pex_strtab_free(&st);
        pex_set_err(err, err_cap, "PEX contains no script objects.");
        return 0;
    }

    // Parse first object (Skyrim Classic PEX has one object per script file).
    uint16_t name_idx = pex_u16be(&r);
    uint32_t obj_size = pex_u32be(&r);
    if (r.err || obj_size < 4 || (size_t)(obj_size - 4) > r.len - r.pos) {
        pex_strtab_free(&st);
        pex_set_err(err, err_cap, "Invalid PEX object size.");
        return 0;
    }
    size_t obj_end = r.pos + (size_t)(obj_size - 4);
    uint16_t parent_idx = pex_u16be(&r);
    pex_skip(&r, 2); // docstring
    pex_skip(&r, 4); // userFlags
    uint16_t auto_state_idx = pex_u16be(&r);
    if (r.err || r.pos > obj_end) {
        pex_strtab_free(&st);
        pex_set_err(err, err_cap, "Truncated PEX object header.");
        return 0;
    }

    out->script_name = pex_dup(pex_strtab_get(&st, name_idx));
    out->parent_name = pex_dup(pex_strtab_get(&st, parent_idx));
    out->auto_state_name = pex_dup(pex_strtab_get(&st, auto_state_idx));
    if (!out->script_name || !out->parent_name || !out->auto_state_name) goto fail_oom;

    // Variables
    uint16_t vcnt = pex_u16be(&r);
    if (r.err || r.pos > obj_end) goto fail_trunc;
    if (vcnt > 0) {
        out->vars = calloc(vcnt, sizeof *out->vars);
        if (!out->vars) goto fail_oom;
        out->var_count = vcnt;
        for (uint16_t i = 0; i < vcnt; i++) {
            uint16_t ni = pex_u16be(&r);
            uint16_t ti = pex_u16be(&r);
            uint32_t uf = pex_u32be(&r);
            PexOpArg def = pex_read_var_data(&r);
            if (r.err || r.pos > obj_end) goto fail_trunc;
            out->vars[i].name = pex_dup(pex_strtab_get(&st, ni));
            out->vars[i].type_name = pex_dup(pex_strtab_get(&st, ti));
            out->vars[i].user_flags = uf;
            out->vars[i].default_type = def.type;
            out->vars[i].is_compiler_var = (uint8_t)pex_is_compiler_var(out->vars[i].name);
            if (!out->vars[i].name || !out->vars[i].type_name) goto fail_oom;
        }
    }

    // Properties
    uint16_t prcnt = pex_u16be(&r);
    if (r.err || r.pos > obj_end) goto fail_trunc;
    if (prcnt > 0) {
        out->props = calloc(prcnt, sizeof *out->props);
        if (!out->props) goto fail_oom;
        out->prop_count = prcnt;
        for (uint16_t i = 0; i < prcnt; i++) {
            uint16_t ni = pex_u16be(&r);
            uint16_t ti = pex_u16be(&r);
            pex_skip(&r, 2); // docstring
            pex_skip(&r, 4); // userFlags
            uint8_t pf = pex_u8(&r);
            if (r.err || r.pos > obj_end) goto fail_trunc;
            out->props[i].name = pex_dup(pex_strtab_get(&st, ni));
            out->props[i].type_name = pex_dup(pex_strtab_get(&st, ti));
            out->props[i].flags = pf;
            if (!out->props[i].name || !out->props[i].type_name) goto fail_oom;
            if (pf & 4u) {
                uint16_t avi = pex_u16be(&r);
                if (r.err || r.pos > obj_end) goto fail_trunc;
                out->props[i].auto_var_name = pex_dup(pex_strtab_get(&st, avi));
                if (!out->props[i].auto_var_name) goto fail_oom;
            } else {
                SkyrimPexFunc tmp = {0};
                if (pf & 1u) {
                    if (!pex_parse_func(&r, &st, "", &tmp)) { pex_free_func(&tmp); goto fail_trunc; }
                    pex_free_func(&tmp);
                }
                if (pf & 2u) {
                    if (!pex_parse_func(&r, &st, "", &tmp)) { pex_free_func(&tmp); goto fail_trunc; }
                    pex_free_func(&tmp);
                }
            }
        }
    }

    // States & functions
    uint16_t state_cnt = pex_u16be(&r);
    if (r.err || r.pos > obj_end) goto fail_trunc;
    if (state_cnt > 0) {
        out->states = calloc(state_cnt, sizeof *out->states);
        if (!out->states) goto fail_oom;
        out->state_count = state_cnt;
        for (uint16_t s = 0; s < state_cnt; s++) {
            uint16_t sni = pex_u16be(&r);
            uint16_t fcnt = pex_u16be(&r);
            if (r.err || r.pos > obj_end) goto fail_trunc;
            out->states[s].name = pex_dup(pex_strtab_get(&st, sni));
            if (!out->states[s].name) goto fail_oom;
            if (fcnt > 0) {
                out->states[s].funcs = calloc(fcnt, sizeof *out->states[s].funcs);
                if (!out->states[s].funcs) goto fail_oom;
                out->states[s].func_count = fcnt;
                for (uint16_t f = 0; f < fcnt; f++) {
                    uint16_t fni = pex_u16be(&r);
                    if (r.err || r.pos > obj_end) goto fail_trunc;
                    if (!pex_parse_func(&r, &st, pex_strtab_get(&st, fni),
                                        &out->states[s].funcs[f]) || r.pos > obj_end) {
                        goto fail_trunc;
                    }
                }
            }
        }
    }

    pex_strtab_free(&st);
    return 1;

fail_oom:
    pex_strtab_free(&st);
    skyrim_pex_free(out);
    pex_set_err(err, err_cap, "Out of memory parsing PEX.");
    return 0;

fail_trunc:
    pex_strtab_free(&st);
    skyrim_pex_free(out);
    pex_set_err(err, err_cap, "Truncated or malformed PEX object body.");
    return 0;
}

const SkyrimPexVar *skyrim_pex_find_var(const SkyrimPexMeta *meta, const char *var_name) {
    if (!meta || !var_name) return NULL;
    for (uint16_t i = 0; i < meta->var_count; i++) {
        if (meta->vars[i].name && strcasecmp(meta->vars[i].name, var_name) == 0) {
            return &meta->vars[i];
        }
    }
    return NULL;
}

const SkyrimPexState *skyrim_pex_find_state(const SkyrimPexMeta *meta, const char *state_name) {
    if (!meta) return NULL;
    if (!state_name) state_name = "";
    for (uint16_t i = 0; i < meta->state_count; i++) {
        if (meta->states[i].name && strcasecmp(meta->states[i].name, state_name) == 0) {
            return &meta->states[i];
        }
    }
    return NULL;
}

const SkyrimPexFunc *skyrim_pex_find_func(const SkyrimPexMeta *meta,
                                          const char *state_name,
                                          const char *func_name) {
    if (!meta || !func_name) return NULL;
    const SkyrimPexState *st = skyrim_pex_find_state(meta, state_name);
    if (!st) return NULL;
    for (uint16_t i = 0; i < st->func_count; i++) {
        if (st->funcs[i].name && strcasecmp(st->funcs[i].name, func_name) == 0) {
            return &st->funcs[i];
        }
    }
    return NULL;
}
