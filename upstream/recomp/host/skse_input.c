// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef WITH_SKSE
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include "script_bridge.h"

// Skyrim 1.9.32.0.8 guest addresses/layouts used by the native SKSE input bridge.
enum {
    SKSE_INPUT_MANAGER_PTR = 0x012E7458u,
    SKSE_UI_MANAGER_PTR = 0x012E35E4u,
    SKSE_INPUT_CONTEXT_OFFSET = 0x34u,
    SKSE_INPUT_ALLOW_TEXT_OFFSET = 0x98u,
    SKSE_INPUT_CONTEXT_COUNT = 17,

    SKSE_DEVICE_KEYBOARD = 0,
    SKSE_DEVICE_MOUSE = 1,
    SKSE_DEVICE_GAMEPAD = 2,

    SKSE_MOUSE_BUTTON_BASE = 256,
    SKSE_GAMEPAD_BASE = 266,
    SKSE_MACRO_MAX = 282,

    // tArray<Mapping> offsets within InputContext.
    SKSE_MAP_KEYBOARD = 0x00,
    SKSE_MAP_MOUSE = 0x0C,
    SKSE_MAP_GAMEPAD = 0x18,
    // tArray layout: entries at +0, capacity at +4, count at +8.
    SKSE_ARRAY_COUNT = 0x08,
    SKSE_MAPPING_SIZE = 0x10,
    SKSE_MAPPING_NAME = 0x00,
    SKSE_MAPPING_BUTTON = 0x04,

    SKSE_UNBOUND = 0xFF,

    // GameMenus / StringCache members used for opening and closing menus.
    SKSE_UIMANAGER_ADD_MESSAGE = 0x00431B00u,
    SKSE_STRING_REF_CTOR = 0x00A511C0u,
    SKSE_STRING_REF_RELEASE = 0x00A511B0u,
    SKSE_UI_MESSAGE_OPEN = 1,
    SKSE_UI_MESSAGE_CLOSE = 3,
};

static pthread_mutex_t g_last_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_last_key[2];
static char g_last_control[2][256];

static uint32_t gamepad_mask_to_code(uint32_t mask) {
    switch (mask) {
    case 0x0001u: return SKSE_GAMEPAD_BASE + 0u;   // D-pad up
    case 0x0002u: return SKSE_GAMEPAD_BASE + 1u;   // D-pad down
    case 0x0004u: return SKSE_GAMEPAD_BASE + 2u;   // D-pad left
    case 0x0008u: return SKSE_GAMEPAD_BASE + 3u;   // D-pad right
    case 0x0010u: return SKSE_GAMEPAD_BASE + 4u;   // Start
    case 0x0020u: return SKSE_GAMEPAD_BASE + 5u;   // Back
    case 0x0040u: return SKSE_GAMEPAD_BASE + 6u;   // Left stick
    case 0x0080u: return SKSE_GAMEPAD_BASE + 7u;   // Right stick
    case 0x0100u: return SKSE_GAMEPAD_BASE + 8u;   // Left shoulder
    case 0x0200u: return SKSE_GAMEPAD_BASE + 9u;   // Right shoulder
    case 0x1000u: return SKSE_GAMEPAD_BASE + 10u;  // A
    case 0x2000u: return SKSE_GAMEPAD_BASE + 11u;  // B
    case 0x4000u: return SKSE_GAMEPAD_BASE + 12u;  // X
    case 0x8000u: return SKSE_GAMEPAD_BASE + 13u;  // Y
    case 0x0009u: return SKSE_GAMEPAD_BASE + 14u;  // Left trigger
    case 0x000Au: return SKSE_GAMEPAD_BASE + 15u;  // Right trigger
    default: return SKSE_MACRO_MAX;
    }
}

