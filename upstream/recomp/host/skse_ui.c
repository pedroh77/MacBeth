// Skyrim Classic SKSE Papyrus UI bridge: GFxMovieView lookups/calls for SkyUI + MCM.
#ifdef WITH_SKSE

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "script_bridge.h"
#include <stdio.h>

extern uint32_t skse_intern(CPU *c, const char *s);
extern int skse_trace;

// Classic Skyrim LE (1.9.32.0.8) guest offsets.
enum {
    MENU_MANAGER_SINGLETON = 0x012E3548u,
    MENU_MANAGER_TABLE = 0xA4u,
    TABLE_SIZE_OFF = 0x04u,
    TABLE_ENTRIES_OFF = 0x18u,
    TABLE_ENTRY_SIZE = 0x10u,
    TABLE_ITEM_NAME = 0x00u,
    TABLE_ITEM_MENU = 0x04u,
    TABLE_ITEM_NEXT = 0x0Cu,
    MENU_VIEW_OFF = 0x08u,
    GFX_VIEW_SET_VARIABLE = 16u,
    GFX_VIEW_GET_VARIABLE = 17u,
    GFX_VIEW_INVOKE = 23u,       // Invoke(name, result, args, numArgs)
    GFX_VALUE_SIZE = 0x10u,
    GFX_TYPE_UNDEFINED = 0u,
    GFX_TYPE_BOOL = 2u,
    GFX_TYPE_NUMBER = 3u,
    GFX_TYPE_STRING = 4u,
    GFX_TYPE_MANAGED = 0x40u,
    GFX_TYPE_MASK = 0x8Fu,
    GFX_RELEASE_MANAGED = 0x00922660u,
    VMVALUE_SIZE = 8u,
    ARRAY_DATA_HEADER = 0x14u,
    VMV_STRING = 2u,
    VMV_INT = 3u,
    VMV_FLOAT = 4u,
    VMV_BOOL = 5u,
    MAX_TABLE_SIZE = 0x100000u,
    MAX_ARRAY_LEN = 0x10000u,
};

typedef enum {
    UIV_BOOL,
    UIV_INT,
    UIV_FLOAT,
    UIV_STRING,
} UiValueKind;

typedef struct {
    UiValueKind kind;
    uint32_t u;
    float f;
    char *s;
} UiValue;

typedef struct UiCommand {
    struct UiCommand *next;
    int is_set;
    char *menu;
    char *target;
    UiValue one;
    UiValue *many;
    uint32_t nmany;
} UiCommand;

static UiCommand *g_cmd_head;
static UiCommand *g_cmd_tail;
static pthread_mutex_t g_cmd_lock = PTHREAD_MUTEX_INITIALIZER;

static char *host_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static uint32_t guest_strdup(const char *s) {
    if (!s) return 0;
    size_t n = strlen(s) + 1;
    // gmalloc takes uint32_t; clamp pathological strings.
    if (n > 0x100000u) return 0;
    uint32_t p = gmalloc((uint32_t)n);
    if (p) memcpy(MEM + p, s, n);
    return p;
}

static int menu_name_matches(uint32_t guest_name, const char *wanted) {
    if (!guest_name || !wanted) return 0;
    const char *n = GSTR(guest_name);
    return n && strcmp(n, wanted) == 0;
}

uint32_t skse_find_menu(const char *menu) {
    if (!menu || !menu[0]) return 0;
    uint32_t mm = G32(MENU_MANAGER_SINGLETON);
    if (!mm) return 0;

    uint32_t table = mm + MENU_MANAGER_TABLE;
    uint32_t size = G32(table + TABLE_SIZE_OFF);
    uint32_t entries = G32(table + TABLE_ENTRIES_OFF);
    if (!entries || !size || size > MAX_TABLE_SIZE) return 0;

    // Walk live slots (collision chains still occupy entries in the backing array).
    for (uint32_t i = 0; i < size; i++) {
        uint32_t entry = entries + i * TABLE_ENTRY_SIZE;
        if (!G32(entry + TABLE_ITEM_NEXT)) continue; // free slot
        if (!menu_name_matches(G32(entry + TABLE_ITEM_NAME), menu)) continue;
        uint32_t menu_inst = G32(entry + TABLE_ITEM_MENU);
        if (!menu_inst) continue; // closed or closing
        uint32_t view = G32(menu_inst + MENU_VIEW_OFF);
        if (!view) continue; // torn down during close
        return menu_inst;
    }
    return 0;
}

