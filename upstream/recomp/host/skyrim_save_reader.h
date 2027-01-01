#pragma once
// Read-only, bounds-checked parser for Skyrim Classic / Legendary Edition save files
// (.ess, TESV_SAVEGAME version 9) and native MacBeth SKSE sidecars (.macbeth-skse).
//
// Zero AppKit / Foundation / guest-memory / GPU dependencies so it can be unit-tested
// standalone and compiled with ASan/UBSan.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SKYRIM_SAVE_OK = 0,
    SKYRIM_SAVE_ERR_IO,
    SKYRIM_SAVE_ERR_INVALID_MAGIC,
    SKYRIM_SAVE_ERR_UNSUPPORTED_VERSION,
    SKYRIM_SAVE_ERR_TRUNCATED,
    SKYRIM_SAVE_ERR_OVERFLOW,
    SKYRIM_SAVE_ERR_INVALID_FORMAT,
    SKYRIM_SAVE_ERR_INVALID_OFFSET,
    SKYRIM_SAVE_ERR_OOM,
    SKYRIM_SAVE_ERR_UNSUPPORTED_SECTION
} SkyrimSaveErrorCode;

typedef struct {
    SkyrimSaveErrorCode code;
    char section[64];
    uint64_t offset;
    char message[256];
    int partial_usable; // 1 if earlier sections remain valid and usable
} SkyrimSaveError;

typedef struct {
    uint32_t save_version;      // 9 for Skyrim LE; 12 for SE/AE (unsupported)
    uint32_t save_number;
    char *player_name;
    uint32_t player_level;
    char *player_location;
    char *game_date;
    char *player_race;
    uint16_t player_sex;
    float current_exp;
    float required_exp;
    uint64_t filetime;
    uint32_t screenshot_width;
    uint32_t screenshot_height;
    uint64_t screenshot_offset;
    uint64_t screenshot_size;
    uint8_t form_version;       // 74 for Skyrim LE 1.9.32
    uint32_t plugin_count;
    char **plugins;
    uint64_t file_size;
} SkyrimSaveHeader;

typedef struct {
    uint16_t name_idx;
    uint16_t type_idx;
} SkyrimSaveVarDef;

typedef struct {
    uint16_t name_idx;
    uint16_t type_idx; // parent / script base type string index
    SkyrimSaveVarDef *vars;
    uint32_t var_count;
    uint32_t instance_count;
} SkyrimSaveScriptDef;

typedef struct {
    uint32_t id;
    uint16_t script_name_idx;
    uint16_t flags;
    uint16_t alias_id;
    uint8_t ref_id[3];
    uint8_t unk_byte;
} SkyrimSaveInstance;

typedef struct {
    uint32_t id;
    uint16_t type_name_idx;
} SkyrimSaveRef;

typedef struct {
    uint32_t id;
    uint8_t elem_type;        // 1 = object, 2 = string, 3 = int, 4 = float, 5 = bool
    uint16_t ref_type_idx;    // for elem_type == 1 or 11
    uint32_t length;
    // Distinct runtime script/object class string indices observed inside element values
    // (capped at 16 per array for bounded memory).
    uint16_t runtime_type_idxs[16];
    uint8_t runtime_type_count;
} SkyrimSaveArray;

// Compact per-(script_def, var_slot) runtime value type summary from ScriptData.
typedef struct {
    uint32_t script_def_idx;
    uint32_t var_idx;
    uint32_t non_null_object_count;
    uint32_t array_ref_count;
    uint16_t runtime_type_idxs[8]; // distinct observed runtime class string indices
    uint8_t runtime_type_count;
} SkyrimSaveVarRuntimeInfo;

typedef struct {
    uint16_t script_name_idx;
    uint16_t base_name_idx;
    uint16_t state_name_idx;   // 0 for default/empty state
    uint16_t func_name_idx;
    uint16_t return_type_idx;
    uint8_t frame_flag;        // bit 0 = native/no-state
    uint8_t func_flags;        // bit 0 = global, bit 1 = native
    uint16_t param_count;
    SkyrimSaveVarDef *params;
    uint16_t local_count;
    SkyrimSaveVarDef *locals;
    uint16_t opcode_count;
    uint32_t instruction_ptr;
    uint64_t signature_hash;
    uint64_t canonical_code_hash;
    uint32_t owner_instance_id;
    uint16_t owner_type_idx;
    uint8_t opcodes_parsed;
} SkyrimSaveStackFrame;

