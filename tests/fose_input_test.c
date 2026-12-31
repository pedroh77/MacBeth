#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fose_input.h"
#include "input.h"

void input_dinput_keyboard_state(uint8_t out[256]);
void input_dinput_mouse_state(int32_t *dx, int32_t *dy, int32_t *dz, uint8_t b[8]);
void input_set_scancode_disabled(int sc, int disabled);
int input_is_scancode_disabled(int sc);
int input_is_script_held(int sc);
void input_script_hold_scancode(int sc);
void input_script_release_scancode(int sc);
void input_script_reset_overrides(void);
void gheap_report(void) {} // input_script_tick's optional weak heap report

static void drain(int dev) {
    uint32_t ofs, data;
    while (input_pop_event(dev, &ofs, &data, -1)) {}
}

int main(void) {
    uint8_t di[256], mb[8];
    int32_t dx, dy, dz;
    uint32_t ofs, data;

    input_script_reset_overrides();

    // Physical input, ascending nth selection, and non-consuming queries.
    input_key(30, 1);
    input_key(42, 1);
    int pending = input_pending(0);
    assert(pending > 0);
    assert(fose_input(0x143a, 30, 0, NULL, NULL, 0) == 1.0);
    assert(fose_input(0x143a, 42, 0, NULL, NULL, 0) == 1.0);
    assert(fose_input(0x143a, 31, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x1440, 0, 0, NULL, NULL, 0) == 2.0);
    assert(fose_input(0x1441, 0, 0, NULL, NULL, 0) == 30.0);
    assert(fose_input(0x1441, 1, 0, NULL, NULL, 0) == 42.0);
    assert(fose_input(0x1441, 2, 0, NULL, NULL, 0) == -1.0);
    assert(fose_input(0x1441, (uint32_t)-1, 0, NULL, NULL, 0) == -1.0);
    assert(input_pending(0) == pending); // queries never consume buffered input
    input_key(30, 0);
    input_key(42, 0);
    drain(0);

    input_mouse_button(6, 1);
    input_mouse_button(2, 1);
    input_mouse_button(0, 0);
    pending = input_pending(1);
    assert(fose_input(0x1442, 0, 0, NULL, NULL, 0) == 2.0);
    assert(fose_input(0x1443, 0, 0, NULL, NULL, 0) == 258.0);
    assert(fose_input(0x1443, 1, 0, NULL, NULL, 0) == 262.0);
    assert(fose_input(0x1443, 2, 0, NULL, NULL, 0) == -1.0);
    assert(fose_input(0x1443, (uint32_t)-1, 0, NULL, NULL, 0) == -1.0);
    assert(input_pending(1) == pending);
    input_mouse_button(6, 0);
    input_mouse_button(2, 0);
    drain(1);

    // Scripted key holds and releases.
    assert(fose_input(0x143c, 17, 0, NULL, NULL, 0) == 1.0);
    assert(input_is_script_held(17));
    assert(fose_input(0x143a, 17, 0, NULL, NULL, 0) == 1.0);
    assert(fose_input(0x143d, 17, 0, NULL, NULL, 0) == 1.0);
    assert(!input_is_script_held(17));
    assert(fose_input(0x143a, 17, 0, NULL, NULL, 0) == 0.0);

    // Disable/tap, bounds, and rejection of scancode 255/0/264.
    input_key(42, 1);
    assert(fose_input(0x143e, 42, 0, NULL, NULL, 0) == 1.0);
    assert(input_is_scancode_disabled(42));
    assert(fose_input(0x143a, 42, 0, NULL, NULL, 0) == 1.0); // raw physical still visible
    input_dinput_keyboard_state(di);
    assert(di[42] == 0);
    assert(fose_input(0x143f, 42, 0, NULL, NULL, 0) == 1.0);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0x80);
    input_key(42, 0);
    drain(0);

    assert(fose_input(0x143b, 19, 0, NULL, NULL, 0) == 1.0);
    input_dinput_keyboard_state(di);
    assert(di[19] == 0x80);
    input_dinput_keyboard_state(di);
    assert(di[19] == 0);
    assert(input_pending(0) == 0); // TapKey is a polling pulse
    assert(fose_input(0x143b, 0, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x143b, 255, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x143b, 264, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x143c, 255, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x143d, 255, 0, NULL, NULL, 0) == 0.0);
    assert(fose_input(0x143e, 255, 0, NULL, NULL, 0) == 0.0);
    assert(!input_is_scancode_disabled(255));
    assert(fose_input(0x143a, 255, 0, NULL, NULL, 0) == 0.0);

    // Controls: keyboard/mouse bindings, queries, null handling, bounds.
    uint8_t keys[4] = {42, 58, 255, 30};
    uint8_t mouse[4] = {255, 0, 255, 2};
    assert(fose_input(0x144e, 0, 0, keys, mouse, 4) == 42.0);
    assert(fose_input(0x144e, 1, 0, keys, mouse, 4) == 58.0);
    assert(fose_input(0x144e, 2, 0, keys, mouse, 4) == -1.0);
    assert(fose_input(0x144e, 4, 0, keys, mouse, 4) == -1.0);
    assert(fose_input(0x144e, 0, 0, NULL, mouse, 4) == -1.0);
    assert(fose_input(0x144f, 1, 0, keys, mouse, 4) == 256.0);
    assert(fose_input(0x144f, 3, 0, keys, mouse, 4) == 258.0);
    assert(fose_input(0x144f, 0, 0, keys, mouse, 4) == -1.0);
    assert(fose_input(0x144f, 4, 0, keys, mouse, 4) == -1.0);
    assert(fose_input(0x144f, 0, 0, keys, NULL, 4) == -1.0);

    input_key(42, 1);
    assert(fose_input(0x148e, 0, 0, keys, mouse, 4) == 1.0);
    assert(fose_input(0x148e, 1, 0, keys, mouse, 4) == 0.0);
    assert(fose_input(0x148e, 4, 0, keys, mouse, 4) == 0.0);
    assert(fose_input(0x148e, 0, 0, NULL, NULL, 4) == 0.0);
    input_mouse_button(0, 1);
    assert(fose_input(0x148e, 1, 0, keys, mouse, 4) == 1.0);
    input_mouse_button(2, 1);
    assert(fose_input(0x148e, 3, 0, keys, mouse, 4) == 1.0);
    input_key(42, 0);
    input_mouse_button(0, 0);
    input_mouse_button(2, 0);
    input_key(30, 1);
    input_mouse_button(2, 0);
    assert(fose_input(0x148e, 3, 0, keys, mouse, 4) == 1.0); // either device
    input_key(30, 0);
    drain(0);
    drain(1);

    // Disable/EnableControl mask and restore both bound devices.
    input_key(42, 1);
    input_mouse_button(0, 1);
    assert(fose_input(0x145d, 0, 0, keys, mouse, 4) == 1.0);
    assert(fose_input(0x145d, 1, 0, keys, mouse, 4) == 1.0);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(mb[0] == 0);
    assert(fose_input(0x145e, 0, 0, keys, mouse, 4) == 1.0);
    assert(fose_input(0x145e, 1, 0, keys, mouse, 4) == 1.0);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0x80);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(mb[0] == 0x80);
    assert(fose_input(0x145d, 4, 0, keys, mouse, 4) == 0.0);
    assert(fose_input(0x145e, 0, 0, NULL, NULL, 4) == 0.0);
    input_key(42, 0);
    input_mouse_button(0, 0);
    drain(0);
    drain(1);

    // TapControl prefers the mouse binding and uses a buffered tap.
    input_dinput_keyboard_state(di);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(fose_input(0x145f, 3, 0, keys, mouse, 4) == 1.0);
    assert(input_pending(0) == 0); // no keyboard queue for a mouse tap
    input_dinput_keyboard_state(di);
    assert(di[30] == 0);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(mb[2] == 0x80);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(mb[2] == 0x80);
    input_dinput_mouse_state(&dx, &dy, &dz, mb);
    assert(mb[2] == 0);

    // Keyboard-only control: buffered press/release in both polling and queue.
    assert(fose_input(0x145f, 0, 0, keys, mouse, 4) == 1.0);
    assert(input_pending(0) == 2);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0x80);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0x80);
    input_dinput_keyboard_state(di);
    assert(di[42] == 0);
    assert(input_pop_event(0, &ofs, &data, -1) && ofs == 42 && data == 0x80);
    assert(input_pop_event(0, &ofs, &data, -1) && ofs == 42 && data == 0x00);
    assert(input_pending(0) == 0);
    assert(fose_input(0x145f, 4, 0, keys, mouse, 4) == 0.0);
    assert(fose_input(0x145f, 0, 0, NULL, NULL, 4) == 0.0);

    // SetControl rebinds and swaps conflicting keyboard bindings.
    uint8_t sk[4] = {42, 58, 255, 30};
    uint8_t sm[4] = {255, 255, 255, 255};
    assert(fose_input(0x1460, 0, 17, sk, sm, 4) == 1.0);
    assert(sk[0] == 17 && sk[1] == 58 && sk[2] == 255 && sk[3] == 30);
    assert(fose_input(0x1460, 1, 17, sk, sm, 4) == 1.0);
    assert(sk[0] == 58 && sk[1] == 17 && sk[2] == 255 && sk[3] == 30);
    assert(fose_input(0x1460, 2, 255, sk, sm, 4) == 1.0);
    assert(sk[2] == 255 && sk[0] == 58 && sk[1] == 17 && sk[3] == 30);
    assert(fose_input(0x1460, 3, 17, sk, sm, 4) == 1.0);
    assert(sk[3] == 17 && sk[1] == 30 && sk[0] == 58 && sk[2] == 255);
    assert(fose_input(0x1460, 3, (uint32_t)-1, sk, sm, 4) == 1.0);
    assert(sk[3] == 255 && sk[1] == 30);
    assert(fose_input(0x1460, 4, 12, sk, sm, 4) == 0.0);
    assert(fose_input(0x1460, 0, 0, sk, sm, 4) == 0.0);
    assert(fose_input(0x1460, 0, 256, sk, sm, 4) == 0.0);
    assert(fose_input(0x1460, 0, 12, NULL, sm, 4) == 0.0);
    assert(fose_input(0x1460, 0, 12, sk, sm, 0) == 0.0);
    assert(sk[0] == 58);

    // Unknown opcode is rejected.
    assert(fose_input(0x9999, 0, 0, keys, mouse, 4) == 0.0);

    puts("PASS: fose_input keys, holds, disable/tap, controls, rebind, null/bounds");
    return 0;
}