static uint32_t find_movie_view(const char *menu) {
    uint32_t instance = skse_find_menu(menu);
    return instance ? G32(instance + MENU_VIEW_OFF) : 0;
}

static uint32_t movie_vcall(CPU *c, uint32_t view, uint32_t slot, int nargs, const uint32_t *args) {
    if (!c || !view) return 0;
    uint32_t vtbl = G32(view);
    if (!vtbl) return 0;
    uint32_t fn = G32(vtbl + slot * 4u);
    if (!fn) return 0;
    return guest_call_thiscall(c, fn, view, nargs, args);
}

static void gfx_set_bool(uint32_t v, int value) {
    P32(v + 0, 0);
    P32(v + 4, GFX_TYPE_BOOL);
    P32(v + 8, value ? 1u : 0u);
    P32(v + 12, 0);
}

static void gfx_set_number(uint32_t v, double d) {
    uint64_t bits;
    memcpy(&bits, &d, sizeof bits);
    P32(v + 0, 0);
    P32(v + 4, GFX_TYPE_NUMBER);
    P32(v + 8, (uint32_t)bits);
    P32(v + 12, (uint32_t)(bits >> 32));
}

static void gfx_set_string(uint32_t v, uint32_t guest_str) {
    P32(v + 0, 0);
    P32(v + 4, GFX_TYPE_STRING);
    P32(v + 8, guest_str);
    P32(v + 12, 0);
}

static void gfx_clean_managed(CPU *c, uint32_t v) {
    uint32_t raw_type = G32(v + 4);
    if (raw_type & GFX_TYPE_MANAGED) {
        uint32_t obj_iface = G32(v + 0);
        if (obj_iface) {
            uint32_t a[2] = { v, G32(v + 8) };
            guest_call_thiscall(c, GFX_RELEASE_MANAGED, obj_iface, 2, a);
        }
        P32(v + 0, 0);
        P32(v + 4, GFX_TYPE_UNDEFINED);
        P32(v + 8, 0);
        P32(v + 12, 0);
    }
}

static uint32_t vmv_float_bits(uint32_t elem) {
    uint32_t bits;
    memcpy(&bits, MEM + elem + 4, 4);
    return bits;
}

static float bits_to_float(uint32_t bits) {
    float f;
    memcpy(&f, &bits, 4);
    return f;
}

static uint32_t float_to_bits(float f) {
    uint32_t bits;
    memcpy(&bits, &f, 4);
    return bits;
}

static uint32_t vmvalue_to_u32(uint32_t elem) {
    uint32_t type = G32(elem);
    switch (type) {
        case VMV_INT:
            return G32(elem + 4);
        case VMV_FLOAT: {
            float f = bits_to_float(vmv_float_bits(elem));
            return (uint32_t)(int64_t)f;
        }
        case VMV_BOOL:
            return MEM[elem + 4] ? 1u : 0u;
        default:
            return 0;
    }
}

static float vmvalue_to_float(uint32_t elem) {
    uint32_t type = G32(elem);
    switch (type) {
        case VMV_INT:
            return (float)(int32_t)G32(elem + 4);
        case VMV_FLOAT:
            return bits_to_float(vmv_float_bits(elem));
        case VMV_BOOL:
            return MEM[elem + 4] ? 1.0f : 0.0f;
        default:
            return 0.0f;
    }
}

static int vmvalue_to_bool(uint32_t elem) {
    uint32_t type = G32(elem);
    switch (type) {
        case VMV_INT:
            return G32(elem + 4) != 0;
        case VMV_FLOAT:
            return bits_to_float(vmv_float_bits(elem)) != 0.0f;
        case VMV_BOOL:
            return MEM[elem + 4] != 0;
        default:
            return 0;
    }
}

static char *vmvalue_to_host_string(uint32_t elem) {
    if (G32(elem) != VMV_STRING) return NULL;
    uint32_t sp = G32(elem + 4);
    return sp ? host_strdup(GSTR(sp)) : NULL;
}

