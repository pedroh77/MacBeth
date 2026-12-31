// SPDX-License-Identifier: GPL-3.0-or-later
// Fallout 3 uses the shared script bridge, without the FNV-specific hooks.
#ifdef WITH_FOSE
#include "script_bridge.h"
#include "script_ext.h"
#include "fose_input.h"
#include <strings.h>
#include "fme_fose.h"
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>

#if defined(FME_FO3_GOG) && defined(FNV_GAME_FALLOUT3)
static const FMEFoseProfile *const profile = &fme_fose_gog_1703;
#elif defined(FME_FO3_STEAM) && defined(FNV_GAME_FALLOUT3)
static const FMEFoseProfile *const profile = &fme_fose_steam_1704;
#else
#error "FOSE requires a verified Fallout 3 executable profile"
#endif

static uint32_t heap_alloc(CPU *c, uint32_t size) {
    if (!profile->form_alloc) return 0;
    return profile->form_heap
        ? guest_call_thiscall(c, profile->form_alloc, profile->form_heap, 1, &size)
        : guest_call_cdecl(c, profile->form_alloc, 1, &size);
}

static void heap_free(CPU *c, uint32_t ptr) {
    if (!ptr || !profile->form_free) return;
    if (profile->form_heap)
        guest_call_thiscall(c, profile->form_free, profile->form_heap, 1, &ptr);
    else
        guest_call_cdecl(c, profile->form_free, 1, &ptr);
}

uint32_t host_script_cmd_base, host_script_cmd_count, host_script_cmd_max_opcode;
static uint32_t version_message;

// Report unsupported FOSE opcodes once in diagnostic runs. Never silently
// claim success for commands that this subset cannot execute.
static void unused_command(CPU *c) {
    static _Thread_local unsigned char logged[FOSE_LIMIT - FOSE_VERSION_OP];
    uint32_t data = ARG(c, 1), pos = ARG(c, 7);
    if (data && pos && getenv("FNV_TRACE_SCRIPT")) {
        uint32_t ip = G32(pos);
        if (ip >= 4 && ip < (1u << 24)) {
            uint32_t op = G32(data + ip - 4) & 0xffff;
            if (op >= FOSE_VERSION_OP && op < FOSE_LIMIT && !logged[op - FOSE_VERSION_OP]) {
                logged[op - FOSE_VERSION_OP] = 1;
                fprintf(stderr, "[fose] unimplemented %#x in script %08x\n", op,
                        ARG(c, 4) ? G32(ARG(c, 4) + 12) : 0);
            }
        }
    }
    RET(c, 0, 0);
}

static void result(CPU *c, int arg, double value) {
    uint32_t out = ARG(c, arg);
    if (out) memcpy(MEM + out, &value, sizeof value);
    RET(c, out != 0, 0);
}

static void version_eval(CPU *c) { result(c, 3, 1); }

static void version_execute(CPU *c) {
    // host_thread_init maps the image's static TLS block into slot zero.
    uint32_t teb = REG(c, 272);
    uint32_t slots = teb ? G32(teb + 0x2c) : 0;
    uint32_t tls = slots ? G32(slots) : 0;
    if (tls && MEM[tls + profile->console_tls_offset]) {
        uint32_t manager = guest_call_cdecl(c, profile->console_manager, 1, (uint32_t[]){1});
        if (manager)
            guest_call_thiscall(c, profile->console_print, manager, 2, (uint32_t[]){version_message, 0});
    }
    result(c, 6, 1);
}

// Scripts are notified independently, including on the first run of a new game.
static uint32_t *notified;
static size_t notified_count, notified_capacity;

typedef struct {
    uint32_t runner, script, data, target, depth, stack[20];
} JumpLabel;
static _Thread_local JumpLabel labels[256];

extern void input_script_reset_overrides(void);
static void reset_ref_scans(void);

void fose_on_load(void) {
    if (host_script_cmd_base != profile->commands) input_script_reset_overrides();
    notified_count = 0;
    memset(labels, 0, sizeof labels);
    reset_ref_scans();
}

static void get_game_loaded(CPU *c) {
    uint32_t script = ARG(c, 4);
    if (!script) { result(c, 6, 0); return; }
    uint32_t id = G32(script + 0xc);
    for (size_t i = 0; i < notified_count; ++i)
        if (notified[i] == id) { result(c, 6, 0); return; }
    if (notified_count == notified_capacity) {
        size_t capacity = notified_capacity ? 2 * notified_capacity : 64;
        uint32_t *next = realloc(notified, capacity * sizeof *next);
        if (!next) { RET(c, 0, 0); return; }
        notified = next;
        notified_capacity = capacity;
    }
    notified[notified_count++] = id;
    if (getenv("FNV_TRACE_SCRIPT")) fprintf(stderr, "[fose] loaded script %08x\n", id);
    result(c, 6, 1);
}

// FO3 ExtractArgs advances the caller's stream position. Its varargs are
// pointers in guest memory, including when a numeric argument is a variable.
static int extract(CPU *c, uint32_t first, uint32_t second) {
    uint32_t args[] = {ARG(c, 0), ARG(c, 1), ARG(c, 7), ARG(c, 2), ARG(c, 3),
                       ARG(c, 4), ARG(c, 5), first, second};
    return guest_call_cdecl(c, profile->extract_args, second ? 9 : 8, args) & 0xff;
}

// Changes are confined to the engine's in-memory collections. FO3 checks
// FalloutPrefs before Fallout.ini, both using an inline list head at +0x10c.
static uint32_t ini_setting(uint32_t global, const char *name) {
    uint32_t collection = G32(global);
    if (!collection) return 0;
    for (uint32_t node = collection + 0x10c; node; node = G32(node + 4)) {
        uint32_t setting = G32(node);
        if (setting && G32(setting + 8) && !strcasecmp(name, GSTR(G32(setting + 8))))
            return setting;
    }
    return 0;
}

static double numeric_value(uint32_t setting, int write, float value) {
    if (!setting || !G32(setting + 8)) return write ? 0 : -1;
    uint32_t field = setting + 4;
    switch (*GSTR(G32(setting + 8))) {
        case 'f':
            if (!write) { memcpy(&value, MEM + field, 4); return value; }
            memcpy(MEM + field, &value, 4);
            break;
        case 'i':
            if (!write) return (int32_t)G32(field);
            if (value < -0x1p31f || value >= 0x1p31f) return 0;
            P32(field, (uint32_t)(int32_t)value);
            break;
        case 'u':
            if (!write) return G32(field);
            if (value < 0 || value >= 0x1p32f) return 0;
            P32(field, (uint32_t)value);
            break;
        case 'b':
            if (!write) return G32(field) != 0;
            P32(field, value != 0);
            break;
        default: return write ? 0 : -1;
    }
    return 1;
}

static void numeric(CPU *c, int ini, int write) {
    // ExtractArgs copies a uint16-length string including a trailing NUL.
    uint32_t name = gmalloc(65536), temp = gmalloc(16);
    if (!name || !temp || !extract(c, name, write ? temp : 0)) {
        if (name) gfree(name);
        if (temp) gfree(temp);
        RET(c, 0, 0);
        return;
    }
    uint32_t setting = 0;
    if (ini) {
        setting = ini_setting(profile->prefs, GSTR(name));
        if (!setting) setting = ini_setting(profile->ini, GSTR(name));
    } else if (G32(profile->settings)) {
        P32(temp + 4, 0);
        guest_call_thiscall(c, profile->settings_lookup, G32(profile->settings) + 0x10c,
                            2, (uint32_t[]){name, temp + 4});
        setting = G32(temp + 4);
    }
    float value = 0;
    if (write) memcpy(&value, MEM + temp, 4);
    gfree(name);
    gfree(temp);
    result(c, 6, isfinite(value) ? numeric_value(setting, write, value) : 0);
}
static void get_gmst(CPU *c) { numeric(c, 0, 0); }
static void set_gmst(CPU *c) { numeric(c, 0, 1); }
static void get_ini(CPU *c) { numeric(c, 1, 0); }
static void set_ini(CPU *c) { numeric(c, 1, 1); }

static void branch(CPU *c, int jump) {
    uint32_t sp = REG(c, R_ESP), runner = REG(c, profile->runner_reg), frame = REG(c, 20);
    uint32_t script = ARG(c, 4), data = ARG(c, 1), offset = ARG(c, 7);
    // Only ExecuteLine owns a length accumulator and conditional stack.
    if (G32(sp) != profile->runner_return || !runner || !frame || !script ||
        !offset || G32(script + 0x30) != data) { RET(c, 0, 0); return; }
    uint32_t arg = sp - 16;
    P32(arg, 0);
    if (!extract(c, arg, 0) || G32(arg) >= 256) { RET(c, 0, 0); return; }
    JumpLabel *label = &labels[G32(arg)];
    uint32_t ip = G32(offset);
    if (!jump) {
        uint32_t depth = G32(runner + 0x20);
        if (depth >= 20) { RET(c, 0, 0); return; }
        *label = (JumpLabel){runner, script, data, ip, depth, {0}};
        memcpy(label->stack, MEM + runner + 0x24, 4 * (depth + 1));
    } else if (label->runner == runner && label->script == script && label->data == data &&
               label->target < ip) {
        uint32_t length = G32(frame + profile->runner_size_arg);
        if (!length) { RET(c, 0, 0); return; }
        P32(length, G32(length) + label->target - ip);
        P32(runner + 0x20, label->depth);
        memcpy(MEM + runner + 0x24, label->stack, 4 * (label->depth + 1));
    }
    RET(c, 1, 0);
}

static void mark_label(CPU *c) { branch(c, 0); }
static void go_to(CPU *c) { branch(c, 1); }

static void control(CPU *c, uint32_t op, int nargs, int condition) {
    uint32_t a = 0, b = 0, temp = 0;
    if (condition) a = ARG(c, 1);
    else if (nargs) {
        temp = gmalloc(16);
        if (!temp || !extract(c, temp, nargs == 2 ? temp + 4 : 0)) {
            if (temp) gfree(temp);
            RET(c, 0, 0);
            return;
        }
        a = G32(temp);
        if (nargs == 2) b = G32(temp + 4);
    }
    uint32_t input = G32(profile->input_global);
    double value = fose_input(op, a, b, input ? MEM + input + profile->keyboard_offset : NULL,
                              input ? MEM + input + profile->mouse_offset : NULL, profile->controls);
    if (temp) gfree(temp);
    result(c, condition ? 3 : 6, value);
}

#define INPUT_COMMANDS(X) \
    X(0x143a, IsKeyPressed, "i", eval_key) \
    X(0x143b, TapKey, "i", NULL) \
    X(0x143c, HoldKey, "i", NULL) \
    X(0x143d, ReleaseKey, "i", NULL) \
    X(0x143e, DisableKey, "i", NULL) \
    X(0x143f, EnableKey, "i", NULL) \
    X(0x1440, GetNumKeysPressed, "", NULL) \
    X(0x1441, GetKeyPress, "i", NULL) \
    X(0x1442, GetNumMouseButtonsPressed, "", NULL) \
    X(0x1443, GetMouseButtonPress, "i", NULL) \
    X(0x144e, GetControl, "i", NULL) \
    X(0x144f, GetAltControl, "i", NULL) \
    X(0x145d, DisableControl, "i", NULL) \
    X(0x145e, EnableControl, "i", NULL) \
    X(0x145f, TapControl, "i", NULL) \
    X(0x1460, SetControl, "ii", NULL) \
    X(0x148e, IsControlPressed, "i", eval_control)

#define INPUT_FN(op, name, sig, eval) static void cmd_##name(CPU *c) { control(c, op, sizeof(sig)-1, 0); }
INPUT_COMMANDS(INPUT_FN)
#undef INPUT_FN
static void eval_key(CPU *c) { control(c, 0x143a, 1, 1); }
static void eval_control(CPU *c) { control(c, 0x148e, 1, 1); }


