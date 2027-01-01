#pragma once
// Skyrim Classic compiled Papyrus (.pex, big-endian 0xFA57C0DE) metadata parser.
// Extracts class/parent, variables, properties, states, functions, signatures, and
// canonical opcode hashes without retaining raw bytecode arrays in memory.
// Pure C (stdlib only).

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char *name;
    char *type_name;
    uint32_t user_flags;
    uint8_t default_type;
    uint8_t is_compiler_var; // 1 if name starts with "::" and ends with "_var"
} SkyrimPexVar;

typedef struct {
    char *name;
    char *type_name;
    char *auto_var_name; // non-NULL for Auto properties
    uint8_t flags;       // bit 0 = read, bit 1 = write, bit 2 = auto
} SkyrimPexProp;

typedef struct {
    char *name;
    char *type_name;
} SkyrimPexParam;

typedef struct {
    char *name;
    char *return_type;
    uint8_t flags; // bit 0 = global, bit 1 = native
    SkyrimPexParam *params;
    uint16_t param_count;
    SkyrimPexParam *locals;
    uint16_t local_count;
    uint16_t opcode_count;
    uint64_t signature_hash;      // FNV-1a 64-bit of return type, flags, and param types
    uint64_t canonical_code_hash; // FNV-1a 64-bit of signature, locals, and resolved opcodes
} SkyrimPexFunc;

typedef struct {
    char *name; // "" for default/empty state
    SkyrimPexFunc *funcs;
    uint16_t func_count;
} SkyrimPexState;

typedef struct {
    char *script_name;
    char *parent_name;
    char *auto_state_name;
    uint8_t major_version;
    uint8_t minor_version;
    uint16_t game_id;
    uint64_t compilation_time;
    uint64_t content_hash; // FNV-1a 64-bit of entire raw PEX blob
    SkyrimPexVar *vars;
    uint16_t var_count;
    SkyrimPexProp *props;
    uint16_t prop_count;
    SkyrimPexState *states;
    uint16_t state_count;
} SkyrimPexMeta;

// Shared FNV-1a 64-bit hashing helpers (also used by skyrim_save_reader.c so
// ESS stack frames and PEX functions produce identical canonical hashes).
#define SKYRIM_FNV1A_64_OFFSET 14695981039346656037ULL
#define SKYRIM_FNV1A_64_PRIME  1099511628211ULL

uint64_t skyrim_papyrus_fnv1a_step(uint64_t h, const void *data, size_t len);
uint64_t skyrim_papyrus_fnv1a_lower_str(uint64_t h, const char *s);
uint64_t skyrim_papyrus_fnv1a_u32(uint64_t h, uint32_t v);
uint64_t skyrim_papyrus_fnv1a_u8(uint64_t h, uint8_t v);

// Shared Papyrus opcode fixed operand counts (opcodes 0x00..0x23).
extern const uint8_t kSkyrimPapyrusOpFixedArgs[36];

// Parses a big-endian Skyrim Classic PEX buffer into `out`.
// Returns 1 on success, 0 on error (with message in `err`).
int skyrim_pex_parse(const uint8_t *data, size_t len, SkyrimPexMeta *out,
                     char *err, size_t err_cap);

void skyrim_pex_free(SkyrimPexMeta *meta);

// Case-insensitive lookup helpers.
const SkyrimPexVar *skyrim_pex_find_var(const SkyrimPexMeta *meta, const char *var_name);
const SkyrimPexState *skyrim_pex_find_state(const SkyrimPexMeta *meta, const char *state_name);
const SkyrimPexFunc *skyrim_pex_find_func(const SkyrimPexMeta *meta,
                                          const char *state_name,
                                          const char *func_name);

#ifdef __cplusplus
}
#endif