static int build_gfx_value(uint32_t dst, const UiValue *val, uint32_t *owned_string) {
    *owned_string = 0;
    switch (val->kind) {
        case UIV_BOOL:
            gfx_set_bool(dst, val->u != 0);
            return 1;
        case UIV_INT:
            gfx_set_number(dst, (double)(int32_t)val->u);
            return 1;
        case UIV_FLOAT:
            gfx_set_number(dst, (double)val->f);
            return 1;
        case UIV_STRING:
            if (val->s) {
                *owned_string = guest_strdup(val->s);
                if (!*owned_string) return 0;
            }
            gfx_set_string(dst, *owned_string);
            return 1;
    }
    return 0;
}

static UiValue value_from_guest(uint32_t kind, uint32_t raw) {
    UiValue v;
    memset(&v, 0, sizeof v);
    switch (kind) {
        case 0: // bool
            v.kind = UIV_BOOL;
            v.u = raw ? 1u : 0u;
            break;
        case 1: // int
            v.kind = UIV_INT;
            v.u = raw;
            break;
        case 2: // float (raw IEEE bits)
            v.kind = UIV_FLOAT;
            v.f = bits_to_float(raw);
            break;
        default: // string (guest const char *)
            v.kind = UIV_STRING;
            v.s = raw ? host_strdup(GSTR(raw)) : NULL;
            break;
    }
    return v;
}

static void ui_value_free(UiValue *v) {
    if (v->kind == UIV_STRING) {
        free(v->s);
        v->s = NULL;
    }
}

static void ui_command_free(UiCommand *cmd) {
    if (!cmd) return;
    free(cmd->menu);
    free(cmd->target);
    ui_value_free(&cmd->one);
    if (cmd->many) {
        for (uint32_t i = 0; i < cmd->nmany; i++) ui_value_free(&cmd->many[i]);
        free(cmd->many);
    }
    free(cmd);
}

static void ui_command_enqueue(UiCommand *cmd) {
    if (!cmd) return;
    cmd->next = NULL;
    pthread_mutex_lock(&g_cmd_lock);
    if (g_cmd_tail) g_cmd_tail->next = cmd;
    else g_cmd_head = cmd;
    g_cmd_tail = cmd;
    pthread_mutex_unlock(&g_cmd_lock);
}

static UiCommand *ui_command_new(const uint32_t *args, int is_set, int kind) {
    if (!args[0] || !args[1]) return NULL;
    UiCommand *cmd = (UiCommand *)calloc(1, sizeof *cmd);
    if (!cmd) return NULL;
    cmd->is_set = is_set;
    cmd->menu = host_strdup(GSTR(args[0]));
    cmd->target = host_strdup(GSTR(args[1]));
    if (!cmd->menu || !cmd->target) {
        ui_command_free(cmd);
        return NULL;
    }
    if (kind >= 0) cmd->one = value_from_guest((uint32_t)kind, args[2]);
    return cmd;
}

static void ui_enqueue_set(const uint32_t *args, int kind) {
    ui_command_enqueue(ui_command_new(args, 1, kind));
}

static void ui_enqueue_invoke_one(const uint32_t *args, int kind) {
    UiCommand *cmd = ui_command_new(args, 0, -1);
    if (!cmd) return;
    cmd->many = calloc(1, sizeof *cmd->many);
    if (!cmd->many) { ui_command_free(cmd); return; }
    cmd->many[0] = value_from_guest(kind, args[2]);
    cmd->nmany = 1;
    ui_command_enqueue(cmd);
}

static void ui_enqueue_invoke_zero(const uint32_t *args) {
    ui_command_enqueue(ui_command_new(args, 0, -1));
}

static void ui_enqueue_invoke_array(const uint32_t *args, int kind) {
    if (!args[0] || !args[1]) return;
    UiCommand *cmd = ui_command_new(args, 0, -1);
    if (!cmd) return;

    uint32_t arr = args[2];
    uint32_t len = 0;
    if (arr) {
        len = G32(arr + 8);
        if (len > MAX_ARRAY_LEN) len = 0;
    }
    if (len) {
        cmd->many = (UiValue *)calloc(len, sizeof *cmd->many);
        if (!cmd->many) {
            ui_command_free(cmd);
            return;
        }
        uint32_t base = arr + ARRAY_DATA_HEADER;
        for (uint32_t i = 0; i < len; i++) {
            uint32_t elem = base + i * VMVALUE_SIZE;
            UiValue *dst = &cmd->many[i];
            switch (kind) {
                case 0:
                    dst->kind = UIV_BOOL;
                    dst->u = vmvalue_to_bool(elem) ? 1u : 0u;
                    break;
                case 1:
                    dst->kind = UIV_INT;
                    dst->u = vmvalue_to_u32(elem);
                    break;
                case 2:
                    dst->kind = UIV_FLOAT;
                    dst->f = vmvalue_to_float(elem);
                    break;
                default:
                    dst->kind = UIV_STRING;
                    dst->s = vmvalue_to_host_string(elem);
                    break;
            }
        }
        cmd->nmany = len;
    }
    ui_command_enqueue(cmd);
}