static int guest_ok(uint32_t addr, uint32_t size) {
    return addr && size && addr >= 0x1000u &&
           (uint64_t)addr + (uint64_t)size <= 0xfff00000ULL;
}

static void result_u32(CPU *c, int arg, uint32_t value) {
    uint32_t out = ARG(c, arg);
    if (out && guest_ok(out, 8)) {
        uint64_t v = value;
        memcpy(MEM + out, &v, 8);
    }
    RET(c, out != 0, 0);
}

static void result_double_at(CPU *c, int arg, double value) {
    uint32_t out = ARG(c, arg);
    if (out && guest_ok(out, 8)) memcpy(MEM + out, &value, sizeof value);
}

static int read_u8(uint32_t addr, uint8_t *v) {
    if (!guest_ok(addr, 1)) return 0;
    *v = MEM[addr];
    return 1;
}

static int read_u16(uint32_t addr, uint16_t *v) {
    if (!guest_ok(addr, 2)) return 0;
    memcpy(v, MEM + addr, 2);
    return 1;
}

static int read_u32(uint32_t addr, uint32_t *v) {
    if (!guest_ok(addr, 4)) return 0;
    memcpy(v, MEM + addr, 4);
    return 1;
}

static int read_double(uint32_t addr, double *v) {
    if (!guest_ok(addr, 8)) return 0;
    memcpy(v, MEM + addr, 8);
    return 1;
}

static int read_float(uint32_t addr, float *v) {
    if (!guest_ok(addr, 4)) return 0;
    memcpy(v, MEM + addr, 4);
    return 1;
}

typedef struct {
    union {
        uint32_t u;
        float f;
        uint32_t form;
        char *s;
    };
    int present;
} FoseArg;

enum {
    FT_GLOBAL = 0x06, FT_ARMO = 0x18, FT_BOOK = 0x19, FT_CLOT = 0x1a,
    FT_CONT = 0x1b, FT_INGR = 0x1d,
    FT_LIGH = 0x1e, FT_MISC = 0x1f, FT_WEAP = 0x28, FT_AMMO = 0x29, FT_NPC = 0x2a,
    FT_CREA = 0x2b, FT_KEY = 0x2e, FT_ALCH = 0x2f, FT_LEVI = 0x34,
    FT_CELL = 0x39, FT_REFR = 0x3a, FT_ACHR = 0x3b,
    FT_ACRE = 0x3c, FT_PMIS = 0x3d, FT_PGRE = 0x3e, FT_PBEA = 0x3f, FT_PFLA = 0x40,
    FT_QUST = 0x47, FT_FLST = 0x55, FT_ARMA = 0x60,
};

static uint32_t attack_damage_offset(uint32_t type) {
    if (type == FT_WEAP) return 0x9c;
    if (type == FT_CREA) return 0x10c;
    return 0;
}

static uint32_t container_offset(uint32_t type) {
    if (type == FT_CONT) return 0x30;
    if (type == FT_NPC || type == FT_CREA) return 0x64;
    return 0;
}

static int is_refr_type(uint32_t t) {
    return t >= FT_REFR && t <= FT_PFLA;
}

static uint32_t form_type_of(uint32_t form) {
    return (form && guest_ok(form, 5)) ? MEM[form + 4] : 0;
}

static uint32_t try_refr_parent(uint32_t form) {
    if (guest_ok(form, 0x20) && is_refr_type(MEM[form + 4])) return G32(form + 0x1c);
    return form;
}

static uint32_t weight_offset(uint32_t type) {
    switch (type) {
        case FT_ARMO: case FT_CLOT: case FT_ARMA: return 0x60;
        case FT_MISC: case FT_KEY: return 0x7c;
        case FT_INGR: case FT_LIGH: return 0x84;
        case FT_BOOK: case FT_WEAP: return 0x8c;
        case FT_ALCH: return 0x94;
        default: return 0;
    }
}

static uint32_t health_offset(uint32_t type) {
    switch (type) {
        case FT_ARMO: case FT_ARMA: return 0x68;
        case FT_WEAP: return 0x94;
        case FT_NPC: case FT_CREA: return 0xb0;
        default: return 0;
    }
}

static uint32_t biped_part_mask(uint32_t form) {
    if (!form || !guest_ok(form, 5)) return 0;
    uint32_t type = MEM[form + 4];
    if (type == FT_WEAP) return 1u << 5;
    if (type == FT_ARMO || type == FT_ARMA)
        return guest_ok(form + 0x74, 4) ? G32(form + 0x74) : 0;
    if (type == FT_CLOT) return guest_ok(form + 0x6c, 4) ? G32(form + 0x6c) : 0;
    return 0;
}

static const char *form_fullname_len(uint32_t form, uint32_t *len_out) {
    if (len_out) *len_out = 0;
    if (!form || !guest_ok(form, 0x3a)) return "";
    uint32_t type = MEM[form + 4];
    switch (type) {
        case FT_ARMO: case FT_CLOT: case FT_WEAP: case FT_MISC: case FT_AMMO:
        case FT_KEY: case FT_LIGH: case FT_BOOK: case FT_INGR: case FT_ALCH:
            break;
        default: return "";
    }
    uint32_t p = G32(form + 0x34);
    uint32_t len = (uint32_t)MEM[form + 0x38] | ((uint32_t)MEM[form + 0x39] << 8);
    if (!p || !len || !guest_ok(p, len + 1)) return "";
    if (len_out) *len_out = len;
    return GSTR(p);
}

static const char *form_fullname(uint32_t form) {
    return form_fullname_len(form, NULL);
}

static uint32_t script_get_ref(uint32_t script, uint32_t idx) {
    if (!script || !idx || !guest_ok(script, 0x4c)) return 0;
    uint32_t node = script + 0x44;
    for (uint32_t steps = 0; steps < 4096; ++steps) {
        if (!node || !guest_ok(node, 8)) return 0;
        if (steps + 1 == idx) {
            uint32_t item = G32(node);
            return (item && guest_ok(item, 0x10)) ? item : 0;
        }
        node = G32(node + 4);
    }
    return 0;
}

static uint32_t event_get_var(uint32_t ev, uint32_t id) {
    if (!ev || !id || !guest_ok(ev, 0x10)) return 0;
    uint32_t node = G32(ev + 0x0c);
    for (uint32_t steps = 0; node && steps < 8192; ++steps) {
        if (!guest_ok(node, 8)) return 0;
        uint32_t var = G32(node);
        if (var && guest_ok(var, 0x10) && G32(var) == id) return var;
        node = G32(node + 4);
    }
    return 0;
}

static uint32_t lookup_form_by_id(CPU *c, uint32_t id) {
    if (!id || !profile->lookup_form) return 0;
    return guest_call_cdecl(c, profile->lookup_form, 1, &id);
}

static int extra_bit_addr(uint32_t list, uint32_t type, uint32_t *addr, uint8_t *mask) {
    if (!list || type >= 0x60) return 0;
    uint32_t a = list + 0x08 + (type >> 3);
    if (!guest_ok(a, 1)) return 0;
    *addr = a;
    *mask = (uint8_t)(1u << (type & 7));
    return 1;
}

static int extra_has_type(uint32_t list, uint32_t type) {
    uint32_t a;
    uint8_t mask;
    if (!extra_bit_addr(list, type, &a, &mask)) return 0;
    return (MEM[a] & mask) != 0;
}

static uint32_t extra_get_by_type(uint32_t list, uint32_t type) {
    if (!extra_has_type(list, type) || !guest_ok(list + 4, 4)) return 0;
    uint32_t node = G32(list + 4);
    for (uint32_t steps = 0; node && steps < 256; ++steps) {
        if (!guest_ok(node, 0x0c)) return 0;
        if (MEM[node + 4] == type) return node;
        node = G32(node + 8);
    }
    return 0;
}

static int extra_add(uint32_t list, uint32_t node) {
    if (!node || !guest_ok(node, 0x0c) || !guest_ok(list + 4, 4)) return 0;
    uint32_t type = MEM[node + 4];
    uint32_t a;
    uint8_t mask;
    if (!extra_bit_addr(list, type, &a, &mask)) return 0;
    if (MEM[a] & mask) return 0;
    P32(node + 8, G32(list + 4));
    P32(list + 4, node);
    MEM[a] |= mask;
    return 1;
}

static int extra_remove(uint32_t list, uint32_t node) {
    if (!node || !guest_ok(node, 0x0c) || !guest_ok(list + 4, 4)) return 0;
    uint32_t type = MEM[node + 4];
    uint32_t prev_addr = list + 4;
    uint32_t cur = G32(prev_addr);
    for (uint32_t steps = 0; cur && steps < 256; ++steps) {
        if (!guest_ok(cur, 0x0c)) return 0;
        if (cur == node) {
            P32(prev_addr, G32(cur + 8));
            uint32_t a;
            uint8_t mask;
            if (extra_bit_addr(list, type, &a, &mask)) MEM[a] &= (uint8_t)~mask;
            return 1;
        }
        prev_addr = cur + 8;
        cur = G32(cur + 8);
    }
    return 0;
}

static uint32_t form_event_list(uint32_t obj) {
    if (!obj || !guest_ok(obj, 5)) return 0;
    uint32_t type = MEM[obj + 4];
    if (type == FT_QUST) return guest_ok(obj, 0x60) ? G32(obj + 0x5c) : 0;
    if (is_refr_type(type)) {
        if (!guest_ok(obj, 0x54)) return 0;
        uint32_t ex = extra_get_by_type(obj + 0x40, 0x0d);
        if (!ex || !guest_ok(ex + 0x10, 4)) return 0;
        return G32(ex + 0x10);
    }
    return 0;
}

static uint32_t external_event(CPU *c, uint32_t ref_idx) {
    uint32_t entry = script_get_ref(ARG(c, 4), ref_idx);
    if (!entry) return 0;
    uint32_t obj = G32(entry + 0x08);
    uint32_t vid = G32(entry + 0x0c);
    if (vid) {
        uint32_t var = event_get_var(ARG(c, 5), vid);
        obj = var ? lookup_form_by_id(c, G32(var + 8)) : 0;
    }
    return form_event_list(obj);
}

static uint32_t sat_i32(double d) {
    if (isnan(d)) return 0;
    if (d >= 2147483647.0) return 0x7fffffffu;
    if (d <= -2147483648.0) return 0x80000000u;
    return (uint32_t)(int32_t)d;
}

static double var_double(uint32_t var) {
    double d = 0;
    if (var && guest_ok(var + 8, 8)) memcpy(&d, MEM + var + 8, 8);
    return d;
}

