// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef WITH_FOSE
#include <stdint.h>
#include "fose_input.h"
#include "input.h"

// Script-override entry points in input.c (not all are in input.h).
void input_set_scancode_disabled(int sc, int disabled);
int input_is_script_held(int sc);
void input_script_tap_scancode(int sc);
void input_script_hold_scancode(int sc);
void input_script_release_scancode(int sc);

enum {
    FOSE_KEY_UNBOUND = 255,
    FOSE_MOUSE_BASE = 256,
    FOSE_MOUSE_BUTTONS = 8,
};

// Keyboard DIK 1..254 and mouse buttons 256..263.  0 is reserved and 255 is
// the unbound sentinel, so neither is ever passed into input.c.
static int valid_scancode(uint32_t sc) {
    return (sc >= 1 && sc <= 254) ||
           (sc >= FOSE_MOUSE_BASE &&
            sc < FOSE_MOUSE_BASE + FOSE_MOUSE_BUTTONS);
}

static int key_down(int sc) {
    if (sc >= 0 && sc < 256) {
        uint8_t state[256];
        input_keyboard_state(state);
        return state[sc] != 0 || input_is_script_held(sc);
    }
    if (sc >= 256 && sc < 264) {
        uint8_t state[8];
        input_mouse_buttons(state);
        return state[sc - 256] != 0 || input_is_script_held(sc);
    }
    return 0;
}

static int scancode_down(uint32_t sc) {
    return valid_scancode(sc) && key_down((int)sc);
}

static int kb_binding(const uint8_t *keys, unsigned count, uint32_t ctrl) {
    if (!keys || ctrl >= count) return -1;
    uint8_t k = keys[ctrl];
    return k == FOSE_KEY_UNBOUND ? -1 : (int)k;
}

static int mouse_binding(const uint8_t *mouse, unsigned count, uint32_t ctrl) {
    if (!mouse || ctrl >= count) return -1;
    uint8_t b = mouse[ctrl];
    return b < FOSE_MOUSE_BUTTONS ? (int)b : -1;
}

static double num_keys_pressed(void) {
    uint8_t state[256];
    input_keyboard_state(state);
    double n = 0.0;
    for (int i = 1; i <= 254; i++)
        if (state[i] || input_is_script_held(i)) n += 1.0;
    return n;
}

static double num_mouse_buttons_pressed(void) {
    uint8_t state[8];
    input_mouse_buttons(state);
    double n = 0.0;
    for (int i = 0; i < FOSE_MOUSE_BUTTONS; i++)
        if (state[i] || input_is_script_held(FOSE_MOUSE_BASE + i)) n += 1.0;
    return n;
}

static double nth_key_pressed(uint32_t nth) {
    if ((int32_t)nth < 0) return -1.0;
    uint8_t state[256];
    input_keyboard_state(state);
    unsigned seen = 0;
    for (int i = 1; i <= 254; i++) {
        if (state[i] || input_is_script_held(i)) {
            if (seen == nth) return (double)i;
            seen++;
        }
    }
    return -1.0;
}

static double nth_mouse_button_pressed(uint32_t nth) {
    if ((int32_t)nth < 0) return -1.0;
    uint8_t state[8];
    input_mouse_buttons(state);
    unsigned seen = 0;
    for (int i = 0; i < FOSE_MOUSE_BUTTONS; i++) {
        if (state[i] || input_is_script_held(FOSE_MOUSE_BASE + i)) {
            if (seen == nth) return (double)(FOSE_MOUSE_BASE + i);
            seen++;
        }
    }
    return -1.0;
}

static int is_control_pressed(uint32_t ctrl, const uint8_t *keys,
                              const uint8_t *mouse, unsigned count) {
    if (ctrl >= count) return 0;
    int kb = kb_binding(keys, count, ctrl);
    if (kb >= 0 && scancode_down((uint32_t)kb)) return 1;
    int mb = mouse_binding(mouse, count, ctrl);
    if (mb >= 0) return scancode_down((uint32_t)(FOSE_MOUSE_BASE + mb));
    return 0;
}

