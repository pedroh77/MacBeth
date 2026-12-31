// Exercise the FO3 command table and real guest callback dispatch without game data.
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "FNVGuestMemory.h"
#include "script_bridge.h"
#include "script_ext.h"
#include "fme_fose.h"

uint8_t *MEM;
uint32_t host_image_base = 0x400000, host_text_start = 0x401000, host_text_end = 0x1000000;
static int printed;
static char console_buf[1024];
static uint32_t lookup_forms[64];
static uint32_t lookup_count;
static int alloc_calls, free_calls;
static const FMEFoseProfile *p;
static const uint32_t cdecl_ecx_sentinel = 0x5a5a5a5au;

void rt_trap(CPU *c, int code, uint32_t addr) {
    fprintf(stderr, "unexpected trap %d at %#x\n", code, addr);
    abort();
}

static void manager(CPU *c) {
    assert(ARG(c, 0) == 1);
    RET(c, 0x12345678, 0);
}

static void print_line(CPU *c) {
    assert(REG(c, R_ECX) == 0x12345678);
    if (GSTR(ARG(c, 0))) snprintf(console_buf, sizeof console_buf, "%s", GSTR(ARG(c, 0)));
    ++printed;
    RET(c, 0, 2);
}

static void extract_args(CPU *c) {
    uint32_t pos = ARG(c, 2);
    if (G32(ARG(c, 0) + 4) == 0) {
        strcpy(GSTR(ARG(c, 7)), "fExample:Display");
        if (ARG(c, 1)) P32(ARG(c, 8), 0x40200000); // 2.5f
    } else {
        P32(ARG(c, 7), 7);
        P32(pos, G32(pos) + 7);
    }
    RET(c, 1, 0);
}

static void form_alloc_mock(CPU *c) {
    uint32_t size = ARG(c, 0);
    if (p->form_heap) assert(REG(c, R_ECX) == p->form_heap);
    else assert(REG(c, R_ECX) == cdecl_ecx_sentinel);
    assert(size == 8 || size == 0x10);
    ++alloc_calls;
    RET(c, gmalloc(size), 0);
}

static void form_free_mock(CPU *c) {
    uint32_t ptr = ARG(c, 0);
    assert(ptr != 0);
    if (p->form_heap) assert(REG(c, R_ECX) == p->form_heap);
    else assert(REG(c, R_ECX) == cdecl_ecx_sentinel);
    ++free_calls;
    gfree(ptr);
    RET(c, 0, 0);
}

static void lookup_form_mock(CPU *c) {
    uint32_t id = ARG(c, 0), result = 0;
    for (uint32_t i = 0; i < lookup_count; ++i)
        if (lookup_forms[i] && G32(lookup_forms[i] + 0x0c) == id) {
            result = lookup_forms[i];
            break;
        }
    RET(c, result, 0);
}

static uint32_t tile_set_calls, tile_set_last_tile, tile_set_last_id;
static uint32_t tile_set_last_bits, tile_set_last_flag;
static char last_trait_query[64];

static void trait_name_to_id_mock(CPU *c) {
    const char *s = GSTR(ARG(c, 0));
    if (!s) { RET(c, 0, 0); return; }
    snprintf(last_trait_query, sizeof last_trait_query, "%s", s);
    uint32_t id = 0x80000000u;
    if (!strcmp(s, "&StartMenu;")) id = 0x3e9;
    else if (!strcmp(s, "&SecondMenu;")) id = 0x3ea;
    else if (!strcmp(s, "&NoMenu;")) id = 0x500;
    else if (!strcasecmp(s, "visible")) id = 0x101;
    else if (!strcasecmp(s, "alpha")) id = 0x102;
    RET(c, id, 0);
}

static void tile_set_float_mock(CPU *c) {
    ++tile_set_calls;
    tile_set_last_tile = REG(c, R_ECX);
    tile_set_last_id = ARG(c, 0);
    tile_set_last_bits = ARG(c, 1);
    tile_set_last_flag = ARG(c, 2);
    RET(c, 1, 0);
}

#ifdef FME_FO3_STEAM
const uint32_t rt_fn_addr[] = {0x711ef0, 0x787530, 0x90e260, 0x90e4a0,
                               0x9d9e20, 0x9d9f40, 0xb4d190, 0xb4c9a0};
const GuestFn rt_fn_ptr[] = {lookup_form_mock, extract_args, manager, print_line,
                             form_alloc_mock, form_free_mock,
                             trait_name_to_id_mock, tile_set_float_mock};
#else
const uint32_t rt_fn_addr[] = {0x401000, 0x401010, 0x455190, 0x517950, 0x62b190, 0x62b5d0,
                               0xbea9e0, 0xbee190};
const GuestFn rt_fn_ptr[] = {form_alloc_mock, form_free_mock, lookup_form_mock,
                             extract_args, print_line, manager,
                             trait_name_to_id_mock, tile_set_float_mock};
#endif
const int rt_fn_count = 8;


typedef struct {
    uint32_t base, ip, pos;
} Script;

static void script_begin(Script *s, uint16_t nargs) {
    s->base = gmalloc(8192);
    s->ip = 16;
    s->pos = s->base + s->ip;
    memcpy(MEM + s->pos, &nargs, 2);
    s->pos += 2;
}

static void script_bytes(Script *s, const void *p, size_t n) {
    memcpy(MEM + s->pos, p, n);
    s->pos += (uint32_t)n;
}

static void script_u16(Script *s, uint16_t v) {
    memcpy(MEM + s->pos, &v, 2);
    s->pos += 2;
}

static void script_u32(Script *s, uint32_t v) {
    memcpy(MEM + s->pos, &v, 4);
    s->pos += 4;
}

static void script_double(Script *s, double v) {
    memcpy(MEM + s->pos, &v, 8);
    s->pos += 8;
}

static void script_str(Script *s, const char *str) {
    uint16_t len = (uint16_t)strlen(str);
    script_u16(s, len);
    script_bytes(s, str, len);
}

static void script_int(Script *s, int32_t v) {
    MEM[s->pos++] = 'n';
    script_u32(s, (uint32_t)v);
}

static void script_float(Script *s, double v) {
    MEM[s->pos++] = 'z';
    script_double(s, v);
}

static void script_form_ref(Script *s, uint16_t idx) {
    MEM[s->pos++] = 'r';
    script_u16(s, idx);
}

static void script_local_float_var(Script *s, uint16_t id) {
    MEM[s->pos++] = 'f';
    script_u16(s, id);
}

static void script_global_var(Script *s, uint16_t idx) {
    MEM[s->pos++] = 'G';
    script_u16(s, idx);
}

static void script_ext_var(Script *s, uint16_t ref, uint16_t id) {
    MEM[s->pos++] = 'r';
    script_u16(s, ref);
    MEM[s->pos++] = 'f';
    script_u16(s, id);
}

static uint32_t new_form(uint8_t type, uint32_t id) {
    uint32_t f = gmalloc(0x200);
    MEM[f + 4] = type;
    P32(f + 0x0c, id);
    return f;
}

static void register_form(uint32_t f) {
    assert(lookup_count < sizeof lookup_forms / sizeof *lookup_forms);
    lookup_forms[lookup_count++] = f;
}

static void form_set_name(uint32_t f, const char *name) {
    uint32_t p = gmalloc((uint32_t)strlen(name) + 1);
    strcpy(GSTR(p), name);
    P32(f + 0x34, p);
    uint32_t len = (uint32_t)strlen(name);
    MEM[f + 0x38] = (uint8_t)(len & 0xff);
    MEM[f + 0x39] = (uint8_t)((len >> 8) & 0xff);
}

static uint32_t make_script_refs(const uint32_t *forms, int count) {
    uint32_t script = gmalloc(0x80);
    uint32_t node = script + 0x44;
    for (int i = 0; i < count; ++i) {
        uint32_t entry = gmalloc(0x10);
        P32(entry + 0x08, forms ? forms[i] : 0);
        P32(entry + 0x0c, 0);
        P32(node, entry);
        if (i + 1 < count) {
            uint32_t next = gmalloc(8);
            P32(node + 4, next);
            node = next;
        } else {
            P32(node + 4, 0);
        }
    }
    return script;
}

static uint32_t make_script_ref_var(uint32_t form, uint32_t var_idx) {
    uint32_t script = gmalloc(0x80);
    uint32_t entry = gmalloc(0x10);
    P32(entry + 0x08, form);
    P32(entry + 0x0c, var_idx);
    P32(script + 0x44, entry);
    P32(script + 0x48, 0);
    return script;
}

static uint32_t make_event_list(uint32_t id, double value) {
    uint32_t ev = gmalloc(0x20);
    uint32_t node = gmalloc(8);
    uint32_t var = gmalloc(0x18);
    P32(var, id);
    P32(var + 4, 0);
    memcpy(MEM + var + 8, &value, 8);
    P32(node, var);
    P32(node + 4, 0);
    P32(ev + 0x0c, node);
    return ev;
}

static uint32_t make_event_list_low32(uint32_t id, uint32_t low) {
    uint32_t ev = gmalloc(0x20);
    uint32_t node = gmalloc(8);
    uint32_t var = gmalloc(0x18);
    P32(var, id);
    P32(var + 4, 0);
    P32(var + 8, low);
    P32(node, var);
    P32(node + 4, 0);
    P32(ev + 0x0c, node);
    return ev;
}

static uint32_t invoke_cmd(CPU *cpu, FMEFoseTable *table, uint32_t op, Script *sc,
                           uint32_t this_obj, uint32_t script_obj, uint32_t event_list,
                           uint32_t out) {
    uint32_t offp = gmalloc(4);
    P32(offp, sc->ip);
    uint32_t args[8] = {0};
    args[0] = table->commands[op - 0x1000].params;
    args[1] = sc->base;
    args[2] = this_obj;
    args[4] = script_obj;
    args[5] = event_list;
    args[6] = out;
    args[7] = offp;
    uint32_t ret = guest_call_cdecl(cpu, table->commands[op - 0x1000].execute, 8, args);
    gfree(offp);
    return ret;
}

static double out_double(uint32_t out) {
    double v;
    memcpy(&v, MEM + out, 8);
    return v;
}

static uint64_t out_u64(uint32_t out) {
    uint64_t v;
    memcpy(&v, MEM + out, 8);
    return v;
}

static void clear_out(uint32_t out) {
    memset(MEM + out, 0xff, 8);
}