static int parse_numeric(CPU *c, uint32_t *pos, int is_float, FoseArg *a) {
    uint32_t p = *pos;
    uint8_t tag;
    if (!read_u8(p, &tag)) return 0;
    if (tag == 'n') {
        uint32_t v;
        if (!read_u32(p + 1, &v)) return 0;
        p += 5;
        if (is_float) a->f = (float)(int32_t)v;
        else a->u = v;
        *pos = p;
        return 1;
    }
    if (tag == 'z') {
        double d;
        if (!read_double(p + 1, &d)) return 0;
        p += 9;
        if (is_float) a->f = (float)d;
        else a->u = sat_i32(d);
        *pos = p;
        return 1;
    }
    if (tag == 'f' || tag == 's') {
        uint16_t id;
        if (!read_u16(p + 1, &id)) return 0;
        p += 3;
        uint32_t var = event_get_var(ARG(c, 5), id);
        double d = var_double(var);
        if (is_float) a->f = (float)d;
        else a->u = sat_i32(d);
        *pos = p;
        return 1;
    }
    if (tag == 'G') {
        uint16_t idx;
        if (!read_u16(p + 1, &idx)) return 0;
        p += 3;
        uint32_t entry = script_get_ref(ARG(c, 4), idx);
        uint32_t form = entry ? G32(entry + 0x08) : 0;
        double d = 0;
        if (form && guest_ok(form, 0x28) && MEM[form + 4] == FT_GLOBAL) {
            float f;
            memcpy(&f, MEM + form + 0x24, 4);
            d = f;
        }
        if (is_float) a->f = (float)d;
        else a->u = sat_i32(d);
        *pos = p;
        return 1;
    }
    if (tag == 'r') {
        uint16_t ref_idx;
        if (!read_u16(p + 1, &ref_idx)) return 0;
        p += 3;
        uint8_t tag2;
        if (!read_u8(p, &tag2)) return 0;
        double d = 0;
        if (tag2 == 'f' || tag2 == 's') {
            uint16_t id;
            if (!read_u16(p + 1, &id)) return 0;
            p += 3;
            uint32_t ev = external_event(c, ref_idx);
            uint32_t var = event_get_var(ev, id);
            d = var_double(var);
        } else if (tag2 == 'G') {
            uint16_t idx;
            if (!read_u16(p + 1, &idx)) return 0;
            p += 3;
            uint32_t entry = script_get_ref(ARG(c, 4), idx);
            uint32_t form = entry ? G32(entry + 0x08) : 0;
            if (form && guest_ok(form, 0x28) && MEM[form + 4] == FT_GLOBAL) {
                float f;
                memcpy(&f, MEM + form + 0x24, 4);
                d = f;
            }
        } else {
            return 0;
        }
        if (is_float) a->f = (float)d;
        else a->u = sat_i32(d);
        *pos = p;
        return 1;
    }
    return 0;
}

static int parse_form_arg(CPU *c, uint32_t *pos, FoseArg *a) {
    uint32_t p = *pos;
    uint8_t tag;
    if (!read_u8(p, &tag)) return 0;
    if (tag == 'f' || tag == 's') {
        uint16_t id;
        if (!read_u16(p + 1, &id)) return 0;
        p += 3;
        uint32_t var = event_get_var(ARG(c, 5), id);
        uint32_t fid = var ? G32(var + 8) : 0;
        a->form = lookup_form_by_id(c, fid);
        *pos = p;
        return 1;
    }
    if (tag == 'n') {
        uint32_t fid;
        if (!read_u32(p + 1, &fid)) return 0;
        p += 5;
        a->form = lookup_form_by_id(c, fid);
        *pos = p;
        return 1;
    }
    if (tag == 'z') {
        double d;
        if (!read_double(p + 1, &d)) return 0;
        p += 9;
        uint32_t fid = (uint32_t)(int64_t)d;
        a->form = lookup_form_by_id(c, fid);
        *pos = p;
        return 1;
    }
    if (tag == 'r') {
        uint16_t ref_idx;
        if (!read_u16(p + 1, &ref_idx)) return 0;
        p += 3;
        uint32_t entry = script_get_ref(ARG(c, 4), ref_idx);
        uint32_t form = 0;
        int is_var = 0;
        if (entry) {
            uint32_t vid = G32(entry + 0x0c);
            if (vid) {
                uint32_t var = event_get_var(ARG(c, 5), vid);
                uint32_t fid = var ? G32(var + 8) : 0;
                form = lookup_form_by_id(c, fid);
                is_var = 1;
            } else {
                form = G32(entry + 0x08);
            }
        }
        if (!is_var) {
            uint32_t ev = external_event(c, ref_idx);
            if (ev) {
                uint8_t tag2;
                if (read_u8(p, &tag2) && tag2 == 'f') {
                    uint16_t id;
                    if (read_u16(p + 1, &id)) {
                        uint32_t var = event_get_var(ev, id);
                        if (var) {
                            form = lookup_form_by_id(c, G32(var + 8));
                            p += 3;
                        }
                    }
                }
            }
        }
        a->form = form;
        *pos = p;
        return 1;
    }
    return 0;
}

static int parse_arg(CPU *c, uint32_t *pos, uint8_t type, FoseArg *a) {
    switch (type) {
        case 0x00: {
            uint16_t len;
            if (!read_u16(*pos, &len)) return 0;
            uint32_t p = *pos + 2;
            if (len && !guest_ok(p, len)) return 0;
            char *s = malloc((size_t)len + 1);
            if (!s) return 0;
            if (len) memcpy(s, MEM + p, len);
            s[len] = 0;
            a->s = s;
            *pos = p + len;
            return 1;
        }
        case 0x01: return parse_numeric(c, pos, 0, a);
        case 0x02: return parse_numeric(c, pos, 1, a);
        case 0x03: case 0x04: case 0x05: case 0x06:
        case 0x15: case 0x25:
            return parse_form_arg(c, pos, a);
        default: return 0;
    }
}

static int extract_ex(CPU *c, int max_args, const uint8_t *types, FoseArg *out, int *out_count) {
    if (out_count) *out_count = 0;
    if (!out || !types || max_args <= 0 || max_args > 64) return 0;
    memset(out, 0, (size_t)max_args * sizeof *out);
    uint32_t data = ARG(c, 1), offp = ARG(c, 7);
    if (!data || !offp || !guest_ok(offp, 4)) return 0;
    uint32_t ip = G32(offp);
    if (ip >= (1u << 24)) return 0;
    uint64_t start = (uint64_t)data + ip;
    if (start + 2 > 0xfff00000ULL || !guest_ok((uint32_t)start, 2)) return 0;
    uint16_t num;
    memcpy(&num, MEM + start, 2);
    if (num > 64) return 0;
    uint32_t pos = (uint32_t)start + 2;
    int want = num < (uint16_t)max_args ? (int)num : max_args;
    for (int i = 0; i < want; ++i) {
        if (!parse_arg(c, &pos, types[i], &out[i])) {
            for (int j = 0; j < i; ++j)
                if (types[j] == 0x00 && out[j].s) {
                    free(out[j].s);
                    out[j].s = NULL;
                }
            return 0;
        }
        out[i].present = 1;
    }
    if (out_count) *out_count = want;
    uint32_t new_off = pos - data;
    if (new_off < (1u << 24)) P32(offp, new_off);
    return 1;
}

static int list_valid(uint32_t list) {
    return list && guest_ok(list, 0x24) && MEM[list + 4] == FT_FLST;
}

static int list_count(uint32_t list) {
    if (!list_valid(list)) return 0;
    int count = 0;
    uint32_t node = list + 0x18;
    for (uint32_t steps = 0; node && steps < 100000; ++steps) {
        if (!guest_ok(node, 8)) return count;
        if (G32(node) != 0) count++;
        node = G32(node + 4);
    }
    return count;
}

static uint32_t list_nth(uint32_t list, int32_t idx) {
    if (!list_valid(list) || idx < 0) return 0;
    uint32_t node = list + 0x18;
    int at = 0;
    for (uint32_t steps = 0; node && steps < 100000; ++steps) {
        if (!guest_ok(node, 8)) return 0;
        uint32_t item = G32(node);
        if (item) {
            if (at == idx) return item;
            at++;
        }
        node = G32(node + 4);
    }
    return 0;
}

static int list_index(uint32_t list, uint32_t form) {
    if (!list_valid(list) || !form) return -1;
    uint32_t node = list + 0x18;
    int at = 0;
    for (uint32_t steps = 0; node && steps < 100000; ++steps) {
        if (!guest_ok(node, 8)) return -1;
        uint32_t item = G32(node);
        if (item) {
            if (item == form) return at;
            at++;
        }
        node = G32(node + 4);
    }
    return -1;
}

static uint32_t list_alloc_node(CPU *c) {
    uint32_t node = heap_alloc(c, 8);
    return (node && guest_ok(node, 8)) ? node : 0;
}

static void list_free_node(CPU *c, uint32_t node) {
    if (!node || !profile->form_free || !guest_ok(node, 8)) return;
    heap_free(c, node);
}

enum { FOSE_LIST_END = -2 };

static int list_add(CPU *c, uint32_t list, uint32_t form, int32_t index) {
    if (!list_valid(list) || !form || (index < 0 && index != FOSE_LIST_END)) return -1;
    uint32_t head = list + 0x18;
    uint32_t head_item = G32(head);
    uint32_t head_next = G32(head + 4);
    if (head_item == 0) {
        if (index > 0) return -1;
        P32(head, form);
        if (index == 0 && G32(list + 0x20) > 0) P32(list + 0x20, G32(list + 0x20) + 1);
        return 0;
    }
    if (index == 0) {
        uint32_t node = list_alloc_node(c);
        if (!node) return -1;
        P32(node, head_item);
        P32(node + 4, head_next);
        P32(head, form);
        P32(head + 4, node);
        if (G32(list + 0x20) > 0) P32(list + 0x20, G32(list + 0x20) + 1);
        return 0;
    }
    if (index == FOSE_LIST_END) {
        uint32_t node = head, tail = head, count = 0;
        for (uint32_t steps = 0; node && steps < 100000; ++steps) {
            if (!guest_ok(node, 8)) return -1;
            if (G32(node) != 0) count++;
            tail = node;
            node = G32(node + 4);
        }
        if (node) return -1;
        uint32_t fresh = list_alloc_node(c);
        if (!fresh) return -1;
        P32(fresh, form);
        P32(fresh + 4, 0);
        P32(tail + 4, fresh);
        // FOSE returns the position it found before linking the new tail.
        return (int)count - 1;
    }
    uint32_t node = head, target = 0;
    int at = 0;
    for (uint32_t steps = 0; node && steps < 100000; ++steps) {
        if (!guest_ok(node, 8)) return -1;
        if (G32(node) != 0) {
            if (at == index) {
                target = node;
                break;
            }
            at++;
        }
        node = G32(node + 4);
    }
    if (!target) return -1;
    uint32_t fresh = list_alloc_node(c);
    if (!fresh) return -1;
    P32(fresh, G32(target));
    P32(fresh + 4, G32(target + 4));
    P32(target, form);
    P32(target + 4, fresh);
    if ((uint32_t)index < G32(list + 0x20)) P32(list + 0x20, G32(list + 0x20) + 1);
    return (int)index;
}

static uint32_t list_remove_nth(CPU *c, uint32_t list, int32_t index) {
    if (!list_valid(list) || index < 0) return 0;
    uint32_t head = list + 0x18;
    uint32_t node = head, prev = 0;
    int at = 0, found = 0;
    uint32_t removed = 0;
    for (uint32_t steps = 0; node && steps < 100000; ++steps) {
        if (!guest_ok(node, 8)) return 0;
        uint32_t item = G32(node);
        if (item) {
            if (at == index) {
                removed = item;
                found = 1;
                if (node == head) {
                    uint32_t next = G32(head + 4);
                    if (next) {
                        if (!guest_ok(next, 8)) return 0;
                        P32(head, G32(next));
                        P32(head + 4, G32(next + 4));
                        list_free_node(c, next);
                    } else {
                        P32(head, 0);
                    }
                } else {
                    uint32_t p = prev ? prev : head;
                    P32(p + 4, G32(node + 4));
                    list_free_node(c, node);
                }
                break;
            }
            at++;
            prev = node;
        }
        node = G32(node + 4);
    }
    if (!found) return 0;
    uint32_t added = G32(list + 0x20);
    if ((uint32_t)index < added && added > 0) P32(list + 0x20, added - 1);
    return removed;
}

static int list_remove_form(CPU *c, uint32_t list, uint32_t form) {
    if (!list_valid(list) || !form) return -1;
    int idx = list_index(list, form);
    if (idx < 0) return -1;
    if (!list_remove_nth(c, list, idx)) return -1;
    return idx;
}

