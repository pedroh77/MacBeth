// Unit tests for upstream/recomp/host/skse_compat.c (SKSE/Papyrus compatibility scanner).
// Builds minimal synthetic Skyrim Classic .pex bytecode files and SKSE/Plugins/*.dll fixtures
// in a temp directory and verifies Vanilla / Ready / Partial / Not yet classification.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fme_macbeth_shim.h"

extern int skse_compat_scan_plugin(const char *plugin_path, FmeMacbethCompat *out);

// Mirror of skse_papyrus.c's implemented table for standalone unit testing.
int skse_papyrus_is_implemented(const char *owner, const char *name) {
    static const struct { const char *o, *n; } kImpl[] = {
        {"SKSE", "GetVersion"},
        {"UI", "GetInt"},
        {"UI", "SetInt"},
        {"UI", "InvokeString"},
        {"Form", "RegisterForMenu"},
    };
    for (size_t i = 0; i < sizeof kImpl / sizeof kImpl[0]; i++) {
        if (!strcasecmp(kImpl[i].o, owner) && !strcasecmp(kImpl[i].n, name)) return 1;
    }
    return 0;
}

// Tiny big-endian buffer builder for synthetic .pex files.
typedef struct {
    uint8_t buf[4096];
    size_t len;
} Buf;

static void b_u8(Buf *b, uint8_t v) { b->buf[b->len++] = v; }
static void b_u16(Buf *b, uint16_t v) { b_u8(b, (uint8_t)(v >> 8)); b_u8(b, (uint8_t)v); }
static void b_u32(Buf *b, uint32_t v) { b_u16(b, (uint16_t)(v >> 16)); b_u16(b, (uint16_t)v); }
static void b_u64(Buf *b, uint64_t v) { b_u32(b, (uint32_t)(v >> 32)); b_u32(b, (uint32_t)v); }
static void b_wstr(Buf *b, const char *s) {
    uint16_t n = (uint16_t)strlen(s);
    b_u16(b, n);
    memcpy(b->buf + b->len, s, n);
    b->len += n;
}

// Build a synthetic .pex with one object (`obj_name` extending `parent_name`) and one function
// containing the given CALLSTATIC(cls, fn) and/or CALLMETHOD(self, fn) calls.
typedef struct {
    int is_static; // 1 = CALLSTATIC(cls, fn), 0 = CALLMETHOD(self, fn)
    const char *cls;
    const char *fn;
} SynthCall;

