#ifdef WITH_SKSE
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "script_bridge.h"

extern uint32_t skse_item_id(CPU *c, uint32_t entry);
extern uint32_t skse_calc_item_id(CPU *c, uint32_t form, uint32_t extra_list);
extern const char *skse_extra_display_name(CPU *c, uint32_t form, uint32_t extra_list);
extern int skse_trace;

// Skyrim 1.9.32.0.8 native ABI addresses (from SKSE 1.7.3 reference headers).
enum {
    SKYRIM_EQUIP_MANAGER_PTR   = 0x012E5FACu,
    SKYRIM_EQUIP_ITEM          = 0x006EF3E0u,
    SKYRIM_UNEQUIP_ITEM        = 0x006EE560u,
    SKYRIM_FORM_HEAP           = 0x01B418B0u,
    SKYRIM_HEAP_ALLOCATE       = 0x00A48D60u,
    SKYRIM_GET_LEFT_HAND_SLOT  = 0x0054C810u,
    SKYRIM_GET_RIGHT_HAND_SLOT = 0x0054C840u,
    SKYRIM_GET_EITHER_SLOT     = 0x0054C870u,
    SKYRIM_LEFT_SLOT_PTR       = 0x012E2560u,
    SKYRIM_RIGHT_SLOT_PTR      = 0x012E2564u,
    SKYRIM_EITHER_SLOT_PTR     = 0x012E2568u,
    SKYRIM_PLAYER_PTR          = 0x01B2E8E4u,
    SKYRIM_MAGIC_FAVORITES_PTR = 0x01B2E39Cu,
    SKYRIM_EXTRA_HOTKEY_VTBL   = 0x01079258u,
    SKYRIM_EXTRA_CANNOTWEAR_VTBL = 0x010791E8u,
    SKYRIM_EXTRA_COUNT_VTBL    = 0x010791B8u,
    SKYRIM_EXTRA_HEALTH_VTBL   = 0x010791F8u,
    SKYRIM_EXTRA_TEXT_VTBL     = 0x01079528u,
    SKYRIM_EXTRA_CONTAINER_CHANGES_VTBL = 0x01079D4Cu,
};

enum {
    FORM_TYPE_RACE        = 14,
    FORM_TYPE_SPELL       = 22,
    FORM_TYPE_ARMOR       = 26,
    FORM_TYPE_WEAPON      = 41,
    FORM_TYPE_AMMO        = 42,
    FORM_TYPE_SHOUT       = 119,
    EXTRA_CONTAINER_CHANGES = 0x15,
    EXTRA_WORN            = 0x16,
    EXTRA_WORN_LEFT       = 0x17,
    EXTRA_CANNOT_WEAR     = 0x3D,
    EXTRA_HOTKEY          = 0x49,
    MAX_LIST_WALK         = 4096,
    MAX_EXTRA_WALK        = 64,
    MAX_FAVORITE_WALK     = 4096,
};

static inline uint8_t guest_u8(uint32_t a) {
    return MEM[a];
}

static inline void guest_set_u8(uint32_t a, uint8_t v) {
    MEM[a] = v;
}

static int fn_is(const char *fn, const char *name) {
    if (!fn || !name) return 0;
    size_t lf = strlen(fn), ln = strlen(name);
    if (lf == ln) return strcmp(fn, name) == 0;
    return lf > ln && fn[lf - ln - 1] == '.' && strcmp(fn + lf - ln, name) == 0;
}

static int guest_fn_present(uint32_t fn) {
    return fn != 0u && MEM[fn] != 0;
}

static uint32_t form_type(uint32_t form) {
    return form ? (uint32_t)guest_u8(form + 0x12u) : 0u;
}