static int find_equipped(uint32_t refr, uint32_t slot, uint32_t *out_form, uint32_t *out_extra) {
    if (out_form) *out_form = 0;
    if (out_extra) *out_extra = 0;
    if (!guest_ok(refr, 0x54) || slot >= 20) return 0;
    uint32_t mask = 1u << slot;
    uint32_t cc = extra_get_by_type(refr + 0x40, 0x15);
    if (!cc || !guest_ok(cc + 0x0c, 4)) return 0;
    uint32_t data = G32(cc + 0x0c);
    if (!data || !guest_ok(data, 4)) return 0;
    uint32_t node = G32(data);
    for (uint32_t steps = 0; node && steps < 4096; ++steps) {
        if (!guest_ok(node, 8)) return 0;
        uint32_t entry = G32(node);
        uint32_t next = G32(node + 4);
        if (entry && guest_ok(entry, 0x0c)) {
            uint32_t extend = G32(entry);
            uint32_t type = G32(entry + 0x08);
            if (extend && (biped_part_mask(type) & mask)) {
                uint32_t m = extend;
                for (uint32_t k = 0; m && k < 256; ++k) {
                    if (!guest_ok(m, 8)) break;
                    uint32_t list = G32(m);
                    uint32_t mnext = G32(m + 4);
                    if (list && (extra_has_type(list, 0x16) || extra_has_type(list, 0x17))) {
                        if (out_form) *out_form = type;
                        if (out_extra) *out_extra = list;
                        return 1;
                    }
                    m = mnext;
                }
            }
        }
        node = next;
    }
    return 0;
}

static uint32_t form_ref_id(uint32_t form) {
    return (form && guest_ok(form, 0x10)) ? G32(form + 0x0c) : 0;
}

static int is_console_mode(CPU *c) {
    uint32_t teb = REG(c, 272);
    if (!teb || !guest_ok(teb + 0x2c, 4)) return 0;
    uint32_t slots = G32(teb + 0x2c);
    if (!slots || !guest_ok(slots, 4)) return 0;
    uint32_t tls = G32(slots);
    if (!tls || !profile->console_tls_offset || !guest_ok(tls + profile->console_tls_offset, 1))
        return 0;
    return MEM[tls + profile->console_tls_offset] != 0;
}

static void console_print_str(CPU *c, const char *text) {
    if (!text) text = "";
    if (getenv("FNV_TRACE_SCRIPT")) fprintf(stderr, "[fose] console: %s\n", text);
    if (!is_console_mode(c)) return;
    uint32_t manager = guest_call_cdecl(c, profile->console_manager, 1, (uint32_t[]){1});
    if (!manager) return;
    uint32_t len = (uint32_t)strlen(text);
    uint32_t addr = gmalloc(len + 1);
    if (!addr) return;
    memcpy(MEM + addr, text, len + 1);
    guest_call_thiscall(c, profile->console_print, manager, 2, (uint32_t[]){addr, 0});
    gfree(addr);
}

static void console_echo(CPU *c, const char *fmt, ...) {
    if (!is_console_mode(c)) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    console_print_str(c, buf);
}

typedef struct {
    CPU *c;
    uint32_t pos;
    int remaining;
    char out[512];
    size_t len;
    int overflow;
} FormatCtx;

enum { FMT_ERR = -1, FMT_END = 0, FMT_CLOSE = 1, FMT_OVERFLOW = -2 };

static int fmt_append(FormatCtx *fc, const char *s, size_t n) {
    if (!n) return 1;
    if (fc->len + n >= sizeof fc->out) {
        fc->overflow = 1;
        return 0;
    }
    memcpy(fc->out + fc->len, s, n);
    fc->len += n;
    return 1;
}

static int fmt_next_arg(FormatCtx *fc, uint8_t kind, FoseArg *a) {
    memset(a, 0, sizeof *a);
    if (fc->remaining <= 0) return 0;
    if (!parse_arg(fc->c, &fc->pos, kind, a)) return -1;
    fc->remaining--;
    a->present = 1;
    return 1;
}

static int format_loop(FormatCtx *fc, const char **pp, const char *end, int emit, int depth) {
    const char *p = *pp;
    while (p < end && *p) {
        if (*p != '%') {
            if (emit && !fmt_append(fc, p, 1)) return FMT_OVERFLOW;
            p++;
            continue;
        }
        p++;
        if (p >= end || !*p) return FMT_ERR;
        char c = *p;
        if (c == '}') {
            if (depth <= 0) return FMT_ERR;
            *pp = p + 1;
            return FMT_CLOSE;
        }
        if (c == '{') {
            p++;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x02, &a);
            if (r < 0) return FMT_ERR;
            int flag = r > 0 && a.f != 0.0f;
            int sub = format_loop(fc, &p, end, emit && flag, depth + 1);
            if (sub == FMT_ERR || sub == FMT_OVERFLOW) return sub;
            if (sub != FMT_CLOSE) return FMT_ERR;
            continue;
        }
        if (c >= '1' && c <= '8' && p + 1 < end && (p[1] == 'x' || p[1] == 'X')) {
            int width = c - '0';
            p += 2;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x01, &a);
            if (r < 0) return FMT_ERR;
            uint32_t v = (uint32_t)(int64_t)(int32_t)a.u;
            char tmp[64];
            int n = snprintf(tmp, sizeof tmp, "%0*X", width, v);
            if (n < 0) return FMT_ERR;
            if (emit && !fmt_append(fc, tmp, (size_t)n)) return FMT_OVERFLOW;
            continue;
        }
        if (c == 'x' || c == 'X') {
            p++;
            int width = 0;
            if (p < end && *p >= '0' && *p <= '9') {
                if (*p >= '1' && *p <= '8') {
                    width = *p - '0';
                    p++;
                } else {
                    return FMT_ERR;
                }
            }
            FoseArg a;
            int r = fmt_next_arg(fc, 0x01, &a);
            if (r < 0) return FMT_ERR;
            uint32_t v = (uint32_t)(int64_t)(int32_t)a.u;
            char tmp[64];
            int n = width ? snprintf(tmp, sizeof tmp, "%0*X", width, v)
                          : snprintf(tmp, sizeof tmp, "%X", v);
            if (n < 0) return FMT_ERR;
            if (emit && !fmt_append(fc, tmp, (size_t)n)) return FMT_OVERFLOW;
            continue;
        }
        if (c == '%') {
            p++;
            if (emit && !fmt_append(fc, "%", 1)) return FMT_OVERFLOW;
            continue;
        }
        if (c == 'r' || c == 'R') {
            p++;
            if (emit && !fmt_append(fc, "\n", 1)) return FMT_OVERFLOW;
            continue;
        }
        if (c == 'e' || c == 'E') {
            p++;
            continue;
        }
        if (c == 'q' || c == 'Q') {
            p++;
            if (emit && !fmt_append(fc, "\"", 1)) return FMT_OVERFLOW;
            continue;
        }
        if (c == 'a' || c == 'A') {
            p++;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x01, &a);
            if (r < 0) return FMT_ERR;
            int ch = (int)(int32_t)a.u;
            if (emit && ch > 0x1f && ch < 0x7f) {
                char cc = (char)ch;
                if (!fmt_append(fc, &cc, 1)) return FMT_OVERFLOW;
            }
            continue;
        }
        if (c == 'i' || c == 'I') {
            p++;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x03, &a);
            if (r < 0) return FMT_ERR;
            uint32_t id = a.form ? form_ref_id(a.form) : 0;
            char tmp[16];
            int n = snprintf(tmp, sizeof tmp, "%08X", id);
            if (n < 0) return FMT_ERR;
            if (emit && !fmt_append(fc, tmp, (size_t)n)) return FMT_OVERFLOW;
            continue;
        }
        if (c == 'n' || c == 'N') {
            p++;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x03, &a);
            if (r < 0) return FMT_ERR;
            uint32_t nlen = 0;
            const char *nm = form_fullname(a.form);
            form_fullname_len(a.form, &nlen);
            if (emit && nm && nlen) {
                size_t actual = strnlen(nm, nlen);
                if (!fmt_append(fc, nm, actual)) return FMT_OVERFLOW;
            }
            continue;
        }
        char tok[24];
        int t = 0;
        tok[t++] = '%';
        int nflags = 0;
        while (p < end && *p && strchr("-+ #0", *p)) {
            if (t >= 14 || ++nflags > 5) return FMT_ERR;
            tok[t++] = *p++;
        }
        int wdigits = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            if (t >= 14 || wdigits >= 3) return FMT_ERR;
            tok[t++] = *p++;
            wdigits++;
        }
        if (p < end && *p == '.') {
            if (t >= 14) return FMT_ERR;
            tok[t++] = *p++;
            int pdigits = 0;
            while (p < end && *p >= '0' && *p <= '9') {
                if (t >= 14 || pdigits >= 3) return FMT_ERR;
                tok[t++] = *p++;
                pdigits++;
            }
        }
        if (p >= end || !*p) return FMT_ERR;
        char conv = *p++;
        int is_int = conv == 'd' || conv == 'D' || conv == 'u' || conv == 'U';
        int is_flt = conv == 'f' || conv == 'F' || conv == 'g' || conv == 'G' ||
                     conv == 'e' || conv == 'E';
        if (!is_int && !is_flt) return FMT_ERR;
        char tmp[768];
        int n;
        if (is_int) {
            if (t + 3 >= (int)sizeof tok) return FMT_ERR;
            tok[t++] = 'l';
            tok[t++] = 'l';
            tok[t++] = (conv == 'D') ? 'd' : (conv == 'U') ? 'u' : conv;
            tok[t] = 0;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x01, &a);
            if (r < 0) return FMT_ERR;
            int64_t iv = (int64_t)(int32_t)a.u;
            if (conv == 'u' || conv == 'U')
                n = snprintf(tmp, sizeof tmp, tok, (unsigned long long)(uint64_t)iv);
            else
                n = snprintf(tmp, sizeof tmp, tok, (long long)iv);
        } else {
            tok[t++] = conv;
            tok[t] = 0;
            FoseArg a;
            int r = fmt_next_arg(fc, 0x02, &a);
            if (r < 0) return FMT_ERR;
            n = snprintf(tmp, sizeof tmp, tok, (double)a.f);
        }
        if (n < 0) return FMT_ERR;
        if (emit) {
            if (n >= 512 || !fmt_append(fc, tmp, (size_t)n)) return FMT_OVERFLOW;
        }
    }
    *pp = p;
    return FMT_END;
}

static int format_fose_string(CPU *c, uint32_t data, uint32_t ip, char *out, size_t out_size,
                              uint32_t *new_ip) {
    if (!out || out_size == 0) return 0;
    uint64_t start = (uint64_t)data + ip;
    if (start + 2 > 0xfff00000ULL || !guest_ok((uint32_t)start, 2)) return 0;
    uint16_t num;
    memcpy(&num, MEM + start, 2);
    if (num < 1 || num > 64) return 0;
    uint32_t pos = (uint32_t)start + 2;
    uint16_t flen;
    if (!read_u16(pos, &flen) || flen > 4096) return 0;
    if (flen && !guest_ok(pos + 2, flen)) return 0;
    char fmt[4097];
    if (flen) memcpy(fmt, MEM + pos + 2, flen);
    fmt[flen] = 0;
    pos += 2u + flen;
    size_t use_len = strnlen(fmt, flen);
    FormatCtx fc;
    memset(&fc, 0, sizeof fc);
    fc.c = c;
    fc.pos = pos;
    fc.remaining = (int)num - 1;
    const char *p = fmt, *end = fmt + use_len;
    int r = format_loop(&fc, &p, end, 1, 0);
    if (r == FMT_OVERFLOW) return -1;
    if (r != FMT_END) return 0;
    fc.out[fc.len] = 0;
    if (fc.len + 1 > out_size) return 0;
    memcpy(out, fc.out, fc.len + 1);
    uint32_t off = fc.pos - data;
    if (off >= (1u << 24)) return 0;
    if (new_ip) *new_ip = off;
    return 1;
}