static void process_set(CPU *c, UiCommand *cmd) {
    uint32_t view = find_movie_view(cmd->menu);
    if (!view) {
        if (skse_trace)
            fprintf(stderr, "[skse:ui] %s %s dropped=no_view\n", cmd->menu, cmd->target);
        return;
    }

    uint32_t name_g = guest_strdup(cmd->target);
    uint32_t value_g = gmalloc(GFX_VALUE_SIZE);
    if (!name_g || !value_g) {
        if (name_g) gfree(name_g);
        if (value_g) gfree(value_g);
        return;
    }
    memset(MEM + value_g, 0, GFX_VALUE_SIZE);

    uint32_t owned = 0;
    int set_ok = 0;
    if (build_gfx_value(value_g, &cmd->one, &owned)) {
        uint32_t a[3] = { name_g, value_g, 1u };
        movie_vcall(c, view, GFX_VIEW_SET_VARIABLE, 3, a);
        set_ok = 1;
    }
    if (skse_trace)
        fprintf(stderr, "[skse:ui] %s %s set ok=%d\n", cmd->menu, cmd->target, set_ok);
    if (owned) gfree(owned);
    gfree(value_g);
    gfree(name_g);
}

static void process_invoke(CPU *c, UiCommand *cmd) {
    uint32_t view = find_movie_view(cmd->menu);
    if (!view) {
        if (skse_trace)
            fprintf(stderr, "[skse:ui] %s %s dropped=no_view\n", cmd->menu, cmd->target);
        return;
    }

    uint32_t name_g = guest_strdup(cmd->target);
    if (!name_g) return;

    uint32_t args_g = 0;
    uint32_t *owned = NULL;
    int ok = 1;
    if (cmd->nmany) {
        if (cmd->nmany > 0x1000u) {
            ok = 0;
        } else {
            args_g = gmalloc(cmd->nmany * GFX_VALUE_SIZE);
            owned = (uint32_t *)calloc(cmd->nmany, sizeof *owned);
            if (!args_g || !owned) ok = 0;
            if (ok) {
                memset(MEM + args_g, 0, cmd->nmany * GFX_VALUE_SIZE);
                for (uint32_t i = 0; i < cmd->nmany; i++) {
                    if (!build_gfx_value(args_g + i * GFX_VALUE_SIZE, &cmd->many[i], &owned[i])) {
                        ok = 0;
                        break;
                    }
                }
            }
        }
    }

    if (ok) {
        uint32_t a[4] = { name_g, 0u, args_g, cmd->nmany };
        uint32_t vtbl = G32(view);
        if (vtbl) {
            uint32_t fn = G32(vtbl + GFX_VIEW_INVOKE * 4u);
            if (fn) {
                int ok = guest_call_thiscall(c, fn, view, 4, a) & 255;
                if (skse_trace)
                    fprintf(stderr, "[skse:ui] %s %s argc=%u fn=%x ok=%d\n", cmd->menu,cmd->target,cmd->nmany,fn,ok);
            }
        }
    }

    if (owned) {
        for (uint32_t i = 0; i < cmd->nmany; i++)
            if (owned[i]) gfree(owned[i]);
        free(owned);
    }
    if (args_g) gfree(args_g);
    gfree(name_g);
}

