// SPDX-License-Identifier: GPL-3.0-or-later
// Native SKSE menu/key/control/mod-event subscriptions, input/menu sinks and
// custom save records for Skyrim Classic (TESV 1.9.32.0.8, SKSE 1.7.3 ABI).
#ifdef WITH_SKSE

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "script_bridge.h"
#include "skse_sidecar_format.h"

// Provided by the SKSE core/Papyrus bridge.
extern uint32_t skse_registry;
extern void skse_finish_remap(CPU *,int);
extern uint32_t skse_intern(CPU *c, const char *s);
extern void skse_pack_form(CPU *c, uint32_t result_vmvalue, uint32_t form);
extern void skse_input_event(uint32_t code, const char *control, int down);
extern int skse_trace;

enum {
    // Skyrim 1.9.32.0.8 guest ABI addresses and offsets (SKSE 1.7.3).
    SKSE_DATA_HANDLER_PTR = 0x012E2CB8u,
    SKSE_DATA_HANDLER_MOD_COUNT = 0x69Cu,
    SKSE_DATA_HANDLER_MODS = 0x6A0u,
    SKSE_MODINFO_NAME = 0x20u,
    SKSE_MAX_PLUGINS = SKSE_SIDECAR_MAX_PLUGINS,
    SKSE_MAX_PLUGIN_NAME = SKSE_SIDECAR_MAX_PLUGIN_NAME,
    SKSE_MENU_MANAGER_PTR = 0x012E3548u,
    SKSE_MENU_OPEN_CLOSE_DISPATCHER = 0x04u,
    SKSE_INPUT_EVENT_DISPATCHER_PTR = 0x01B2E724u,
    SKSE_ADD_EVENT_SINK_FN = 0x006E3E30u,

    SKSE_REGISTRY_QUEUE_EVENT_SLOT = 0x23u,
    SKSE_OUTPUT_RESIZE_FN = 0x008C2A70u,
    SKSE_VMVALUE_DESTROY_FN = 0x00C328E0u,
    SKSE_STRING_REF_SET_FN = 0x00A51210u,

    // MenuOpenCloseEvent { BSFixedString menuName; bool opening; }
    SKSE_MENU_EVENT_NAME = 0x00u,
    SKSE_MENU_EVENT_OPENING = 0x04u,
    SKSE_MENU_EVENT_SIZE = 0x08u,

    // InputEvent / ButtonEvent (polymorphic InputEvent is the primary base, IDEvent follows it).
    SKSE_INPUT_DEVICE = 0x04u,
    SKSE_INPUT_TYPE = 0x08u,
    SKSE_INPUT_NEXT = 0x0Cu,
    SKSE_BUTTON_CONTROL_ID = 0x10u,
    SKSE_BUTTON_KEY_MASK = 0x14u,
    SKSE_BUTTON_FLAGS = 0x18u,
    SKSE_BUTTON_TIMER = 0x1Cu,
    SKSE_BUTTON_SIZE = 0x20u,
    SKSE_INPUT_EVENT_BUTTON = 0,
    SKSE_DEVICE_KEYBOARD = 0,
    SKSE_DEVICE_MOUSE = 1,
    SKSE_DEVICE_GAMEPAD = 2,
    SKSE_MOUSE_KEY_BASE = 256u,
    SKSE_GAMEPAD_KEY_BASE = 266u,
    SKSE_MAX_INPUT_KEY = 282u,
    SKSE_MAX_INPUT_EVENTS = 1024u,

    // VMValue / VMValue::Output / IFunctionArguments layouts.
    SKSE_VM_TYPE_NONE = 0u,
    SKSE_VM_TYPE_STRING = 2u,
    SKSE_VM_TYPE_INT = 3u,
    SKSE_VM_TYPE_FLOAT = 4u,
    SKSE_VM_TYPE_BOOL = 5u,
    SKSE_VMVALUE_SIZE = 8u,
    SKSE_OUTPUT_DATA = 0x04u,
    SKSE_OUTPUT_SIZE = 0x0Cu,
    SKSE_OUTPUT_MIN_SIZE = 0x10u,

    // Guest IFunctionArguments object (vtable + magic + count + 4 descriptors + Ref).
    SKSE_ARGS_VPTR = 0x00u,
    SKSE_ARGS_MAGIC_OFF = 0x04u,
    SKSE_ARGS_COUNT_OFF = 0x08u,
    SKSE_ARGS_LIST_OFF = 0x0Cu,
    SKSE_ARGS_DESC_SIZE = 8u,
    SKSE_ARGS_EVENT_REF_OFF = 0x2Cu,
    SKSE_ARGS_SIZE = 0x30u,
    SKSE_ARGS_MAGIC = 0x534B4152u, // 'SKAR'

    SKSE_ARG_STRING = 1u,
    SKSE_ARG_INT = 2u,
    SKSE_ARG_FLOAT = 3u,
    SKSE_ARG_BOOL = 4u,
    SKSE_ARG_FORM = 5u,
    SKSE_MAX_ARGS = 4,
    SKSE_FORM_MIN_SIZE = 0x14u,

    // Bounded registration tables.
    SKSE_MAX_MENUS = SKSE_SIDECAR_MAX_MENUS,
    SKSE_MAX_KEYS = SKSE_SIDECAR_MAX_KEYS,
    SKSE_MAX_CONTROLS = SKSE_SIDECAR_MAX_CONTROLS,
    SKSE_MAX_MODS = SKSE_SIDECAR_MAX_MODS,
    SKSE_MAX_NAME = SKSE_SIDECAR_MAX_NAME,
    SKSE_MAX_DYNAMIC_STR = 1024,

    SKSE_IO_MAGIC = SKSE_SIDECAR_MAGIC,
    SKSE_IO_VERSION_V1 = SKSE_SIDECAR_VERSION_V1,
    SKSE_IO_VERSION = SKSE_SIDECAR_VERSION_V2,
    SKSE_IO_TRAILER = SKSE_SIDECAR_TRAILER
};

typedef struct {
    uint64_t handle;
    char name[SKSE_MAX_NAME];
} SkseMenuReg;

typedef struct {
    uint64_t handle;
    uint32_t key;
} SkseKeyReg;

typedef struct {
    uint64_t handle;
    char name[SKSE_MAX_NAME];
} SkseControlReg;

typedef struct {
    uint64_t handle;
    char event[SKSE_MAX_NAME];
    char callback[SKSE_MAX_NAME];
} SkseModReg;

typedef struct {
    uint8_t mod_index;
    char name[SKSE_MAX_PLUGIN_NAME];
} SksePluginEntry;

static pthread_mutex_t g_event_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_vtable_lock = PTHREAD_MUTEX_INITIALIZER;

static SkseMenuReg g_menus[SKSE_MAX_MENUS];
static SkseKeyReg g_keys[SKSE_MAX_KEYS];
static SkseControlReg g_controls[SKSE_MAX_CONTROLS];
static SkseModReg g_mods[SKSE_MAX_MODS];
static size_t g_menu_count, g_key_count, g_control_count, g_mod_count;
static int g_crafting_open;

