// upstream/fme/fme_nvse_ui.c: the UI path traversal NVSE paths and MCM 1.5 depend on.
//
// Builds synthetic guest Tile nodes in the 4 GiB window and runs the real fme_nvse_ui.c against them,
// through the extension's own FMEInterface (this file supplies fme_api()). The three behaviours pinned
// here are the ones MCM 1.5 + Project Nevada + Just Assorted Mods need to draw their menus:
//
//   * child ORDER: FNV's Tile::AddChild prepends to children.first (+0x04), so XML declaration order is
//     children.last (+0x08) walked back through node->prev (+0x04). Upstream's walk started at +0x04.
//   * the ":N" suffixes: NVSE's wildcard "*:N" is 1-based ("*:1" and "*:0" are both the first child)
//     while a named "Name:N" is 0-based ("MCM:0" is the first MCM). Upstream treated both as 0-based.
//   * the virtual "childcount" trait: Tile::childCount is at +0x0c and is not in the tile's value list,
//     so GetUIFloat and fme_ui_get_float have to answer it when Tile::GetValue finds nothing.
//
// The Tile layout used is the fnv_decomp's: name (BSFixedString) at +0x20, children {first, last, count}
// at +0x04, and Tile::Value {id, tile, float, text, ...}.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "FNVGuestMemory.h"
#include "rt32.h"
#include "fme.h"

uint8_t *MEM;

static int failed;
static void check(const char *what, int good) {
    printf("%s: %s\n", good ? "PASS" : "FAIL", what);
    failed += !good;
}

// ---- the parts of the runtime fme_nvse_ui.c references but this test never reaches ------------------
// Only guest functions reachable through FMEInterface::call / call_this are used: Tile::TextToTrait,
// Tile::GetValue, Tile::GetOrCreateValue and Tile::Value::SetFloat. Everything else is a trap.
void rt_log(const char *fmt, ...) {
    (void)fmt;
}
void rt_trap(CPU *c, int code, uint32_t addr);
void rt_import_call(CPU *c, uint32_t a) { rt_trap(c, 1, a); }
void rt_script_call(CPU *c, uint32_t a) { rt_trap(c, 1, a); }
void rt_fallback(CPU *c, uint32_t a) { rt_trap(c, 1, a); }
void rt_call(CPU *c, uint32_t a) { rt_trap(c, 1, a); }
void rt_trap(CPU *c, int code, uint32_t addr) {
    (void)c;
    fprintf(stderr, "unexpected trap %d at %#x\n", code, addr);
    abort();
}
uint64_t rt_rdtsc(void) { return 0; }
void rt_cpuid(CPU *c) { (void)c; }
void rt_lock(void) {}
void rt_unlock(void) {}
void rt_calltrace_dump(void) {}
int rt_has_fn(uint32_t a) { (void)a; return 0; }
CPU *rt_cpu(void) {
    static CPU cpu;
    return &cpu;
}
RtThread *rt_thread(void) {
    static RtThread t;
    return &t;
}

static uint32_t gheap = 0x00100000u;
uint32_t gmalloc(uint32_t n) {
    uint32_t p = gheap;
    gheap += (n + 15u) & ~15u;
    assert(gheap < 0x01000000u);
    memset(MEM + p, 0, n);
    return p;
}
void gfree(uint32_t p) { (void)p; }
uint32_t gcalloc(size_t count, size_t size) {
    uint32_t n = (uint32_t)(count * size);
    return gmalloc(n);
}
uint32_t grealloc(uint32_t p, uint32_t n) { (void)p; return gmalloc(n); }
uint32_t gstrdup(const char *s) {
    size_t l = strlen(s) + 1;
    uint32_t p = gmalloc((uint32_t)l);
    memcpy(MEM + p, s, l);
    return p;
}

// ---- Tile nodes ------------------------------------------------------------------------------------
// Tile +0x0c is childCount, +0x04 children.first, +0x08 children.last, +0x20 the tile's name.
enum { TILE_SIZE = 0x40 };
static uint32_t arena = 0x20000000u;   // tiles
static uint32_t node_arena = 0x24000000u;   // DList nodes {next +0x00, prev +0x04, tile +0x08}

static uint32_t tile_new(const char *name) {
    uint32_t t = arena;
    arena += TILE_SIZE;
    assert(arena < 0x24100000u);
    memset(MEM + t, 0, TILE_SIZE);
    if (name && name[0]) {   // a BSFixedString that is a plain char* here: the code only reads through it
        size_t l = strlen(name) + 1;
        uint32_t s = gheap;
        gheap += (uint32_t)((l + 15u) & ~15u);
        memcpy(MEM + s, name, l);
        wr32(t + 0x20, s);
    }
    return t;
}