static int ui_read_string_buf(CPU *c, uint32_t view, const char *path,
                              char *out, size_t outlen) {
    if (outlen) out[0] = '\0';
    if (!c || !view || !path || !outlen) return 0;
    uint32_t path_g = guest_strdup(path);
    uint32_t value_g = gmalloc(GFX_VALUE_SIZE);
    if (!path_g || !value_g) {
        if (path_g) gfree(path_g);
        if (value_g) gfree(value_g);
        return 0;
    }
    memset(MEM + value_g, 0, GFX_VALUE_SIZE);
    uint32_t a[2] = { value_g, path_g };
    int ok = 0;
    if (movie_vcall(c, view, GFX_VIEW_GET_VARIABLE, 2, a)) {
        uint32_t raw_type = G32(value_g + 4);
        uint32_t type = raw_type & GFX_TYPE_MASK;
        if (type == GFX_TYPE_STRING) {
            uint32_t str_ptr;
            if (raw_type & GFX_TYPE_MANAGED) {
                uint32_t managed = G32(value_g + 8);
                str_ptr = managed ? G32(managed) : 0;
            } else {
                str_ptr = G32(value_g + 8);
            }
            const char *s = str_ptr ? GSTR(str_ptr) : NULL;
            if (s) {
                snprintf(out, outlen, "%s", s);
                ok = 1;
            }
        }
    }
    gfx_clean_managed(c, value_g);
    gfree(value_g);
    gfree(path_g);
    return ok;
}

static int ui_read_int_val(CPU *c, uint32_t view, const char *path,
                           int32_t *out) {
    if (!c || !view || !path || !out) return 0;
    uint32_t path_g = guest_strdup(path);
    uint32_t value_g = gmalloc(GFX_VALUE_SIZE);
    if (!path_g || !value_g) {
        if (path_g) gfree(path_g);
        if (value_g) gfree(value_g);
        return 0;
    }
    memset(MEM + value_g, 0, GFX_VALUE_SIZE);
    uint32_t a[2] = { value_g, path_g };
    int ok = 0;
    if (movie_vcall(c, view, GFX_VIEW_GET_VARIABLE, 2, a)) {
        uint32_t raw_type = G32(value_g + 4);
        uint32_t type = raw_type & GFX_TYPE_MASK;
        if (type == GFX_TYPE_NUMBER) {
            double d;
            memcpy(&d, MEM + value_g + 8, sizeof d);
            *out = (int32_t)d;
            ok = 1;
        }
    }
    gfx_clean_managed(c, value_g);
    gfree(value_g);
    gfree(path_g);
    return ok;
}

static void ui_trace_sanitize(const char *src, char *dst, size_t cap) {
    if (!cap) return;
    if (!src) src = "";
    size_t i = 0;
    for (; src[i] && i + 1u < cap; i++) {
        char ch = src[i];
        if (ch == '"') ch = '\'';
        else if (ch == '\r' || ch == '\n') ch = ' ';
        dst[i] = ch;
    }
    dst[i] = '\0';
}

static int ui_parse_leading_int(const char *s, int32_t *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s) return 0;
    *out = (int32_t)v;
    return 1;
}