static void print_common(CPU *c) {
    uint32_t data = ARG(c, 1), offp = ARG(c, 7);
    if (!data || !offp || !guest_ok(offp, 4)) {
        result_double_at(c, 6, 0);
        RET(c, 0, 0);
        return;
    }
    uint32_t ip = G32(offp);
    if (ip >= (1u << 24)) {
        result_double_at(c, 6, 0);
        RET(c, 0, 0);
        return;
    }
    char out[512];
    uint32_t new_ip = 0;
    int r = format_fose_string(c, data, ip, out, sizeof out, &new_ip);
    if (r < 0) {
        console_print_str(c, "PrintToConsole >> Max length exceeded (512 chars)");
        result_double_at(c, 6, 0);
        RET(c, 1, 0);
        return;
    }
    if (r == 0) {
        result_double_at(c, 6, 0);
        RET(c, 1, 0);
        return;
    }
    P32(offp, new_ip);
    console_print_str(c, out);
    result_double_at(c, 6, 1);
    RET(c, 1, 0);
}

static const uint8_t T_F[] = {0x02};
static const uint8_t T_FFF[] = {0x02, 0x02, 0x02};
static const uint8_t T_I[] = {0x01};
static const uint8_t T_III[] = {0x01, 0x01, 0x01};
static const uint8_t T_S[] = {0x00};
static const uint8_t T_SF[] = {0x00, 0x02};
static const uint8_t T_L[] = {0x25};
static const uint8_t T_LI[] = {0x25, 0x01};
static const uint8_t T_LO[] = {0x25, 0x15};
static const uint8_t T_O[] = {0x15};
static const uint8_t T_LOI[] = {0x25, 0x15, 0x01};
static const uint8_t T_V[] = {0x03};
static const uint8_t T_FV[] = {0x02, 0x03};
static const uint8_t T_FI[] = {0x02, 0x01};

static uint32_t target_form(CPU *c, const FoseArg *a, int n, int idx) {
    uint32_t form = (idx < n && a[idx].present) ? a[idx].form : ARG(c, 2);
    return try_refr_parent(form);
}

static double form_weight(uint32_t form) {
    if (!form || !guest_ok(form, 5)) return 0;
    uint32_t off = weight_offset(MEM[form + 4]);
    if (!off || !guest_ok(form + off + 4, 4)) return 0;
    float w = 0;
    memcpy(&w, MEM + form + off + 4, 4);
    return (double)w;
}

static uint32_t base_health_of(uint32_t form) {
    if (!form || !guest_ok(form, 5)) return 0;
    uint32_t off = health_offset(MEM[form + 4]);
    if (!off || !guest_ok(form + off + 4, 4)) return 0;
    return G32(form + off + 4);
}

static void cmd_get_weight(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_V, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form = try_refr_parent((n > 0 && a[0].present) ? a[0].form : ARG(c, 2));
    double w = form_weight(form);
    console_echo(c, "GetWeight >> %.2f", w);
    result(c, 6, w);
}

static void eval_get_weight(CPU *c) {
    uint32_t raw = ARG(c, 1);
    if (!raw) raw = ARG(c, 0);
    uint32_t form = (raw && guest_ok(raw, 0x20) && MEM[raw + 4] != 0) ? try_refr_parent(raw) : 0;
    result(c, 3, form_weight(form));
}

static void cmd_get_weapon_ammo(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_V, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form = try_refr_parent((n > 0 && a[0].present) ? a[0].form : ARG(c, 2));
    uint32_t id = 0;
    if (form && guest_ok(form, 0xac) && MEM[form + 4] == FT_WEAP) {
        uint32_t ammo = G32(form + 0xa8);
        if (ammo) id = form_ref_id(ammo);
    }
    console_echo(c, "GetWeaponAmmo >> %08X", id);
    result_u32(c, 6, id);
}

static void cmd_get_health(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_V, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form = try_refr_parent((n > 0 && a[0].present) ? a[0].form : ARG(c, 2));
    double h = (double)base_health_of(form);
    console_echo(c, "GetHealth >> %g", h);
    result(c, 6, h);
}

static void cmd_list_get_count(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_L, a, &n)) { RET(c, 0, 0); return; }
    double cnt = (double)list_count((n > 0 && a[0].present) ? a[0].form : 0);
    console_echo(c, "ListGetCount >> %g", cnt);
    result(c, 6, cnt);
}

static void cmd_list_get_nth_form(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_LI, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    int32_t idx = (n > 1 && a[1].present) ? (int32_t)a[1].u : 0;
    uint32_t id = form_ref_id(list_nth(list, idx));
    console_echo(c, "ListGetNthForm >> %08X", id);
    result_u32(c, 6, id);
}

static void cmd_list_add_form(CPU *c) {
    FoseArg a[3];
    int n = 0;
    if (!extract_ex(c, 3, T_LOI, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    uint32_t form = (n > 1 && a[1].present) ? a[1].form : 0;
    int32_t idx = (n > 2 && a[2].present) ? (int32_t)a[2].u : FOSE_LIST_END;
    int res = list_add(c, list, form, idx);
    console_echo(c, "Index: %d", res);
    result(c, 6, (double)res);
}

static void cmd_list_get_form_index(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_LO, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    uint32_t form = (n > 1 && a[1].present) ? a[1].form : 0;
    int res = list_index(list, form);
    console_echo(c, "Index: %d", res);
    result(c, 6, (double)res);
}

static void cmd_list_add_reference(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_LI, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    int32_t idx = (n > 1 && a[1].present) ? (int32_t)a[1].u : FOSE_LIST_END;
    int res = list_add(c, list, ARG(c, 2), idx);
    console_echo(c, "Index: %d", res);
    result(c, 6, (double)res);
}

static void cmd_set_weight(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_FV, a, &n)) { RET(c, 0, 0); return; }
    float val = a[0].present ? a[0].f : 0.0f;
    uint32_t form = target_form(c, a, n, 1);
    if (isfinite(val) && form && guest_ok(form, 5)) {
        uint32_t off = weight_offset(MEM[form + 4]);
        if (off && guest_ok(form + off + 4, 4)) memcpy(MEM + form + off + 4, &val, 4);
    }
    result(c, 6, 0);
}

static void cmd_print_to_console(CPU *c) { print_common(c); }

static uint32_t debug_bits[8];

static void cmd_debug_print(CPU *c) {
    uint32_t script = ARG(c, 4);
    uint32_t id = (script && guest_ok(script + 0x0c, 4)) ? G32(script + 0x0c) : 0;
    uint32_t mod = id >> 24;
    if (mod >= 256 || !(debug_bits[mod >> 5] & (1u << (mod & 31)))) {
        result_double_at(c, 6, 0);
        RET(c, 1, 0);
        return;
    }
    print_common(c);
}

static void cmd_get_equipped_object(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_I, a, &n)) { RET(c, 0, 0); return; }
    uint32_t slot = (n > 0 && a[0].present) ? a[0].u : 0;
    uint32_t form = 0, extra = 0;
    find_equipped(ARG(c, 2), slot, &form, &extra);
    uint32_t id = form_ref_id(form);
    console_echo(c, "GetEquippedObject >> %08X", id);
    result_u32(c, 6, id);
}

static void cmd_set_weapon_anim_mult(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_FV, a, &n)) { RET(c, 0, 0); return; }
    float val = a[0].present ? a[0].f : 0.0f;
    uint32_t form = target_form(c, a, n, 1);
    if (form && isfinite(val) && guest_ok(form, 5) && MEM[form + 4] == FT_WEAP &&
        guest_ok(form + 0xf8, 4))
        memcpy(MEM + form + 0xf8, &val, 4);
    result(c, 6, 0);
}

static void cmd_get_crosshair_ref(CPU *c) {
    uint32_t intfc = 0;
    if (profile->interface_manager && guest_ok(profile->interface_manager, 4))
        intfc = G32(profile->interface_manager);
    uint32_t ref = (intfc && guest_ok(intfc + 0xfc, 4)) ? G32(intfc + 0xfc) : 0;
    uint32_t id = (ref && guest_ok(ref + 0x0c, 4)) ? G32(ref + 0x0c) : 0;
    console_echo(c, "GetCrosshairRef >> %08x", id);
    result_u32(c, 6, id);
}

static void cmd_list_remove_nth_form(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_LI, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    int32_t idx = (n > 1 && a[1].present) ? (int32_t)a[1].u : -1;
    uint32_t removed = list_remove_nth(c, list, idx);
    uint32_t id = form_ref_id(removed);
    console_echo(c, "ListRemoveNthForm >> %08X", id);
    result_u32(c, 6, id);
}

static void cmd_list_remove_form(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_LO, a, &n)) { RET(c, 0, 0); return; }
    uint32_t list = (n > 0 && a[0].present) ? a[0].form : 0;
    uint32_t form = (n > 1 && a[1].present) ? a[1].form : 0;
    int idx = (!list || !form) ? 0 : list_remove_form(c, list, form);
    console_echo(c, "ListRemoveForm >> %d", idx);
    result(c, 6, (double)idx);
}

static void cmd_get_equipped_current_health(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_I, a, &n)) { RET(c, 0, 0); return; }
    uint32_t slot = (n > 0 && a[0].present) ? a[0].u : 0;
    uint32_t form = 0, extra = 0;
    double val = 0;
    if (find_equipped(ARG(c, 2), slot, &form, &extra)) {
        uint32_t hx = extra ? extra_get_by_type(extra, 0x25) : 0;
        if (hx && guest_ok(hx + 0x0c, 4)) {
            float h = 0;
            memcpy(&h, MEM + hx + 0x0c, 4);
            val = (double)h;
        } else {
            val = (double)base_health_of(form);
        }
    }
    console_echo(c, "GetEquippedCurrentHealth: %.2f", val);
    result(c, 6, val);
}

static void cmd_set_equipped_current_health(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_FI, a, &n)) { RET(c, 0, 0); return; }
    float val = a[0].present ? a[0].f : 0.0f;
    uint32_t slot = (n > 1 && a[1].present) ? a[1].u : 0;
    if (!isfinite(val)) { result(c, 6, 0); return; }
    if (val < 0.0f) val = 0.0f;
    uint32_t form = 0, extra = 0;
    if (!find_equipped(ARG(c, 2), slot, &form, &extra) || !form || !extra) {
        result(c, 6, 0);
        return;
    }
    uint32_t base = base_health_of(form);
    if (!base) {
        result(c, 6, 0);
        return;
    }
    uint32_t hx = extra_get_by_type(extra, 0x25);
    if ((double)val >= (double)base) {
        if (hx) {
            extra_remove(extra, hx);
            heap_free(c, hx);
        }
    } else if (hx) {
        if (guest_ok(hx + 0x0c, 4)) memcpy(MEM + hx + 0x0c, &val, 4);
    } else if (profile->form_alloc) {
        uint32_t node = heap_alloc(c, 0x10);
        if (node && guest_ok(node, 0x10)) {
            memset(MEM + node, 0, 0x10);
            P32(node, profile->extra_health_vtbl);
            MEM[node + 4] = 0x25;
            P32(node + 8, 0);
            memcpy(MEM + node + 0x0c, &val, 4);
            if (!extra_add(extra, node)) heap_free(c, node);
        }
    }
    result(c, 6, 0);
}

static void cmd_get_type(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_O, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form;
    if (n > 0 && a[0].present) form = try_refr_parent(a[0].form);
    else form = try_refr_parent(ARG(c, 2));
    uint32_t type = form_type_of(form);
    console_echo(c, "GetType >> %u", type);
    result(c, 6, (double)type);
}

static void cmd_floor(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_F, a, &n)) { RET(c, 0, 0); return; }
    double x = a[0].present ? (double)a[0].f : 0.0;
    double ans = floor(x);
    console_echo(c, "Floor >> %g", ans);
    result(c, 6, ans);
}