static int list_add_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list,
                        uint32_t form, int have_idx, int32_t idx) {
    uint32_t refs[2] = {list, form};
    uint32_t so = make_script_refs(refs, 2);
    Script sc;
    script_begin(&sc, have_idx ? 3 : 2);
    script_form_ref(&sc, 1);
    script_form_ref(&sc, 2);
    if (have_idx) script_int(&sc, idx);
    invoke_cmd(cpu, table, 0x1428, &sc, 0, so, 0, out);
    return (int)out_double(out);
}

static int list_count_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list) {
    uint32_t refs[1] = {list};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, 1);
    script_form_ref(&sc, 1);
    invoke_cmd(cpu, table, 0x1426, &sc, 0, so, 0, out);
    return (int)out_double(out);
}

static uint32_t list_nth_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list,
                             int32_t idx) {
    uint32_t refs[1] = {list};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, 2);
    script_form_ref(&sc, 1);
    script_int(&sc, idx);
    clear_out(out);
    invoke_cmd(cpu, table, 0x1427, &sc, 0, so, 0, out);
    return (uint32_t)out_u64(out);
}

static int list_index_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list,
                          uint32_t form) {
    uint32_t refs[2] = {list, form};
    uint32_t so = make_script_refs(refs, 2);
    Script sc;
    script_begin(&sc, 2);
    script_form_ref(&sc, 1);
    script_form_ref(&sc, 2);
    invoke_cmd(cpu, table, 0x1429, &sc, 0, so, 0, out);
    return (int)out_double(out);
}

static int list_add_ref_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list,
                            uint32_t this_obj, int have_idx, int32_t idx) {
    uint32_t refs[1] = {list};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, have_idx ? 2 : 1);
    script_form_ref(&sc, 1);
    if (have_idx) script_int(&sc, idx);
    invoke_cmd(cpu, table, 0x142a, &sc, this_obj, so, 0, out);
    return (int)out_double(out);
}

static uint32_t list_remove_nth_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out,
                                    uint32_t list, int have_idx, int32_t idx) {
    uint32_t refs[1] = {list};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, have_idx ? 2 : 1);
    script_form_ref(&sc, 1);
    if (have_idx) script_int(&sc, idx);
    clear_out(out);
    invoke_cmd(cpu, table, 0x148f, &sc, 0, so, 0, out);
    return (uint32_t)out_u64(out);
}

static int list_remove_form_cmd(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t list,
                                uint32_t form) {
    uint32_t refs[2] = {list, form};
    uint32_t so = make_script_refs(refs, 2);
    Script sc;
    script_begin(&sc, 2);
    script_form_ref(&sc, 1);
    script_form_ref(&sc, 2);
    invoke_cmd(cpu, table, 0x1490, &sc, 0, so, 0, out);
    return (int)out_double(out);
}

static uint32_t invoke_form1(CPU *cpu, FMEFoseTable *table, uint32_t op, uint32_t out,
                             uint32_t form) {
    uint32_t refs[1] = {form};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, 1);
    script_form_ref(&sc, 1);
    return invoke_cmd(cpu, table, op, &sc, 0, so, 0, out);
}

static uint32_t invoke_float_form(CPU *cpu, FMEFoseTable *table, uint32_t op, uint32_t out,
                                  float value, uint32_t form) {
    uint32_t refs[1] = {form};
    uint32_t so = make_script_refs(refs, 1);
    Script sc;
    script_begin(&sc, 2);
    script_float(&sc, value);
    script_form_ref(&sc, 1);
    return invoke_cmd(cpu, table, op, &sc, 0, so, 0, out);
}

static double invoke_slot_cmd(CPU *cpu, FMEFoseTable *table, uint32_t op, uint32_t out,
                              uint32_t refr, int32_t slot) {
    Script sc;
    script_begin(&sc, 1);
    script_int(&sc, slot);
    invoke_cmd(cpu, table, op, &sc, refr, 0, 0, out);
    return out_double(out);
}

static uint32_t invoke_equipped_object(CPU *cpu, FMEFoseTable *table, uint32_t out,
                                       uint32_t refr, int32_t slot) {
    Script sc;
    script_begin(&sc, 1);
    script_int(&sc, slot);
    clear_out(out);
    invoke_cmd(cpu, table, 0x1459, &sc, refr, 0, 0, out);
    return (uint32_t)out_u64(out);
}

static double invoke_equipped_health_set(CPU *cpu, FMEFoseTable *table, uint32_t out,
                                         uint32_t refr, float value, int32_t slot) {
    Script sc;
    script_begin(&sc, 2);
    script_float(&sc, value);
    script_int(&sc, slot);
    invoke_cmd(cpu, table, 0x1492, &sc, refr, 0, 0, out);
    return out_double(out);
}

static double invoke_floor(CPU *cpu, FMEFoseTable *table, uint32_t out, double value) {
    Script sc;
    script_begin(&sc, 1);
    script_float(&sc, value);
    invoke_cmd(cpu, table, 0x1498, &sc, 0, 0, 0, out);
    return out_double(out);
}

static double invoke_fmod(CPU *cpu, FMEFoseTable *table, uint32_t out, double x, double m,
                          double offset, int have_offset) {
    Script sc;
    script_begin(&sc, have_offset ? 3 : 2);
    script_float(&sc, x);
    script_float(&sc, m);
    if (have_offset) script_float(&sc, offset);
    invoke_cmd(cpu, table, 0x14a0, &sc, 0, 0, 0, out);
    return out_double(out);
}

typedef struct {
    uint32_t refr, inv_data, tail;
} InvFixture;

static void inv_init(InvFixture *f) {
    f->refr = gmalloc(0x100);
    MEM[f->refr + 4] = 0x3b;
    f->inv_data = gmalloc(0x10);
    uint32_t cc = gmalloc(0x10);
    MEM[cc + 4] = 0x15;
    P32(cc + 8, 0);
    P32(cc + 0x0c, f->inv_data);
    uint32_t list = f->refr + 0x40;
    P32(list + 4, cc);
    MEM[list + 8 + (0x15 >> 3)] |= (uint8_t)(1u << (0x15 & 7));
    f->tail = 0;
}

static void inv_add_delta(InvFixture *f, uint32_t item, int32_t delta) {
    uint32_t entry = gmalloc(0x0c);
    P32(entry + 0x00, 0);
    P32(entry + 0x04, (uint32_t)delta);
    P32(entry + 0x08, item);
    uint32_t node = gmalloc(8);
    P32(node, entry);
    P32(node + 4, 0);
    if (!f->tail) P32(f->inv_data, node);
    else P32(f->tail + 4, node);
    f->tail = node;
}

static uint32_t inv_add(InvFixture *f, uint32_t item, int worn_type) {
    uint32_t entry = gmalloc(0x0c);
    uint32_t stack = gmalloc(0x20);
    if (worn_type) MEM[stack + 8 + ((uint32_t)worn_type >> 3)] |=
        (uint8_t)(1u << ((uint32_t)worn_type & 7));
    uint32_t ext = gmalloc(8);
    P32(ext, stack);
    P32(ext + 4, 0);
    P32(entry + 0x00, ext);
    P32(entry + 0x04, 1);
    P32(entry + 0x08, item);
    uint32_t node = gmalloc(8);
    P32(node, entry);
    P32(node + 4, 0);
    if (!f->tail) P32(f->inv_data, node);
    else P32(f->tail + 4, node);
    f->tail = node;
    return stack;
}

static uint32_t make_tile(const char *name) {
    uint32_t tile = gmalloc(0x40);
    uint32_t nb = gmalloc((uint32_t)strlen(name) + 1);
    strcpy(GSTR(nb), name);
    P32(tile + 0x20, nb);
    uint16_t len = (uint16_t)strlen(name);
    memcpy(MEM + tile + 0x24, &len, 2);
    return tile;
}

static void tile_add_child(uint32_t parent, uint32_t child) {
    uint32_t cn = gmalloc(0x0c);
    P32(cn + 0x08, child);
    uint32_t node = gmalloc(8);
    P32(node, cn);
    if (!G32(parent + 0x04)) {
        P32(parent + 0x04, cn);
        P32(parent + 0x08, 0);
        return;
    }
    P32(node + 4, G32(parent + 0x08));
    P32(parent + 0x08, node);
}

static uint32_t tile_add_value(uint32_t tile, uint32_t trait_id, float value) {
    uint32_t val = gmalloc(0x18);
    P32(val + 0x00, trait_id);
    P32(val + 0x04, tile);
    memcpy(MEM + val + 0x08, &value, 4);
    uint32_t old_size = G32(tile + 0x18);
    uint32_t old_data = G32(tile + 0x14);
    uint32_t data = gmalloc((old_size + 1) * 4);
    if (old_size && old_data) memcpy(MEM + data, MEM + old_data, old_size * 4);
    P32(data + old_size * 4, val);
    P32(tile + 0x14, data);
    P32(tile + 0x18, old_size + 1);
    return val;
}

static void add_extra(uint32_t list, uint8_t type, uint32_t data) {
    uint32_t node = gmalloc(0x10);
    MEM[node + 4] = type;
    P32(node + 0x08, G32(list + 4));
    P32(node + 0x0c, data);
    P32(list + 4, node);
    MEM[list + 8 + (type >> 3)] |= (uint8_t)(1u << (type & 7));
}

static void cell_add_ref(uint32_t cell, uint32_t refr) {
    uint32_t head = cell + 0xac;
    uint32_t node = gmalloc(8);
    P32(node, refr);
    P32(node + 4, 0);
    uint32_t cur = head;
    while (G32(cur + 4)) cur = G32(cur + 4);
    P32(cur + 4, node);
}

static void container_add_formcount(uint32_t base, uint32_t head_off, int32_t count,
                                    uint32_t form) {
    uint32_t fc = gmalloc(8);
    P32(fc, (uint32_t)count);
    P32(fc + 4, form);
    uint32_t node = gmalloc(8);
    P32(node, fc);
    P32(node + 4, 0);
    uint32_t head = base + head_off;
    uint32_t cur = head;
    while (G32(cur + 4)) cur = G32(cur + 4);
    P32(cur + 4, node);
}

static uint32_t make_ref(uint32_t base, uint32_t id, uint32_t flags) {
    uint32_t r = new_form(0x3a, id);
    P32(r + 0x1c, base);
    P32(r + 0x08, flags);
    return r;
}