static void trace_ui_state(CPU *c) {
    static char last_barter[1024];
    static char last_msgbox[512];

    uint32_t bview = find_movie_view("BarterMenu");
    if (!bview) {
        last_barter[0] = 0;
    } else {
        char vendor[256], item[256], confirm[256];
        char vs[128], ps[128];
        int32_t vgold = -1, pgold = -1, fid = 0, cnt = 0, offered = -1;
        if (!ui_read_string_buf(c, bview,
                "_root.Menu_mc.bottomBar.playerInfoCard.VendorGoldLabel.text",
                vendor, sizeof vendor))
            vendor[0] = '\0';
        if (!ui_read_int_val(c, bview, "_root.Menu_mc.bottomBar._vendorGold",
                             &vgold)) {
            if (ui_read_string_buf(c, bview,
                    "_root.Menu_mc.bottomBar.playerInfoCard.VendorGoldValue.text",
                    vs, sizeof vs))
                ui_parse_leading_int(vs, &vgold);
            else
                vgold = -1;
        }
        if (!ui_read_int_val(c, bview, "_root.Menu_mc.bottomBar._playerGold",
                             &pgold)) {
            if (ui_read_string_buf(c, bview,
                    "_root.Menu_mc.bottomBar.playerInfoCard.PlayerGoldValue.text",
                    ps, sizeof ps))
                ui_parse_leading_int(ps, &pgold);
            else
                pgold = -1;
        }
        if (!ui_read_int_val(c, bview,
                "_root.Menu_mc.inventoryLists.itemList.selectedEntry.formId",
                &fid))
            fid = 0;
        if (!ui_read_int_val(c, bview,
                "_root.Menu_mc.inventoryLists.itemList.selectedEntry.count",
                &cnt))
            cnt = 0;
        if (!ui_read_int_val(c, bview,
                "_root.Menu_mc.itemCard._itemInfo.value", &offered)) {
            if (!ui_read_int_val(c, bview,
                    "_root.Menu_mc.inventoryLists.itemList.selectedEntry.infoValue",
                    &offered))
                offered = -1;
        }
        if (!ui_read_string_buf(c, bview,
                "_root.Menu_mc.inventoryLists.itemList.selectedEntry.text",
                item, sizeof item))
            item[0] = '\0';
        if (!ui_read_string_buf(c, bview,
                "_root.Menu_mc.itemCard.MessageText.text",
                confirm, sizeof confirm) &&
            !ui_read_string_buf(c, bview,
                "_root.Menu_mc.itemCardFadeHolder.ItemCard_mc.MessageText.text",
                confirm, sizeof confirm))
            confirm[0] = '\0';
        char svendor[256], sitem[256], sconfirm[256];
        ui_trace_sanitize(vendor, svendor, sizeof svendor);
        ui_trace_sanitize(item, sitem, sizeof sitem);
        ui_trace_sanitize(confirm, sconfirm, sizeof sconfirm);
        char line[1024];
        snprintf(line, sizeof line,
                 "[skse:barter] vendor=\"%s\" vendorGold=%d playerGold=%d formId=%08x count=%d offered=%d item=\"%s\" confirm=\"%s\"",
                 svendor, (int)vgold, (int)pgold, (uint32_t)fid, (int)cnt,
                 (int)offered, sitem, sconfirm);
        if ((svendor[0] || vgold >= 0 || sconfirm[0]) &&
            strcmp(line, last_barter) != 0) {
            fprintf(stderr, "%s\n", line);
            snprintf(last_barter, sizeof last_barter, "%s", line);
        }
    }

    uint32_t mview = find_movie_view("MessageBoxMenu");
    if (!mview) {
        last_msgbox[0] = 0;
    } else {
        char text[256];
        if (!ui_read_string_buf(c, mview,
                "_root.MessageMenu.MessageText.text", text, sizeof text))
            text[0] = '\0';
        char stext[256];
        ui_trace_sanitize(text, stext, sizeof stext);
        if (stext[0]) {
            char line[512];
            snprintf(line, sizeof line, "[skse:msgbox] text=\"%s\"", stext);
            if (strcmp(line, last_msgbox) != 0) {
                fprintf(stderr, "%s\n", line);
                snprintf(last_msgbox, sizeof last_msgbox, "%s", line);
            }
        }
    }
}

void skse_ui_flush(CPU *c) {
    if (!c) return;
    pthread_mutex_lock(&g_cmd_lock);
    UiCommand *cmd = g_cmd_head;
    g_cmd_head = g_cmd_tail = NULL;
    pthread_mutex_unlock(&g_cmd_lock);

    while (cmd) {
        UiCommand *next = cmd->next;
        if (cmd->is_set) process_set(c, cmd);
        else process_invoke(c, cmd);
        ui_command_free(cmd);
        cmd = next;
    }
    if (skse_trace) trace_ui_state(c);
}

static uint32_t ui_get_value(CPU *c, const char *menu, uint32_t source, int kind) {
    if (!menu || !source) return 0;
    uint32_t view = find_movie_view(menu);
    if (!view) return 0;

    uint32_t value_g = gmalloc(GFX_VALUE_SIZE);
    if (!value_g) return 0;
    memset(MEM + value_g, 0, GFX_VALUE_SIZE);

    uint32_t a[2] = { value_g, source };
    uint32_t ret = 0;
    if (movie_vcall(c, view, GFX_VIEW_GET_VARIABLE, 2, a)) {
        uint32_t raw_type = G32(value_g + 4);
        uint32_t type = raw_type & GFX_TYPE_MASK;
        if (kind == 0) { // bool
            if (type == GFX_TYPE_BOOL) ret = MEM[value_g + 8] ? 1u : 0u;
        } else if (kind == 1) { // int
            if (type == GFX_TYPE_NUMBER) {
                double d;
                memcpy(&d, MEM + value_g + 8, sizeof d);
                ret = (uint32_t)(int32_t)d;
            }
        } else if (kind == 2) { // float
            if (type == GFX_TYPE_NUMBER) {
                double d;
                memcpy(&d, MEM + value_g + 8, sizeof d);
                ret = float_to_bits((float)d);
            }
        } else { // string
            if (type == GFX_TYPE_STRING) {
                const char *s = NULL;
                uint32_t str_ptr;
                if (raw_type & GFX_TYPE_MANAGED) {
                    uint32_t managed = G32(value_g + 8);
                    str_ptr = managed ? G32(managed) : 0;
                } else {
                    str_ptr = G32(value_g + 8);
                }
                if (str_ptr) s = GSTR(str_ptr);
                if (s) ret = skse_intern(c, s);
            }
        }
    }
    gfx_clean_managed(c, value_g);
    gfree(value_g);
    return ret;
}