// Staging buffers keep a failed load from corrupting live subscriptions.
static SkseMenuReg g_load_menus[SKSE_MAX_MENUS];
static SkseKeyReg g_load_keys[SKSE_MAX_KEYS];
static SkseControlReg g_load_controls[SKSE_MAX_CONTROLS];
static SkseModReg g_load_mods[SKSE_MAX_MODS];
static SksePluginEntry g_io_plugins[SKSE_MAX_PLUGINS];
static SksePluginEntry g_cur_plugins[SKSE_MAX_PLUGINS];

static uint32_t g_args_vtable;
static uint32_t g_menu_sink_vtable;
static uint32_t g_input_sink_vtable;
static uint32_t g_menu_sink;
static uint32_t g_input_sink;
static uint32_t g_menu_dispatcher_added;
static uint32_t g_input_dispatcher_added;

typedef struct {
    uint32_t type;
    uint32_t u;
    const char *str;
} SkseEvArg;

static int guest_ok(uint32_t addr, uint32_t size) {
    return addr >= 0x1000u && size != 0u &&
           (uint64_t)addr + (uint64_t)size <= 0xfff00000ULL;
}

static uint32_t float_bits(float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    return bits;
}

static int copy_host_name(const char *src, char *dst) {
    if (!src) return 0;
    for (size_t i = 0; i < SKSE_MAX_NAME; ++i) {
        char ch = src[i];
        if (!ch) {
            if (i == 0) return 0;
            memcpy(dst, src, i + 1u);
            return 1;
        }
    }
    return 0;
}

static int valid_cstr(const char *s, size_t limit) {
    if (!s) return 0;
    for (size_t i = 0; i < limit; ++i)
        if (!s[i]) return 1;
    return 0;
}

static int guest_cstr_copy(uint32_t addr, char *dst, size_t cap) {
    if (!MEM || !addr || !dst || cap == 0u || !guest_ok(addr, 1u)) return 0;
    for (size_t i = 0; i < cap; ++i) {
        uint32_t p = addr + (uint32_t)i;
        if (!guest_ok(p, 1u)) return 0;
        char ch = (char)MEM[p];
        dst[i] = ch;
        if (ch == '\0') return 1;
    }
    dst[cap - 1u] = '\0';
    return 0;
}