// FNV 0x00a0c9f0 (DList<Tile>::Add): PREPEND at first (+0x04), keep the oldest at last (+0x08).
static void tile_add_child(uint32_t parent, uint32_t child) {
    uint32_t node = node_arena;
    node_arena += 0x10u;
    assert(node_arena < 0x24800000u);
    memset(MEM + node, 0, 0x10u);
    wr32(node + 0x08, child);
    uint32_t first = rd32(parent + 0x04);
    wr32(node + 0x00, first);          // node->next = first
    wr32(node + 0x04, 0);              // node->prev = NULL (the newest)
    if (first)
        wr32(first + 0x04, node);      // first->prev = node
    else
        wr32(parent + 0x08, node);     // last = node
    wr32(parent + 0x04, node);         // first = node
    wr32(parent + 0x0c, rd32(parent + 0x0c) + 1u);
}

// ---- Tile::Value ------------------------------------------------------------------------------------
enum { MAX_VALUES = 256 };
static uint32_t value_arena = 0x25000000u;

static uint32_t value_new(uint32_t tile, uint32_t trait) {
    uint32_t v = value_arena;
    value_arena += 0x20u;
    assert(value_arena < 0x25800000u);
    memset(MEM + v, 0, 0x20u);
    wr32(v + 0x00, trait);   // id
    wr32(v + 0x04, tile);
    return v;
}

// ---- FMEInterface: the four guest functions fme_nvse_ui.c calls -------------------------------------

// Tile::TextToTrait(trait name) (cdecl): a small table of names, 0x80000000 for anything else - exactly
// how the real one reports "this is not a trait of any tile".
static uint32_t trait_id(const char *t) {
    static const char *const names[] = {"_MCM",   "_offset", "width",     "visible", "_enable",
                                        "_modIndex", "_modIndex2", "string", "text", "listindex",
                                        "locus",  "height",  "_y",        "x",      "y",
                                        "depth",  "systemcolor"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strcasecmp(names[i], t)) return 0x100u + (uint32_t)i;
    return 0x80000000u;
}

// Every (tile, trait) value created so far, so GetValue can find it again and GetOrCreateValue reuse it.
static struct {
    uint32_t tile, trait, value;
} values[MAX_VALUES];
static int nvalues;

static uint32_t find_value(uint32_t tile, uint32_t trait) {
    for (int i = 0; i < nvalues; i++)
        if (values[i].tile == tile && values[i].trait == trait) return values[i].value;
    return 0;
}

static uint32_t get_or_create_value(uint32_t tile, uint32_t trait) {
    uint32_t v = find_value(tile, trait);
    if (v) return v;
    if (nvalues == MAX_VALUES) return 0;
    v = value_new(tile, trait);
    values[nvalues].tile = tile;
    values[nvalues].trait = trait;
    values[nvalues].value = v;
    nvalues++;
    return v;
}

static uint32_t ui_trait_id(uint32_t addr) {
    return trait_id((const char *)gp(addr));
}

static uint32_t api_call(uint32_t addr, int nargs, const uint32_t *args) {
    if (addr != 0x00a01860u || nargs != 1) {
        fprintf(stderr, "unexpected cdecl guest call %#x/%d\n", addr, nargs);
        abort();
    }
    return ui_trait_id(args[0]);
}
static uint32_t api_call_this(uint32_t addr, uint32_t this_ptr, int nargs, const uint32_t *args) {
    if (addr == 0x00a03da0u) {   // Tile::GetChildByName: pre-order over first (+0x04), recursing into children
        if (nargs != 1) abort();
        const char *want = (const char *)gp(args[0]);
        uint32_t stack[64];
        int sp = 0;
        stack[sp++] = this_ptr;
        while (sp) {
            uint32_t t = stack[--sp];
            for (uint32_t node = rd32(t + 0x04); node; node = rd32(node + 0x00)) {
                uint32_t child = rd32(node + 0x08), nm = child ? rd32(child + 0x20) : 0;
                if (nm && !strcasecmp((const char *)gp(nm), want)) return child;
                if (child && sp < 64) stack[sp++] = child;
            }
        }
        return 0;
    }
    if (addr == 0x00a00f30u) {   // Tile::GetValue(trait)
        if (nargs != 1) abort();
        return find_value(this_ptr, args[0]);
    }
    if (addr == 0x00a01000u) {   // Tile::GetOrCreateValue(trait)
        if (nargs != 1) abort();
        return get_or_create_value(this_ptr, args[0]);
    }
    if (addr == 0x00a0a270u) {   // Tile::Value::SetFloat(float, clear actions)
        if (nargs != 2) abort();
        memcpy(MEM + this_ptr + 0x08, &args[0], 4);
        return 1;
    }
    if (addr == 0x00a0a300u) {   // Tile::Value::SetString(text, update)
        if (nargs != 2) abort();
        wr32(this_ptr + 0x0c, args[0]);
        return 1;
    }
    fprintf(stderr, "unexpected thiscall guest call %#x this=%#x n=%d\n", addr, this_ptr, nargs);
    abort();
}
static void *api_g2h(uint32_t guest) { return gp(guest); }
static uint32_t api_h2g(const void *host) { return hg(host); }
static uint32_t api_lookup_form(uint32_t id) { (void)id; return 0; }
static void api_console_print(const char *fmt, ...) {
    (void)fmt;
}
static void api_log(const char *fmt, ...) {
    (void)fmt;
}
static int api_is_console(void) { return 0; }