// The SkyUI 5.1 enchanting list occupies more of the stage than the
// vanilla panel. Wrap its hint within the right column. These coordinates
// are relative to the SWF's right-aligned holder, independent of render scale.
void skse_layout_enchanting(CPU *c, uint32_t view) {
    const char *menu = "Crafting Menu";
    if (!view || view != find_movie_view(menu)) return;
    char *width = "_root.Menu.MenuDescriptionHolder.MenuDescription._width";
    uint32_t key = guest_strdup(width);
    if (!key) return;
    int w = (int32_t)ui_get_value(c, menu, key, 1);
    gfree(key);
    if (w < 500 || w > 600) return;
    UiCommand cmd = {.target=width, .menu="Crafting Menu", .one={.kind=UIV_INT,.u=410}};
    process_set(c, &cmd);
    cmd.target = "_root.Menu.MenuDescriptionHolder.MenuDescription._x";
    cmd.one.u = (uint32_t)-484;
    process_set(c, &cmd);
    cmd.target = "_root.Menu.MenuDescriptionHolder.MenuDescription._height";
    cmd.one.u = 180;
    process_set(c, &cmd);
    if (skse_trace) fprintf(stderr,"[skse:layout] enchanting hint width=%d -> 410\n",w);
}

uint32_t skse_ui(CPU *c, const char *fn, const uint32_t *args) {
    if (!fn || !args) return 0;

    if (!strcmp(fn, "IsMenuOpen")) {
        const char *menu = args[0] ? GSTR(args[0]) : NULL;
        return find_movie_view(menu) ? 1u : 0u;
    }
    if (!strcmp(fn, "GetBool")) return ui_get_value(c, GSTR(args[0]), args[1], 0);
    if (!strcmp(fn, "GetInt")) return ui_get_value(c, GSTR(args[0]), args[1], 1);
    if (!strcmp(fn, "GetFloat")) return ui_get_value(c, GSTR(args[0]), args[1], 2);
    if (!strcmp(fn, "GetString")) return ui_get_value(c, GSTR(args[0]), args[1], 3);

    if (!strcmp(fn, "SetBool")) { ui_enqueue_set(args, 0); return 0; }
    if (!strcmp(fn, "SetInt")) { ui_enqueue_set(args, 1); return 0; }
    if (!strcmp(fn, "SetFloat")) { ui_enqueue_set(args, 2); return 0; }
    if (!strcmp(fn, "SetString")) { ui_enqueue_set(args, 3); return 0; }

    if (!strcmp(fn, "InvokeInt")) { ui_enqueue_invoke_one(args, 1); return 0; }
    if (!strcmp(fn, "InvokeBool")) { ui_enqueue_invoke_one(args, 0); return 0; }
    if (!strcmp(fn, "InvokeFloat")) { ui_enqueue_invoke_one(args, 2); return 0; }
    if (!strcmp(fn, "InvokeString")) { ui_enqueue_invoke_one(args, 3); return 0; }
    if (!strcmp(fn, "InvokeIntA")) { ui_enqueue_invoke_array(args, 1); return 0; }
    if (!strcmp(fn, "InvokeBoolA")) { ui_enqueue_invoke_array(args, 0); return 0; }
    if (!strcmp(fn, "InvokeFloatA")) { ui_enqueue_invoke_array(args, 2); return 0; }
    if (!strcmp(fn, "InvokeStringA")) { ui_enqueue_invoke_array(args, 3); return 0; }
    if (!strcmp(fn, "Invoke")) { ui_enqueue_invoke_zero(args); return 0; }

    return 0;
}

#endif // WITH_SKSE