static void write_synth_pex(const char *path, const char *obj_name, const char *parent_name,
                            const SynthCall *calls, size_t ncalls) {
    // Collect unique strings.
    const char *strs[64];
    uint16_t nstrs = 0;
    strs[nstrs++] = "";          // 0
    strs[nstrs++] = obj_name;    // 1
    strs[nstrs++] = parent_name; // 2
    strs[nstrs++] = "TestFn";    // 3
    strs[nstrs++] = "self";      // 4
    strs[nstrs++] = "None";      // 5

    uint16_t cls_idx[32], fn_idx[32];
    for (size_t i = 0; i < ncalls; i++) {
        const char *c = calls[i].cls ? calls[i].cls : "";
        const char *f = calls[i].fn;
        uint16_t ci = 0, fi = 0;
        for (uint16_t j = 0; j < nstrs; j++) if (!strcmp(strs[j], c)) { ci = j; goto found_c; }
        ci = nstrs; strs[nstrs++] = c;
    found_c:
        for (uint16_t j = 0; j < nstrs; j++) if (!strcmp(strs[j], f)) { fi = j; goto found_f; }
        fi = nstrs; strs[nstrs++] = f;
    found_f:
        cls_idx[i] = ci;
        fn_idx[i] = fi;
    }

    Buf b = {{0}, 0};
    b_u32(&b, 0xFA57C0DEu);
    b_u8(&b, 3); b_u8(&b, 2); b_u16(&b, 1);
    b_u64(&b, 0);
    b_wstr(&b, "test.psc"); b_wstr(&b, "user"); b_wstr(&b, "host");
    b_u16(&b, nstrs);
    for (uint16_t i = 0; i < nstrs; i++) b_wstr(&b, strs[i]);
    b_u8(&b, 0);  // hasDebugInfo = 0
    b_u16(&b, 0); // userFlagCount = 0
    b_u16(&b, 1); // objectCount = 1

    b_u16(&b, 1); // obj nameIdx
    size_t size_pos = b.len;
    b_u32(&b, 0); // placeholder size
    b_u16(&b, 2); // parentClassNameIdx
    b_u16(&b, 0); // docstringIdx
    b_u32(&b, 0); // userFlags
    b_u16(&b, 0); // autoStateNameIdx
    b_u16(&b, 0); // varCount
    b_u16(&b, 0); // propCount
    b_u16(&b, 1); // stateCount
    b_u16(&b, 0); // stateNameIdx ("")
    b_u16(&b, 1); // funcCount
    b_u16(&b, 3); // funcNameIdx ("TestFn")
    // Function header
    b_u16(&b, 5); // returnType ("None")
    b_u16(&b, 0); // docstring
    b_u32(&b, 0); // userFlags
    b_u8(&b, 0);  // flags
    b_u16(&b, 0); // paramCount
    b_u16(&b, 0); // localCount
    b_u16(&b, (uint16_t)ncalls);
    for (size_t i = 0; i < ncalls; i++) {
        if (calls[i].is_static) {
            b_u8(&b, 0x19); // CALLSTATIC
            b_u8(&b, 1); b_u16(&b, cls_idx[i]); // typeName
            b_u8(&b, 1); b_u16(&b, fn_idx[i]);  // funcName
            b_u8(&b, 0);                        // dest = null
            b_u8(&b, 3); b_u32(&b, 0);          // 0 varargs
        } else {
            b_u8(&b, 0x17); // CALLMETHOD
            b_u8(&b, 1); b_u16(&b, fn_idx[i]);  // funcName
            b_u8(&b, 1); b_u16(&b, 4);          // object = "self"
            b_u8(&b, 0);                        // dest = null
            b_u8(&b, 3); b_u32(&b, 0);          // 0 varargs
        }
    }
    uint32_t obj_size = (uint32_t)(b.len - size_pos);
    b.buf[size_pos]     = (uint8_t)(obj_size >> 24);
    b.buf[size_pos + 1] = (uint8_t)(obj_size >> 16);
    b.buf[size_pos + 2] = (uint8_t)(obj_size >> 8);
    b.buf[size_pos + 3] = (uint8_t)(obj_size);

    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(fwrite(b.buf, 1, b.len, fp) == b.len);
    fclose(fp);
}

static void touch_file(const char *path) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    fputs("TES4", fp);
    fclose(fp);
}