// The parameters of the two commands under test; extract_args hands out the arguments this sets up.
static uint32_t arg_string;      // FME_PARAM_STRING argument (a guest address)
static float arg_float;
static int given;                // how many arguments the "script" gave

static int api_extract_args(const FMECall *call, FMEArg *out, int n) {
    (void)call;
    for (int i = 0; i < n; i++) {
        memset(&out[i], 0, sizeof out[i]);
        if (i >= given) {
            out[i].type = FME_PARAM_ABSENT;
            continue;
        }
        if (i == 0) {
            out[i].type = FME_PARAM_STRING;
            snprintf(out[i].s, sizeof out[i].s, "%s", (const char *)gp(arg_string));
        } else {
            out[i].type = FME_PARAM_FLOAT;
            out[i].f = arg_float;
            out[i].d = arg_float;
        }
    }
    return 1;
}

static const FMEInterface api = {
    FME_VERSION, 0x0104000C, NULL, NULL, api_extract_args, api_g2h, api_h2g, api_call, api_call_this, gmalloc,
    gfree,       api_lookup_form, api_console_print, api_log, api_is_console,
};
const FMEInterface *fme_api(void) { return &api; }
int nvse_param_count(uint16_t op) {
    if (op == 0x14a4u) return 1;   // GetUIFloat  path
    if (op == 0x14a5u) return 2;   // SetUIFloat  path value
    return 0;
}
int fme_format(char *out, size_t n, const char *fmt, const FMEArg *args, int nargs) {
    (void)args;
    (void)nargs;
    snprintf(out, n, "%s", fmt);
    return (int)strlen(out);
}
// The three entry points under test, all exported by fme_nvse_ui.c.
uint32_t fme_ui_tile(const char *path);
int fme_ui_get_float(const char *path, double *out);
FMEExecute nvse_ui_lookup(const char *name);

// ---- the test --------------------------------------------------------------------------------------

// Builds the shape MCM 1.5 declares: StartMenu > NOGLOW_BRANCH > main_container with three children,
// and under StartMenu an MCM menu whose children are declared in a known XML order.
static uint32_t start_menu, main_container, mcm;
static uint32_t opts, scale, modlist;   // the 1st, 2nd and 3rd children MCM declares

// Runs GetUIFloat/SetUIFloat through the real command lookup, with the arguments the "script" gives.
static void run_command(const char *name, uint32_t sarg, float farg, int nargs, double *out) {
    FMEExecute fn = nvse_ui_lookup(name);
    if (!fn) {
        fprintf(stderr, "no such command %s\n", name);
        abort();
    }
    arg_string = sarg;
    arg_float = farg;
    given = nargs;
    FMECall call;
    memset(&call, 0, sizeof call);
    if (!strcmp(name, "GetUIFloat")) call.opcode = 0x14a4u;
    else call.opcode = 0x14a5u;
    *out = -12345;
    fn(&call, out);
}

