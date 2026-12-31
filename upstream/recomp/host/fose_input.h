// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// Native Fallout 3 keyboard/mouse helper for FOSE script commands.
// keys/mouse are nullable engine control-binding arrays with `count` entries;
// a binding byte of 255 means unbound.
double fose_input(uint32_t opcode, uint32_t a, uint32_t b,
                  uint8_t *keys, uint8_t *mouse, unsigned count);