static uint32_t gamepad_code_to_mask(uint32_t code) {
    switch (code) {
    case SKSE_GAMEPAD_BASE + 0u: return 0x0001u;
    case SKSE_GAMEPAD_BASE + 1u: return 0x0002u;
    case SKSE_GAMEPAD_BASE + 2u: return 0x0004u;
    case SKSE_GAMEPAD_BASE + 3u: return 0x0008u;
    case SKSE_GAMEPAD_BASE + 4u: return 0x0010u;
    case SKSE_GAMEPAD_BASE + 5u: return 0x0020u;
    case SKSE_GAMEPAD_BASE + 6u: return 0x0040u;
    case SKSE_GAMEPAD_BASE + 7u: return 0x0080u;
    case SKSE_GAMEPAD_BASE + 8u: return 0x0100u;
    case SKSE_GAMEPAD_BASE + 9u: return 0x0200u;
    case SKSE_GAMEPAD_BASE + 10u: return 0x1000u;
    case SKSE_GAMEPAD_BASE + 11u: return 0x2000u;
    case SKSE_GAMEPAD_BASE + 12u: return 0x4000u;
    case SKSE_GAMEPAD_BASE + 13u: return 0x8000u;
    case SKSE_GAMEPAD_BASE + 14u: return 0x0009u;
    case SKSE_GAMEPAD_BASE + 15u: return 0x000Au;
    default: return SKSE_UNBOUND;
    }
}

static uint32_t input_map_array_offset(int device) {
    if (device == SKSE_DEVICE_MOUSE) return SKSE_MAP_MOUSE;
    if (device == SKSE_DEVICE_GAMEPAD) return SKSE_MAP_GAMEPAD;
    return SKSE_MAP_KEYBOARD;
}

static uint32_t input_context(uint32_t manager, int context) {
    if (!manager || context < 0 || context >= SKSE_INPUT_CONTEXT_COUNT)
        return 0;
    return G32(manager + SKSE_INPUT_CONTEXT_OFFSET + 4u * (uint32_t)context);
}

void skse_input_event(uint32_t code, const char *control, int down) {
    int slot = down ? 1 : 0;
    pthread_mutex_lock(&g_last_lock);
    g_last_key[slot] = code;
    if (control) {
        size_t len = strlen(control);
        if (len >= sizeof g_last_control[slot])
            len = sizeof g_last_control[slot] - 1u;
        memcpy(g_last_control[slot], control, len);
        g_last_control[slot][len] = '\0';
    } else {
        g_last_control[slot][0] = '\0';
    }
    pthread_mutex_unlock(&g_last_lock);
}

int skse_last_key(int down) {
    int slot = down ? 1 : 0;
    pthread_mutex_lock(&g_last_lock);
    uint32_t key = g_last_key[slot];
    pthread_mutex_unlock(&g_last_lock);
    return (int)key;
}

void skse_last_control(int down, char *out, size_t cap) {
    if (!out || cap == 0)
        return;
    int slot = down ? 1 : 0;
    pthread_mutex_lock(&g_last_lock);
    size_t len = strlen(g_last_control[slot]);
    if (len >= cap)
        len = cap - 1u;
    memcpy(out, g_last_control[slot], len);
    out[len] = '\0';
    pthread_mutex_unlock(&g_last_lock);
}

int skse_mapped_key(CPU *c, const char *control, int device, int context) {
    (void)c;
    if (!control)
        return -1;

    uint32_t manager = G32(SKSE_INPUT_MANAGER_PTR);
    uint32_t ctx = input_context(manager, context);
    if (!ctx)
        return -1;

    uint32_t arr = ctx + input_map_array_offset(device);
    uint32_t entries = G32(arr);
    uint32_t count = G32(arr + SKSE_ARRAY_COUNT);
    if (!entries)
        return -1;

    uint32_t key = SKSE_UNBOUND;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t mapping = entries + i * SKSE_MAPPING_SIZE;
        uint32_t name_ptr = G32(mapping + SKSE_MAPPING_NAME);
        const char *name = name_ptr ? GSTR(name_ptr) : NULL;
        if (name && strcmp(name, control) == 0) {
            key = G32(mapping + SKSE_MAPPING_BUTTON);
            break;
        }
    }
    if (key == SKSE_UNBOUND)
        return -1;

    if (device == SKSE_DEVICE_MOUSE)
        return (int)(key + (uint32_t)SKSE_MOUSE_BUTTON_BASE);
    if (device == SKSE_DEVICE_GAMEPAD) {
        uint32_t mapped = gamepad_mask_to_code(key);
        return mapped != SKSE_MACRO_MAX ? (int)mapped : -1;
    }
    return (int)key;
}