static double invoke_ui_get(CPU *cpu, FMEFoseTable *table, uint32_t out, const char *path) {
    Script sc;
    script_begin(&sc, 1);
    script_str(&sc, path);
    clear_out(out);
    uint32_t ret = invoke_cmd(cpu, table, 0x14b4, &sc, 0, 0, 0, out);
    assert(ret == 1);
    return out_double(out);
}

static double invoke_ui_set(CPU *cpu, FMEFoseTable *table, uint32_t out, const char *path,
                            float value) {
    Script sc;
    script_begin(&sc, 2);
    script_str(&sc, path);
    script_float(&sc, value);
    clear_out(out);
    uint32_t ret = invoke_cmd(cpu, table, 0x14b5, &sc, 0, 0, 0, out);
    assert(ret == 1);
    return out_double(out);
}

static uint32_t ref_scan_first(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t script_obj,
                               int nargs, int32_t form_type, int32_t depth, int32_t include) {
    Script sc;
    script_begin(&sc, (uint16_t)nargs);
    if (nargs > 0) script_int(&sc, form_type);
    if (nargs > 1) script_int(&sc, depth);
    if (nargs > 2) script_int(&sc, include);
    clear_out(out);
    assert(invoke_cmd(cpu, table, 0x14af, &sc, 0, script_obj, 0, out) == 1);
    return (uint32_t)out_u64(out);
}

static uint32_t ref_scan_next(CPU *cpu, FMEFoseTable *table, uint32_t out,
                              uint32_t script_obj) {
    Script sc;
    script_begin(&sc, 0);
    clear_out(out);
    assert(invoke_cmd(cpu, table, 0x14b0, &sc, 0, script_obj, 0, out) == 1);
    return (uint32_t)out_u64(out);
}

static uint32_t invoke_inv_object(CPU *cpu, FMEFoseTable *table, uint32_t out, uint32_t refr,
                                  int32_t idx) {
    Script sc;
    script_begin(&sc, 1);
    script_int(&sc, idx);
    clear_out(out);
    assert(invoke_cmd(cpu, table, 0x14c2, &sc, refr, 0, 0, out) == 1);
    return (uint32_t)out_u64(out);
}

static void world_add_cell(uint32_t world, int32_t x, int32_t y, uint32_t cell) {
    uint32_t map = G32(world + 0x30);
    uint32_t nb = G32(map + 4);
    uint32_t buckets = G32(map + 8);
    uint32_t key = ((uint32_t)(uint16_t)(int16_t)x << 16) | (uint16_t)(int16_t)y;
    uint32_t entry = gmalloc(0x0c);
    P32(entry + 0x00, G32(buckets + (key % nb) * 4));
    P32(entry + 0x04, key);
    P32(entry + 0x08, cell);
    P32(buckets + (key % nb) * 4, entry);
}

// Distinct bytecode commands in FWE 6.03a, including optional plugins.
// Check the published guest table independently of the host registration list.
static void check_fwe_commands(const FMEFoseTable *table) {
    static const struct { uint32_t op; const char *name; } expected[] = {
        {0x1400, "GetFOSEVersion"},
        {0x1404, "GetWeight"},
        {0x1406, "GetWeaponAmmo"},
        {0x1408, "GetAttackDamage"},
        {0x140a, "GetWeaponMinSpread"},
        {0x140d, "GetWeaponSightFOV"},
        {0x140f, "GetWeaponMaxRange"},
        {0x1411, "GetWeaponActionPoints"},
        {0x1412, "GetWeaponCritDamage"},
        {0x1413, "GetWeaponCritChance"},
        {0x1417, "GetHealth"},
        {0x1419, "GetWeaponFireRate"},
        {0x141f, "GetWeaponAnimShotsPerSec"},
        {0x1420, "GetWeaponAnimReloadTime"},
        {0x1422, "GetWeaponSkill"},
        {0x1426, "ListGetCount"},
        {0x1427, "ListGetNthForm"},
        {0x1428, "ListAddForm"},
        {0x1429, "ListGetFormIndex"},
        {0x142a, "ListAddReference"},
        {0x142e, "SetWeaponSightFOV"},
        {0x1436, "SetWeight"},
        {0x1437, "PrintToConsole"},
        {0x1438, "DebugPrint"},
        {0x143a, "IsKeyPressed"},
        {0x143c, "HoldKey"},
        {0x143d, "ReleaseKey"},
        {0x143e, "DisableKey"},
        {0x143f, "EnableKey"},
        {0x1441, "GetKeyPress"},
        {0x1443, "GetMouseButtonPress"},
        {0x1444, "con_SetGameSetting"},
        {0x1447, "con_SetCameraFOV"},
        {0x144e, "GetControl"},
        {0x144f, "GetAltControl"},
        {0x1454, "SetNumericGameSetting"},
        {0x1455, "Label"},
        {0x1456, "Goto"},
        {0x1459, "GetEquippedObject"},
        {0x145d, "DisableControl"},
        {0x145e, "EnableControl"},
        {0x145f, "TapControl"},
        {0x1460, "SetControl"},
        {0x146c, "GetWeaponBaseVATSChance"},
        {0x146e, "GetWeaponNumProjectiles"},
        {0x1473, "SetWeaponAnimMult"},
        {0x147e, "GetNumericIniSetting"},
        {0x147f, "SetNumericIniSetting"},
        {0x1484, "GetCrosshairRef"},
        {0x148d, "GetWeaponHasScope"},
        {0x148e, "IsControlPressed"},
        {0x148f, "ListRemoveNthForm"},
        {0x1490, "ListRemoveForm"},
        {0x1491, "GetEquippedCurrentHealth"},
        {0x1492, "SetEquippedCurrentHealth"},
        {0x1493, "GetType"},
        {0x1495, "GetParentCell"},
        {0x1498, "Floor"},
        {0x14a0, "fmod"},
        {0x14a6, "GetOpenKey"},
        {0x14a8, "GetGameLoaded"},
        {0x14af, "GetFirstRef"},
        {0x14b0, "GetNextRef"},
        {0x14b4, "GetUIFloat"},
        {0x14b5, "SetUIFloat"},
        {0x14c1, "GetNumItems"},
        {0x14c2, "GetInventoryObject"},
        {0x14c6, "IsQuestItem"},
        {0x14c9, "GetParentCellOwner"},
        {0x14ca, "GetOwner"},
    };
    for (size_t i = 0; i < sizeof expected / sizeof *expected; ++i) {
        assert(expected[i].op < FOSE_LIMIT);
        const FMEFoseCommand *entry = &table->commands[expected[i].op - FOSE_FIRST];
        assert(entry->opcode == expected[i].op && entry->name && entry->execute);
        assert(entry->execute != table->commands[0x238].execute);
        assert(!strcmp(GSTR(entry->name), expected[i].name));
    }
}