int main(void) {
    char root[] = "/tmp/skse_compat_test_XXXXXX";
    assert(mkdtemp(root) != NULL);

    char p[512], sdir[512], pex[512], esp[512];
    FmeMacbethCompat out;

    // 1. Vanilla mod (only vanilla Papyrus calls -> PLAIN)
    snprintf(p, sizeof p, "%s/mod_vanilla", root);
    mkdir(p, 0755);
    snprintf(sdir, sizeof sdir, "%s/Scripts", p);
    mkdir(sdir, 0755);
    snprintf(esp, sizeof esp, "%s/VanillaMod.esp", p);
    touch_file(esp);
    snprintf(pex, sizeof pex, "%s/VanillaScript.pex", sdir);
    SynthCall vanilla_calls[] = { {1, "Debug", "Notification"} };
    write_synth_pex(pex, "VanillaScript", "Quest", vanilla_calls, 1);
    assert(skse_compat_scan_plugin(esp, &out) == 1);
    assert(out.status == FME_MACBETH_COMPAT_PLAIN);
    assert(out.scripts == 1 && out.commands == 0);

    // 2. Ready mod (all SKSE calls implemented, including inherited Form.RegisterForMenu via Quest)
    snprintf(p, sizeof p, "%s/mod_ready", root);
    mkdir(p, 0755);
    snprintf(sdir, sizeof sdir, "%s/Scripts", p);
    mkdir(sdir, 0755);
    snprintf(esp, sizeof esp, "%s/ReadyMod.esp", p);
    touch_file(esp);
    snprintf(pex, sizeof pex, "%s/ReadyScript.pex", sdir);
    SynthCall ready_calls[] = {
        {1, "SKSE", "GetVersion"},
        {1, "UI", "GetInt"},
        {0, NULL, "RegisterForMenu"},
    };
    write_synth_pex(pex, "ReadyScript", "Quest", ready_calls, 3);
    assert(skse_compat_scan_plugin(esp, &out) == 1);
    assert(out.status == FME_MACBETH_COMPAT_OK);
    assert(out.scripts == 1 && out.commands == 3 && out.calls == 3 && out.missing == 0);

    // 3. Partial mod (1 of 5 calls missing: < 25% -> PARTIAL)
    snprintf(p, sizeof p, "%s/mod_partial", root);
    mkdir(p, 0755);
    snprintf(sdir, sizeof sdir, "%s/Scripts", p);
    mkdir(sdir, 0755);
    snprintf(esp, sizeof esp, "%s/PartialMod.esp", p);
    touch_file(esp);
    snprintf(pex, sizeof pex, "%s/PartialScript.pex", sdir);
    SynthCall partial_calls[] = {
        {1, "SKSE", "GetVersion"},
        {1, "UI", "GetInt"},
        {1, "UI", "SetInt"},
        {1, "UI", "InvokeString"},
        {1, "UI", "OpenCustomMenu"}, // missing
    };
    write_synth_pex(pex, "PartialScript", "Quest", partial_calls, 5);
    assert(skse_compat_scan_plugin(esp, &out) == 1);
    assert(out.status == FME_MACBETH_COMPAT_PARTIAL);
    assert(out.commands == 5 && out.calls == 5 && out.missing == 1 && out.missing_calls == 1);
    assert(strstr(out.report, "OpenCustomMenu") != NULL);

    // 4. Not yet mod (SKSE/Plugins/*.dll present -> NO)
    snprintf(p, sizeof p, "%s/mod_dll", root);
    mkdir(p, 0755);
    char sksedir[512], plugdir[512], dll[512];
    snprintf(sksedir, sizeof sksedir, "%s/SKSE", p);
    mkdir(sksedir, 0755);
    snprintf(plugdir, sizeof plugdir, "%s/Plugins", sksedir);
    mkdir(plugdir, 0755);
    snprintf(dll, sizeof dll, "%s/RaceMenu.dll", plugdir);
    touch_file(dll);
    snprintf(esp, sizeof esp, "%s/RaceMenu.esp", p);
    touch_file(esp);
    assert(skse_compat_scan_plugin(esp, &out) == 1);
    assert(out.status == FME_MACBETH_COMPAT_NO);
    assert(strstr(out.report, "RaceMenu.dll") != NULL);

    // 5. SkyUI base class inheritance (SKI_WidgetBase -> SKI_QuestBase -> Quest -> Form).
    snprintf(p, sizeof p, "%s/mod_skyui_base", root);
    mkdir(p, 0755);
    snprintf(sdir, sizeof sdir, "%s/Scripts", p);
    mkdir(sdir, 0755);
    snprintf(esp, sizeof esp, "%s/SKYIWidgetBase.esp", p);
    touch_file(esp);
    snprintf(pex, sizeof pex, "%s/WidgetScript.pex", sdir);
    SynthCall widget_calls[] = { {0, NULL, "RegisterForMenu"} };
    write_synth_pex(pex, "WidgetScript", "SKI_WidgetBase", widget_calls, 1);
    assert(skse_compat_scan_plugin(esp, &out) == 1);
    assert(out.status == FME_MACBETH_COMPAT_OK);
    assert(out.scripts == 1 && out.commands == 1 && out.calls == 1 && out.missing == 0);

    printf("PASS: skse_compat_test (5/5 cases)\n");
    return 0;
}