static int set_control(uint32_t ctrl, uint32_t key, uint8_t *keys,
                       unsigned count) {
    if (!keys || ctrl >= count) return 0;
    int new_key;
    if (key == FOSE_KEY_UNBOUND || key == UINT32_MAX)
        new_key = FOSE_KEY_UNBOUND;
    else if (key >= 1 && key <= 254)
        new_key = (int)key;
    else
        return 0;

    uint8_t old_key = keys[ctrl];
    keys[ctrl] = (uint8_t)new_key;
    if (new_key == FOSE_KEY_UNBOUND) return 1;
    // Swap with the control that already owns the requested key.  Never treat
    // the unbound sentinel as a binding to steal.
    for (unsigned i = 0; i < count; i++) {
        if (i != ctrl && keys[i] == (uint8_t)new_key) {
            keys[i] = old_key;
            break;
        }
    }
    return 1;
}

double fose_input(uint32_t opcode, uint32_t a, uint32_t b,
                  uint8_t *keys, uint8_t *mouse, unsigned count) {
    switch (opcode) {
    case 0x143a: // IsKeyPressed
        return scancode_down(a) ? 1.0 : 0.0;
    case 0x143b: // TapKey
        if (!valid_scancode(a)) return 0.0;
        input_script_tap_scancode((int)a);
        return 1.0;
    case 0x143c: // HoldKey
        if (!valid_scancode(a)) return 0.0;
        input_script_hold_scancode((int)a);
        return 1.0;
    case 0x143d: // ReleaseKey
        if (!valid_scancode(a)) return 0.0;
        input_script_release_scancode((int)a);
        return 1.0;
    case 0x143e: // DisableKey
        if (!valid_scancode(a)) return 0.0;
        input_set_scancode_disabled((int)a, 1);
        return 1.0;
    case 0x143f: // EnableKey
        if (!valid_scancode(a)) return 0.0;
        input_set_scancode_disabled((int)a, 0);
        return 1.0;
    case 0x1440: // GetNumKeysPressed
        return num_keys_pressed();
    case 0x1441: // GetKeyPress
        return nth_key_pressed(a);
    case 0x1442: // GetNumMouseButtonsPressed
        return num_mouse_buttons_pressed();
    case 0x1443: // GetMouseButtonPress
        return nth_mouse_button_pressed(a);
    case 0x144e: { // GetControl
        int kb = kb_binding(keys, count, a);
        return kb < 0 ? -1.0 : (double)kb;
    }
    case 0x144f: { // GetAltControl
        int mb = mouse_binding(mouse, count, a);
        return mb < 0 ? -1.0 : (double)(FOSE_MOUSE_BASE + mb);
    }
    case 0x145d: // DisableControl
    case 0x145e: { // EnableControl
        if (a >= count || (!keys && !mouse)) return 0.0;
        int disable = opcode == 0x145d;
        int kb = kb_binding(keys, count, a);
        if (kb >= 0 && valid_scancode((uint32_t)kb))
            input_set_scancode_disabled(kb, disable);
        int mb = mouse_binding(mouse, count, a);
        if (mb >= 0)
            input_set_scancode_disabled(FOSE_MOUSE_BASE + mb, disable);
        return 1.0;
    }
    case 0x145f: { // TapControl: mouse takes precedence over keyboard.
        int mb = mouse_binding(mouse, count, a);
        int kb = kb_binding(keys, count, a);
        if (mb >= 0) {
            input_script_tap_buffered(FOSE_MOUSE_BASE + mb);
            return 1.0;
        }
        if (kb >= 0 && valid_scancode((uint32_t)kb)) {
            input_script_tap_buffered(kb);
            return 1.0;
        }
        return 0.0;
    }
    case 0x1460: // SetControl
        return set_control(a, b, keys, count) ? 1.0 : 0.0;
    case 0x148e: // IsControlPressed
        return is_control_pressed(a, keys, mouse, count) ? 1.0 : 0.0;
    default:
        return 0.0;
    }
}
#endif