static void cmd_fmod(CPU *c) {
    FoseArg a[3];
    int n = 0;
    if (!extract_ex(c, 3, T_FFF, a, &n)) { RET(c, 0, 0); return; }
    double x = a[0].present ? (double)a[0].f : 0.0;
    double m = a[1].present ? (double)a[1].f : 0.0;
    double offset = (n > 2 && a[2].present) ? (double)a[2].f : 0.0;
    double answer = 0;
    if (m != 0.0 && isfinite(x) && isfinite(m) && isfinite(offset)) {
        answer = x - m * floor(x / m);
        if (offset != 0.0) {
            double bump = m * floor(offset / m);
            double bound = offset - bump;
            answer += bump;
            int bigger = m > 0.0;
            if ((bigger && answer < bound) || (!bigger && answer > bound)) answer += m;
        }
    }
    console_echo(c, "fmod >> %g", answer);
    result(c, 6, answer);
}


static double weapon_has_scope_value(uint32_t form) {
    if (!form || !guest_ok(form, 5) || MEM[form + 4] != FT_WEAP) return 0;
    uint8_t flags = 0;
    if (!read_u8(form + 0x100, &flags)) return 0;
    return (flags & 0x04) ? 1.0 : 0.0;
}

static void get_weapon_prop(CPU *c, unsigned prop) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_V, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form = target_form(c, a, n, 0);
    uint32_t type = (form && guest_ok(form, 5)) ? MEM[form + 4] : 0;
    double val = 0;
    if (prop == 0x1408) {
        uint32_t off = attack_damage_offset(type);
        uint16_t damage = 0;
        if (off && read_u16(form + off + 4, &damage)) val = (double)damage;
    } else if (prop == 0x148d) {
        val = weapon_has_scope_value(form);
    } else if (type == FT_WEAP) {
        float f = 0;
        uint32_t u = 0;
        uint8_t b = 0;
        switch (prop) {
            case 0x140a: if (read_float(form + 0x104, &f)) val = (double)f; break;
            case 0x140d: if (read_float(form + 0x110, &f)) val = (double)f; break;
            case 0x140f: if (read_float(form + 0x124, &f)) val = (double)f; break;
            case 0x1411: if (read_float(form + 0x138, &f)) val = (double)f; break;
            case 0x1412: if (read_u32(form + 0x17c, &u)) val = (double)u; break;
            case 0x1413: if (read_float(form + 0x180, &f)) val = (double)f; break;
            case 0x1419: if (read_float(form + 0x134, &f)) val = (double)f; break;
            case 0x141f: if (read_float(form + 0x14c, &f)) val = (double)f; break;
            case 0x1420: if (read_float(form + 0x150, &f)) val = (double)f; break;
            case 0x1422: if (read_u32(form + 0x15c, &u)) val = (double)u; break;
            case 0x146c: if (read_u8(form + 0x11c, &b)) val = (double)b; break;
            case 0x146e: if (read_u8(form + 0x11e, &b)) val = (double)b; break;
            default: break;
        }
    }
    console_echo(c, "%s >> %g", prop == 0x1408 ? "GetAttackDamage" :
                 prop == 0x1422 ? "GetWeaponSkill" :
                 prop == 0x148d ? "GetWeaponHasScope" :
                 prop == 0x140f ? "GetWeaponMaxRange" : "GetWeaponProp", val);
    result(c, 6, val);
}

static void cmd_get_attack_damage(CPU *c) { get_weapon_prop(c, 0x1408); }
static void cmd_get_weapon_min_spread(CPU *c) { get_weapon_prop(c, 0x140a); }
static void cmd_get_weapon_sight_fov(CPU *c) { get_weapon_prop(c, 0x140d); }
static void cmd_get_weapon_max_range(CPU *c) { get_weapon_prop(c, 0x140f); }
static void cmd_get_weapon_action_points(CPU *c) { get_weapon_prop(c, 0x1411); }
static void cmd_get_weapon_crit_damage(CPU *c) { get_weapon_prop(c, 0x1412); }
static void cmd_get_weapon_crit_chance(CPU *c) { get_weapon_prop(c, 0x1413); }
static void cmd_get_weapon_fire_rate(CPU *c) { get_weapon_prop(c, 0x1419); }
static void cmd_get_weapon_anim_shots_per_sec(CPU *c) { get_weapon_prop(c, 0x141f); }
static void cmd_get_weapon_anim_reload_time(CPU *c) { get_weapon_prop(c, 0x1420); }
static void cmd_get_weapon_skill(CPU *c) { get_weapon_prop(c, 0x1422); }
static void cmd_get_weapon_base_vats_chance(CPU *c) { get_weapon_prop(c, 0x146c); }
static void cmd_get_weapon_num_projectiles(CPU *c) { get_weapon_prop(c, 0x146e); }
static void cmd_get_weapon_has_scope(CPU *c) { get_weapon_prop(c, 0x148d); }

static void eval_get_weapon_has_scope(CPU *c) {
    uint32_t raw = ARG(c, 1);
    if (!raw) raw = ARG(c, 0);
    uint32_t form = 0;
    if (raw && guest_ok(raw, 0x104) && MEM[raw + 4] != 0) form = try_refr_parent(raw);
    result(c, 3, weapon_has_scope_value(form));
}

static void cmd_set_weapon_sight_fov(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_FV, a, &n)) { RET(c, 0, 0); return; }
    float val = a[0].present ? a[0].f : 0.0f;
    uint32_t form = target_form(c, a, n, 1);
    if (form && guest_ok(form, 0x114) && MEM[form + 4] == FT_WEAP)
        memcpy(MEM + form + 0x110, &val, 4);
    result(c, 6, 0);
}

static uint32_t ui_find_value(CPU *c, const char *path) {
    if (!path || !path[0] || !profile->tile_menu_array || !profile->trait_name_to_id) return 0;
    size_t plen = strlen(path);
    if (plen >= 512) return 0;
    char buf[512];
    memcpy(buf, path, plen + 1);
    char *sep = strpbrk(buf, "/\\");
    if (!sep) return 0;
    size_t seg_len = (size_t)(sep - buf);
    if (seg_len == 0 || seg_len >= 0x1d) return 0;
    *sep = 0;
    char menu_name[64];
    menu_name[0] = '&';
    memcpy(menu_name + 1, buf, seg_len);
    menu_name[seg_len + 1] = ';';
    menu_name[seg_len + 2] = 0;
    uint32_t tmp_guest = gmalloc((uint32_t)(seg_len + 3));
    if (!tmp_guest) return 0;
    memcpy(MEM + tmp_guest, menu_name, seg_len + 3);
    uint32_t menu_id = guest_call_cdecl(c, profile->trait_name_to_id, 1, (uint32_t[]){tmp_guest});
    gfree(tmp_guest);
    if (menu_id < 0x3e9 || menu_id > 0x424) return 0;
    uint32_t arr = profile->tile_menu_array;
    if (!guest_ok(arr, 0x0c)) return 0;
    uint32_t data = G32(arr + 4);
    uint16_t length = 0;
    if (!read_u16(arr + 0x0a, &length)) return 0;
    uint32_t idx = menu_id - 0x3e9;
    if (idx >= 0x3c || idx >= length || !guest_ok(data + idx * 4, 4)) return 0;
    uint32_t tile_menu = G32(data + idx * 4);
    if (!guest_ok(tile_menu, 0x40)) return 0;
    uint32_t menu = G32(tile_menu + 0x3c);
    if (!guest_ok(menu, 0x08)) return 0;
    uint32_t root = G32(menu + 0x04);
    if (!guest_ok(root, 0x38)) return 0;
    char *rest = sep + 1;
    uint32_t cur_tile = root;
    while (1) {
        while (*rest == '/' || *rest == '\\') rest++;
        if (!*rest) break;
        char *tok = rest;
        while (*rest && *rest != '/' && *rest != '\\') rest++;
        if (*rest) { *rest = 0; rest++; }
        char *q = rest;
        while (*q == '/' || *q == '\\') q++;
        int has_more = (*q != 0);
        int found_child = 0;
        uint32_t node = cur_tile + 0x04;
        for (uint32_t steps = 0; steps < 10000; ++steps) {
            if (!guest_ok(node, 8)) break;
            uint32_t item = G32(node);
            uint32_t next = G32(node + 4);
            if (item && guest_ok(item, 0x0c)) {
                uint32_t child = G32(item + 0x08);
                if (child && guest_ok(child, 0x38)) {
                    uint32_t name_ptr = G32(child + 0x20);
                    uint16_t name_len = 0;
                    read_u16(child + 0x24, &name_len);
                    uint32_t limit = name_len ? name_len : 255;
                    if (limit > 255) limit = 255;
                    if (name_ptr && guest_ok(name_ptr, limit)) {
                        size_t clen = strnlen((const char *)(MEM + name_ptr), limit);
                        size_t tlen = strlen(tok);
                        if (clen == tlen &&
                            strncasecmp((const char *)(MEM + name_ptr), tok, tlen) == 0) {
                            cur_tile = child;
                            found_child = 1;
                            break;
                        }
                    }
                }
            }
            if (!next) break;
            node = next;
        }
        if (found_child) continue;
        if (has_more) return 0;
        uint32_t tok_guest = gmalloc((uint32_t)strlen(tok) + 1);
        if (!tok_guest) return 0;
        strcpy((char *)(MEM + tok_guest), tok);
        uint32_t trait_id = guest_call_cdecl(c, profile->trait_name_to_id, 1, &tok_guest);
        gfree(tok_guest);
        if (!guest_ok(cur_tile + 0x10, 0x0c)) return 0;
        uint32_t vdata = G32(cur_tile + 0x14);
        uint32_t vsize = G32(cur_tile + 0x18);
        if (vsize > 10000) vsize = 10000;
        for (uint32_t i = 0; i < vsize; ++i) {
            if (!guest_ok(vdata + i * 4, 4)) break;
            uint32_t val = G32(vdata + i * 4);
            if (val && guest_ok(val, 0x14) && G32(val) == trait_id) return val;
        }
        return 0;
    }
    return 0;
}

static void cmd_get_ui_float(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_S, a, &n)) { RET(c, 0, 0); return; }
    const char *path = (n >= 1 && a[0].present && a[0].s) ? a[0].s : "";
    uint32_t val = ui_find_value(c, path);
    double out_val = -999.0;
    if (val) {
        float f = 0;
        if (read_float(val + 0x08, &f)) out_val = (double)f;
        console_echo(c, "GetUIFloat >> %.4f", out_val);
    } else {
        console_echo(c, "Trait not found");
    }
    if (a[0].s) free(a[0].s);
    result(c, 6, out_val);
}

static void cmd_set_ui_float(CPU *c) {
    FoseArg a[2];
    int n = 0;
    if (!extract_ex(c, 2, T_SF, a, &n)) { RET(c, 0, 0); return; }
    const char *path = (n >= 1 && a[0].present && a[0].s) ? a[0].s : "";
    if (n == 2) {
        uint32_t val = ui_find_value(c, path);
        if (!val) {
            console_echo(c, "Trait not found");
        } else if (profile->tile_set_float && guest_ok(val, 0x14)) {
            uint32_t parent = G32(val + 0x04);
            uint32_t id = G32(val);
            float nv = a[1].present ? a[1].f : 0.0f;
            uint32_t fb = 0;
            memcpy(&fb, &nv, 4);
            if (guest_ok(parent, 0x38)) {
                uint32_t args[3] = {id, fb, 1};
                guest_call_thiscall(c, profile->tile_set_float, parent, 3, args);
            }
        }
    }
    if (a[0].s) free(a[0].s);
    result(c, 6, 0);
}

static void cmd_get_parent_cell(CPU *c) {
    uint32_t refr = ARG(c, 2);
    uint32_t id = 0;
    if (guest_ok(refr, 0x40)) {
        uint32_t cell = G32(refr + 0x3c);
        id = form_ref_id(cell);
    }
    console_echo(c, "GetParentCell >> %08X", id);
    result_u32(c, 6, id);
}