static int host_str_parse_u32(const char *s, uint32_t *out) {
    if (!s || !s[0] || !out) return 0;
    uint64_t v = 0;
    for (size_t i = 0; s[i]; ++i) {
        char ch = s[i];
        if (ch < '0' || ch > '9') return 0;
        v = v * 10u + (uint64_t)(ch - '0');
        if (v > 0xffffffffULL) return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static int name_equal(const char *a, const char *b) {
    return a && b && strcasecmp(a, b) == 0;
}

// ---- IFunctionArguments and sink thunks -------------------------------------

static void args_dtor(CPU *c) {
    RET(c, REG(c, R_ECX), 1);
}

static void args_copy(CPU *c) {
    uint32_t obj = REG(c, R_ECX);
    uint32_t dst = ARG(c, 0);

    if (!guest_ok(obj, SKSE_ARGS_SIZE) ||
        G32(obj + SKSE_ARGS_MAGIC_OFF) != SKSE_ARGS_MAGIC ||
        !guest_ok(dst, SKSE_OUTPUT_MIN_SIZE)) {
        RET(c, 0, 1);
        return;
    }

    uint32_t count = G32(obj + SKSE_ARGS_COUNT_OFF);
    if (count == 0u || count > SKSE_MAX_ARGS) {
        RET(c, 0, 1);
        return;
    }

    uint32_t len = count;
    if (!guest_call_thiscall(c, SKSE_OUTPUT_RESIZE_FN, dst, 1, &len)) {
        RET(c, 0, 1);
        return;
    }

    uint32_t data = G32(dst + SKSE_OUTPUT_DATA);
    uint32_t size = G32(dst + SKSE_OUTPUT_SIZE);
    if (size < count || !guest_ok(data, count * SKSE_VMVALUE_SIZE)) {
        RET(c, 0, 1);
        return;
    }

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t desc = obj + SKSE_ARGS_LIST_OFF + i * SKSE_ARGS_DESC_SIZE;
        uint32_t vm = data + i * SKSE_VMVALUE_SIZE;
        uint32_t type = G32(desc);
        uint32_t value = G32(desc + 4u);

        switch (type) {
            case SKSE_ARG_STRING: {
                if (!value || !guest_ok(value, 1u)) {
                    RET(c, 0, 1);
                    return;
                }
                guest_call_thiscall(c, SKSE_VMVALUE_DESTROY_FN, vm, 0, NULL);
                P32(vm, SKSE_VM_TYPE_STRING);
                P32(vm + 4u, 0u);
                uint32_t str_arg = value;
                guest_call_thiscall(c, SKSE_STRING_REF_SET_FN, vm + 4u, 1, &str_arg);
                uint32_t set = G32(vm + 4u);
                if (!set || !guest_ok(set, 1u)) {
                    P32(vm, SKSE_VM_TYPE_NONE);
                    P32(vm + 4u, 0u);
                    RET(c, 0, 1);
                    return;
                }
                break;
            }
            case SKSE_ARG_INT:
                guest_call_thiscall(c, SKSE_VMVALUE_DESTROY_FN, vm, 0, NULL);
                P32(vm, SKSE_VM_TYPE_INT);
                P32(vm + 4u, value);
                break;
            case SKSE_ARG_FLOAT:
                guest_call_thiscall(c, SKSE_VMVALUE_DESTROY_FN, vm, 0, NULL);
                P32(vm, SKSE_VM_TYPE_FLOAT);
                P32(vm + 4u, value);
                break;
            case SKSE_ARG_BOOL:
                guest_call_thiscall(c, SKSE_VMVALUE_DESTROY_FN, vm, 0, NULL);
                P32(vm, SKSE_VM_TYPE_BOOL);
                P32(vm + 4u, value ? 1u : 0u);
                break;
            case SKSE_ARG_FORM:
                if (value && !guest_ok(value, SKSE_FORM_MIN_SIZE)) {
                    RET(c, 0, 1);
                    return;
                }
                guest_call_thiscall(c, SKSE_VMVALUE_DESTROY_FN, vm, 0, NULL);
                skse_pack_form(c, vm, value);
                break;
            default:
                RET(c, 0, 1);
                return;
        }
    }

    RET(c, 1, 1);
}

static uint32_t ensure_args_vtable(void) {
    pthread_mutex_lock(&g_vtable_lock);
    if (!g_args_vtable) {
        uint32_t tbl = gmalloc(2u * 4u);
        if (tbl) {
            uint32_t dtor = script_thunk_alloc("skse_args_dtor", args_dtor);
            uint32_t copy = script_thunk_alloc("skse_args_copy", args_copy);
            P32(tbl, dtor);
            P32(tbl + 4u, copy);
            g_args_vtable = tbl;
        }
    }
    uint32_t v = g_args_vtable;
    pthread_mutex_unlock(&g_vtable_lock);
    return v;
}

static int args_valid_for_event(CPU *c, uint32_t obj) {
    (void)c;
    return obj && guest_ok(obj, SKSE_ARGS_SIZE) &&
           G32(obj + SKSE_ARGS_MAGIC_OFF) == SKSE_ARGS_MAGIC;
}

// QueueEvent copies its arguments synchronously into VM-owned values.
static void free_args(uint32_t obj) {
    for (uint32_t i=0; i<G32(obj+SKSE_ARGS_COUNT_OFF); ++i) {
        uint32_t desc=obj+SKSE_ARGS_LIST_OFF+i*SKSE_ARGS_DESC_SIZE;
        if (G32(desc)==SKSE_ARG_STRING) gfree(G32(desc+4));
    }
    gfree(obj);
}

static uint32_t build_args_object(CPU *c, const SkseEvArg *args, int nargs) {
    if (!c || !args || nargs < 1 || nargs > SKSE_MAX_ARGS) return 0u;
    uint32_t vtbl = ensure_args_vtable();
    if (!vtbl) return 0u;

    uint32_t obj = gmalloc(SKSE_ARGS_SIZE);
    if (!obj) return 0u;
    P32(obj + SKSE_ARGS_VPTR, vtbl);
    P32(obj + SKSE_ARGS_MAGIC_OFF, SKSE_ARGS_MAGIC);
    P32(obj + SKSE_ARGS_COUNT_OFF, (uint32_t)nargs);

    for (int i = 0; i < nargs; ++i) {
        uint32_t desc = obj + SKSE_ARGS_LIST_OFF + (uint32_t)i * SKSE_ARGS_DESC_SIZE;
        uint32_t type = args[i].type;
        uint32_t value = args[i].u;
        if (type == SKSE_ARG_STRING) {
            const char *s = args[i].str ? args[i].str : "";
            if (!valid_cstr(s, SKSE_MAX_DYNAMIC_STR)) {
                free_args(obj);
                return 0u;
            }
            uint32_t data = gmalloc((uint32_t)strlen(s)+1);
            if (data) strcpy(GSTR(data), s);
            if (!data || !guest_ok(data, 1u)) {
                free_args(obj);
                return 0u;
            }
            value = data;
        } else if (type == SKSE_ARG_FORM) {
            if (value && !guest_ok(value, SKSE_FORM_MIN_SIZE)) {
                free_args(obj);
                return 0u;
            }
        } else if (type != SKSE_ARG_INT && type != SKSE_ARG_FLOAT && type != SKSE_ARG_BOOL) {
            free_args(obj);
            return 0u;
        }
        P32(desc, type);
        P32(desc + 4u, value);
    }
    return obj;
}

static void queue_prepared(CPU *c, uint32_t obj, uint64_t handle, uint32_t event_data) {
    if (!c || !obj || !handle || !event_data || !args_valid_for_event(c, obj)) return;
    if (!guest_ok(event_data, 1u)) return;
    uint32_t reg = skse_registry;
    if (!guest_ok(reg, 4u)) return;
    uint32_t vtbl = G32(reg);
    if (!guest_ok(vtbl, (SKSE_REGISTRY_QUEUE_EVENT_SLOT + 1u) * 4u)) return;
    uint32_t fn = G32(vtbl + SKSE_REGISTRY_QUEUE_EVENT_SLOT * 4u);
    if (!fn) return;

    P32(obj + SKSE_ARGS_EVENT_REF_OFF, event_data);
    uint32_t qargs[4] = {
        (uint32_t)handle,
        (uint32_t)(handle >> 32),
        obj + SKSE_ARGS_EVENT_REF_OFF,
        obj
    };
    guest_call_thiscall(c, fn, reg, 4, qargs);
}

// ---- Registration table helpers --------------------------------------------

static void unregister_all_handle_locked(uint64_t handle) {
    size_t i = 0;
    while (i < g_menu_count) {
        if (g_menus[i].handle == handle) g_menus[i] = g_menus[--g_menu_count];
        else ++i;
    }
    i = 0;
    while (i < g_key_count) {
        if (g_keys[i].handle == handle) g_keys[i] = g_keys[--g_key_count];
        else ++i;
    }
    i = 0;
    while (i < g_control_count) {
        if (g_controls[i].handle == handle) g_controls[i] = g_controls[--g_control_count];
        else ++i;
    }
    i = 0;
    while (i < g_mod_count) {
        if (g_mods[i].handle == handle) g_mods[i] = g_mods[--g_mod_count];
        else ++i;
    }
}

static void add_menu_locked(const char *name, uint64_t handle) {
    for (size_t i = 0; i < g_menu_count; ++i)
        if (g_menus[i].handle == handle && name_equal(g_menus[i].name, name)) return;
    if (g_menu_count >= SKSE_MAX_MENUS) return;
    SkseMenuReg *e = &g_menus[g_menu_count++];
    e->handle = handle;
    memcpy(e->name, name, strlen(name) + 1u);
}

static void remove_menu_locked(const char *name, uint64_t handle) {
    for (size_t i = 0; i < g_menu_count; ++i) {
        if (g_menus[i].handle == handle && name_equal(g_menus[i].name, name)) {
            g_menus[i] = g_menus[--g_menu_count];
            return;
        }
    }
}

static void unregister_all_menus_locked(uint64_t handle) {
    size_t i = 0;
    while (i < g_menu_count) {
        if (g_menus[i].handle == handle) g_menus[i] = g_menus[--g_menu_count];
        else ++i;
    }
}

static void add_key_locked(uint32_t key, uint64_t handle) {
    for (size_t i = 0; i < g_key_count; ++i)
        if (g_keys[i].handle == handle && g_keys[i].key == key) return;
    if (g_key_count >= SKSE_MAX_KEYS) return;
    SkseKeyReg *e = &g_keys[g_key_count++];
    e->handle = handle;
    e->key = key;
}

static void remove_key_locked(uint32_t key, uint64_t handle) {
    for (size_t i = 0; i < g_key_count; ++i) {
        if (g_keys[i].handle == handle && g_keys[i].key == key) {
            g_keys[i] = g_keys[--g_key_count];
            return;
        }
    }
}

static void unregister_all_keys_locked(uint64_t handle) {
    size_t i = 0;
    while (i < g_key_count) {
        if (g_keys[i].handle == handle) g_keys[i] = g_keys[--g_key_count];
        else ++i;
    }
}

static void add_control_locked(const char *name, uint64_t handle) {
    for (size_t i = 0; i < g_control_count; ++i)
        if (g_controls[i].handle == handle && name_equal(g_controls[i].name, name)) return;
    if (g_control_count >= SKSE_MAX_CONTROLS) return;
    SkseControlReg *e = &g_controls[g_control_count++];
    e->handle = handle;
    memcpy(e->name, name, strlen(name) + 1u);
}

static void remove_control_locked(const char *name, uint64_t handle) {
    for (size_t i = 0; i < g_control_count; ++i) {
        if (g_controls[i].handle == handle && name_equal(g_controls[i].name, name)) {
            g_controls[i] = g_controls[--g_control_count];
            return;
        }
    }
}

static void unregister_all_controls_locked(uint64_t handle) {
    size_t i = 0;
    while (i < g_control_count) {
        if (g_controls[i].handle == handle) g_controls[i] = g_controls[--g_control_count];
        else ++i;
    }
}

static void add_mod_locked(const char *event, const char *callback, uint64_t handle) {
    // EventRegistration is ordered by handle within an event: keep the first callback.
    for (size_t i = 0; i < g_mod_count; ++i)
        if (g_mods[i].handle == handle && name_equal(g_mods[i].event, event)) return;
    if (g_mod_count >= SKSE_MAX_MODS) return;
    SkseModReg *e = &g_mods[g_mod_count++];
    e->handle = handle;
    memcpy(e->event, event, strlen(event) + 1u);
    memcpy(e->callback, callback, strlen(callback) + 1u);
}

static void remove_mod_locked(const char *event, uint64_t handle) {
    for (size_t i = 0; i < g_mod_count; ++i) {
        if (g_mods[i].handle == handle && name_equal(g_mods[i].event, event)) {
            g_mods[i] = g_mods[--g_mod_count];
            return;
        }
    }
}

static void unregister_all_mods_locked(uint64_t handle) {
    size_t i = 0;
    while (i < g_mod_count) {
        if (g_mods[i].handle == handle) g_mods[i] = g_mods[--g_mod_count];
        else ++i;
    }
}

static int next_menu(size_t start, const char *name, SkseMenuReg *out, size_t *next) {
    int found = 0;
    pthread_mutex_lock(&g_event_lock);
    for (size_t i = start; i < g_menu_count; ++i) {
        if (g_menus[i].handle && name_equal(g_menus[i].name, name)) {
            *out = g_menus[i];
            *next = i + 1u;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_event_lock);
    return found;
}

static int handle_subscribes_mod_locked(uint64_t handle, const char *event) {
    for (size_t i = 0; i < g_mod_count; ++i)
        if (g_mods[i].handle == handle && name_equal(g_mods[i].event, event)) return 1;
    return 0;
}

static int next_key(size_t start, uint32_t key, SkseKeyReg *out, size_t *next) {
    int found = 0;
    pthread_mutex_lock(&g_event_lock);
    for (size_t i = start; i < g_key_count; ++i) {
        if (g_keys[i].handle && g_keys[i].key == key) {
            if (g_crafting_open &&
                handle_subscribes_mod_locked(g_keys[i].handle, "SKIFM_groupAdd")) {
                if (skse_trace)
                    fprintf(stderr, "[skse:ev] key %u skipped handle=%llx crafting\n",
                            key, (unsigned long long)g_keys[i].handle);
                continue;
            }
            *out = g_keys[i];
            *next = i + 1u;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_event_lock);
    return found;
}

static int next_control(size_t start, const char *name, SkseControlReg *out, size_t *next) {
    int found = 0;
    pthread_mutex_lock(&g_event_lock);
    for (size_t i = start; i < g_control_count; ++i) {
        if (g_controls[i].handle && name_equal(g_controls[i].name, name)) {
            *out = g_controls[i];
            *next = i + 1u;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_event_lock);
    return found;
}

static int next_mod(size_t start, const char *event, SkseModReg *out, size_t *next) {
    int found = 0;
    pthread_mutex_lock(&g_event_lock);
    for (size_t i = start; i < g_mod_count; ++i) {
        if (g_mods[i].handle && name_equal(g_mods[i].event, event)) {
            *out = g_mods[i];
            *next = i + 1u;
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_event_lock);
    return found;
}

// ---- Public registration API -----------------------------------------------

void skse_event_register(CPU *c, const char *fn, uint64_t handle,
                         const char *key, const char *callback, int code) {
    (void)c;
    if (!fn || !handle) return;

    const char *op = fn;
    for (const char *p = fn; *p; ++p)
        if (*p == '.' || *p == ':' || *p == '/') op = p + 1;
    if (!op[0]) return;

    char keybuf[SKSE_MAX_NAME];
    char cbbuf[SKSE_MAX_NAME];
    int has_key = copy_host_name(key, keybuf);
    int has_cb = copy_host_name(callback, cbbuf);
    if (skse_trace)
        fprintf(stderr, "[skse:ev] %s handle=%llx key=%s cb=%s code=%d\n",
                op, (unsigned long long)handle, has_key ? keybuf : "",
                has_cb ? cbbuf : "", code);

    if (strcasecmp(op, "RegisterForMenu") == 0) {
        if (!has_key) return;
        pthread_mutex_lock(&g_event_lock);
        add_menu_locked(keybuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForMenu") == 0) {
        if (!has_key) return;
        pthread_mutex_lock(&g_event_lock);
        remove_menu_locked(keybuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForAllMenus") == 0) {
        pthread_mutex_lock(&g_event_lock);
        unregister_all_menus_locked(handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "RegisterForKey") == 0) {
        if (code < 0) return;
        uint32_t kc = (uint32_t)code;
        if (kc == 0u && has_key) {
            uint32_t parsed;
            if (host_str_parse_u32(keybuf, &parsed)) kc = parsed;
        }
        pthread_mutex_lock(&g_event_lock);
        add_key_locked(kc, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForKey") == 0) {
        if (code < 0) return;
        uint32_t kc = (uint32_t)code;
        if (kc == 0u && has_key) {
            uint32_t parsed;
            if (host_str_parse_u32(keybuf, &parsed)) kc = parsed;
        }
        pthread_mutex_lock(&g_event_lock);
        remove_key_locked(kc, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForAllKeys") == 0) {
        pthread_mutex_lock(&g_event_lock);
        unregister_all_keys_locked(handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "RegisterForControl") == 0) {
        if (!has_key) return;
        pthread_mutex_lock(&g_event_lock);
        add_control_locked(keybuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForControl") == 0) {
        if (!has_key) return;
        pthread_mutex_lock(&g_event_lock);
        remove_control_locked(keybuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForAllControls") == 0) {
        pthread_mutex_lock(&g_event_lock);
        unregister_all_controls_locked(handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "RegisterForModEvent") == 0) {
        if (!has_key || !has_cb) return;
        pthread_mutex_lock(&g_event_lock);
        add_mod_locked(keybuf, cbbuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForModEvent") == 0 ||
               strcasecmp(op, "UnregisterForModEventCallback") == 0) {
        if (!has_key) return;
        pthread_mutex_lock(&g_event_lock);
        remove_mod_locked(keybuf, handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForAllModEvents") == 0 ||
               strcasecmp(op, "UnregisterForAllEvents") == 0) {
        pthread_mutex_lock(&g_event_lock);
        unregister_all_mods_locked(handle);
        pthread_mutex_unlock(&g_event_lock);
    } else if (strcasecmp(op, "UnregisterForAll") == 0) {
        pthread_mutex_lock(&g_event_lock);
        unregister_all_handle_locked(handle);
        pthread_mutex_unlock(&g_event_lock);
    }
}

// ---- Event dispatch --------------------------------------------------------

static void dispatch_menu(CPU *c, const char *menu, int opening) {
    if (!c || !menu || !menu[0]) return;
    if (skse_trace)
        fprintf(stderr, "[skse:ev] menu %s %s\n", menu, opening ? "open" : "close");
    size_t idx = 0;
    SkseMenuReg reg;
    if (!next_menu(0, menu, &reg, &idx)) return;
    const char *event = opening ? "OnMenuOpen" : "OnMenuClose";
    SkseEvArg args[1] = { { SKSE_ARG_STRING, 0u, menu } };
    uint32_t obj = build_args_object(c, args, 1);
    if (!obj) return;
    uint32_t event_data = skse_intern(c, event);
    if (!event_data) { free_args(obj); return; }
    do {
        queue_prepared(c, obj, reg.handle, event_data);
    } while (next_menu(idx, menu, &reg, &idx));
    guest_call_thiscall(c,0xa511b0,obj+SKSE_ARGS_EVENT_REF_OFF,0,NULL);
    free_args(obj);
}

static void dispatch_key(CPU *c, uint32_t code, int down, float timer) {
    if (!c) return;
    if (skse_trace)
        fprintf(stderr, "[skse:ev] key %u %s\n", code, down ? "down" : "up");
    size_t idx = 0;
    SkseKeyReg reg;
    if (!next_key(0, code, &reg, &idx)) return;
    const char *event = down ? "OnKeyDown" : "OnKeyUp";
    SkseEvArg args[2];
    args[0].type = SKSE_ARG_INT;
    args[0].u = code;
    args[0].str = NULL;
    int nargs = 1;
    if (!down) {
        args[1].type = SKSE_ARG_FLOAT;
        args[1].u = float_bits(timer);
        args[1].str = NULL;
        nargs = 2;
    }
    uint32_t obj = build_args_object(c, args, nargs);
    if (!obj) return;
    uint32_t event_data = skse_intern(c, event);
    if (!event_data) { free_args(obj); return; }
    do {
        queue_prepared(c, obj, reg.handle, event_data);
    } while (next_key(idx, code, &reg, &idx));
    guest_call_thiscall(c,0xa511b0,obj+SKSE_ARGS_EVENT_REF_OFF,0,NULL);
    free_args(obj);
}

static void dispatch_control(CPU *c, const char *control, int down, float timer) {
    if (!c || !control || !control[0]) return;
    if (skse_trace)
        fprintf(stderr, "[skse:ev] control %s %s\n", control, down ? "down" : "up");
    size_t idx = 0;
    SkseControlReg reg;
    if (!next_control(0, control, &reg, &idx)) return;
    const char *event = down ? "OnControlDown" : "OnControlUp";
    SkseEvArg args[2];
    args[0].type = SKSE_ARG_STRING;
    args[0].u = 0;
    args[0].str = control;
    int nargs = 1;
    if (!down) {
        args[1].type = SKSE_ARG_FLOAT;
        args[1].u = float_bits(timer);
        args[1].str = NULL;
        nargs = 2;
    }
    uint32_t obj = build_args_object(c, args, nargs);
    if (!obj) return;
    uint32_t event_data = skse_intern(c, event);
    if (!event_data) { free_args(obj); return; }
    do {
        queue_prepared(c, obj, reg.handle, event_data);
    } while (next_control(idx, control, &reg, &idx));
    guest_call_thiscall(c,0xa511b0,obj+SKSE_ARGS_EVENT_REF_OFF,0,NULL);
    free_args(obj);
}

void skse_send_mod(CPU *c, const char *event, const char *str,
                   float number, uint32_t sender) {
    if (!c || !event || !event[0]) return;
    if (!valid_cstr(event, SKSE_MAX_DYNAMIC_STR)) return;
    if (str && !valid_cstr(str, SKSE_MAX_DYNAMIC_STR)) return;
    if (sender && !guest_ok(sender, SKSE_FORM_MIN_SIZE)) return;
    if (skse_trace)
        fprintf(stderr, "[skse:ev] mod %s sender=%x\n", event, sender);

    size_t idx = 0;
    SkseModReg reg;
    if (!next_mod(0, event, &reg, &idx)) return;

    SkseEvArg args[4];
    args[0].type = SKSE_ARG_STRING;
    args[0].u = 0;
    args[0].str = event;
    args[1].type = SKSE_ARG_STRING;
    args[1].u = 0;
    args[1].str = str ? str : "";
    args[2].type = SKSE_ARG_FLOAT;
    args[2].u = float_bits(number);
    args[2].str = NULL;
    args[3].type = SKSE_ARG_FORM;
    args[3].u = sender;
    args[3].str = NULL;

    uint32_t obj = build_args_object(c, args, 4);
    if (!obj) return;

    do {
        uint32_t cb_data = skse_intern(c, reg.callback);
        if (cb_data) {
            queue_prepared(c, obj, reg.handle, cb_data);
            guest_call_thiscall(c,0xa511b0,obj+SKSE_ARGS_EVENT_REF_OFF,0,NULL);
        }
    } while (next_mod(idx, event, &reg, &idx));
    free_args(obj);
}

// ---- Menu and input event sinks --------------------------------------------

static void menu_sink_dtor(CPU *c) {
    RET(c, REG(c, R_ECX), 1);
}

static void menu_sink_event(CPU *c) {
    uint32_t ev = ARG(c, 0);
    if (!guest_ok(ev, SKSE_MENU_EVENT_SIZE)) {
        RET(c, 0, 2);
        return;
    }
    uint32_t name_ptr = G32(ev + SKSE_MENU_EVENT_NAME);
    char name[SKSE_MAX_NAME];
    if (guest_cstr_copy(name_ptr, name, sizeof name)) {
        int opening = MEM[ev + SKSE_MENU_EVENT_OPENING] != 0;
        if (name_equal(name, "Crafting Menu")) {
            pthread_mutex_lock(&g_event_lock);
            g_crafting_open = opening;
            pthread_mutex_unlock(&g_event_lock);
        }
        if (!opening && !strcmp(name,"Journal Menu")) skse_finish_remap(c,-1);
        dispatch_menu(c, name, opening);
    }
    RET(c, 0, 2);
}

static void input_sink_dtor(CPU *c) {
    RET(c, REG(c, R_ECX), 1);
}

static uint32_t gamepad_mask_to_key(uint32_t mask) {
    switch (mask) {
        case 0x0001u: return SKSE_GAMEPAD_KEY_BASE + 0u;
        case 0x0002u: return SKSE_GAMEPAD_KEY_BASE + 1u;
        case 0x0004u: return SKSE_GAMEPAD_KEY_BASE + 2u;
        case 0x0008u: return SKSE_GAMEPAD_KEY_BASE + 3u;
        case 0x0010u: return SKSE_GAMEPAD_KEY_BASE + 4u;
        case 0x0020u: return SKSE_GAMEPAD_KEY_BASE + 5u;
        case 0x0040u: return SKSE_GAMEPAD_KEY_BASE + 6u;
        case 0x0080u: return SKSE_GAMEPAD_KEY_BASE + 7u;
        case 0x0100u: return SKSE_GAMEPAD_KEY_BASE + 8u;
        case 0x0200u: return SKSE_GAMEPAD_KEY_BASE + 9u;
        case 0x1000u: return SKSE_GAMEPAD_KEY_BASE + 10u;
        case 0x2000u: return SKSE_GAMEPAD_KEY_BASE + 11u;
        case 0x4000u: return SKSE_GAMEPAD_KEY_BASE + 12u;
        case 0x8000u: return SKSE_GAMEPAD_KEY_BASE + 13u;
        case 0x0009u: return SKSE_GAMEPAD_KEY_BASE + 14u;
        case 0x000Au: return SKSE_GAMEPAD_KEY_BASE + 15u;
        default: return SKSE_MAX_INPUT_KEY;
    }
}

static void input_sink_event(CPU *c) {
    uint32_t list_ptr = ARG(c, 0);
    if (!guest_ok(list_ptr, 4u)) {
        RET(c, 0, 2);
        return;
    }
    uint32_t event = G32(list_ptr);
    for (uint32_t steps = 0; event && steps < SKSE_MAX_INPUT_EVENTS; ++steps) {
        if (!guest_ok(event, SKSE_BUTTON_SIZE)) break;
        uint32_t base = event;
        uint32_t event_type = G32(event + SKSE_INPUT_TYPE);
        uint32_t next = G32(event + SKSE_INPUT_NEXT);
        if (event_type == SKSE_INPUT_EVENT_BUTTON) {
            uint32_t device = G32(event + SKSE_INPUT_DEVICE);
            uint32_t key_mask = G32(base + SKSE_BUTTON_KEY_MASK);
            uint32_t flags = G32(base + SKSE_BUTTON_FLAGS);
            float timer;
            memcpy(&timer, MEM + base + SKSE_BUTTON_TIMER, sizeof timer);

            uint32_t code;
            if (device == SKSE_DEVICE_MOUSE)
                code = SKSE_MOUSE_KEY_BASE + key_mask;
            else if (device == SKSE_DEVICE_GAMEPAD)
                code = gamepad_mask_to_key(key_mask);
            else
                code = key_mask;

            if (code < SKSE_MAX_INPUT_KEY) {
                uint32_t control_ptr = G32(base + SKSE_BUTTON_CONTROL_ID);
                char control[SKSE_MAX_NAME];
                if (!guest_cstr_copy(control_ptr, control, sizeof control))
                    control[0] = '\0';

                int is_down = flags != 0u && timer == 0.0f;
                int is_up = flags == 0u && timer != 0.0f;
                if (is_down) {
                    skse_finish_remap(c,(int)code);
                    skse_input_event(code, control, 1);
                    dispatch_key(c, code, 1, timer);
                    dispatch_control(c, control, 1, timer);
                } else if (is_up) {
                    skse_input_event(code, control, 0);
                    dispatch_key(c, code, 0, timer);
                    dispatch_control(c, control, 0, timer);
                }
            }
        }
        event = next;
    }
    RET(c, 0, 2);
}

void skse_events_init(CPU *c) {
    if (!c) return;

    uint32_t menu_disp = 0;
    uint32_t input_disp = 0;
    uint32_t mm = G32(SKSE_MENU_MANAGER_PTR);
    if (guest_ok(mm, SKSE_MENU_OPEN_CLOSE_DISPATCHER + 0x30u))
        menu_disp = mm + SKSE_MENU_OPEN_CLOSE_DISPATCHER;
    uint32_t id = G32(SKSE_INPUT_EVENT_DISPATCHER_PTR);
    if (guest_ok(id, 0x40u)) input_disp = id;

    pthread_mutex_lock(&g_vtable_lock);
    if (menu_disp && !g_menu_sink) {
        uint32_t tbl = gmalloc(2u * 4u);
        if (tbl) {
            uint32_t d = script_thunk_alloc("skse_menu_sink_dtor", menu_sink_dtor);
            uint32_t r = script_thunk_alloc("skse_menu_sink_event", menu_sink_event);
            P32(tbl, d);
            P32(tbl + 4u, r);
            uint32_t sink = gmalloc(4u);
            if (sink) {
                P32(sink, tbl);
                g_menu_sink_vtable = tbl;
                g_menu_sink = sink;
            } else {
                gfree(tbl);
            }
        }
    }
    if (input_disp && !g_input_sink) {
        uint32_t tbl = gmalloc(2u * 4u);
        if (tbl) {
            uint32_t d = script_thunk_alloc("skse_input_sink_dtor", input_sink_dtor);
            uint32_t r = script_thunk_alloc("skse_input_sink_event", input_sink_event);
            P32(tbl, d);
            P32(tbl + 4u, r);
            uint32_t sink = gmalloc(4u);
            if (sink) {
                P32(sink, tbl);
                g_input_sink_vtable = tbl;
                g_input_sink = sink;
            } else {
                gfree(tbl);
            }
        }
    }
    uint32_t menu_sink = g_menu_sink;
    uint32_t input_sink = g_input_sink;
    pthread_mutex_unlock(&g_vtable_lock);

    if (menu_disp && menu_sink && g_menu_dispatcher_added != menu_disp) {
        uint32_t arg = menu_sink;
        guest_call_thiscall(c, SKSE_ADD_EVENT_SINK_FN, menu_disp, 1, &arg);
        g_menu_dispatcher_added = menu_disp;
    }
    if (input_disp && input_sink && g_input_dispatcher_added != input_disp) {
        uint32_t arg = input_sink;
        guest_call_thiscall(c, SKSE_ADD_EVENT_SINK_FN, input_disp, 1, &arg);
        g_input_dispatcher_added = input_disp;
    }
}

// ---- Reset and custom save/load records ------------------------------------

void skse_events_reset(void) {
    pthread_mutex_lock(&g_event_lock);
    g_menu_count = 0;
    g_key_count = 0;
    g_control_count = 0;
    g_mod_count = 0;
    g_crafting_open = 0;
    pthread_mutex_unlock(&g_event_lock);
}

static int io_bytes(FILE *fp, void *p, size_t n, int writing) {
    if (!n) return 1;
    return writing ? (fwrite(p, 1, n, fp) == n) : (fread(p, 1, n, fp) == n);
}

static int io_u32(FILE *fp, uint32_t *v, int writing) {
    uint8_t b[4];
    if (writing) {
        b[0] = (uint8_t)(*v);
        b[1] = (uint8_t)(*v >> 8);
        b[2] = (uint8_t)(*v >> 16);
        b[3] = (uint8_t)(*v >> 24);
        return io_bytes(fp, b, sizeof b, 1);
    }
    if (!io_bytes(fp, b, sizeof b, 0)) return 0;
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) |
         ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 1;
}

static int io_u64(FILE *fp, uint64_t *v, int writing) {
    uint8_t b[8];
    if (writing) {
        for (int i = 0; i < 8; ++i) b[i] = (uint8_t)(*v >> (8 * i));
        return io_bytes(fp, b, sizeof b, 1);
    }
    if (!io_bytes(fp, b, sizeof b, 0)) return 0;
    uint64_t out = 0;
    for (int i = 0; i < 8; ++i) out |= (uint64_t)b[i] << (8 * i);
    *v = out;
    return 1;
}

static int io_u16(FILE *fp, uint16_t *v, int writing) {
    uint8_t b[2];
    if (writing) {
        b[0] = (uint8_t)(*v);
        b[1] = (uint8_t)(*v >> 8);
        return io_bytes(fp, b, sizeof b, 1);
    }
    if (!io_bytes(fp, b, sizeof b, 0)) return 0;
    *v = (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
    return 1;
}

static int io_u8(FILE *fp, uint8_t *v, int writing) {
    return io_bytes(fp, v, 1u, writing);
}

static int io_str(FILE *fp, char *s, size_t max_buf, int writing) {
    if (writing) {
        size_t len = strlen(s);
        if (len == 0u || len >= max_buf) return 0;
        uint16_t n = (uint16_t)len;
        if (!io_u16(fp, &n, 1)) return 0;
        return io_bytes(fp, s, len, 1);
    }
    uint16_t n = 0;
    if (!io_u16(fp, &n, 0) || n == 0u || (size_t)n >= max_buf) return 0;
    if (!io_bytes(fp, s, n, 0)) return 0;
    if (memchr(s, '\0', n) != NULL) return 0;
    s[n] = '\0';
    return 1;
}

static int io_name(FILE *fp, char *s, int writing) {
    return io_str(fp, s, SKSE_MAX_NAME, writing);
}

static int current_plugin_table(uint32_t *mods, uint32_t *count) {
    if (!MEM) return 0;
    uint32_t dh = G32(SKSE_DATA_HANDLER_PTR);
    if (!guest_ok(dh, SKSE_DATA_HANDLER_MOD_COUNT + 4u)) return 0;
    uint32_t n = G32(dh + SKSE_DATA_HANDLER_MOD_COUNT);
    if (n == 0u || n > SKSE_MAX_PLUGINS) return 0;
    uint32_t table = dh + SKSE_DATA_HANDLER_MODS;
    if (!guest_ok(table, n * 4u)) return 0;
    *mods = table;
    *count = n;
    return 1;
}

static int current_plugin_name(uint32_t mods, uint32_t slot, char *name) {
    uint32_t mod = G32(mods + slot * 4u);
    return guest_ok(mod, SKSE_MODINFO_NAME + 1u) &&
           guest_cstr_copy(mod + SKSE_MODINFO_NAME, name, SKSE_MAX_PLUGIN_NAME) &&
           name[0];
}

uint32_t skse_get_mod_by_name(uint32_t guest_name) {
    char requested[SKSE_MAX_PLUGIN_NAME];
    if (!MEM || !guest_cstr_copy(guest_name, requested, sizeof requested) ||
        !requested[0])
        return 255u;
    uint32_t mods, count;
    if (!current_plugin_table(&mods, &count)) return 255u;
    for (uint32_t i = 0; i < count; ++i) {
        char name[SKSE_MAX_PLUGIN_NAME];
        if (current_plugin_name(mods, i, name) && !strcasecmp(name, requested))
            return i;
    }
    return 255u;
}

static size_t read_current_plugins(SksePluginEntry *out) {
    uint32_t mods, count;
    if (!current_plugin_table(&mods, &count)) return 0;
    size_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        char name[SKSE_MAX_PLUGIN_NAME];
        if (!current_plugin_name(mods, i, name)) continue;
        out[n].mod_index = (uint8_t)i;
        memcpy(out[n].name, name, strlen(name) + 1u);
        ++n;
    }
    return n;
}

static int remap_handle(uint64_t h, const int16_t mod_map[256], uint64_t *out,
                        size_t *remapped, size_t *dropped) {
    uint8_t old_mod = (uint8_t)((uint32_t)h >> 24);
    int16_t new_mod = mod_map[old_mod];
    if (new_mod < 0) {
        (*dropped)++;
        return 0;
    }
    uint64_t nh = (h & 0xFFFFFFFF00FFFFFFULL) | ((uint64_t)(uint8_t)new_mod << 24);
    if ((uint8_t)new_mod != old_mod) (*remapped)++;
    *out = nh;
    return 1;
}

void skse_events_io(FILE *fp, int writing) {
    if (!fp) return;
    int ok = 0;
    size_t saved_plugins = 0, remapped_handles = 0, dropped_handles = 0;
    int did_remap = 0;
    pthread_mutex_lock(&g_event_lock);

    if (writing) {
        uint32_t magic = SKSE_IO_MAGIC, version = SKSE_IO_VERSION;
        if (!io_u32(fp, &magic, 1) || !io_u32(fp, &version, 1)) goto out;

        saved_plugins = read_current_plugins(g_io_plugins);
        uint32_t pn = (uint32_t)saved_plugins;
        if (!io_u32(fp, &pn, 1)) goto out;
        for (size_t i = 0; i < saved_plugins; ++i) {
            uint8_t idx = g_io_plugins[i].mod_index;
            if (!io_u8(fp, &idx, 1) ||
                !io_str(fp, g_io_plugins[i].name, SKSE_MAX_PLUGIN_NAME, 1)) goto out;
        }

        uint32_t n = (uint32_t)g_menu_count;
        if (!io_u32(fp, &n, 1)) goto out;
        for (size_t i = 0; i < g_menu_count; ++i) {
            if (!io_u64(fp, &g_menus[i].handle, 1) ||
                !io_name(fp, g_menus[i].name, 1)) goto out;
        }
        n = (uint32_t)g_key_count;
        if (!io_u32(fp, &n, 1)) goto out;
        for (size_t i = 0; i < g_key_count; ++i) {
            if (!io_u64(fp, &g_keys[i].handle, 1) ||
                !io_u32(fp, &g_keys[i].key, 1)) goto out;
        }
        n = (uint32_t)g_control_count;
        if (!io_u32(fp, &n, 1)) goto out;
        for (size_t i = 0; i < g_control_count; ++i) {
            if (!io_u64(fp, &g_controls[i].handle, 1) ||
                !io_name(fp, g_controls[i].name, 1)) goto out;
        }
        n = (uint32_t)g_mod_count;
        if (!io_u32(fp, &n, 1)) goto out;
        for (size_t i = 0; i < g_mod_count; ++i) {
            if (!io_u64(fp, &g_mods[i].handle, 1) ||
                !io_name(fp, g_mods[i].event, 1) ||
                !io_name(fp, g_mods[i].callback, 1)) goto out;
        }
        uint32_t trailer = SKSE_IO_TRAILER;
        if (!io_u32(fp, &trailer, 1)) goto out;
        ok = 1;
    } else {
        uint32_t magic = 0, version = 0;
        if (!io_u32(fp, &magic, 0) || magic != SKSE_IO_MAGIC ||
            !io_u32(fp, &version, 0) ||
            (version != SKSE_IO_VERSION_V1 && version != SKSE_IO_VERSION)) goto out;

        if (version == SKSE_IO_VERSION) {
            uint32_t pn = 0;
            if (!io_u32(fp, &pn, 0) || pn > SKSE_MAX_PLUGINS) goto out;
            uint8_t seen[SKSE_MAX_PLUGINS];
            memset(seen, 0, sizeof seen);
            saved_plugins = pn;
            for (size_t i = 0; i < saved_plugins; ++i) {
                uint8_t idx = 0;
                if (!io_u8(fp, &idx, 0) || idx >= SKSE_MAX_PLUGINS || seen[idx])
                    goto out;
                seen[idx] = 1;
                if (!io_str(fp, g_io_plugins[i].name, SKSE_MAX_PLUGIN_NAME, 0))
                    goto out;
                g_io_plugins[i].mod_index = idx;
            }
        }

        size_t mn = 0, kn = 0, cn = 0, modn = 0;
        uint32_t n = 0;
        if (!io_u32(fp, &n, 0) || n > SKSE_MAX_MENUS) goto out;
        mn = n;
        for (size_t i = 0; i < mn; ++i) {
            uint64_t h = 0;
            if (!io_u64(fp, &h, 0) || !h ||
                !io_name(fp, g_load_menus[i].name, 0)) goto out;
            g_load_menus[i].handle = h;
        }
        if (!io_u32(fp, &n, 0) || n > SKSE_MAX_KEYS) goto out;
        kn = n;
        for (size_t i = 0; i < kn; ++i) {
            uint64_t h = 0;
            uint32_t k = 0;
            if (!io_u64(fp, &h, 0) || !h || !io_u32(fp, &k, 0)) goto out;
            g_load_keys[i].handle = h;
            g_load_keys[i].key = k;
        }
        if (!io_u32(fp, &n, 0) || n > SKSE_MAX_CONTROLS) goto out;
        cn = n;
        for (size_t i = 0; i < cn; ++i) {
            uint64_t h = 0;
            if (!io_u64(fp, &h, 0) || !h ||
                !io_name(fp, g_load_controls[i].name, 0)) goto out;
            g_load_controls[i].handle = h;
        }
        if (!io_u32(fp, &n, 0) || n > SKSE_MAX_MODS) goto out;
        modn = n;
        for (size_t i = 0; i < modn; ++i) {
            uint64_t h = 0;
            if (!io_u64(fp, &h, 0) || !h ||
                !io_name(fp, g_load_mods[i].event, 0) ||
                !io_name(fp, g_load_mods[i].callback, 0)) goto out;
            g_load_mods[i].handle = h;
        }
        uint32_t trailer = 0;
        if (!io_u32(fp, &trailer, 0) || trailer != SKSE_IO_TRAILER) goto out;
        if (fgetc(fp) != EOF) goto out;

        int16_t mod_map[256];
        if (version == SKSE_IO_VERSION && saved_plugins > 0) {
            size_t cur_plugins = read_current_plugins(g_cur_plugins);
            if (cur_plugins > 0) {
                did_remap = 1;
                for (int i = 0; i < 255; ++i) mod_map[i] = -1;
                mod_map[255] = 0xFF;
                for (size_t i = 0; i < saved_plugins; ++i) {
                    for (size_t j = 0; j < cur_plugins; ++j) {
                        if (name_equal(g_io_plugins[i].name, g_cur_plugins[j].name)) {
                            mod_map[g_io_plugins[i].mod_index] = g_cur_plugins[j].mod_index;
                            break;
                        }
                    }
                }
            }
        }

        if (did_remap) {
            g_menu_count = 0;
            g_key_count = 0;
            g_control_count = 0;
            g_mod_count = 0;
            for (size_t i = 0; i < mn; ++i) {
                uint64_t nh = 0;
                if (remap_handle(g_load_menus[i].handle, mod_map, &nh,
                                 &remapped_handles, &dropped_handles))
                    add_menu_locked(g_load_menus[i].name, nh);
            }
            for (size_t i = 0; i < kn; ++i) {
                uint64_t nh = 0;
                if (remap_handle(g_load_keys[i].handle, mod_map, &nh,
                                 &remapped_handles, &dropped_handles))
                    add_key_locked(g_load_keys[i].key, nh);
            }
            for (size_t i = 0; i < cn; ++i) {
                uint64_t nh = 0;
                if (remap_handle(g_load_controls[i].handle, mod_map, &nh,
                                 &remapped_handles, &dropped_handles))
                    add_control_locked(g_load_controls[i].name, nh);
            }
            for (size_t i = 0; i < modn; ++i) {
                uint64_t nh = 0;
                if (remap_handle(g_load_mods[i].handle, mod_map, &nh,
                                 &remapped_handles, &dropped_handles))
                    add_mod_locked(g_load_mods[i].event, g_load_mods[i].callback, nh);
            }
        } else {
            memcpy(g_menus, g_load_menus, mn * sizeof g_menus[0]);
            memcpy(g_keys, g_load_keys, kn * sizeof g_keys[0]);
            memcpy(g_controls, g_load_controls, cn * sizeof g_controls[0]);
            memcpy(g_mods, g_load_mods, modn * sizeof g_mods[0]);
            g_menu_count = mn;
            g_key_count = kn;
            g_control_count = cn;
            g_mod_count = modn;
        }
        ok = 1;
    }

out:
    if (skse_trace) {
        if (ok) {
            fprintf(stderr, "[skse:ev] %s menus=%zu keys=%zu controls=%zu mods=%zu\n",
                    writing ? "saved" : "loaded",
                    g_menu_count, g_key_count, g_control_count, g_mod_count);
            if (!writing) {
                fprintf(stderr, "[skse:ev] loaded_keys ");
                if (!g_key_count) fprintf(stderr, "none");
                for (size_t i = 0; i < g_key_count; ++i)
                    fprintf(stderr, "%s%u", i ? "," : "", g_keys[i].key);
                fputc('\n', stderr);
                if (did_remap && (remapped_handles || dropped_handles))
                    fprintf(stderr, "[skse:ev] remapped plugins=%zu handles=%zu dropped=%zu\n",
                            saved_plugins, remapped_handles, dropped_handles);
            }
        } else if (!writing)
            fprintf(stderr, "[skse:ev] rejected malformed sidecar\n");
    }
    pthread_mutex_unlock(&g_event_lock);
}

#endif // WITH_SKSE