static uint32_t extra_type(CPU *c, uint32_t node) {
    if (!node) return 0xFFFFFFFFu;
    uint32_t vt = G32(node);
    if (!vt) return 0xFFFFFFFFu;
    if (vt == SKYRIM_EXTRA_HOTKEY_VTBL) return EXTRA_HOTKEY;
    if (vt == SKYRIM_EXTRA_CANNOTWEAR_VTBL) return EXTRA_CANNOT_WEAR;
    if (vt == SKYRIM_EXTRA_COUNT_VTBL) return 0x24u;
    if (vt == SKYRIM_EXTRA_HEALTH_VTBL) return 0x25u;
    if (vt == SKYRIM_EXTRA_TEXT_VTBL) return 0x99u;
    if (vt == SKYRIM_EXTRA_CONTAINER_CHANGES_VTBL) return EXTRA_CONTAINER_CHANGES;
    if (vt >= 0x00400000u && vt < 0x02000000u) {
        uint32_t get_type = G32(vt + 4u);
        if (get_type >= 0x00400000u && get_type < 0x02000000u &&
            guest_fn_present(get_type)) {
            return guest_call_thiscall(c, get_type, node, 0, NULL);
        }
    }
    return 0xFFFFFFFFu;
}

static int list_has_type(CPU *c, uint32_t list, uint32_t type) {
    if (!list) return 0;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = guest_u8(presence + (type >> 3));
        return (bits & (uint8_t)(1u << (type & 7u))) != 0;
    }
    uint32_t node = G32(list);
    for (int i = 0; i < MAX_EXTRA_WALK && node; i++) {
        if (extra_type(c, node) == type) return 1;
        node = G32(node + 4u);
    }
    return 0;
}

static uint32_t extra_get_by_type(CPU *c, uint32_t list, uint32_t type) {
    if (!list) return 0;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = guest_u8(presence + (type >> 3));
        if ((bits & (uint8_t)(1u << (type & 7u))) == 0) return 0;
    }
    uint32_t node = G32(list);
    for (int i = 0; i < MAX_EXTRA_WALK && node; i++) {
        uint32_t t = extra_type(c, node);
        if (t == type) return node;
        node = G32(node + 4u);
    }
    return 0;
}