const char *skse_mapped_control(CPU *c, int code) {
    (void)c;
    if (code < 0 || code >= SKSE_MACRO_MAX)
        return NULL;

    int device;
    uint32_t button;
    if (code >= SKSE_GAMEPAD_BASE) {
        device = SKSE_DEVICE_GAMEPAD;
        button = gamepad_code_to_mask((uint32_t)code);
        if (button == SKSE_UNBOUND)
            return NULL;
    } else if (code >= SKSE_MOUSE_BUTTON_BASE) {
        device = SKSE_DEVICE_MOUSE;
        button = (uint32_t)(code - SKSE_MOUSE_BUTTON_BASE);
    } else {
        device = SKSE_DEVICE_KEYBOARD;
        button = (uint32_t)code;
    }
    if (button == SKSE_UNBOUND)
        return NULL;

    uint32_t manager = G32(SKSE_INPUT_MANAGER_PTR);
    uint32_t ctx = input_context(manager, 0);
    if (!ctx)
        return NULL;

    uint32_t arr = ctx + input_map_array_offset(device);
    uint32_t entries = G32(arr);
    uint32_t count = G32(arr + SKSE_ARRAY_COUNT);
    if (!entries)
        return NULL;

    for (uint32_t i = 0; i < count; i++) {
        uint32_t mapping = entries + i * SKSE_MAPPING_SIZE;
        if (G32(mapping + SKSE_MAPPING_BUTTON) == button) {
            uint32_t name_ptr = G32(mapping + SKSE_MAPPING_NAME);
            return name_ptr ? GSTR(name_ptr) : NULL;
        }
    }
    return NULL;
}

void skse_allow_text(CPU *c, int allow) {
    (void)c;
    uint32_t manager = G32(SKSE_INPUT_MANAGER_PTR);
    if (!manager)
        return;
    uint32_t addr = manager + SKSE_INPUT_ALLOW_TEXT_OFFSET;
    uint8_t count = MEM[addr];
    if (allow) {
        if (count != 0xFFu)
            count++;
    } else {
        if (count != 0)
            count--;
    }
    MEM[addr] = count;
}

void skse_open_menu(CPU *c, const char *name, int open) {
    if (!c || !name)
        return;
    uint32_t ui = G32(SKSE_UI_MANAGER_PTR);
    if (!ui)
        return;

    size_t len = strlen(name) + 1u;
    uint32_t name_guest = gmalloc((uint32_t)len);
    uint32_t ref = gmalloc(4u);
    if (!name_guest || !ref) {
        if (name_guest) gfree(name_guest);
        if (ref) gfree(ref);
        return;
    }
    memcpy(MEM + name_guest, name, len);

    uint32_t ctor_arg = name_guest;
    guest_call_thiscall(c, SKSE_STRING_REF_CTOR, ref, 1, &ctor_arg);

    uint32_t msg_args[3] = {
        ref,
        (uint32_t)(open ? SKSE_UI_MESSAGE_OPEN : SKSE_UI_MESSAGE_CLOSE),
        0u,
    };
    guest_call_thiscall(c, SKSE_UIMANAGER_ADD_MESSAGE, ui, 3, msg_args);

    guest_call_thiscall(c, SKSE_STRING_REF_RELEASE, ref, 0, NULL);
    gfree(ref);
    gfree(name_guest);
}
#endif