typedef struct {
    uint32_t id;
    uint8_t active_type;
    uint8_t flag;
    uint8_t stack_type;
    SkyrimSaveStackFrame *frames;
    uint32_t frame_count;
    uint8_t tail_flag;
} SkyrimSaveActiveStack;

typedef struct {
    SkyrimSaveHeader header;

    // File Location Table
    uint32_t flt[10];
    uint32_t *form_ids;
    uint32_t form_id_count;

    // Global Data Table 3 / Papyrus section metadata
    uint8_t has_papyrus;
    uint16_t papyrus_version;
    uint64_t papyrus_offset;
    uint64_t papyrus_size;

    char **strings;
    uint32_t string_count;

    SkyrimSaveScriptDef *scripts;
    uint32_t script_count;

    SkyrimSaveInstance *instances;
    uint32_t instance_count;

    SkyrimSaveRef *refs;
    uint32_t ref_count;

    SkyrimSaveArray *arrays;
    uint32_t array_count;

    SkyrimSaveVarRuntimeInfo *var_runtime;
    uint32_t var_runtime_count;
    uint32_t var_runtime_cap;

    uint32_t papyrus_runtime;
    SkyrimSaveActiveStack *active_stacks;
    uint32_t active_stack_count;

    // Parse completeness
    int complete;
    int script_data_parsed;
    int ref_data_parsed;
    int array_data_parsed;
    int active_stacks_parsed;
    int trailing_parsed;
    char partial_note[256];

    SkyrimSaveError error;
} SkyrimSaveData;

// SKSE native MacBeth sidecar (.macbeth-skse) structures.
typedef struct {
    uint8_t mod_index;
    char name[260];
} SkyrimSidecarPlugin;

typedef struct {
    uint64_t handle;
    char name[128];
} SkyrimSidecarNameReg;

typedef struct {
    uint64_t handle;
    uint32_t key_code;
} SkyrimSidecarKeyReg;

typedef struct {
    uint64_t handle;
    char event[128];
    char callback[128];
} SkyrimSidecarModReg;

typedef struct {
    uint32_t version; // 1 or 2
    SkyrimSidecarPlugin *plugins;
    uint32_t plugin_count;
    SkyrimSidecarNameReg *menus;
    uint32_t menu_count;
    SkyrimSidecarKeyReg *keys;
    uint32_t key_count;
    SkyrimSidecarNameReg *controls;
    uint32_t control_count;
    SkyrimSidecarModReg *mods;
    uint32_t mod_count;
    uint64_t file_size;
    SkyrimSaveError error;
} SkyrimSidecarData;

// Reads only header + plugin list (fast, suitable for save browser discovery).
int skyrim_save_read_header(const char *path, SkyrimSaveHeader *out, SkyrimSaveError *err);
void skyrim_save_free_header(SkyrimSaveHeader *hdr);

// Lazily reads raw RGB screenshot bytes (width * height * 3) from a save file.
// Caller frees `*out_rgb`.
int skyrim_save_read_screenshot(const char *path, const SkyrimSaveHeader *hdr,
                                uint8_t **out_rgb, size_t *out_len, SkyrimSaveError *err);

// Performs a full bounded read of header, FormID table, and Papyrus section.
// On partial failure where header/earlier tables succeeded, returns 0 with
// `out->error.partial_usable == 1` and populated fields still readable (and
// still must be freed via `skyrim_save_free`).
int skyrim_save_read_full(const char *path, SkyrimSaveData *out);
void skyrim_save_free(SkyrimSaveData *data);

// Safe string lookup helper (never returns NULL).
const char *skyrim_save_string(const SkyrimSaveData *data, uint32_t idx);

// Resolves a 3-byte Skyrim RefID against the save's FormID array.
// Returns 1 and writes `*out_form_id` on success, 0 if invalid.
int skyrim_save_resolve_refid(const SkyrimSaveData *data, const uint8_t ref[3],
                              uint32_t *out_form_id);

// Reads and validates a MacBeth native SKSE sidecar (.macbeth-skse).
int skyrim_sidecar_read(const char *path, SkyrimSidecarData *out);
void skyrim_sidecar_free(SkyrimSidecarData *data);

#ifdef __cplusplus
}
#endif
