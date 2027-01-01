#pragma once
// Shared binary format constants for MacBeth's native Skyrim Classic SKSE sidecar
// (<save-name>.macbeth-skse). Included by both skse_events.c (runtime I/O) and
// skyrim_save_reader.c (read-only offline diagnostics) so both sides enforce the
// exact same layout and bounds.

#define SKSE_SIDECAR_MAGIC           0x534B4556u  /* 'SKEV' */
#define SKSE_SIDECAR_VERSION_V1      1u
#define SKSE_SIDECAR_VERSION_V2      2u
#define SKSE_SIDECAR_TRAILER         0x534B454Eu  /* 'SKEN' */

#define SKSE_SIDECAR_MAX_PLUGINS     255u
#define SKSE_SIDECAR_MAX_PLUGIN_NAME 260u
#define SKSE_SIDECAR_MAX_MENUS       1024u
#define SKSE_SIDECAR_MAX_KEYS        1024u
#define SKSE_SIDECAR_MAX_CONTROLS    1024u
#define SKSE_SIDECAR_MAX_MODS        1024u
#define SKSE_SIDECAR_MAX_NAME        128u