static void cmd_get_open_key(CPU *c) {
    uint32_t refr = ARG(c, 2);
    uint32_t key = 0;
    if (guest_ok(refr, 0x54)) {
        uint32_t xlock = extra_get_by_type(refr + 0x40, 0x2a);
        if (guest_ok(xlock, 0x10)) {
            uint32_t data = G32(xlock + 0x0c);
            if (guest_ok(data, 0x08)) key = G32(data + 0x04);
        }
    }
    result_u32(c, 6, form_ref_id(key));
}

static void cmd_get_parent_cell_owner(CPU *c) {
    uint32_t refr = ARG(c, 2);
    uint32_t owner = 0;
    uint32_t cell = guest_ok(refr, 0x40) ? G32(refr + 0x3c) : 0;
    if (guest_ok(cell, 0x3c)) {
        uint32_t xown = extra_get_by_type(cell + 0x28, 0x21);
        if (guest_ok(xown, 0x10)) owner = G32(xown + 0x0c);
    }
    result_u32(c, 6, form_ref_id(owner));
}

static void cmd_get_owner(CPU *c) {
    uint32_t refr = ARG(c, 2);
    uint32_t owner = 0;
    if (guest_ok(refr, 0x54)) {
        uint32_t xown = extra_get_by_type(refr + 0x40, 0x21);
        if (guest_ok(xown, 0x10)) owner = G32(xown + 0x0c);
    }
    result_u32(c, 6, form_ref_id(owner));
}

static void cmd_is_quest_item(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_V, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form = target_form(c, a, n, 0);
    uint32_t flags = 0;
    if (form && !read_u32(form + 0x08, &flags)) flags = 0;
    double q = (flags & 0x400u) ? 1.0 : 0.0;
    console_echo(c, "IsQuestItem >> %g", q);
    result(c, 6, q);
}

typedef struct {
    uint32_t script_id, cur_cell, orig_cell, world, prev_node;
    int32_t cur_x, cur_y, base_x, base_y;
    uint32_t form_type;
    uint8_t cell_depth, include_taken, started;
} RefScan;

static RefScan *ref_scans;
static size_t ref_scan_count, ref_scan_capacity;

static void reset_ref_scans(void) {
    free(ref_scans);
    ref_scans = NULL;
    ref_scan_count = 0;
    ref_scan_capacity = 0;
}

static size_t ref_scan_find(uint32_t script_id) {
    for (size_t i = 0; i < ref_scan_count; ++i)
        if (ref_scans[i].script_id == script_id) return i;
    return (size_t)-1;
}

static void ref_scan_remove(size_t idx) {
    if (idx >= ref_scan_count) return;
    if (idx + 1 < ref_scan_count)
        memmove(&ref_scans[idx], &ref_scans[idx + 1],
                (ref_scan_count - idx - 1) * sizeof *ref_scans);
    ref_scan_count--;
}

static uint32_t world_cell_at(uint32_t world, int32_t x, int32_t y) {
    if (!world || !guest_ok(world, 0x34)) return 0;
    uint32_t map = G32(world + 0x30);
    if (!guest_ok(map, 0x10)) return 0;
    uint32_t nb = G32(map + 0x04);
    uint32_t buckets = G32(map + 0x08);
    if (!nb || nb > 65536 || !guest_ok(buckets, nb * 4)) return 0;
    uint32_t key = ((uint32_t)(uint16_t)(int16_t)x << 16) | (uint16_t)(int16_t)y;
    uint32_t bucket = key % nb;
    uint32_t entry = G32(buckets + bucket * 4);
    for (uint32_t steps = 0; entry && steps < 4096; ++steps) {
        if (!guest_ok(entry, 0x0c)) return 0;
        if (G32(entry + 0x04) == key) return G32(entry + 0x08);
        entry = G32(entry);
    }
    return 0;
}

static int scan_ref_matches(const RefScan *s, uint32_t refr, uint32_t base) {
    uint32_t flags = G32(refr + 0x08);
    int taken = (flags & 0x22u) == 0x22u;
    uint32_t base_type = MEM[base + 4];
    if (s->form_type == 0) return s->include_taken || !taken;
    if (s->form_type == 200) {
        if (base_type == FT_CREA) return 1;
        if (base_type == FT_NPC) return G32(base + 0x0c) != 7;
        return 0;
    }
    if (s->form_type == 201) {
        if (!s->include_taken && taken) return 0;
        switch (base_type) {
            case FT_ARMO: case FT_BOOK: case FT_CLOT: case FT_INGR: case FT_MISC:
            case FT_WEAP: case FT_AMMO: case FT_KEY: case FT_ALCH: case FT_ARMA:
                return 1;
            case FT_LIGH: {
                if (!guest_ok(base, 0x66)) return 0;
                uint16_t carry = 0;
                if (!read_u16(base + 0x64, &carry)) return 0;
                return carry != 0;
            }
            default: return 0;
        }
    }
    if (!s->include_taken && taken) return 0;
    if (base_type != s->form_type) return 0;
    return G32(base + 0x0c) != 7;
}

static int scan_advance_cell_coords(RefScan *s) {
    int32_t max_x = s->base_x + (int32_t)s->cell_depth;
    int32_t max_y = s->base_y + (int32_t)s->cell_depth;
    if (s->cur_x < max_x) {
        s->cur_x++;
    } else {
        if (s->cur_y >= max_y) return 0;
        s->cur_y++;
        s->cur_x = s->base_x - (int32_t)s->cell_depth;
    }
    return 1;
}

static uint32_t scan_advance(RefScan *s) {
    for (;;) {
        if (!s->cur_cell) {
            if (!s->world || s->cell_depth == 0) return 0;
            if (s->started) {
                if (!scan_advance_cell_coords(s)) return 0;
            } else {
                s->started = 1;
            }
            uint32_t cell = world_cell_at(s->world, s->cur_x, s->cur_y);
            if (!cell) continue;
            s->cur_cell = cell;
            s->prev_node = 0;
        }
        uint32_t cell = s->cur_cell;
        if (!guest_ok(cell, 0xb4) || MEM[cell + 4] != FT_CELL) {
            s->cur_cell = 0;
            s->prev_node = 0;
            continue;
        }
        uint32_t node;
        if (s->prev_node)
            node = guest_ok(s->prev_node, 8) ? G32(s->prev_node + 4) : 0;
        else
            node = cell + 0xac;
        for (uint32_t steps = 0; node && steps < 100000; ++steps) {
            if (!guest_ok(node, 8)) break;
            uint32_t refr = G32(node);
            uint32_t next = G32(node + 4);
            if (refr && guest_ok(refr, 0x54) && is_refr_type(MEM[refr + 4])) {
                uint32_t base = G32(refr + 0x1c);
                if (base && guest_ok(base, 0x18) && scan_ref_matches(s, refr, base)) {
                    s->prev_node = node;
                    return refr;
                }
            }
            node = next;
        }
        s->prev_node = 0;
        s->cur_cell = 0;
    }
}

static uint32_t scan_script_id(CPU *c) {
    uint32_t script = ARG(c, 4);
    uint32_t id = 0;
    if (script && guest_ok(script + 0x0c, 4)) id = G32(script + 0x0c);
    return id;
}

static int scan_player_cell(uint32_t *out_player, uint32_t *out_cell) {
    if (!profile->player_global || !guest_ok(profile->player_global, 4)) return 0;
    uint32_t player = G32(profile->player_global);
    if (!guest_ok(player, 0x40)) return 0;
    uint32_t cell = G32(player + 0x3c);
    if (!guest_ok(cell, 0xe0)) return 0;
    if (out_player) *out_player = player;
    if (out_cell) *out_cell = cell;
    return 1;
}

static void cmd_get_first_ref(CPU *c) {
    FoseArg a[3];
    int n = 0;
    if (!extract_ex(c, 3, T_III, a, &n)) { RET(c, 0, 0); return; }
    uint32_t form_type = 0, depth = 0xffffffffu, include_taken = 0;
    if (n >= 1 && a[0].present) form_type = a[0].u;
    if (n >= 2 && a[1].present) depth = a[1].u;
    if (n >= 3 && a[2].present) include_taken = a[2].u ? 1 : 0;
    if (depth == 0xffffffffu) depth = 0;
    if (depth > 16) depth = 16;
    uint32_t pc_cell = 0;
    if (!scan_player_cell(NULL, &pc_cell)) { result_u32(c, 6, 0); return; }
    uint32_t script_id = scan_script_id(c);
    size_t idx = ref_scan_find(script_id);
    if (idx == (size_t)-1) {
        if (ref_scan_count == ref_scan_capacity) {
            size_t cap = ref_scan_capacity ? ref_scan_capacity * 2 : 16;
            RefScan *next = realloc(ref_scans, cap * sizeof *next);
            if (!next) { result_u32(c, 6, 0); return; }
            ref_scans = next;
            ref_scan_capacity = cap;
        }
        idx = ref_scan_count++;
    }
    RefScan *s = &ref_scans[idx];
    memset(s, 0, sizeof *s);
    s->script_id = script_id;
    s->orig_cell = pc_cell;
    s->form_type = form_type;
    s->include_taken = (uint8_t)include_taken;
    s->cell_depth = (uint8_t)depth;
    s->prev_node = 0;
    uint32_t world = G32(pc_cell + 0xc0);
    int exterior = 0;
    if (world && depth > 0 && guest_ok(world, 0x34)) {
        uint32_t coords = G32(pc_cell + 0x44);
        if (guest_ok(coords, 8)) {
            int32_t bx = (int32_t)G32(coords);
            int32_t by = (int32_t)G32(coords + 4);
            s->world = world;
            s->base_x = bx;
            s->base_y = by;
            s->cur_x = bx - (int32_t)depth;
            s->cur_y = by - (int32_t)depth;
            s->cur_cell = 0;
            s->started = 0;
            exterior = 1;
        }
    }
    if (!exterior) {
        s->world = 0;
        s->cell_depth = 0;
        s->cur_cell = pc_cell;
        s->started = 1;
    }
    uint32_t refr = scan_advance(s);
    uint32_t id = refr ? form_ref_id(refr) : 0;
    if (!refr) ref_scan_remove(idx);
    console_echo(c, "GetFirstRef >> %08x", id);
    result_u32(c, 6, id);
}

static void cmd_get_next_ref(CPU *c) {
    uint32_t pc_cell = 0;
    if (!scan_player_cell(NULL, &pc_cell)) { result_u32(c, 6, 0); return; }
    (void)pc_cell;
    uint32_t script_id = scan_script_id(c);
    size_t idx = ref_scan_find(script_id);
    if (idx == (size_t)-1) { result_u32(c, 6, 0); return; }
    uint32_t refr = scan_advance(&ref_scans[idx]);
    uint32_t id = refr ? form_ref_id(refr) : 0;
    if (!refr) ref_scan_remove(idx);
    console_echo(c, "GetNextRef >> %08x", id);
    result_u32(c, 6, id);
}

typedef struct {
    uint32_t form;
    int32_t count;
    uint8_t used;
} InvEntry;

static int inv_collect_entries(uint32_t refr, InvEntry **out, size_t *out_count) {
    *out = NULL;
    *out_count = 0;
    if (!guest_ok(refr, 0x54)) return 0;
    uint32_t cc = extra_get_by_type(refr + 0x40, 0x15);
    if (!cc || !guest_ok(cc + 0x0c, 4)) return 1;
    uint32_t data = G32(cc + 0x0c);
    if (!guest_ok(data, 4)) return 1;
    uint32_t node = G32(data);
    InvEntry *arr = NULL;
    size_t len = 0, cap = 0;
    for (uint32_t steps = 0; node && steps < 65536; ++steps) {
        if (!guest_ok(node, 8)) break;
        uint32_t entry = G32(node);
        uint32_t next = G32(node + 4);
        if (entry && guest_ok(entry, 0x0c)) {
            uint32_t form = G32(entry + 0x08);
            int32_t count = (int32_t)G32(entry + 0x04);
            if (len == cap) {
                size_t ncap = cap ? cap * 2 : 16;
                if (ncap > 65536) ncap = 65536;
                if (ncap <= len) break;
                InvEntry *grown = realloc(arr, ncap * sizeof *grown);
                if (!grown) { free(arr); return 0; }
                arr = grown;
                cap = ncap;
            }
            arr[len].form = form;
            arr[len].count = count;
            arr[len].used = 0;
            len++;
        }
        node = next;
    }
    *out = arr;
    *out_count = len;
    return 1;
}