// Standard IEEE CRC-32 with an explicit seed, matching HashUtil::CRC32(str, start).
static uint32_t crc32_seeded(const char *str, uint32_t seed) {
    uint32_t crc = ~seed;
    if (str) {
        for (const unsigned char *p = (const unsigned char *)str; *p; ++p) {
            crc ^= (uint32_t)*p;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

// TESFullName lives at +0x24 on TESBoundObject forms, +0x18 on other forms.
static const char *form_full_name_fav(uint32_t form) {
    if (!form) return NULL;
    uint32_t name_ptr = 0;
    switch (form_type(form)) {
        case FORM_TYPE_ARMOR:
        case 27: case FORM_TYPE_WEAPON: case FORM_TYPE_AMMO:
        case 30: case 46: case 52:
        case FORM_TYPE_SPELL: case 23: case 21:
            name_ptr = G32(form + 0x24u);
            break;
        default:
            name_ptr = G32(form + 0x18u);
            break;
    }
    return name_ptr ? GSTR(name_ptr) : NULL;
}

uint32_t skse_actor_base_container(CPU *c, uint32_t actor) {
    if (!actor) return 0;
    uint32_t base = G32(actor + 0x24u); // TESObjectREFR::baseForm
    if (!base || !guest_fn_present(0xf51daeu)) return 0;
    uint32_t cast_args[5] = { base, 0u, 0x123b000u, 0x123f178u, 0u };
    return guest_call_cdecl(c, 0xf51daeu, 5, cast_args);
}

int32_t skse_base_container_count(CPU *c, uint32_t actor, uint32_t item) {
    if (!actor || !item) return 0;
    uint32_t cont = skse_actor_base_container(c, actor);
    if (!cont) return 0;
    uint32_t entries = G32(cont + 4u);
    uint32_t num = G32(cont + 8u);
    if (!entries || num == 0u) return 0;
    if (num > 1024u) num = 1024u;
    int32_t sum = 0;
    for (uint32_t i = 0; i < num; i++) {
        uint32_t e = G32(entries + 4u * i);
        if (!e) continue;
        if (G32(e + 4u) == item)
            sum += (int32_t)G32(e + 0u);
    }
    return sum;
}

uint32_t skse_base_container_form(CPU *c, uint32_t actor, uint32_t form_id) {
    if (!actor || !form_id) return 0;
    uint32_t cont = skse_actor_base_container(c, actor);
    if (!cont) return 0;
    uint32_t entries = G32(cont + 4u);
    uint32_t num = G32(cont + 8u);
    if (!entries || num == 0u) return 0;
    if (num > 1024u) num = 1024u;
    for (uint32_t i = 0; i < num; i++) {
        uint32_t e = G32(entries + 4u * i);
        if (!e) continue;
        uint32_t form = G32(e + 4u);
        if (form && G32(form + 0x0Cu) == form_id) return form;
    }
    return 0;
}

static int32_t extra_count(CPU *c, uint32_t xlist) {
    uint32_t node = extra_get_by_type(c, xlist, 0x24u);
    return node ? (int32_t)G32(node + 8u) : 1;
}

static void extra_remove(uint32_t list, uint32_t type, uint32_t node) {
    if (!list || !node) return;
    uint32_t prev = 0, cur = G32(list);
    int removed = 0;
    for (int i = 0; i < MAX_EXTRA_WALK && cur; i++) {
        if (cur == node) {
            if (prev) P32(prev + 4u, G32(cur + 4u));
            else P32(list, G32(cur + 4u));
            removed = 1;
            break;
        }
        prev = cur;
        cur = G32(cur + 4u);
    }
    if (removed) {
        uint32_t presence = G32(list + 4u);
        if (presence) {
            uint32_t off = presence + (type >> 3);
            uint8_t bits = guest_u8(off);
            bits &= (uint8_t)~(1u << (type & 7u));
            guest_set_u8(off, bits);
        }
    }
}

static int extra_add(uint32_t list, uint32_t type, uint32_t node) {
    if (!list || !node) return 0;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = guest_u8(presence + (type >> 3));
        if (bits & (uint8_t)(1u << (type & 7u))) return 0;
    }
    P32(node + 4u, G32(list));
    P32(list, node);
    if (presence) {
        uint32_t off = presence + (type >> 3);
        uint8_t bits = guest_u8(off);
        bits |= (uint8_t)(1u << (type & 7u));
        guest_set_u8(off, bits);
    }
    return 1;
}

static uint32_t alloc_cannot_wear(CPU *c) {
    if (!guest_fn_present(SKYRIM_HEAP_ALLOCATE)) return 0u;
    uint32_t a[3] = { 0x0Cu, 0u, 0u };
    uint32_t mem = guest_call_thiscall(c, SKYRIM_HEAP_ALLOCATE, SKYRIM_FORM_HEAP, 3, a);
    if (!mem) return 0;
    P32(mem + 0u, SKYRIM_EXTRA_CANNOTWEAR_VTBL);
    P32(mem + 4u, 0u);
    P32(mem + 8u, 0u);
    return mem;
}

static uint32_t container_data_for_actor(CPU *c, uint32_t actor) {
    if (!actor) return 0;
    uint32_t changes = extra_get_by_type(c, actor + 0x48u, EXTRA_CONTAINER_CHANGES);
    return changes ? G32(changes + 8u) : 0u;
}

static uint32_t entry_list_head(uint32_t data) {
    if (!data) return 0;
    return G32(data + 0u);
}

static uint32_t find_entry_by_form(uint32_t data, uint32_t form) {
    if (!data || !form) return 0;
    uint32_t node = entry_list_head(data);
    for (int i = 0; i < MAX_LIST_WALK && node; i++) {
        uint32_t entry = G32(node);
        if (!entry) break;
        if (G32(entry + 0u) == form) return entry;
        node = G32(node + 4u);
    }
    return 0;
}

int32_t skse_item_total_count(CPU *c, uint32_t actor, uint32_t item) {
    if (!actor || !item) return 0;
    int32_t total = skse_base_container_count(c, actor, item);
    uint32_t data = container_data_for_actor(c, actor);
    uint32_t entry = find_entry_by_form(data, item);
    if (entry) total += (int32_t)G32(entry + 8u);
    return total;
}

typedef struct {
    uint32_t entry;
    uint32_t first_extra;
    uint32_t first_free;
    uint32_t worn_right;
    uint32_t worn_left;
    int is_worn;
    int is_worn_left;
    int is_type_worn;
    int is_type_worn_left;
} EntryLists;

static void scan_entry_lists(CPU *c, uint32_t entry, EntryLists *out) {
    memset(out, 0, sizeof(*out));
    out->entry = entry;
    if (!entry) return;
    uint32_t list = G32(entry + 4u);
    if (!list) return;
    uint32_t node = list;
    for (int i = 0; i < MAX_LIST_WALK && node; i++) {
        uint32_t xlist = G32(node);
        if (!xlist) break;
        if (!out->first_extra) out->first_extra = xlist;
        int wr = list_has_type(c, xlist, EXTRA_WORN);
        int wl = list_has_type(c, xlist, EXTRA_WORN_LEFT);
        if (wr) {
            out->is_type_worn = 1;
            out->is_worn = 1;
            out->worn_right = xlist;
        }
        if (wl) {
            out->is_type_worn_left = 1;
            out->is_worn_left = 1;
            out->worn_left = xlist;
        }
        if (!wr && !wl && !out->first_free) out->first_free = xlist;
        node = G32(node + 4u);
    }
}

static uint32_t biped_parts(uint32_t form) {
    switch (form_type(form)) {
        case FORM_TYPE_ARMOR: return G32(form + 0xE4u);
        case 102:             return G32(form + 0x20u); // ARMA
        case FORM_TYPE_RACE:  return G32(form + 0x3Cu);
        default:              return 0u;
    }
}

static uint32_t find_equipped_entry(CPU *c, uint32_t data, uint32_t form,
                                    int check_worn, int check_worn_left,
                                    uint32_t *out_list) {
    if (!data || !form) return 0;
    uint32_t node = entry_list_head(data);
    for (int i = 0; i < MAX_LIST_WALK && node; i++) {
        uint32_t entry = G32(node);
        if (!entry) break;
        if (G32(entry + 0u) == form) {
            uint32_t list = G32(entry + 4u);
            if (list) {
                uint32_t enode = list;
                for (int j = 0; j < MAX_LIST_WALK && enode; j++) {
                    uint32_t xlist = G32(enode);
                    if (!xlist) break;
                    int hit = (check_worn && list_has_type(c, xlist, EXTRA_WORN)) ||
                              (check_worn_left && list_has_type(c, xlist, EXTRA_WORN_LEFT));
                    if (hit) {
                        if (out_list) *out_list = xlist;
                        return entry;
                    }
                    enode = G32(enode + 4u);
                }
            }
        }
        node = G32(node + 4u);
    }
    return 0;
}

static uint32_t find_worn_by_mask(CPU *c, uint32_t data, uint32_t mask, uint32_t *out_list) {
    if (!data || !mask) return 0;
    uint32_t node = entry_list_head(data);
    for (int i = 0; i < MAX_LIST_WALK && node; i++) {
        uint32_t entry = G32(node);
        if (!entry) break;
        uint32_t form = G32(entry + 0u);
        if (form && (biped_parts(form) & mask) != 0) {
            uint32_t list = G32(entry + 4u);
            if (list) {
                uint32_t enode = list;
                for (int j = 0; j < MAX_LIST_WALK && enode; j++) {
                    uint32_t xlist = G32(enode);
                    if (!xlist) break;
                    if (list_has_type(c, xlist, EXTRA_WORN) ||
                        list_has_type(c, xlist, EXTRA_WORN_LEFT)) {
                        if (out_list) *out_list = xlist;
                        return entry;
                    }
                    enode = G32(enode + 4u);
                }
            }
        }
        node = G32(node + 4u);
    }
    return 0;
}

static uint32_t get_hand_slot(CPU *c, uint32_t global_ptr, uint32_t fn_addr) {
    uint32_t slot = G32(global_ptr);
    if (slot) return slot;
    if (!guest_fn_present(fn_addr)) return 0u;
    return guest_call_cdecl(c, fn_addr, 0, NULL);
}

static uint32_t get_left_slot(CPU *c) {
    return get_hand_slot(c, SKYRIM_LEFT_SLOT_PTR, SKYRIM_GET_LEFT_HAND_SLOT);
}

static uint32_t get_right_slot(CPU *c) {
    return get_hand_slot(c, SKYRIM_RIGHT_SLOT_PTR, SKYRIM_GET_RIGHT_HAND_SLOT);
}

static uint32_t get_either_slot(CPU *c) {
    return get_hand_slot(c, SKYRIM_EITHER_SLOT_PTR, SKYRIM_GET_EITHER_SLOT);
}

static uint32_t get_equip_slot_by_id(CPU *c, int32_t slot_id) {
    if (slot_id == 1) return get_right_slot(c);
    if (slot_id == 2) return get_left_slot(c);
    return 0;
}

static uint32_t bgsequip_component(uint32_t item) {
    switch (form_type(item)) {
        case FORM_TYPE_SPELL: return item + 0x50u;
        case FORM_TYPE_ARMOR: return item + 0xD8u;
        case 30:              return item + 0x7Cu; // Ingredient
        case 31:              return item + 0x70u; // Light
        case FORM_TYPE_WEAPON: return item + 0x78u;
        case 46:              return item + 0x88u; // Potion
        case FORM_TYPE_SHOUT: return item + 0x24u;
        default:              return 0u;
    }
}

static int can_equip_both_hands(CPU *c, uint32_t actor, uint32_t item) {
    if (!actor || !item) return 0;
    uint32_t comp = bgsequip_component(item);
    if (!comp) return 0;
    uint32_t equip_slot = G32(comp + 4u);
    if (!equip_slot) return 0;
    uint32_t either = get_either_slot(c);
    if (either && equip_slot == either) return 1;
    uint32_t left = get_left_slot(c);
    uint32_t right = get_right_slot(c);
    if (equip_slot == left || equip_slot == right) {
        uint32_t race = G32(actor + 0x130u);
        if (!race) return 0;
        uint32_t flags = G32(race + 0xA4u);
        return (flags & 0x40000000u) != 0 && form_type(item) == FORM_TYPE_WEAPON;
    }
    return 0;
}

static uint32_t equip_manager(void) {
    return G32(SKYRIM_EQUIP_MANAGER_PTR);
}

static void equip_manager_equip(CPU *c, uint32_t actor, uint32_t item,
                                uint32_t extra_list, int32_t count,
                                uint32_t equip_slot, int equip_sound,
                                int prevent_unequip) {
    uint32_t mgr = equip_manager();
    if (!mgr || !guest_fn_present(SKYRIM_EQUIP_ITEM)) return;
    uint32_t a[9] = {
        actor,
        item,
        extra_list,
        (uint32_t)count,
        equip_slot,
        equip_sound ? 1u : 0u,
        prevent_unequip ? 1u : 0u,
        0u,
        0u
    };
    guest_call_thiscall(c, SKYRIM_EQUIP_ITEM, mgr, 9, a);
}

static uint32_t equip_manager_unequip(CPU *c, uint32_t actor, uint32_t item,
                                      uint32_t extra_list, int32_t count,
                                      uint32_t equip_slot, int flag1,
                                      int prevent_equip) {
    uint32_t mgr = equip_manager();
    if (!mgr || !guest_fn_present(SKYRIM_UNEQUIP_ITEM)) return 0;
    uint32_t a[10] = {
        actor,
        item,
        extra_list,
        (uint32_t)count,
        equip_slot,
        flag1 ? 1u : 0u,
        prevent_equip ? 1u : 0u,
        1u,
        0u,
        0u
    };
    return guest_call_thiscall(c, SKYRIM_UNEQUIP_ITEM, mgr, 10, a);
}

static void update_cannot_wear(CPU *c, uint32_t list, int prevent_unequip) {
    if (!list) return;
    uint32_t existing = extra_get_by_type(c, list, EXTRA_CANNOT_WEAR);
    if (!prevent_unequip) {
        if (existing) extra_remove(list, EXTRA_CANNOT_WEAR, existing);
    } else if (!existing) {
        uint32_t obj = alloc_cannot_wear(c);
        if (obj) extra_add(list, EXTRA_CANNOT_WEAR, obj);
    }
}

static uint32_t get_equipped_object(CPU *c, uint32_t actor, uint32_t location) {
    if (!actor) return 0;
    if (location == 2u) return G32(actor + 0x128u);
    uint32_t pm = G32(actor + 0x88u);
    if (!pm) return 0;
    return G32(pm + (location == 0u ? 0x68u : 0x6Cu));
}

static uint32_t actor_get_equipped_object(CPU *c, uint32_t actor, uint32_t location) {
    return get_equipped_object(c, actor, location);
}

static uint32_t actor_get_equipped_item_id(CPU *c, uint32_t actor, uint32_t location) {
    if (!actor) return 0;
    uint32_t form = get_equipped_object(c, actor, location == 0u ? 0u : 1u);
    if (!form) return 0;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return 0;
    int check_worn = (location == 1u);
    int check_left = (location == 0u);
    uint32_t matched_list = 0;
    uint32_t entry = find_equipped_entry(c, data, form, check_worn, check_left, &matched_list);
    if (!entry) return 0;
    return skse_calc_item_id(c, form, matched_list);
}

static uint32_t actor_get_worn_form(CPU *c, uint32_t actor, uint32_t mask) {
    if (!actor) return 0;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return 0;
    uint32_t entry = find_worn_by_mask(c, data, mask, NULL);
    return entry ? G32(entry + 0u) : 0u;
}

static uint32_t actor_get_worn_item_id(CPU *c, uint32_t actor, uint32_t mask) {
    if (!actor) return 0;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return 0;
    uint32_t matched_list = 0;
    uint32_t entry = find_worn_by_mask(c, data, mask, &matched_list);
    if (!entry) return 0;
    return skse_calc_item_id(c, G32(entry + 0u), matched_list);
}

static void equip_item_ex_impl(CPU *c, uint32_t actor, uint32_t item,
                               int32_t slot_id, int prevent_unequip,
                               int equip_sound) {
    if (!actor || !item) return;
    uint32_t mgr = equip_manager();
    if (!mgr) return;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return;
    int32_t base_count = skse_base_container_count(c, actor, item);
    uint32_t entry = find_entry_by_form(data, item);
    if (!entry && base_count <= 0) return;

    EntryLists lists;
    if (entry) scan_entry_lists(c, entry, &lists);
    else memset(&lists, 0, sizeof lists);
    int32_t item_count = base_count + (entry ? (int32_t)G32(entry + 8u) : 0);
    int has_item = item_count > 0;
    int32_t equip_count = (form_type(item) == FORM_TYPE_AMMO) ? item_count : 1;
    uint32_t target_slot = get_equip_slot_by_id(c, slot_id);
    uint32_t right_slot = get_right_slot(c);
    uint32_t left_slot = get_left_slot(c);

    int in_use = 0;
    uint32_t cur_list = 0;
    uint32_t enchant_list = 0;

    if (has_item) {
        if (lists.worn_left && lists.worn_right) {
            in_use = 1;
            cur_list = (target_slot == left_slot) ? lists.worn_left : lists.worn_right;
        } else if (lists.worn_right) {
            in_use = (target_slot == right_slot);
            cur_list = lists.worn_right;
        } else if (lists.worn_left) {
            in_use = (target_slot == left_slot);
            cur_list = lists.worn_left;
        } else {
            in_use = 0;
            enchant_list = lists.first_extra;
        }
    }

    if (in_use) {
        update_cannot_wear(c, cur_list, prevent_unequip);
        return;
    }

    int is_equipped = (lists.worn_right != 0 || lists.worn_left != 0);
    if (target_slot && is_equipped && can_equip_both_hands(c, actor, item))
        has_item = item_count > 1;

    if (has_item) {
        equip_manager_equip(c, actor, item, enchant_list, equip_count,
                            target_slot, equip_sound, prevent_unequip);
    }
}

static void actor_equip_item_ex(CPU *c, uint32_t actor, uint32_t item,
                                const uint32_t *args) {
    equip_item_ex_impl(c, actor, item, (int32_t)args[1],
                       args[2] != 0u, args[3] != 0u);
}

static void actor_equip_item_by_id(CPU *c, uint32_t actor, uint32_t item,
                                   const uint32_t *args) {
    int32_t item_id = (int32_t)args[1];
    int32_t slot_id = (int32_t)args[2];
    int prevent_unequip = args[3] != 0u;
    int equip_sound = args[4] != 0u;
    if (!actor || !item || item_id == 0) return;
    if (form_type(item) == FORM_TYPE_AMMO) {
        equip_item_ex_impl(c, actor, item, slot_id, prevent_unequip, equip_sound);
        return;
    }
    uint32_t mgr = equip_manager();
    if (!mgr) return;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return;

    int32_t base_count = skse_base_container_count(c, actor, item);
    uint32_t seed = G32(item + 0x0Cu) & 0x00FFFFFFu;
    const char *base_name = form_full_name_fav(item);
    int matched_base = (base_name && *base_name &&
        (int32_t)crc32_seeded(base_name, seed) == item_id);
    int32_t match_count = matched_base ? base_count : 0;

    uint32_t item_list = 0;
    uint32_t item_worn_list = 0, item_worn_left_list = 0;
    uint32_t other_worn_list = 0, other_worn_left_list = 0;
    int is_item_worn = 0, is_item_worn_left = 0;

    uint32_t entry = find_entry_by_form(data, item);
    if (entry) {
        if (matched_base) match_count += (int32_t)G32(entry + 8u);
        uint32_t node = G32(entry + 4u);
        for (int i = 0; i < MAX_LIST_WALK && node; i++) {
            uint32_t xlist = G32(node);
            if (!xlist) break;
            int32_t xc = extra_count(c, xlist);
            const char *dname = skse_extra_display_name(c, item, xlist);
            if (dname && !*dname) dname = NULL;
            int wr = list_has_type(c, xlist, EXTRA_WORN);
            int wl = list_has_type(c, xlist, EXTRA_WORN_LEFT);
            int xmatches;
            if (matched_base) {
                xmatches = !dname ||
                    (int32_t)crc32_seeded(dname, seed) == item_id;
            } else {
                xmatches = dname &&
                    (int32_t)crc32_seeded(dname, seed) == item_id;
            }
            if (xmatches) {
                if (!matched_base) match_count += xc;
                if (wr) { is_item_worn = 1; item_worn_list = xlist; }
                if (wl) { is_item_worn_left = 1; item_worn_left_list = xlist; }
                if (!wr && !wl) item_list = xlist;
            } else {
                if (matched_base) match_count -= xc;
                if (wr) other_worn_list = xlist;
                if (wl) other_worn_left_list = xlist;
            }
            node = G32(node + 4u);
        }
    }

    uint32_t target_slot = get_equip_slot_by_id(c, slot_id);
    uint32_t right_slot = get_right_slot(c);
    uint32_t left_slot = get_left_slot(c);
    int in_use = 0;
    if (is_item_worn && is_item_worn_left) {
        in_use = 1;
    } else if (is_item_worn) {
        in_use = (target_slot == right_slot) || (target_slot == 0u);
    } else if (is_item_worn_left) {
        in_use = (target_slot == left_slot);
    }
    if (in_use || match_count <= 0) return;

    if ((target_slot == right_slot || target_slot == 0u) && other_worn_list)
        equip_manager_unequip(c, actor, item, other_worn_list, 1, 0u, 0, 0);
    if (target_slot == left_slot && other_worn_left_list)
        equip_manager_unequip(c, actor, item, other_worn_left_list, 1, 0u, 0, 0);

    uint32_t new_list = item_list;
    if (form_type(item) == FORM_TYPE_WEAPON && target_slot &&
        (is_item_worn || is_item_worn_left) &&
        can_equip_both_hands(c, actor, item) && match_count < 2) {
        uint32_t unequip_list = is_item_worn_left ? item_worn_left_list
                                                   : item_worn_list;
        if (unequip_list) {
            uint32_t destroyed = equip_manager_unequip(c, actor, item, unequip_list,
                                                        1, 0u, 0, 0);
            new_list = destroyed ? 0u : unequip_list;
        }
    }
    equip_manager_equip(c, actor, item, new_list, 1, target_slot,
                        equip_sound, prevent_unequip);
}

static void actor_unequip_item_ex(CPU *c, uint32_t actor, uint32_t item,
                                  const uint32_t *args) {
    int32_t slot_id = (int32_t)args[1];
    int prevent_equip = args[2] != 0u;
    if (!actor || !item) return;
    uint32_t mgr = equip_manager();
    if (!mgr) return;
    uint32_t data = container_data_for_actor(c, actor);
    if (!data) return;
    uint32_t entry = find_entry_by_form(data, item);
    if (!entry) return;

    EntryLists lists;
    scan_entry_lists(c, entry, &lists);
    int32_t item_count = (int32_t)G32(entry + 8u);
    int32_t equip_count = (form_type(item) == FORM_TYPE_AMMO) ? item_count : 1;
    uint32_t target_slot = get_equip_slot_by_id(c, slot_id);
    uint32_t right_slot = get_right_slot(c);
    uint32_t left_slot = get_left_slot(c);

    int unequip_right = 0, unequip_left = 0;
    if (target_slot && target_slot == right_slot) {
        unequip_right = 1;
    } else if (target_slot && target_slot == left_slot) {
        unequip_left = 1;
    } else {
        unequip_right = 1;
        unequip_left = 1;
    }

    if (lists.worn_right && unequip_right) {
        update_cannot_wear(c, lists.worn_right, 0);
        equip_manager_unequip(c, actor, item, lists.worn_right, equip_count,
                              right_slot, 1, prevent_equip);
    }
    if (lists.worn_left && unequip_left) {
        update_cannot_wear(c, lists.worn_left, 0);
        equip_manager_unequip(c, actor, item, lists.worn_left, equip_count,
                              left_slot, 1, prevent_equip);
    }
}

static int magic_favorites_has_form(uint32_t form) {
    if (!form) return 0;
    uint32_t fav = G32(SKYRIM_MAGIC_FAVORITES_PTR);
    if (!fav) return 0;
    uint32_t entries = G32(fav + 0x08u);
    uint32_t count = G32(fav + 0x10u);
    if (!entries || count == 0) return 0;
    if (count > MAX_FAVORITE_WALK) count = MAX_FAVORITE_WALK;
    for (uint32_t i = 0; i < count; i++) {
        if (G32(entries + 4u * i) == form) return 1;
    }
    return 0;
}

static int container_has_hotkey_for_form(CPU *c, uint32_t player, uint32_t form) {
    uint32_t data = container_data_for_actor(c, player);
    if (!data) return 0;
    uint32_t node = entry_list_head(data);
    for (int i = 0; i < MAX_LIST_WALK && node; i++) {
        uint32_t entry = G32(node);
        if (!entry) break;
        if (G32(entry + 0u) == form) {
            uint32_t list = G32(entry + 4u);
            if (list) {
                uint32_t enode = list;
                for (int j = 0; j < MAX_LIST_WALK && enode; j++) {
                    uint32_t xlist = G32(enode);
                    if (!xlist) break;
                    if (list_has_type(c, xlist, EXTRA_HOTKEY) &&
                        extra_get_by_type(c, xlist, EXTRA_HOTKEY)) {
                        return 1;
                    }
                    enode = G32(enode + 4u);
                }
            }
        }
        node = G32(node + 4u);
    }
    return 0;
}

static uint32_t game_is_object_favorited(CPU *c, const uint32_t *args) {
    uint32_t form = args[0];
    uint32_t player = G32(SKYRIM_PLAYER_PTR);
    if (!player || !form) return 0u;
    uint32_t type = form_type(form);
    if (type == FORM_TYPE_SPELL || type == FORM_TYPE_SHOUT)
        return magic_favorites_has_form(form) ? 1u : 0u;
    return container_has_hotkey_for_form(c, player, form) ? 1u : 0u;
}

uint32_t skse_favorites(CPU *c, const char *fn, uint32_t self, const uint32_t *args) {
    if (!fn || !args) return 0u;
    uint32_t result = 0u;

    if (fn_is(fn, "GetEquippedObject"))
        result = actor_get_equipped_object(c, self, args[0]);
    else if (fn_is(fn, "GetEquippedItemId"))
        result = actor_get_equipped_item_id(c, self, args[0]);
    else if (fn_is(fn, "GetWornForm"))
        result = actor_get_worn_form(c, self, args[0]);
    else if (fn_is(fn, "GetWornItemId"))
        result = actor_get_worn_item_id(c, self, args[0]);
    else if (fn_is(fn, "EquipItemEx"))
        actor_equip_item_ex(c, self, args[0], args);
    else if (fn_is(fn, "EquipItemById"))
        actor_equip_item_by_id(c, self, args[0], args);
    else if (fn_is(fn, "UnequipItemEx"))
        actor_unequip_item_ex(c, self, args[0], args);
    else if (fn_is(fn, "IsObjectFavorited"))
        result = game_is_object_favorited(c, args);

    if (skse_trace) {
        uint32_t form = args[0];
        uint32_t form_id = form ? G32(form + 0x0Cu) : 0u;
        fprintf(stderr, "[skse:fav] %s self=%x form=%x formId=%x a1=%x res=%x\n",
                fn, self, form, form_id, args[1], result);
    }
    return result;
}
#endif