int main(void) {
    void *window = fnv_reserve_guest();
    assert(window != MAP_FAILED);
    MEM = window;
    // nvse_ui_lookup binds the interface the file caches (fx); the extension always reaches these
    // entry points through it, so the test does too.
    assert(nvse_ui_lookup("GetUIFloat") != NULL);

    // The InterfaceManager at 0x011d8a80 holds the root tile at +0x9c, and that root's children are the
    // MENUS: "StartMenu" is a child of it, exactly as upstream/fme/fme_jip.c's paths assume
    // ("StartMenu/MCM/..."). A menu's own children then hang off the menu tile.
    uint32_t root_tile = tile_new("MenuRoot");
    start_menu = tile_new("StartMenu");
    wr32(0x011d8a80u, 0x011d9000u);   // InterfaceManager*
    wr32(0x011d9000u + 0x9c, root_tile);
    tile_add_child(root_tile, start_menu);

    uint32_t noglow = tile_new("NOGLOW_BRANCH");
    main_container = tile_new("main_container");
    tile_add_child(start_menu, noglow);
    tile_add_child(noglow, main_container);
    uint32_t c1 = tile_new("child_one"), c2 = tile_new("child_two"), c3 = tile_new("child_three");
    tile_add_child(main_container, c1);
    tile_add_child(main_container, c2);
    tile_add_child(main_container, c3);

    mcm = tile_new("MCM");
    tile_add_child(start_menu, mcm);
    opts = tile_new("MCM_Options");
    scale = tile_new("MCM_Scale");
    modlist = tile_new("MCM_ModList");
    tile_add_child(mcm, opts);
    tile_add_child(mcm, scale);
    tile_add_child(mcm, modlist);

    char path[256];
    double v;

    // ---- 1. XML declaration order: children.last (+0x08) -> node->prev (+0x04) ----
    // tile_add_child PREPENDS, so the newest node is first and declaration order is the reverse:
    // StartMenu's first declared child is NOGLOW_BRANCH (the oldest), then MCM.
    check("StartMenu/*:1 is the first declared child (NOGLOW_BRANCH)", fme_ui_tile("StartMenu/*:1") == noglow);
    check("StartMenu/*:2 is the second declared child (MCM)", fme_ui_tile("StartMenu/*:2") == mcm);
    check("StartMenu/*:3 does not exist", fme_ui_tile("StartMenu/*:3") == 0);
    check("children.first (+0x04) is the newest, so a *:1 walk must not start there",
          rd32(start_menu + 0x04) != 0 && rd32(rd32(start_menu + 0x04) + 0x08) == mcm);

    // ---- 2. wildcard indexes are 1-based; a named index is 0-based ----
    check("*:0 is the first child too (NVSE's wildcard is 1-based)", fme_ui_tile("StartMenu/*:0") == noglow);
    check("*:1 is the first child", fme_ui_tile("StartMenu/MCM/*:1") == opts);
    check("*:2 is the second child", fme_ui_tile("StartMenu/MCM/*:2") == scale);
    check("*:3 is the third child", fme_ui_tile("StartMenu/MCM/*:3") == modlist);
    check("*:4 does not exist", fme_ui_tile("StartMenu/MCM/*:4") == 0);
    // "StartMenu/MCM/*:5" is what MCM 1.5's list code asks for when there is no fifth entry: no tile.
    check("*:5 of a three-child menu is nothing", fme_ui_tile("StartMenu/MCM/*:5") == 0);

    check("a plain name still resolves through Tile::GetChildByName", fme_ui_tile("StartMenu/MCM") == mcm);
    check("a plain child name resolves", fme_ui_tile("StartMenu/MCM/MCM_ModList") == modlist);

    // A child list with only "first" recorded (no "last") still walks: the +0x04 -> next fallback. Its own
    // root keeps the fixture above untouched.
    uint32_t root2 = tile_new("MenuRoot2"), lone = tile_new("LONELY"), lone_kid = tile_new("only_child");
    tile_add_child(root2, lone);
    uint32_t node = node_arena;
    node_arena += 0x10u;
    memset(MEM + node, 0, 0x10u);
    wr32(node + 0x08, lone_kid);
    wr32(lone + 0x04, node);   // first only; last (+0x08) stays 0
    wr32(lone + 0x0c, 1);
    uint32_t saved_root = rd32(0x011d9000u + 0x9c);
    wr32(0x011d9000u + 0x9c, root2);
    check("a list with no last node falls back to first (+0x04) through next",
          fme_ui_tile("LONELY/*:1") == lone_kid);
    wr32(0x011d9000u + 0x9c, saved_root);

    // ---- 3. the virtual "childcount" trait (MCMMainScript line 167) ----
    // main_container has three children and no "childcount" value: Tile::GetValue fails, and +0x0c answers.
    check("main_container's +0x0c is 3", rd32(main_container + 0x0c) == 3u);
    snprintf(path, sizeof path, "StartMenu/NOGLOW_BRANCH/main_container/childcount");
    run_command("GetUIFloat", gstrdup(path), 0, 1, &v);
    check("GetUIFloat .../childcount returns Tile::childCount (3)", v == 3.0);

    double out = -1;
    check("fme_ui_get_float .../childcount succeeds", fme_ui_get_float(path, &out) == 1);
    check("fme_ui_get_float .../childcount returns Tile::childCount (3)", out == 3.0);

    snprintf(path, sizeof path, "StartMenu/MCM/childcount");
    check("MCM's childcount is 3", fme_ui_get_float(path, &out) == 1 && out == 3.0);
    run_command("GetUIFloat", gstrdup(path), 0, 1, &v);
    check("GetUIFloat StartMenu/MCM/childcount is 3", v == 3.0);

    // Case-insensitive, and only when the parent tile exists.
    snprintf(path, sizeof path, "StartMenu/MCM/ChildCount");
    check("childcount is case-insensitive", fme_ui_get_float(path, &out) == 1 && out == 3.0);
    snprintf(path, sizeof path, "StartMenu/NoSuchMenu/childcount");
    check("no parent tile: no childcount", fme_ui_get_float(path, &out) == 0);
    run_command("GetUIFloat", gstrdup("StartMenu/NoSuchMenu/childcount"), 0, 1, &v);
    check("GetUIFloat with no parent tile is -999", v == -999.0);
    snprintf(path, sizeof path, "StartMenu/MCM/countchildren");
    check("a trait merely ending in childcount is not the virtual one", fme_ui_get_float(path, &out) == 0);

    // Tile::TextToTrait does not know "childcount" (it is not a trait of any tile), so Tile::GetValue cannot
    // ever answer it: 0x80000000 is what the game returns for the name, which is why the +0x0c fallback is the
    // only way this path can produce a number at all.
    check("Tile::TextToTrait does not know childcount", trait_id("childcount") == 0x80000000u);

    // ---- 4. a plain trait read through the same path walk ----
    uint32_t off = get_or_create_value(opts, trait_id("_offset"));
    float off_v = 4.5f;
    memcpy(MEM + off + 0x08, &off_v, 4);
    // child_one lives under main_container, so a wildcard of StartMenu's *first* child reaches it and the
    // second does not: proof the index really selects by declaration order and not by the name's position.
    check("the wildcard path resolves child_one under NOGLOW_BRANCH",
          fme_ui_tile("StartMenu/*:1/main_container/*:1") == c1);
    check("the second declared child (MCM) has no main_container",
          fme_ui_tile("StartMenu/*:2/main_container") == 0);
    snprintf(path, sizeof path, "StartMenu/MCM/*:1/_offset");
    check("a wildcard path reads a real trait", fme_ui_get_float(path, &out) == 1 && out == 4.5);

    // ---- 5. SetUIFloat still creates the value MCM 1.5 writes ----
    snprintf(path, sizeof path, "StartMenu/MCM/*:2/_enable");
    run_command("SetUIFloat", gstrdup(path), 1.0f, 2, &v);
    check("SetUIFloat creates and writes _enable on *:2 (MCM_Scale)", fme_ui_get_float(path, &out) == 1 && out == 1.0);
    check("the written value is MCM_Scale's, not the menu's",
          fme_ui_get_float("StartMenu/MCM/*:1/_enable", &out) == 0);

    // ---- 6. two menus with the same name: the NAME:N suffix is the only way to pick one ----
    // The plain "StartMenu/MCM" goes through Tile::GetChildByName, which walks children.first (the newest)
    // and recurses - the game's own answer, unchanged. The ":N" form walks declaration order, so MCM:0 is
    // the first MCM the XML declared even though it is not the first child in the list.
    uint32_t mcm2 = tile_new("MCM");
    tile_add_child(start_menu, mcm2);
    check("MCM:0 is the first declared MCM (named indexes are 0-based)", fme_ui_tile("StartMenu/MCM:0") == mcm);
    check("MCM:1 is the second declared MCM", fme_ui_tile("StartMenu/MCM:1") == mcm2);
    check("MCM:2 does not exist", fme_ui_tile("StartMenu/MCM:2") == 0);
    check("the plain name is Tile::GetChildByName's answer (the newest), not declaration order",
          fme_ui_tile("StartMenu/MCM") == mcm2);

    if (failed) {
        printf("%d check(s) failed\n", failed);
        return 1;
    }
    printf("all UI path checks passed\n");
    return 0;
}