static int inv_query(uint32_t refr, int want_idx, uint32_t *out_count, uint32_t *out_form) {
    if (out_count) *out_count = 0;
    if (out_form) *out_form = 0;
    InvEntry *entries = NULL;
    size_t ec = 0;
    if (!inv_collect_entries(refr, &entries, &ec)) return 0;
    uint32_t cur = 0;
    uint32_t base = guest_ok(refr, 0x54) ? G32(refr + 0x1c) : 0;
    if (base && guest_ok(base, 0x70)) {
        uint32_t off = container_offset(MEM[base + 4]);
        if (off) {
            uint32_t node = base + off + 4;
            for (uint32_t steps = 0; node && steps < 65536; ++steps) {
                if (!guest_ok(node, 8)) break;
                uint32_t fc = G32(node);
                uint32_t next = G32(node + 4);
                if (fc && guest_ok(fc, 8)) {
                    int32_t total = (int32_t)G32(fc);
                    uint32_t form = G32(fc + 0x04);
                    if (form && guest_ok(form, 5) && MEM[form + 4] != FT_LEVI) {
                        for (size_t i = 0; i < ec; ++i) {
                            if (!entries[i].used && entries[i].form == form) {
                                entries[i].used = 1;
                                total += entries[i].count;
                                break;
                            }
                        }
                        if (total > 0) {
                            if (want_idx >= 0 && cur == (uint32_t)want_idx) {
                                if (out_form) *out_form = form;
                                free(entries);
                                return 1;
                            }
                            cur++;
                        }
                    }
                }
                node = next;
            }
        }
    }
    for (size_t i = 0; i < ec; ++i) {
        if (!entries[i].used && entries[i].count > 0) {
            uint32_t form = entries[i].form;
            if (!form || !guest_ok(form, 5) || MEM[form + 4] == FT_LEVI) continue;
            if (want_idx >= 0 && cur == (uint32_t)want_idx) {
                if (out_form) *out_form = form;
                free(entries);
                return 1;
            }
            cur++;
        }
    }
    free(entries);
    if (out_count) *out_count = cur;
    return want_idx < 0 ? 1 : 0;
}

static void cmd_get_num_items(CPU *c) {
    uint32_t count = 0, form = 0;
    inv_query(ARG(c, 2), -1, &count, &form);
    console_echo(c, "item count: %u", count);
    result(c, 6, (double)count);
}

static void cmd_get_inventory_object(CPU *c) {
    FoseArg a[1];
    int n = 0;
    if (!extract_ex(c, 1, T_I, a, &n)) { RET(c, 0, 0); return; }
    int32_t idx = (n >= 1 && a[0].present) ? (int32_t)a[0].u : 0;
    uint32_t form = 0;
    if (idx >= 0) {
        uint32_t count = 0;
        inv_query(ARG(c, 2), idx, &count, &form);
    }
    uint32_t id = form_ref_id(form);
    console_echo(c, "%d: %08X (%s)", idx, id, form ? form_fullname(form) : "");
    result_u32(c, 6, id);
}

static int register_commands(FMEFoseTable *table, uint32_t base) {
    static const struct {
        uint32_t op;
        const char *name, *sig;
        ShimFn execute, eval;
        uint16_t needs_ref;
    } commands[] = {
#define INPUT_ENTRY(op, name, sig, eval) {op, #name, sig, cmd_##name, eval, 0},
        INPUT_COMMANDS(INPUT_ENTRY)
#undef INPUT_ENTRY
        {0x1453, "GetNumericGameSetting", "s", get_gmst, NULL, 0},
        {0x1454, "SetNumericGameSetting", "sf", set_gmst, NULL, 0},
        {0x147e, "GetNumericIniSetting", "s", get_ini, NULL, 0},
        {0x147f, "SetNumericIniSetting", "sf", set_ini, NULL, 0},
        {0x1455, "Label", "I", mark_label, NULL, 0},
        {0x1456, "Goto", "I", go_to, NULL, 0},
        {0x14a8, "GetGameLoaded", "", get_game_loaded, NULL, 0},
        {0x1404, "GetWeight", "V", cmd_get_weight, eval_get_weight, 0},
        {0x1406, "GetWeaponAmmo", "V", cmd_get_weapon_ammo, NULL, 0},
        {0x1417, "GetHealth", "V", cmd_get_health, NULL, 0},
        {0x1426, "ListGetCount", "l", cmd_list_get_count, NULL, 0},
        {0x1427, "ListGetNthForm", "li", cmd_list_get_nth_form, NULL, 0},
        {0x1428, "ListAddForm", "loI", cmd_list_add_form, NULL, 0},
        {0x1429, "ListGetFormIndex", "lo", cmd_list_get_form_index, NULL, 0},
        {0x142a, "ListAddReference", "lI", cmd_list_add_reference, NULL, 1},
        {0x1436, "SetWeight", "fV", cmd_set_weight, NULL, 0},
        {0x1437, "PrintToConsole", "%", cmd_print_to_console, NULL, 0},
        {0x1438, "DebugPrint", "%", cmd_debug_print, NULL, 0},
        {0x1459, "GetEquippedObject", "i", cmd_get_equipped_object, NULL, 1},
        {0x1473, "SetWeaponAnimMult", "fV", cmd_set_weapon_anim_mult, NULL, 0},
        {0x1484, "GetCrosshairRef", "", cmd_get_crosshair_ref, NULL, 0},
        {0x148f, "ListRemoveNthForm", "lI", cmd_list_remove_nth_form, NULL, 0},
        {0x1490, "ListRemoveForm", "lo", cmd_list_remove_form, NULL, 0},
        {0x1491, "GetEquippedCurrentHealth", "i", cmd_get_equipped_current_health, NULL, 1},
        {0x1492, "SetEquippedCurrentHealth", "fi", cmd_set_equipped_current_health, NULL, 1},
        {0x1493, "GetType", "O", cmd_get_type, NULL, 0},
        {0x1498, "Floor", "f", cmd_floor, NULL, 0},
        {0x14a0, "fmod", "ffF", cmd_fmod, NULL, 0},
        {0x1408, "GetAttackDamage", "V", cmd_get_attack_damage, NULL, 0},
        {0x140a, "GetWeaponMinSpread", "V", cmd_get_weapon_min_spread, NULL, 0},
        {0x140d, "GetWeaponSightFOV", "V", cmd_get_weapon_sight_fov, NULL, 0},
        {0x140f, "GetWeaponMaxRange", "V", cmd_get_weapon_max_range, NULL, 0},
        {0x1411, "GetWeaponActionPoints", "V", cmd_get_weapon_action_points, NULL, 0},
        {0x1412, "GetWeaponCritDamage", "V", cmd_get_weapon_crit_damage, NULL, 0},
        {0x1413, "GetWeaponCritChance", "V", cmd_get_weapon_crit_chance, NULL, 0},
        {0x1419, "GetWeaponFireRate", "V", cmd_get_weapon_fire_rate, NULL, 0},
        {0x141f, "GetWeaponAnimShotsPerSec", "V", cmd_get_weapon_anim_shots_per_sec, NULL, 0},
        {0x1420, "GetWeaponAnimReloadTime", "V", cmd_get_weapon_anim_reload_time, NULL, 0},
        {0x1422, "GetWeaponSkill", "V", cmd_get_weapon_skill, NULL, 0},
        {0x146c, "GetWeaponBaseVATSChance", "V", cmd_get_weapon_base_vats_chance, NULL, 0},
        {0x146e, "GetWeaponNumProjectiles", "V", cmd_get_weapon_num_projectiles, NULL, 0},
        {0x148d, "GetWeaponHasScope", "V", cmd_get_weapon_has_scope, eval_get_weapon_has_scope, 0},
        {0x142e, "SetWeaponSightFOV", "fV", cmd_set_weapon_sight_fov, NULL, 0},
        {0x14b4, "GetUIFloat", "s", cmd_get_ui_float, NULL, 0},
        {0x14b5, "SetUIFloat", "sf", cmd_set_ui_float, NULL, 0},
        {0x1495, "GetParentCell", "", cmd_get_parent_cell, NULL, 1},
        {0x14a6, "GetOpenKey", "", cmd_get_open_key, NULL, 1},
        {0x14c9, "GetParentCellOwner", "", cmd_get_parent_cell_owner, NULL, 1},
        {0x14ca, "GetOwner", "", cmd_get_owner, NULL, 1},
        {0x14c6, "IsQuestItem", "V", cmd_is_quest_item, NULL, 0},
        {0x14af, "GetFirstRef", "III", cmd_get_first_ref, NULL, 0},
        {0x14b0, "GetNextRef", "", cmd_get_next_ref, NULL, 0},
        {0x14c1, "GetNumItems", "", cmd_get_num_items, NULL, 1},
        {0x14c2, "GetInventoryObject", "i", cmd_get_inventory_object, NULL, 1},
    };
    for (size_t i = 0; i < sizeof commands / sizeof *commands; ++i) {
        const char *name = commands[i].name;
        uint32_t execute = script_thunk_alloc(name, commands[i].execute);
        uint32_t eval = commands[i].eval ? script_thunk_alloc(name, commands[i].eval) : 0;
        if (!fme_fose_add_ex(table, base, commands[i].op, name, commands[i].sig,
                             commands[i].needs_ref, execute, eval))
            return 0;
    }
    static const struct { uint32_t op, id; const char *name; } imports[] = {
        {0x1444, 0x124, "con_SetGameSetting"},
        {0x1447, 0x138, "con_SetCameraFOV"},
    };
    const FMEFoseCommand *console = (const FMEFoseCommand *)(MEM + profile->console_table);
    for (size_t i = 0; i < sizeof imports / sizeof *imports; ++i) {
        uint32_t index = imports[i].id - 0x100;
        if (index >= profile->console_count || console[index].opcode != imports[i].id ||
            !console[index].name || strcasecmp(GSTR(console[index].name), imports[i].name + 4) ||
            !fme_fose_import(table, base, imports[i].op, imports[i].name, &console[index])) return 0;
    }
    return 1;
}

void script_ext_init(void) {
    host_script_cmd_base = profile->commands;
    host_script_cmd_count = profile->count;
    host_script_cmd_max_opcode = FOSE_FIRST + profile->count;
    const char *mode = getenv("FO3_SCRIPT_EXT");
    if (!mode || strcmp(mode, "1")) return;

    uint32_t base = gmalloc(sizeof(FMEFoseTable));
    FMEFoseTable *table = (FMEFoseTable *)(MEM + base);
    const FMEFoseCommand *original = (const FMEFoseCommand *)(MEM + profile->commands);
    if (!base || !fme_fose_build(profile, original, table, base,
                                 script_thunk_alloc("FOSE reserved", unused_command),
                                 script_thunk_alloc("GetFOSEVersion", version_execute),
                                 script_thunk_alloc("GetFOSEVersion.eval", version_eval)) ||
        !register_commands(table, base)) {
        if (base) gfree(base);
        fprintf(stderr, "[fose] command table unavailable, keeping vanilla commands\n");
        return;
    }
    fose_on_load();
    version_message = base + offsetof(FMEFoseTable, message);
    host_script_cmd_base = base;
    host_script_cmd_count = FOSE_LIMIT - FOSE_FIRST;
    host_script_cmd_max_opcode = FOSE_LIMIT;
    fprintf(stderr, "[fose] experimental mode enabled (FWE 6.03a command set)\n");
}
#endif