int main(void) {
    MEM = fnv_reserve_guest();
    assert(MEM != MAP_FAILED);
#ifdef FME_FO3_STEAM
    p = &fme_fose_steam_1704;
#else
    p = &fme_fose_gog_1703;
#endif
    FMEFoseCommand *original = (FMEFoseCommand *)(MEM + p->commands);
    for (unsigned i = 0; i <= p->count; ++i) original[i].opcode = 0x1000 + i;
    FMEFoseCommand *console = (FMEFoseCommand *)(MEM + p->console_table);
    console[0x24] = (FMEFoseCommand){.opcode = 0x124, .name = gmalloc(32), .parse = p->parse,
                                    .execute = 0x53f1a0, .num_params = 2, .params = 0xf515f8};
    strcpy(GSTR(console[0x24].name), "SetGameSetting");
    console[0x38] = (FMEFoseCommand){.opcode = 0x138, .name = gmalloc(32), .parse = p->parse,
                                    .execute = 0x5338c0};
    strcpy(GSTR(console[0x38].name), "SetCameraFOV");
    original[23].execute = 0xabcdef;
    setenv("FNV_SCRIPT_EXT", "1", 1);
    unsetenv("FO3_SCRIPT_EXT");
    script_ext_init();
    assert(host_script_cmd_base == p->commands && host_script_cmd_count == 568);
    setenv("FO3_SCRIPT_EXT", "0", 1);
    script_ext_init();
    assert(host_script_cmd_max_opcode == 0x1238);
    setenv("FO3_SCRIPT_EXT", "1", 1);
    original[p->count].opcode++;
    script_ext_init();
    assert(host_script_cmd_base == p->commands && host_script_cmd_max_opcode == 0x1238);
    original[p->count].opcode--;
    script_ext_init();
    assert(host_script_cmd_count == 0x4cb && host_script_cmd_max_opcode == 0x14cb);
    assert(host_script_cmd_base != p->commands);
    FMEFoseTable *table = (FMEFoseTable *)(MEM + host_script_cmd_base);
    assert(!memcmp(original, table->commands, p->count * 40));
    assert(table->end.opcode == 0x14cb && original[p->count].opcode == 0x1238);
    check_fwe_commands(table);
    FMEFoseCommand cmd = table->commands[0x400];
    assert(cmd.opcode == 0x1400 && !strcmp(GSTR(cmd.name), "GetFOSEVersion"));
    assert(cmd.parse == p->parse && !cmd.num_params && cmd.flags == 1);
    CPU cpu = {0};
    SETREG(&cpu, R_ECX, cdecl_ecx_sentinel);
    SETREG(&cpu, R_ESP, gmalloc(65536) + 64000);
    uint32_t out = gmalloc(8);
    uint32_t args[8] = {0};
    args[6] = out;
    assert(!guest_call_cdecl(&cpu, table->commands[568].execute, 8, args));
    assert(guest_call_cdecl(&cpu, cmd.execute, 8, args) == 1);
    double value;
    memcpy(&value, MEM + out, sizeof value);
    assert(value == 1 && !printed);
    uint32_t teb = gmalloc(128), slots = gmalloc(4), tls = gmalloc(680);
    SETREG(&cpu, 272, teb);
    P32(teb + 0x2c, slots);
    P32(slots, tls);
    MEM[tls + p->console_tls_offset] = 1;
    assert(guest_call_cdecl(&cpu, cmd.execute, 8, args) == 1 && printed == 1);
    memset(MEM + out, 0, sizeof value);
    assert(guest_call_cdecl(&cpu, cmd.eval, 4, (uint32_t[]){0,0,0,out}) == 1);
    memcpy(&value, MEM + out, sizeof value);
    assert(value == 1 && printed == 1);
    assert(!strcmp(console_buf, "GetFOSEVersion >> 1"));
    FMEFoseCommand imported = table->commands[0x444];
    assert(imported.opcode == 0x1444 && !strcmp(GSTR(imported.name), "con_SetGameSetting"));
    assert(imported.params == 0xf515f8 && imported.execute == 0x53f1a0 && !*GSTR(imported.alias));
    assert(table->commands[0x455].params && G32(table->commands[0x455].params + 8) == 1);
    assert(table->commands[0x460].num_params == 2);
    assert(!table->commands[0x4a8].num_params && table->commands[0x43a].eval);
    uint32_t loaded = table->commands[0x4a8].execute;
    args[4] = gmalloc(80);
    extern void fose_on_load(void);
    for (int i = 0; i < 4; ++i) {
        if (i == 3) fose_on_load();
        P32(args[4] + 12, i == 2 ? 0x8134567 : 0x8123456);
        assert(guest_call_cdecl(&cpu, loaded, 8, args) == 1);
        memcpy(&value, MEM + out, sizeof value);
        assert(value == (i != 1));
    }
    // FO3 passes a pointer to the current line size as ExecuteLine's fourth
    // argument. Goto must also restore the conditional state saved by Label.
    uint32_t runner = gmalloc(160), frame = gmalloc(64), length = gmalloc(4);
    uint32_t sp = REG(&cpu, R_ESP);
    SETREG(&cpu, 20, frame);
    SETREG(&cpu, (int)p->runner_reg, runner);
    P32(frame + p->runner_size_arg, length);
    P32(runner + 0x20, 1);
    P32(runner + 0x28, 12);
    args[7] = gmalloc(4);
    args[1] = gmalloc(128);
    P32(args[4] + 0x30, args[1]);
    for (int jump = 0; jump < 2; ++jump) {
        FMEFoseCommand branch = table->commands[0x455 + jump];
        args[0] = branch.params;
        P32(args[7], jump ? 40 : 10);
        P32(length, 7);
        P32(sp, p->runner_return);
        memcpy(MEM + sp + 4, args, sizeof args);
        rt_call(&cpu, branch.execute);
        assert(REG(&cpu, R_EAX) == 1 && REG(&cpu, R_ESP) == sp + 4);
        SETREG(&cpu, R_ESP, sp);
        if (!jump) { P32(runner + 0x20, 0); P32(runner + 0x28, 0); }
    }
    assert(G32(length) + 40 == 17 && G32(runner + 0x20) == 1 && G32(runner + 0x28) == 12);

    uint32_t prefs = gmalloc(0x120), setting = gmalloc(12);
    P32(p->prefs, prefs);
    P32(prefs + 0x10c, setting);
    P32(setting + 8, gmalloc(32));
    strcpy(GSTR(G32(setting + 8)), "fExample:Display");
    args[0] = table->commands[0x47f].params;
    assert(guest_call_cdecl(&cpu, table->commands[0x47f].execute, 8, args) == 1);
    assert(G32(setting + 4) == 0x40200000);
    args[1] = 0;
    args[0] = table->commands[0x47e].params;
    assert(guest_call_cdecl(&cpu, table->commands[0x47e].execute, 8, args) == 1);
    memcpy(&value, MEM + out, sizeof value);
    assert(value == 2.5);

    // ---- FOSE 0x14cb table bounds and new metadata ----
    assert(table->commands[0x4ca].opcode == 0x14ca);
    uint32_t dummy_args[8] = {0};
    assert(!guest_call_cdecl(&cpu, table->commands[0x4ca].execute, 8, dummy_args));
    FMEFoseCommand *ptc = &table->commands[0x437];
    assert(ptc->num_params == 21);
    assert(ptc->params == host_script_cmd_base +
                         (uint32_t)((uint8_t *)table->fmt_params - (uint8_t *)table));
    assert(G32(ptc->params + 4) == 0x00 && G32(ptc->params + 8) == 0);
    assert(G32(ptc->params + 12 + 4) == 0x02 && G32(ptc->params + 12 + 8) == 1);
    FMEFoseCommand *laf = &table->commands[0x428];
    assert(laf->num_params == 3);
    assert(G32(laf->params + 4) == 0x25);
    assert(G32(laf->params + 12 + 4) == 0x15);
    assert(G32(laf->params + 24 + 4) == 0x01 && G32(laf->params + 24 + 8) == 1);
    assert(table->commands[0x42a].needs_ref == 1);
    assert(table->commands[0x459].needs_ref == 1);
    assert(table->commands[0x404].eval && table->commands[0x404].flags == 1);

    uint32_t out2 = gmalloc(8);

    // ---- form lists ----
    uint32_t list = new_form(0x55, 0x0000B000);
    uint32_t fa = new_form(0x1f, 0x0000B001), fb = new_form(0x1f, 0x0000B002);
    uint32_t fc = new_form(0x1f, 0x0000B003), fd = new_form(0x1f, 0x0000B004);
    uint32_t fe = new_form(0x1f, 0x0000B005), fr = new_form(0x3a, 0x0000B006);
    uint32_t base_r = new_form(0x28, 0x0000B007);
    P32(fr + 0x1c, base_r);
    assert(list_count_cmd(&cpu, table, out2, list) == 0);
    assert(list_count_cmd(&cpu, table, out2, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, fa) == 0);
    assert(list_add_cmd(&cpu, table, out2, list, fa, 0, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 1);
    // An omitted index appends and returns the position of the old tail.
    assert(list_add_cmd(&cpu, table, out2, list, fa, 0, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 2);
    assert(list_add_cmd(&cpu, table, out2, list, fb, 1, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 3);
    P32(list + 0x20, 3);
    assert(list_add_cmd(&cpu, table, out2, list, fc, 1, 0) == 0);
    assert(G32(list + 0x20) == 4);
    assert(list_add_cmd(&cpu, table, out2, list, fd, 1, 2) == 2);
    assert(G32(list + 0x20) == 5);
    assert(list_count_cmd(&cpu, table, out2, list) == 5);
    assert(list_add_cmd(&cpu, table, out2, list, fe, 1, 100) == -1);
    assert(list_add_cmd(&cpu, table, out2, list, 0, 0, 0) == -1);
    assert(list_add_cmd(&cpu, table, out2, list, fe, 1, 5) == -1);
    assert(list_add_cmd(&cpu, table, out2, list, fe, 1, -1) == -1);
    assert(list_add_ref_cmd(&cpu, table, out2, list, fr, 1, -1) == -1);
    assert(list_add_cmd(&cpu, table, out2, list, fe, 1, -3) == -1);
    assert(list_count_cmd(&cpu, table, out2, list) == 5);
    assert(list_add_cmd(&cpu, table, out2, list, fe, 1, -2) == 4);
    assert(list_add_ref_cmd(&cpu, table, out2, list, fr, 1, -2) == 5);
    assert(list_count_cmd(&cpu, table, out2, list) == 7);
    assert(list_nth_cmd(&cpu, table, out2, list, 5) == 0x0000B005);
    assert(list_nth_cmd(&cpu, table, out2, list, 6) == 0x0000B006);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 6) == 0x0000B006);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 5) == 0x0000B005);
    assert(G32(list + 0x20) == 5);
    assert(list_count_cmd(&cpu, table, out2, list) == 5);
    assert(list_nth_cmd(&cpu, table, out2, list, 0) == 0x0000B003);
    assert(list_nth_cmd(&cpu, table, out2, list, 1) == 0x0000B002);
    assert(list_nth_cmd(&cpu, table, out2, list, 2) == 0x0000B004);
    assert(list_nth_cmd(&cpu, table, out2, list, 3) == 0x0000B001);
    assert(list_nth_cmd(&cpu, table, out2, list, 4) == 0x0000B001);
    assert(list_nth_cmd(&cpu, table, out2, list, 5) == 0);
    assert(list_nth_cmd(&cpu, table, out2, list, -1) == 0);
    assert(list_index_cmd(&cpu, table, out2, list, fa) == 3);
    assert(list_index_cmd(&cpu, table, out2, list, fb) == 1);
    assert(list_index_cmd(&cpu, table, out2, list, fe) == -1);
    assert(list_add_ref_cmd(&cpu, table, out2, list, fr, 0, 0) == 4);
    assert(list_count_cmd(&cpu, table, out2, list) == 6);
    assert(list_index_cmd(&cpu, table, out2, list, fr) == 5);
    assert(list_index_cmd(&cpu, table, out2, list, base_r) == -1);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 0) == 0x0000B003);
    assert(G32(list + 0x20) == 4);
    assert(list_count_cmd(&cpu, table, out2, list) == 5);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 2) == 0x0000B001);
    assert(G32(list + 0x20) == 3);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 3) == 0x0000B006);
    assert(G32(list + 0x20) == 3);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 5) == 0);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 0, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 3);
    assert(list_remove_form_cmd(&cpu, table, out2, list, fd) == 1);
    assert(G32(list + 0x20) == 2);
    assert(list_remove_form_cmd(&cpu, table, out2, list, fe) == -1);
    assert(list_remove_form_cmd(&cpu, table, out2, 0, fa) == 0);
    assert(list_remove_form_cmd(&cpu, table, out2, list, 0) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 2);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 0) == 0x0000B002);
    assert(list_remove_nth_cmd(&cpu, table, out2, list, 1, 0) == 0x0000B001);
    assert(G32(list + 0x20) == 0);
    assert(list_count_cmd(&cpu, table, out2, list) == 0);
    assert(list_nth_cmd(&cpu, table, out2, list, 0) == 0);

    // ---- forms, weight, equipment, health, type, ammo, anim mult ----
    uint32_t weapon = new_form(0x28, 0x00123456);
    uint32_t ammo = new_form(0x29, 0x0010ABCD);
    uint32_t armor = new_form(0x18, 0x0000A002);
    uint32_t helmet = new_form(0x18, 0x0000A003);
    uint32_t misc = new_form(0x1f, 0x0000A001);
    register_form(weapon);
    register_form(ammo);
    register_form(armor);
    register_form(helmet);
    register_form(misc);
    form_set_name(weapon, "TestGun");
    float fw = 4.0f;
    memcpy(MEM + weapon + 0x90, &fw, 4);
    P32(weapon + 0x98, 100);
    P32(weapon + 0xa8, ammo);
    float fam = 1.25f;
    memcpy(MEM + armor + 0x64, &fam, 4);
    P32(armor + 0x6c, 50);
    P32(armor + 0x74, 1u << 2);
    P32(helmet + 0x6c, 25);
    P32(helmet + 0x74, 1u << 0);
    float fm = 3.5f;
    memcpy(MEM + misc + 0x80, &fm, 4);
    float sentinel = 9.0f;
    memcpy(MEM + ammo + 0x80, &sentinel, 4);

    InvFixture f1, f2;
    inv_init(&f1);
    inv_init(&f2);
    P32(f1.refr + 0x1c, weapon);
    uint32_t stack_w = inv_add(&f1, weapon, 0x16);
    uint32_t stack_a = inv_add(&f1, armor, 0x17);
    (void)inv_add(&f1, helmet, 0x16);
    (void)inv_add(&f1, misc, 0x16);
    uint32_t stack_w2 = inv_add(&f2, weapon, 0x16);
    assert(invoke_equipped_object(&cpu, table, out2, f1.refr, 5) == 0x00123456);
    assert(invoke_equipped_object(&cpu, table, out2, f1.refr, 2) == 0x0000A002);
    assert(invoke_equipped_object(&cpu, table, out2, f1.refr, 0) == 0x0000A003);
    assert(invoke_equipped_object(&cpu, table, out2, f1.refr, 4) == 0);
    assert(invoke_equipped_object(&cpu, table, out2, f1.refr, 20) == 0);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 5) == 100);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 2) == 50);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 0) == 25);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 4) == 0);
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, 60.0f, 5) == 0);
    uint32_t hp_bit = stack_w + 8 + (0x25 >> 3);
    assert(MEM[hp_bit] & (1u << (0x25 & 7)));
    uint32_t hx = G32(stack_w + 4);
    assert(hx && MEM[hx + 4] == 0x25 && G32(hx) == p->extra_health_vtbl);
    float hv;
    memcpy(&hv, MEM + hx + 0x0c, 4);
    assert(fabsf(hv - 60.0f) < 0.001f);
    assert(G32(weapon + 0x98) == 100);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 5) == 60);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f2.refr, 5) == 100);
    assert(!(MEM[stack_w2 + 8 + (0x25 >> 3)] & (1u << (0x25 & 7))));
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, 42.5f, 5) == 0);
    assert(G32(stack_w + 4) == hx);
    memcpy(&hv, MEM + hx + 0x0c, 4);
    assert(fabsf(hv - 42.5f) < 0.001f);
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, -10.0f, 5) == 0);
    memcpy(&hv, MEM + hx + 0x0c, 4);
    assert(hv == 0.0f);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 5) == 0);
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, NAN, 5) == 0);
    memcpy(&hv, MEM + hx + 0x0c, 4);
    assert(hv == 0.0f);
    int free_before = free_calls;
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, 100.0f, 5) == 0);
    assert(free_calls == free_before + 1);
    assert(!(MEM[hp_bit] & (1u << (0x25 & 7))));
    assert(G32(stack_w + 4) == 0);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 5) == 100);
    assert(G32(weapon + 0x98) == 100);
    assert(invoke_equipped_health_set(&cpu, table, out2, f1.refr, 30.0f, 2) == 0);
    assert(invoke_slot_cmd(&cpu, table, 0x1491, out2, f1.refr, 2) == 30);
    assert(G32(armor + 0x6c) == 50);
    (void)stack_a;

    invoke_form1(&cpu, table, 0x1404, out2, misc);
    assert(out_double(out2) == 3.5);
    invoke_form1(&cpu, table, 0x1404, out2, armor);
    assert(out_double(out2) == 1.25);
    invoke_form1(&cpu, table, 0x1404, out2, weapon);
    assert(out_double(out2) == 4.0);
    {
        Script sc;
        script_begin(&sc, 0);
        invoke_cmd(&cpu, table, 0x1404, &sc, f1.refr, 0, 0, out2);
        assert(out_double(out2) == 4.0);
    }
    {
        uint32_t eargs[4] = {0, weapon, 0, out2};
        memset(MEM + out2, 0, 8);
        assert(guest_call_cdecl(&cpu, table->commands[0x404].eval, 4, eargs) == 1);
        assert(out_double(out2) == 4.0);
    }
    invoke_float_form(&cpu, table, 0x1436, out2, 2.5f, misc);
    assert(out_double(out2) == 0);
    float changed;
    memcpy(&changed, MEM + misc + 0x80, 4);
    assert(changed == 2.5f);
    invoke_float_form(&cpu, table, 0x1436, out2, 7.5f, armor);
    memcpy(&changed, MEM + armor + 0x64, 4);
    assert(changed == 7.5f);
    invoke_float_form(&cpu, table, 0x1436, out2, 6.25f, weapon);
    memcpy(&changed, MEM + weapon + 0x90, 4);
    assert(changed == 6.25f);
    invoke_float_form(&cpu, table, 0x1436, out2, 5.0f, ammo);
    memcpy(&changed, MEM + ammo + 0x80, 4);
    assert(changed == 9.0f);
    invoke_form1(&cpu, table, 0x1406, out2, weapon);
    if (out_u64(out2) != 0x0010ABCD) {
        fprintf(stderr, "GetWeaponAmmo got %llx\n", (unsigned long long)out_u64(out2));
        abort();
    }
    clear_out(out2);
    invoke_form1(&cpu, table, 0x1406, out2, weapon);
    assert(out_u64(out2) == 0x0010ABCD);
    uint32_t weapon_empty = new_form(0x28, 0x00123457);
    clear_out(out2);
    invoke_form1(&cpu, table, 0x1406, out2, weapon_empty);
    assert(out_u64(out2) == 0);
    invoke_form1(&cpu, table, 0x1417, out2, weapon);
    assert(out_double(out2) == 100);
    invoke_form1(&cpu, table, 0x1417, out2, armor);
    assert(out_double(out2) == 50);
    invoke_float_form(&cpu, table, 0x1473, out2, 2.5f, weapon);
    assert(out_double(out2) == 0);
    memcpy(&changed, MEM + weapon + 0xf8, 4);
    assert(changed == 2.5f);
    memcpy(MEM + armor + 0xf8, &sentinel, 4);
    invoke_float_form(&cpu, table, 0x1473, out2, 5.0f, armor);
    memcpy(&changed, MEM + armor + 0xf8, 4);
    assert(changed == 9.0f);
    invoke_form1(&cpu, table, 0x1493, out2, misc);
    assert(out_double(out2) == 0x1f);
    uint32_t refr = new_form(0x3a, 0x00200001);
    P32(refr + 0x1c, misc);
    invoke_form1(&cpu, table, 0x1493, out2, refr);
    assert(out_double(out2) == 0x1f);
    {
        Script sc;
        script_begin(&sc, 0);
        invoke_cmd(&cpu, table, 0x1493, &sc, refr, 0, 0, out2);
        assert(out_double(out2) == 0x1f);
    }
    {
        Script sc;
        script_begin(&sc, 1);
        script_int(&sc, 0x00777777);
        uint32_t ret = invoke_cmd(&cpu, table, 0x1493, &sc, 0, 0, 0, out2);
        assert(ret == 1 && out_double(out2) == 0);
    }

    // ---- crosshair ref ----
    {
        Script sc;
        script_begin(&sc, 0);
        P32(p->interface_manager, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x1484, &sc, 0, 0, 0, out2);
        assert(out_u64(out2) == 0);
        uint32_t intfc = gmalloc(0x120);
        uint32_t xref = gmalloc(0x40);
        P32(intfc + 0xfc, xref);
        P32(xref + 0x0c, 0x00112233);
        P32(p->interface_manager, intfc);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x1484, &sc, 0, 0, 0, out2);
        assert(out_u64(out2) == 0x00112233);
        P32(intfc + 0xfc, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x1484, &sc, 0, 0, 0, out2);
        assert(out_u64(out2) == 0);
    }

    // ---- variable argument decoding ----
    {
        uint32_t ev = make_event_list(7, 2.5);
        Script sc;
        script_begin(&sc, 1);
        script_local_float_var(&sc, 7);
        invoke_cmd(&cpu, table, 0x1498, &sc, 0, 0, ev, out2);
        assert(out_double(out2) == 2.0);
    }
    {
        uint32_t gform = new_form(0x06, 0x00300001);
        float gv = 4.25f;
        memcpy(MEM + gform + 0x24, &gv, 4);
        uint32_t refs[1] = {gform};
        uint32_t so = make_script_refs(refs, 1);
        Script sc;
        script_begin(&sc, 1);
        script_global_var(&sc, 1);
        invoke_cmd(&cpu, table, 0x1498, &sc, 0, so, 0, out2);
        assert(out_double(out2) == 4.0);
    }
    {
        uint32_t quest = new_form(0x47, 0x00300002);
        uint32_t ev = make_event_list(5, 7.0);
        P32(quest + 0x5c, ev);
        uint32_t refs[1] = {quest};
        uint32_t so = make_script_refs(refs, 1);
        Script sc;
        script_begin(&sc, 1);
        script_ext_var(&sc, 1, 5);
        invoke_cmd(&cpu, table, 0x1498, &sc, 0, so, 0, out2);
        assert(out_double(out2) == 7.0);
    }
    {
        uint32_t so = make_script_ref_var(0, 9);
        uint32_t ev = make_event_list_low32(9, 0x0000A001);
        Script sc;
        script_begin(&sc, 1);
        script_form_ref(&sc, 1);
        invoke_cmd(&cpu, table, 0x1493, &sc, 0, so, ev, out2);
        assert(out_double(out2) == 0x1f);
    }
    {
        uint32_t quest = new_form(0x47, 0x00300003);
        uint32_t ev = make_event_list_low32(5, 0x0000A001);
        P32(quest + 0x5c, ev);
        uint32_t refs[1] = {quest};
        uint32_t so = make_script_refs(refs, 1);
        Script sc;
        script_begin(&sc, 1);
        script_ext_var(&sc, 1, 5);
        invoke_cmd(&cpu, table, 0x1493, &sc, 0, so, 0, out2);
        assert(out_double(out2) == 0x1f);
    }

    // ---- PrintToConsole / DebugPrint ----
    {
        uint32_t refs[1] = {weapon};
        uint32_t so = make_script_refs(refs, 1);
        Script sc;
        script_begin(&sc, 1);
        script_str(&sc, "Hi %% %r%q");
        int before = printed;
        memset(console_buf, 0, sizeof console_buf);
        clear_out(out2);
        assert(invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2) == 1);
        assert(out_double(out2) == 1 && printed == before + 1);
        assert(!strcmp(console_buf, "Hi % \n\""));

        script_begin(&sc, 2);
        script_str(&sc, "ID=%i");
        script_form_ref(&sc, 1);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, so, 0, out2);
        assert(!strcmp(console_buf, "ID=00123456"));

        uint32_t null_refs[1] = {0};
        uint32_t null_so = make_script_refs(null_refs, 1);
        script_begin(&sc, 2);
        script_str(&sc, "%i");
        script_form_ref(&sc, 1);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, null_so, 0, out2);
        assert(!strcmp(console_buf, "00000000"));

        script_begin(&sc, 2);
        script_str(&sc, "Name=%n");
        script_form_ref(&sc, 1);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, so, 0, out2);
        assert(!strcmp(console_buf, "Name=TestGun"));

        script_begin(&sc, 2);
        script_str(&sc, "Hex=%x");
        script_int(&sc, 255);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "Hex=FF"));

        script_begin(&sc, 2);
        script_str(&sc, "%x4");
        script_int(&sc, 255);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "00FF"));

        script_begin(&sc, 2);
        script_str(&sc, "F=%.2f");
        script_float(&sc, 3.14159);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "F=3.14"));

        script_begin(&sc, 2);
        script_str(&sc, "%a");
        script_int(&sc, 65);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "A"));
        script_begin(&sc, 1);
        script_str(&sc, "A%eB");
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "AB"));

        script_begin(&sc, 3);
        script_str(&sc, "A%{X%xB%}C");
        script_int(&sc, 0);
        script_int(&sc, 255);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "AC"));
        script_begin(&sc, 3);
        script_str(&sc, "A%{X%xB%}C");
        script_int(&sc, 1);
        script_int(&sc, 255);
        memset(console_buf, 0, sizeof console_buf);
        invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2);
        assert(!strcmp(console_buf, "AXFFBC"));

        script_begin(&sc, 1);
        script_str(&sc, "%z");
        before = printed;
        clear_out(out2);
        assert(invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2) == 1);
        assert(out_double(out2) == 0 && printed == before);

        char longfmt[601];
        memset(longfmt, 'A', 600);
        longfmt[600] = 0;
        script_begin(&sc, 1);
        script_str(&sc, longfmt);
        before = printed;
        memset(console_buf, 0, sizeof console_buf);
        clear_out(out2);
        assert(invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2) == 1);
        assert(out_double(out2) == 0 && printed == before + 1);
        assert(!strcmp(console_buf, "PrintToConsole >> Max length exceeded (512 chars)"));

        script_begin(&sc, 1);
        script_str(&sc, "NoPrint");
        before = printed;
        memset(console_buf, 0, sizeof console_buf);
        clear_out(out2);
        assert(invoke_cmd(&cpu, table, 0x1438, &sc, 0, 0, 0, out2) == 1);
        assert(out_double(out2) == 0 && printed == before);
    }

    // ---- math ----
    assert(invoke_floor(&cpu, table, out2, 2.7) == 2.0);
    assert(invoke_floor(&cpu, table, out2, -2.1) == -3.0);
    assert(invoke_floor(&cpu, table, out2, 0.5) == 0.0);
    assert(invoke_floor(&cpu, table, out2, 5.0) == 5.0);
    assert(invoke_fmod(&cpu, table, out2, 7.0, 3.0, 0.0, 0) == 1.0);
    assert(invoke_fmod(&cpu, table, out2, -7.0, 3.0, 0.0, 0) == 2.0);
    assert(invoke_fmod(&cpu, table, out2, 7.0, 3.0, 2.0, 1) == 4.0);
    assert(invoke_fmod(&cpu, table, out2, 7.0, 3.0, 1.0, 1) == 1.0);
    assert(invoke_fmod(&cpu, table, out2, 7.0, 0.0, 0.0, 0) == 0.0);
    assert(invoke_fmod(&cpu, table, out2, NAN, 3.0, 0.0, 0) == 0.0);

    // ---- malformed bytecode rejection ----
    {
        Script sc;
        script_begin(&sc, 65);
        clear_out(out2);
        assert(invoke_cmd(&cpu, table, 0x1498, &sc, 0, 0, 0, out2) == 0);
        script_begin(&sc, 1);
        script_float(&sc, 1.0);
        sc.ip = 1u << 24;
        assert(invoke_cmd(&cpu, table, 0x1498, &sc, 0, 0, 0, out2) == 0);
        script_begin(&sc, 1);
        assert(invoke_cmd(&cpu, table, 0x1498, &sc, 0, 0, 0, out2) == 0);
        script_begin(&sc, 1);
        script_str(&sc, "literal");
        assert(invoke_cmd(&cpu, table, 0x1437, &sc, 0, 0, 0, out2) == 1);
    }

    // ---- all 74 commands registered and metadata ----
    {
        static const struct {
            uint32_t op;
            const char *name;
            uint16_t needs_ref;
            int has_eval;
        } expected_new[] = {
            {0x1408, "GetAttackDamage", 0, 0},
            {0x140a, "GetWeaponMinSpread", 0, 0},
            {0x140d, "GetWeaponSightFOV", 0, 0},
            {0x140f, "GetWeaponMaxRange", 0, 0},
            {0x1411, "GetWeaponActionPoints", 0, 0},
            {0x1412, "GetWeaponCritDamage", 0, 0},
            {0x1413, "GetWeaponCritChance", 0, 0},
            {0x1419, "GetWeaponFireRate", 0, 0},
            {0x141f, "GetWeaponAnimShotsPerSec", 0, 0},
            {0x1420, "GetWeaponAnimReloadTime", 0, 0},
            {0x1422, "GetWeaponSkill", 0, 0},
            {0x146c, "GetWeaponBaseVATSChance", 0, 0},
            {0x146e, "GetWeaponNumProjectiles", 0, 0},
            {0x148d, "GetWeaponHasScope", 0, 1},
            {0x142e, "SetWeaponSightFOV", 0, 0},
            {0x14b4, "GetUIFloat", 0, 0},
            {0x14b5, "SetUIFloat", 0, 0},
            {0x1495, "GetParentCell", 1, 0},
            {0x14a6, "GetOpenKey", 1, 0},
            {0x14c9, "GetParentCellOwner", 1, 0},
            {0x14ca, "GetOwner", 1, 0},
            {0x14c6, "IsQuestItem", 0, 0},
            {0x14af, "GetFirstRef", 0, 0},
            {0x14b0, "GetNextRef", 0, 0},
            {0x14c1, "GetNumItems", 1, 0},
            {0x14c2, "GetInventoryObject", 1, 0},
        };
        uint32_t registered = 0;
        for (uint32_t op = 0x1400; op < 0x14cb; ++op) {
            FMEFoseCommand *cmd = &table->commands[op - 0x1000];
            assert(cmd->opcode == op);
            if (cmd->name && GSTR(cmd->name) && GSTR(cmd->name)[0]) {
                assert(cmd->execute != 0);
                registered++;
            }
        }
        assert(registered == 74);
        assert(table->end.opcode == 0x14cb);
        for (size_t i = 0; i < sizeof expected_new / sizeof *expected_new; ++i) {
            FMEFoseCommand *cmd = &table->commands[expected_new[i].op - 0x1000];
            assert(cmd->opcode == expected_new[i].op);
            assert(cmd->name && !strcmp(GSTR(cmd->name), expected_new[i].name));
            assert(cmd->needs_ref == expected_new[i].needs_ref);
            assert((cmd->eval != 0) == expected_new[i].has_eval);
            assert(cmd->execute != 0);
        }
        FMEFoseCommand *ui_get = &table->commands[0x4b4], *ui_set = &table->commands[0x4b5];
        assert(ui_get->num_params == 1 && ui_set->num_params == 2);
        assert(G32(ui_get->params + 4) == 0x00);
        assert(G32(ui_set->params + 4) == 0x00);
        assert(G32(ui_set->params + 12 + 4) == 0x02);
        FMEFoseCommand *first = &table->commands[0x4af];
        assert(first->num_params == 3);
        assert(G32(first->params + 4) == 0x01 && G32(first->params + 8) == 1);
        assert(G32(first->params + 12 + 4) == 0x01 && G32(first->params + 12 + 8) == 1);
        assert(G32(first->params + 24 + 4) == 0x01 && G32(first->params + 24 + 8) == 1);
    }

    // ---- weapon getters, scope eval, SetWeaponSightFOV ----
    {
        uint16_t wdmg = 17;
        memcpy(MEM + weapon + 0xa0, &wdmg, 2);
        float fval;
        fval = 1.5f; memcpy(MEM + weapon + 0x104, &fval, 4);
        fval = 65.0f; memcpy(MEM + weapon + 0x110, &fval, 4);
        fval = 120.5f; memcpy(MEM + weapon + 0x124, &fval, 4);
        fval = 25.0f; memcpy(MEM + weapon + 0x138, &fval, 4);
        fval = 0.25f; memcpy(MEM + weapon + 0x180, &fval, 4);
        fval = 3.5f; memcpy(MEM + weapon + 0x134, &fval, 4);
        fval = 8.0f; memcpy(MEM + weapon + 0x14c, &fval, 4);
        fval = 1.75f; memcpy(MEM + weapon + 0x150, &fval, 4);
        P32(weapon + 0x17c, 33);
        P32(weapon + 0x15c, 44);
        MEM[weapon + 0x100] = 0x04;
        MEM[weapon + 0x11c] = 55;
        MEM[weapon + 0x11e] = 6;

        uint32_t crea = new_form(0x2b, 0x00123458);
        uint16_t cdmg = 77;
        memcpy(MEM + crea + 0x110, &cdmg, 2);
        uint32_t refr_weapon = make_ref(weapon, 0x00200020, 0);

        static const struct { uint32_t op; double expected; } wgets[] = {
            {0x1408, 17}, {0x140a, 1.5}, {0x140d, 65}, {0x140f, 120.5},
            {0x1411, 25}, {0x1412, 33}, {0x1413, 0.25}, {0x1419, 3.5},
            {0x141f, 8}, {0x1420, 1.75}, {0x1422, 44}, {0x146c, 55},
            {0x146e, 6}, {0x148d, 1},
        };
        for (size_t i = 0; i < sizeof wgets / sizeof *wgets; ++i) {
            invoke_form1(&cpu, table, wgets[i].op, out2, weapon);
            assert(out_double(out2) == wgets[i].expected);
            invoke_form1(&cpu, table, wgets[i].op, out2, armor);
            assert(out_double(out2) == 0);
        }
        invoke_form1(&cpu, table, 0x1408, out2, crea);
        assert(out_double(out2) == 77);
        invoke_form1(&cpu, table, 0x148d, out2, refr_weapon);
        assert(out_double(out2) == 1);

        uint32_t eargs[4] = {0, weapon, 0, out2};
        clear_out(out2);
        assert(guest_call_cdecl(&cpu, table->commands[0x48d].eval, 4, eargs) == 1);
        assert(out_double(out2) == 1);
        eargs[1] = 0; eargs[0] = weapon;
        clear_out(out2);
        assert(guest_call_cdecl(&cpu, table->commands[0x48d].eval, 4, eargs) == 1);
        assert(out_double(out2) == 1);
        eargs[0] = 0; eargs[1] = refr_weapon;
        clear_out(out2);
        assert(guest_call_cdecl(&cpu, table->commands[0x48d].eval, 4, eargs) == 1);
        assert(out_double(out2) == 1);
        eargs[0] = 0; eargs[1] = armor;
        clear_out(out2);
        assert(guest_call_cdecl(&cpu, table->commands[0x48d].eval, 4, eargs) == 1);
        assert(out_double(out2) == 0);
        MEM[weapon + 0x100] = 0;
        invoke_form1(&cpu, table, 0x148d, out2, weapon);
        assert(out_double(out2) == 0);
        eargs[0] = 0; eargs[1] = weapon;
        clear_out(out2);
        assert(guest_call_cdecl(&cpu, table->commands[0x48d].eval, 4, eargs) == 1);
        assert(out_double(out2) == 0);
        MEM[weapon + 0x100] = 0x04;

        float armor_sentinel = 9.0f;
        memcpy(MEM + armor + 0x110, &armor_sentinel, 4);
        invoke_float_form(&cpu, table, 0x142e, out2, 42.5f, weapon);
        assert(out_double(out2) == 0);
        float got;
        memcpy(&got, MEM + weapon + 0x110, 4);
        assert(got == 42.5f);
        invoke_float_form(&cpu, table, 0x142e, out2, 12.0f, armor);
        memcpy(&got, MEM + armor + 0x110, 4);
        assert(got == 9.0f);
    }

    // ---- UI tile path lookup, GetUIFloat / SetUIFloat ----
    {
        uint32_t ui_arr = p->tile_menu_array;
        uint32_t entries = gmalloc(0x3c * 4);
        P32(ui_arr + 4, entries);
        uint16_t length = 1;
        memcpy(MEM + ui_arr + 0x0a, &length, 2);
        uint32_t tile_menu = gmalloc(0x40);
        uint32_t menu = gmalloc(0x08);
        uint32_t root = make_tile("Root");
        P32(entries, tile_menu);
        P32(tile_menu + 0x3c, menu);
        P32(menu + 0x04, root);

        uint32_t child1 = make_tile("ChildOne");
        uint32_t child2 = make_tile("ChildTwo");
        tile_add_child(root, child1);
        tile_add_child(root, child2);
        uint32_t grand = make_tile("Grand");
        tile_add_child(child1, grand);
        uint32_t val_visible = tile_add_value(child1, 0x101, 12.5f);
        (void)val_visible;
        tile_add_value(grand, 0x102, 3.5f);

        assert(invoke_ui_get(&cpu, table, out2, "StartMenu/ChildOne/visible") == 12.5);
        assert(invoke_ui_get(&cpu, table, out2, "StartMenu\\childone/VISIBLE") == 12.5);
        assert(invoke_ui_get(&cpu, table, out2, "StartMenu//ChildOne\\\\Grand/alpha") == 3.5);
        int printed_before = printed;
        memset(console_buf, 0, sizeof console_buf);
        assert(invoke_ui_get(&cpu, table, out2, "StartMenu/ChildOne/missing") == -999.0);
        assert(printed == printed_before + 1 && !strcmp(console_buf, "Trait not found"));
        assert(invoke_ui_get(&cpu, table, out2, "NoMenu/visible") == -999.0);
        assert(invoke_ui_get(&cpu, table, out2, "StartMenu/ChildOne/NoSuchChild/visible") == -999.0);
        assert(invoke_ui_get(&cpu, table, out2, "") == -999.0);
        assert(invoke_ui_get(&cpu, table, out2, "StartMenu") == -999.0);
        assert(invoke_ui_get(&cpu, table, out2, "/visible") == -999.0);
        char long_seg[64];
        memset(long_seg, 'A', 40);
        long_seg[40] = 0;
        strcat(long_seg, "/visible");
        assert(invoke_ui_get(&cpu, table, out2, long_seg) == -999.0);
        char long_path[601];
        memset(long_path, 'a', 600);
        long_path[600] = 0;
        long_path[9] = '/';
        assert(invoke_ui_get(&cpu, table, out2, long_path) == -999.0);

        tile_set_calls = 0;
        assert(invoke_ui_set(&cpu, table, out2, "StartMenu/ChildOne/visible", 7.5f) == 0);
        assert(tile_set_calls == 1 && tile_set_last_tile == child1);
        assert(tile_set_last_id == 0x101 && tile_set_last_flag == 1);
        float sent = 7.5f;
        uint32_t sent_bits;
        memcpy(&sent_bits, &sent, 4);
        assert(tile_set_last_bits == sent_bits);
        assert(invoke_ui_set(&cpu, table, out2, "StartMenu\\ChildOne\\Grand/alpha", 2.5f) == 0);
        assert(tile_set_calls == 2 && tile_set_last_tile == grand);
        assert(tile_set_last_id == 0x102 && tile_set_last_flag == 1);
        assert(invoke_ui_set(&cpu, table, out2, "StartMenu/ChildOne/missing", 1.0f) == 0);
        assert(invoke_ui_set(&cpu, table, out2, "BadPath", 1.0f) == 0);
        assert(tile_set_calls == 2);
    }

    // ---- cell, key, ownership, quest item ----
    {
        Script sc;
        script_begin(&sc, 0);
        uint32_t cell = new_form(0x39, 0x00C0FFEE);
        uint32_t ref_cell = new_form(0x3a, 0x00ABCDEF);
        P32(ref_cell + 0x3c, cell);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x1495, &sc, ref_cell, 0, 0, out2);
        assert(out_u64(out2) == 0x00C0FFEE);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x1495, &sc, 0, 0, 0, out2);
        assert(out_u64(out2) == 0);

        uint32_t key_form = new_form(0x2e, 0x00AAAAAA);
        uint32_t lock_data = gmalloc(0x08);
        P32(lock_data + 4, key_form);
        uint32_t ref_lock = new_form(0x3a, 0x00A00001);
        add_extra(ref_lock + 0x40, 0x2a, lock_data);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14a6, &sc, ref_lock, 0, 0, out2);
        assert(out_u64(out2) == 0x00AAAAAA);
        uint32_t ref_nolock = new_form(0x3a, 0x00A00002);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14a6, &sc, ref_nolock, 0, 0, out2);
        assert(out_u64(out2) == 0);
        uint32_t ref_badlock = new_form(0x3a, 0x00A00003);
        add_extra(ref_badlock + 0x40, 0x2a, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14a6, &sc, ref_badlock, 0, 0, out2);
        assert(out_u64(out2) == 0);

        uint32_t owner_form = new_form(0x2a, 0x00BBBBBB);
        uint32_t ref_own = new_form(0x3a, 0x00A00004);
        add_extra(ref_own + 0x40, 0x21, owner_form);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14ca, &sc, ref_own, 0, 0, out2);
        assert(out_u64(out2) == 0x00BBBBBB);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14ca, &sc, ref_nolock, 0, 0, out2);
        assert(out_u64(out2) == 0);

        uint32_t cell_owned = new_form(0x39, 0x00C0FFEF);
        add_extra(cell_owned + 0x28, 0x21, owner_form);
        uint32_t ref_cell_owned = new_form(0x3a, 0x00A00005);
        P32(ref_cell_owned + 0x3c, cell_owned);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c9, &sc, ref_cell_owned, 0, 0, out2);
        assert(out_u64(out2) == 0x00BBBBBB);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c9, &sc, ref_nolock, 0, 0, out2);
        assert(out_u64(out2) == 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c9, &sc, ref_cell, 0, 0, out2);
        assert(out_u64(out2) == 0);

        uint32_t quest_item = new_form(0x1f, 0x00CCCCCC);
        P32(quest_item + 0x08, 0x400);
        uint32_t ref_quest = make_ref(quest_item, 0x00A00006, 0);
        invoke_form1(&cpu, table, 0x14c6, out2, quest_item);
        assert(out_double(out2) == 1.0);
        invoke_form1(&cpu, table, 0x14c6, out2, ref_quest);
        assert(out_double(out2) == 1.0);
        invoke_form1(&cpu, table, 0x14c6, out2, misc);
        assert(out_double(out2) == 0.0);
        script_begin(&sc, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c6, &sc, quest_item, 0, 0, out2);
        assert(out_double(out2) == 1.0);
    }

    // ---- GetFirstRef / GetNextRef ----
    {
        uint32_t cell = new_form(0x39, 0x00CE1100);
        uint32_t player = new_form(0x3b, 0x00000014);
        P32(player + 0x3c, cell);
        P32(p->player_global, player);

        uint32_t base_misc = new_form(0x1f, 0x000A0001);
        uint32_t base_player = new_form(0x2a, 0x00000007);
        uint32_t base_npc = new_form(0x2a, 0x000A0003);
        uint32_t base_crea = new_form(0x2b, 0x000A0004);
        uint32_t base_ligh_yes = new_form(0x1e, 0x000A0005);
        uint16_t carry = 1;
        memcpy(MEM + base_ligh_yes + 0x64, &carry, 2);
        uint32_t base_ligh_no = new_form(0x1e, 0x000A0006);
        uint32_t base_weap = new_form(0x28, 0x000A0007);

        uint32_t r1 = make_ref(base_misc, 0x00F00001, 0);
        uint32_t r_player = make_ref(base_player, 0x00F00002, 0);
        uint32_t r_npc = make_ref(base_npc, 0x00F00003, 0);
        uint32_t r_crea = make_ref(base_crea, 0x00F00004, 0);
        uint32_t r_ligh_yes = make_ref(base_ligh_yes, 0x00F00005, 0);
        uint32_t r_ligh_no = make_ref(base_ligh_no, 0x00F00006, 0);
        uint32_t r_taken = make_ref(base_misc, 0x00F00007, 0x22);
        uint32_t r_weap = make_ref(base_weap, 0x00F00008, 0);
        uint32_t refs_order[] = {r1, r_player, r_npc, r_crea, r_ligh_yes,
                                 r_ligh_no, r_taken, r_weap};
        for (size_t i = 0; i < sizeof refs_order / sizeof *refs_order; ++i)
            cell_add_ref(cell, refs_order[i]);

        uint32_t so1 = gmalloc(0x80);
        P32(so1 + 0x0c, 0x0000A100);
        uint32_t first = ref_scan_first(&cpu, table, out2, so1, 0, 0, 0, 0);
        assert(first == 0x00F00001);
        uint32_t all_expected[] = {0x00F00001, 0x00F00002, 0x00F00003, 0x00F00004,
                                   0x00F00005, 0x00F00006, 0x00F00008};
        for (size_t i = 1; i < sizeof all_expected / sizeof *all_expected; ++i) {
            uint32_t got = ref_scan_next(&cpu, table, out2, so1);
            assert(got == all_expected[i]);
        }
        assert(ref_scan_next(&cpu, table, out2, so1) == 0);
        assert(ref_scan_next(&cpu, table, out2, so1) == 0);

        uint32_t so2 = gmalloc(0x80);
        P32(so2 + 0x0c, 0x0000A101);
        assert(ref_scan_first(&cpu, table, out2, so2, 1, 200, 0, 0) == 0x00F00003);
        assert(ref_scan_next(&cpu, table, out2, so2) == 0x00F00004);
        assert(ref_scan_next(&cpu, table, out2, so2) == 0);

        uint32_t so3 = gmalloc(0x80);
        P32(so3 + 0x0c, 0x0000A102);
        assert(ref_scan_first(&cpu, table, out2, so3, 1, 201, 0, 0) == 0x00F00001);
        assert(ref_scan_next(&cpu, table, out2, so3) == 0x00F00005);
        assert(ref_scan_next(&cpu, table, out2, so3) == 0x00F00008);
        assert(ref_scan_next(&cpu, table, out2, so3) == 0);

        uint32_t so4 = gmalloc(0x80);
        P32(so4 + 0x0c, 0x0000A103);
        assert(ref_scan_first(&cpu, table, out2, so4, 3, 201, 0, 1) == 0x00F00001);
        assert(ref_scan_next(&cpu, table, out2, so4) == 0x00F00005);
        assert(ref_scan_next(&cpu, table, out2, so4) == 0x00F00007);
        assert(ref_scan_next(&cpu, table, out2, so4) == 0x00F00008);
        assert(ref_scan_next(&cpu, table, out2, so4) == 0);

        uint32_t so5 = gmalloc(0x80);
        P32(so5 + 0x0c, 0x0000A104);
        assert(ref_scan_first(&cpu, table, out2, so5, 3, 0, 0, 1) == 0x00F00001);
        for (int i = 2; i <= 8; ++i)
            assert(ref_scan_next(&cpu, table, out2, so5) == 0x00F00000u + (uint32_t)i);
        assert(ref_scan_next(&cpu, table, out2, so5) == 0);

        uint32_t so6 = gmalloc(0x80);
        P32(so6 + 0x0c, 0x0000A105);
        assert(ref_scan_first(&cpu, table, out2, so6, 1, 0x1f, 0, 0) == 0x00F00001);
        assert(ref_scan_next(&cpu, table, out2, so6) == 0);
        uint32_t so7 = gmalloc(0x80);
        P32(so7 + 0x0c, 0x0000A106);
        assert(ref_scan_first(&cpu, table, out2, so7, 3, 0x1f, 0, 1) == 0x00F00001);
        assert(ref_scan_next(&cpu, table, out2, so7) == 0x00F00007);
        assert(ref_scan_next(&cpu, table, out2, so7) == 0);

        uint32_t so8 = gmalloc(0x80);
        P32(so8 + 0x0c, 0x0000A107);
        assert(ref_scan_next(&cpu, table, out2, so8) == 0);

        // fose_on_load clears active cursors.
        uint32_t so9 = gmalloc(0x80);
        P32(so9 + 0x0c, 0x0000A108);
        assert(ref_scan_first(&cpu, table, out2, so9, 0, 0, 0, 0) == 0x00F00001);
        fose_on_load();
        assert(ref_scan_next(&cpu, table, out2, so9) == 0);
        assert(ref_scan_first(&cpu, table, out2, so9, 0, 0, 0, 0) == 0x00F00001);

        // Missing player or cell returns 0 cleanly.
        uint32_t so10 = gmalloc(0x80);
        P32(so10 + 0x0c, 0x0000A109);
        P32(p->player_global, 0);
        assert(ref_scan_first(&cpu, table, out2, so10, 0, 0, 0, 0) == 0);
        assert(ref_scan_next(&cpu, table, out2, so10) == 0);
        P32(p->player_global, player);
        P32(player + 0x3c, 0);
        assert(ref_scan_first(&cpu, table, out2, so10, 0, 0, 0, 0) == 0);
        P32(player + 0x3c, cell);

        // Exterior multi-cell scan via NiTPointerMap.
        uint32_t world = new_form(0x3f, 0x00D00000);
        uint32_t cell_map = gmalloc(0x10);
        uint32_t buckets = gmalloc(4);
        P32(world + 0x30, cell_map);
        P32(cell_map + 4, 1);
        P32(cell_map + 8, buckets);
        P32(buckets, 0);

        uint32_t ext_cell = new_form(0x39, 0x00CE2200);
        P32(ext_cell + 0xc0, world);
        uint32_t coords = gmalloc(8);
        P32(coords, 0);
        P32(coords + 4, 0);
        P32(ext_cell + 0x44, coords);
        uint32_t rA = make_ref(base_misc, 0x00E00001, 0);
        cell_add_ref(ext_cell, rA);
        uint32_t cell_b = new_form(0x39, 0x00CE2201);
        uint32_t rB = make_ref(base_misc, 0x00E00002, 0);
        cell_add_ref(cell_b, rB);
        uint32_t cell_c = new_form(0x39, 0x00CE2202);
        uint32_t rC = make_ref(base_misc, 0x00E00003, 0);
        cell_add_ref(cell_c, rC);
        uint32_t cell_d = new_form(0x39, 0x00CE2203);
        uint32_t rD = make_ref(base_misc, 0x00E00004, 0);
        cell_add_ref(cell_d, rD);
        world_add_cell(world, 0, 0, ext_cell);
        world_add_cell(world, 1, 0, cell_b);
        world_add_cell(world, 0, 1, cell_c);
        world_add_cell(world, -1, 1, cell_d);
        P32(player + 0x3c, ext_cell);

        uint32_t so11 = gmalloc(0x80);
        P32(so11 + 0x0c, 0x0000A10A);
        uint32_t got_cells[8];
        int got_count = 0;
        uint32_t id = ref_scan_first(&cpu, table, out2, so11, 2, 0, 1, 0);
        while (id && got_count < 8) {
            got_cells[got_count++] = id;
            id = ref_scan_next(&cpu, table, out2, so11);
        }
        assert(got_count == 4);
        int seen[4] = {0, 0, 0, 0};
        for (int i = 0; i < got_count; ++i)
            for (int j = 0; j < 4; ++j)
                if (got_cells[i] == 0x00E00001u + (uint32_t)j) seen[j] = 1;
        assert(seen[0] && seen[1] && seen[2] && seen[3]);
        assert(id == 0);

        uint32_t so12 = gmalloc(0x80);
        P32(so12 + 0x0c, 0x0000A10B);
        assert(ref_scan_first(&cpu, table, out2, so12, 2, 0, 0, 0) == 0x00E00001);
        assert(ref_scan_next(&cpu, table, out2, so12) == 0);

        uint32_t so13 = gmalloc(0x80);
        P32(so13 + 0x0c, 0x0000A10C);
        id = ref_scan_first(&cpu, table, out2, so13, 2, 0, 999, 0);
        got_count = 0;
        while (id && got_count < 8) {
            got_cells[got_count++] = id;
            id = ref_scan_next(&cpu, table, out2, so13);
        }
        assert(got_count == 4 && id == 0);
    }

    // ---- inventory enumeration ----
    {
        InvFixture invf;
        inv_init(&invf);
        uint32_t base = new_form(0x1b, 0x00B00000);
        P32(invf.refr + 0x1c, base);
        uint32_t item_a = new_form(0x1f, 0x00B00001);
        uint32_t item_b = new_form(0x1f, 0x00B00002);
        uint32_t item_c = new_form(0x1f, 0x00B00003);
        uint32_t item_d = new_form(0x1f, 0x00B00004);
        uint32_t item_lev = new_form(0x34, 0x00B00005);
        uint32_t item_e = new_form(0x1f, 0x00B00006);
        container_add_formcount(base, 0x34, 2, item_a);
        container_add_formcount(base, 0x34, 1, item_b);
        container_add_formcount(base, 0x34, 5, item_lev);
        container_add_formcount(base, 0x34, 1, item_d);
        inv_add_delta(&invf, item_b, -1);
        inv_add_delta(&invf, item_c, 3);
        inv_add_delta(&invf, item_a, 1);
        inv_add_delta(&invf, item_e, -2);

        Script sc;
        script_begin(&sc, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c1, &sc, invf.refr, 0, 0, out2);
        assert(out_double(out2) == 3);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, 0) == 0x00B00001);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, 1) == 0x00B00004);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, 2) == 0x00B00003);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, 3) == 0);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, 100) == 0);
        assert(invoke_inv_object(&cpu, table, out2, invf.refr, -1) == 0);
        script_begin(&sc, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c1, &sc, 0, 0, 0, out2);
        assert(out_double(out2) == 0);
        assert(invoke_inv_object(&cpu, table, out2, 0, 0) == 0);

        InvFixture crea_f;
        inv_init(&crea_f);
        uint32_t crea_base = new_form(0x2b, 0x00B00100);
        P32(crea_f.refr + 0x1c, crea_base);
        container_add_formcount(crea_base, 0x68, 4, item_a);
        script_begin(&sc, 0);
        clear_out(out2);
        invoke_cmd(&cpu, table, 0x14c1, &sc, crea_f.refr, 0, 0, out2);
        assert(out_double(out2) == 1);
        assert(invoke_inv_object(&cpu, table, out2, crea_f.refr, 0) == 0x00B00001);
    }

#ifdef FME_FO3_STEAM
    puts("FOSE Steam command table and callbacks passed");
#else
    puts("FOSE GOG command table and callbacks passed");
#endif
}
