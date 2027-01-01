// Skyrim LE (1.9.32.0.8) SkyUI item-card data extension.
// Layouts/offsets follow the SKSE 1.07.03 ABI (GameForms.h/GameFormComponents.h/
// GameObjects.h/GameExtraData.h).  All guest pointers are 32-bit guest addresses.
#ifdef WITH_SKSE
#include <math.h>
#include <string.h>
#include "skse.h"

extern void skse_gfx_number(CPU *c, uint32_t value, const char *key, double num);
extern void skse_gfx_bool(CPU *c, uint32_t value, const char *key, int flag);

// Form types (FormType enum in GameForms.h).
enum {
    FT_Enchantment = 21,
    FT_EffectSetting = 18,
    FT_Spell = 22,
    FT_ScrollItem = 23,
    FT_Armor = 26,
    FT_Book = 27,
    FT_Ingredient = 30,
    FT_Weapon = 41,
    FT_Ammo = 42,
    FT_Potion = 46,
    FT_SoulGem = 52
};

// Game entry points (Skyrim LE 1.9.32.0.8, from SKSE member-function addresses).
enum {
    FN_INVENTORY_ENTRY_GENERATE_NAME = 0x00475AA0u,
    FN_MAGIC_ITEM_GET_COSTLIEST_EFFECT = 0x00407860u,
    FN_PLAYER_GET_ARMOR_VALUE = 0x007307E0u,
    FN_PLAYER_GET_DAMAGE = 0x00730810u,
    ADDR_THE_PLAYER = 0x01B2E8E4u
};

// TESForm: flags +0x08, formID +0x0C, formType (uint8) +0x12.
static uint8_t rd8(uint32_t a) { return MEM[a]; }
static uint16_t rd16(uint32_t a) { uint16_t v; memcpy(&v, MEM + a, 2); return v; }
static float rdf(uint32_t a) { float v; memcpy(&v, MEM + a, 4); return v; }

static int form_type(uint32_t form) { return (int)rd8(form + 0x12u); }

static int guest_fn_present(uint32_t fn) {
    return fn != 0u && MEM[fn] != 0;
}

// The host bridge exposes pointer returns through EAX, but MSVC returns doubles in x87 ST0.
// Mirror the bridge's call frame and sample ST0 (rt.h keeps ST0 at register-file +4352).
static double call_double_thiscall(CPU *c, uint32_t fn, uint32_t this_ptr,
                                   int nargs, const uint32_t *args) {
    CPU saved = *c;
    uint32_t sp = (REG(c, R_ESP) - 64u - 4u * (uint32_t)nargs) & ~15u;
    P32(sp, HOST_EXIT_THUNK);
    for (int i = 0; i < nargs; i++)
        P32(sp + 4u + 4u * (uint32_t)i, args[i]);
    SETREG(c, R_ESP, sp);
    SETREG(c, R_ECX, this_ptr);
    rt_call(c, fn);
    double result;
    memcpy(&result, c->r + 4352, sizeof result);
    *c = saved;
    return result;
}

static double call_double_cdecl(CPU *c, uint32_t fn, int nargs, const uint32_t *args) {
    CPU saved = *c;
    uint32_t sp = (REG(c, R_ESP) - 64u - 4u * (uint32_t)nargs) & ~15u;
    P32(sp, HOST_EXIT_THUNK);
    for (int i = 0; i < nargs; i++)
        P32(sp + 4u + 4u * (uint32_t)i, args[i]);
    SETREG(c, R_ESP, sp);
    rt_call(c, fn);
    double result;
    memcpy(&result, c->r + 4352, sizeof result);
    *c = saved;
    return result;
}

static uint32_t dynamic_cast_guest(CPU *c, uint32_t obj, uint32_t from_rtti, uint32_t to_rtti) {
    if (!obj || !guest_fn_present(0xf51daeu)) return 0u;
    uint32_t args[5] = { obj, 0u, from_rtti, to_rtti, 0u };
    return guest_call_cdecl(c, 0xf51daeu, 5, args);
}

static uint32_t extra_get_type_fast(CPU *c, uint32_t node) {
    if (!node) return 0xFFFFFFFFu;
    uint32_t vt = G32(node);
    if (!vt) return 0xFFFFFFFFu;
    switch (vt) {
    case 0x010791B8u: return 0x24u; // ExtraCount
    case 0x010791F8u: return 0x25u; // ExtraHealth
    case 0x01079528u: return 0x99u; // ExtraTextDisplayData
    case 0x01079318u: return 0x9Bu; // ExtraEnchantment
    case 0x01079258u: return 0x49u; // ExtraHotkey
    case 0x010791E8u: return 0x3Du; // ExtraCannotWear
    case 0x01079D4Cu: return 0x15u; // ExtraContainerChanges
    default: break;
    }
    uint32_t fn = G32(vt + 4u);
    if (fn >= 0x00400000u && fn < 0x02000000u && guest_fn_present(fn))
        return guest_call_thiscall(c, fn, node, 0, NULL);
    return 0xFFFFFFFFu;
}

static uint32_t extra_find(CPU *c, uint32_t list, uint32_t type) {
    if (!list) return 0u;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = MEM[presence + (type >> 3)];
        if ((bits & (uint8_t)(1u << (type & 7u))) == 0) return 0u;
    }
    uint32_t node = G32(list);
    for (int i = 0; i < 64 && node; i++) {
        if (extra_get_type_fast(c, node) == type) return node;
        node = G32(node + 4u);
    }
    return 0u;
}

static double round_away(double v) {
    return (v >= 0.0) ? floor(v + 0.5) : ceil(v - 0.5);
}

// Standard CRC-32 with an explicit initial seed, matching HashUtil::CRC32(str, start).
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

// Fallback full name lookup (used only when the guest GenerateName entry point is unavailable).
static const char *form_full_name(uint32_t form) {
    int ft = form_type(form);
    uint32_t name_ptr = 0;
    switch (ft) {
    case FT_Armor:
    case FT_Book:
    case FT_Weapon:
    case FT_Ammo:
    case FT_Ingredient:
    case FT_Potion:
    case FT_SoulGem:
    case FT_Spell:
    case FT_ScrollItem:
    case FT_Enchantment:
        // TESFullName lives at +0x20 on TESBoundObject item forms; name.data is +4 inside it.
        name_ptr = G32(form + 0x24u);
        break;
    default:
        // TESFullName at +0x14 on non-bound forms (e.g. EffectSetting).
        name_ptr = G32(form + 0x18u);
        break;
    }
    return GSTR(name_ptr);
}

const char *skse_extra_display_name(CPU *c, uint32_t form, uint32_t extra_list) {
    if (!form || !extra_list) return NULL;
    float health = 1.0f;
    uint32_t x_health = extra_find(c, extra_list, 0x25u);
    if (x_health) memcpy(&health, MEM + x_health + 8u, 4);

    uint32_t x_text = extra_find(c, extra_list, 0x99u);
    if (!x_text && guest_fn_present(0x418590u))
        x_text = guest_call_thiscall(c, 0x418590u, extra_list, 0, NULL);

    if (x_text && guest_fn_present(0x428ca0u)) {
        uint32_t hbits;
        memcpy(&hbits, &health, 4);
        uint32_t args[2] = { form, hbits };
        uint32_t r = guest_call_thiscall(c, 0x428ca0u, x_text, 2, args);
        return r ? GSTR(r) : NULL;
    }

    if (!x_text && health != 1.0f && guest_fn_present(0x428ca0u)) {
        uint32_t tmp = gmalloc(0x20);
        if (tmp) {
            memset(MEM + tmp, 0, 0x20);
            P32(tmp, 0x01079528u);
            P32(tmp + 0x14u, 0xFFFFFFFFu);
            float defh = 1.0f;
            memcpy(MEM + tmp + 0x18u, &defh, 4);
            uint32_t hbits;
            memcpy(&hbits, &health, 4);
            uint32_t args[2] = { form, hbits };
            uint32_t r = guest_call_thiscall(c, 0x428ca0u, tmp, 2, args);
            const char *s = r ? GSTR(r) : NULL;
            if (s && !(r >= tmp && r < tmp + 0x20u)) {
                gfree(tmp);
                return s;
            }
            static _Thread_local char namebuf[256];
            if (s) {
                strncpy(namebuf, s, 255);
                namebuf[255] = 0;
                gfree(tmp);
                return namebuf;
            }
            gfree(tmp);
        }
    }
    return NULL;
}

// Shared with the favorites menu: CRC32(generated item name, formID & 0x00FFFFFF).
uint32_t skse_item_id(CPU *c, uint32_t entry) {
    if (!c || !entry) return 0u;
    uint32_t form = G32(entry);
    if (!form) return 0u;

    const char *name = NULL;
    if (guest_fn_present(FN_INVENTORY_ENTRY_GENERATE_NAME)) {
        uint32_t name_addr = guest_call_thiscall(c, FN_INVENTORY_ENTRY_GENERATE_NAME, entry, 0, NULL);
        name = GSTR(name_addr);
    }
    if (!name) name = form_full_name(form);
    if (!name) name = "";
    return crc32_seeded(name, G32(form + 0x0Cu) & 0x00FFFFFFu);
}

uint32_t skse_calc_item_id(CPU *c, uint32_t form, uint32_t extra_list) {
    if (!form) return 0u;
    const char *name = extra_list ? skse_extra_display_name(c, form, extra_list) : NULL;
    if (!name || !*name) name = form_full_name(form);
    if (!name || !*name) return 0u;
    return crc32_seeded(name, G32(form + 0x0Cu) & 0x00FFFFFFu);
}

static void extend_weapon(CPU *c, uint32_t value, uint32_t form) {
    double weapon_type = (double)rd8(form + 0xF1u); // TESObjectWEAP::GameData.type
    skse_gfx_number(c, value, "subType", weapon_type); // deprecated alias
    skse_gfx_number(c, value, "weaponType", weapon_type);
    skse_gfx_number(c, value, "speed", (double)rdf(form + 0xC4u));
    skse_gfx_number(c, value, "reach", (double)rdf(form + 0xC8u));
    skse_gfx_number(c, value, "stagger", (double)rdf(form + 0xDCu));
    skse_gfx_number(c, value, "critDamage", (double)rd16(form + 0xFCu));
    skse_gfx_number(c, value, "minRange", (double)rdf(form + 0xCCu));
    skse_gfx_number(c, value, "maxRange", (double)rdf(form + 0xD0u));
    skse_gfx_number(c, value, "baseDamage", (double)rd16(form + 0x6Cu)); // TESAttackDamageForm

    uint32_t equip_slot = G32(form + 0x7Cu); // BGSEquipType::unk04/equipSlot
    if (equip_slot)
        skse_gfx_number(c, value, "equipSlot", (double)G32(equip_slot + 0x0Cu));
}

static void extend_book(CPU *c, uint32_t value, uint32_t form) {
    uint8_t flags = rd8(form + 0x94u);
    uint8_t book_type = rd8(form + 0x95u);
    skse_gfx_number(c, value, "flags", (double)flags);
    skse_gfx_number(c, value, "bookType", (double)book_type);

    // TESObjectBOOK::Data::GetSanitizedType(): spell takes priority over skill.
    uint32_t teaches = G32(form + 0x98u);
    if (flags & (1u << 2)) { // kType_Spell
        uint32_t taught_spell = teaches;
        double spell_id = taught_spell ? (double)G32(taught_spell + 0x0Cu) : -1.0;
        skse_gfx_number(c, value, "teachesSpell", spell_id);
    } else if (flags & (1u << 0)) { // kType_Skill
        skse_gfx_number(c, value, "teachesSkill", (double)teaches);
    }
}

static void extend_effect_setting(CPU *c, uint32_t value, uint32_t mgef) {
    uint32_t effect_name = G32(mgef + 0x18u);
    if (effect_name) skse_gfx_string_unmanaged(c, value, "effectName", effect_name);
    // EffectSetting::properties begins at +0x38; 0x14 TESFullName, 0x1C menu, 0x24 keywords.
    uint32_t school = G32(mgef + 0x44u); // properties.school
    skse_gfx_number(c, value, "subType", (double)school); // deprecated alias
    skse_gfx_number(c, value, "effectFlags", (double)G32(mgef + 0x38u));
    skse_gfx_number(c, value, "school", (double)school);
    skse_gfx_number(c, value, "skillLevel", (double)G32(mgef + 0x60u));
    skse_gfx_number(c, value, "archetype", (double)G32(mgef + 0x78u));
    skse_gfx_number(c, value, "deliveryType", (double)G32(mgef + 0x8Cu));
    skse_gfx_number(c, value, "castTime", (double)rdf(mgef + 0x68u));
    skse_gfx_number(c, value, "delayTime", (double)rdf(mgef + 0xCCu));
    skse_gfx_number(c, value, "actorValue", (double)G32(mgef + 0x7Cu));
    skse_gfx_number(c, value, "castType", (double)G32(mgef + 0x88u));
    skse_gfx_number(c, value, "magicType", (double)G32(mgef + 0x48u));
}

// Fallback when the guest GetCostliestEffectItem entry point is unavailable: pick the
// highest-cost entry from MagicItem::effectItemList (tArray at +0x34, count at +0x3C).
static uint32_t find_costliest_effect(uint32_t form) {
    uint32_t entries = G32(form + 0x34u);
    uint32_t count = G32(form + 0x3Cu);
    if (!entries || !count) return 0u;
    uint32_t best = 0u;
    float best_cost = -1.0f;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t eff = G32(entries + 4u * i);
        if (!eff) continue;
        float cost = rdf(eff + 0x10u);
        if (!best || cost > best_cost) {
            best = eff;
            best_cost = cost;
        }
    }
    return best;
}

static void extend_magic_item(CPU *c, uint32_t value, uint32_t form, int ft) {
    if (ft == FT_Spell || ft == FT_ScrollItem || ft == FT_Ingredient ||
        ft == FT_Potion || ft == FT_Enchantment) {
        uint32_t spell_name = G32(form + 0x24u);
        if (spell_name) skse_gfx_string_unmanaged(c, value, "spellName", spell_name);

        uint32_t effect = 0u;
        if (guest_fn_present(FN_MAGIC_ITEM_GET_COSTLIEST_EFFECT)) {
            uint32_t args[2] = { 5u, 0u };
            effect = guest_call_thiscall(c, FN_MAGIC_ITEM_GET_COSTLIEST_EFFECT, form, 2, args);
        } else {
            effect = find_costliest_effect(form);
        }
        if (effect) {
            skse_gfx_number(c, value, "magnitude", (double)rdf(effect + 0x00u));
            skse_gfx_number(c, value, "duration", (double)G32(effect + 0x08u));
            skse_gfx_number(c, value, "area", (double)G32(effect + 0x04u));
            uint32_t mgef = G32(effect + 0x0Cu);
            if (mgef) extend_effect_setting(c, value, mgef);
        }

        // SpellItem (SPEL/SCRL): data at +0x6C, equipType at +0x50.
        if (ft == FT_Spell || ft == FT_ScrollItem) {
            skse_gfx_number(c, value, "spellType", (double)G32(form + 0x74u));
            skse_gfx_number(c, value, "trueCost", (double)G32(form + 0x6Cu));
            uint32_t equip_slot = G32(form + 0x54u);
            if (equip_slot)
                skse_gfx_number(c, value, "equipSlot", (double)G32(equip_slot + 0x0Cu));
        }

        // EnchantmentItem: base form flags (TESForm::flags at +0x08).
        if (ft == FT_Enchantment)
            skse_gfx_number(c, value, "flags", (double)G32(form + 0x08u));
    } else if (ft == FT_EffectSetting) {
        extend_effect_setting(c, value, form);
    }
    // Shout words need string/array/object creation (not exposed by this host bridge).
}

void skse_extend_item_ex(CPU *c, uint32_t value, uint32_t form, uint32_t entry,
                         uint32_t movie, unsigned flags) {
    if (!c || !value) return;
    if (!form && entry) form = G32(entry);
    if (!form) return;

    int ft = form_type(form);

    // CommonItemData
    skse_gfx_number(c, value, "formType", (double)ft);
    skse_gfx_number(c, value, "formId", (double)G32(form + 0x0Cu));

    // StandardItemData
    switch (ft) {
    case FT_Armor:
        // BGSBipedObjectForm at +0xE0: data.parts +0x04, data.weightClass +0x08.
        skse_gfx_number(c, value, "partMask", (double)G32(form + 0xE4u));
        skse_gfx_number(c, value, "weightClass", (double)G32(form + 0xE8u));
        break;
    case FT_Ammo:
        // TESAmmo::settings at +0x8C: projectile, flags +0x04, damage +0x08.
        skse_gfx_number(c, value, "flags", (double)G32(form + 0x90u));
        break;
    case FT_Weapon:
        extend_weapon(c, value, form);
        break;
    case FT_SoulGem:
        skse_gfx_number(c, value, "soulSize", (double)rd8(form + 0x8Cu));
        skse_gfx_number(c, value, "gemSize", (double)rd8(form + 0x8Du));
        break;
    case FT_Potion:
        // AlchemyItem::itemData at +0xA4: value +0, flags +0x04.
        skse_gfx_number(c, value, "flags", (double)G32(form + 0xA8u));
        break;
    case FT_Book:
        extend_book(c, value, form);
        break;
    default:
        break;
    }

    // InventoryData
    if (entry) {
        uint32_t player = G32(ADDR_THE_PLAYER);
        if (ft == FT_Armor) {
            double armor;
            if (player && guest_fn_present(FN_PLAYER_GET_ARMOR_VALUE)) {
                uint32_t arg = entry;
                armor = call_double_thiscall(c, FN_PLAYER_GET_ARMOR_VALUE, player, 1, &arg);
            } else {
                armor = (double)G32(form + 0x110u) / 100.0; // armorValTimes100
            }
            skse_gfx_number(c, value, "armor", round_away(armor));
        } else if (ft == FT_Weapon || ft == FT_Ammo) {
            double damage;
            if (player && guest_fn_present(FN_PLAYER_GET_DAMAGE)) {
                uint32_t arg = entry;
                damage = call_double_thiscall(c, FN_PLAYER_GET_DAMAGE, player, 1, &arg);
            } else if (ft == FT_Weapon) {
                damage = (double)rd16(form + 0x6Cu);
            } else {
                damage = (double)rdf(form + 0x94u);
            }
            skse_gfx_number(c, value, "damage", round_away(damage));
        }
    }

    // MagicItemData
    extend_magic_item(c, value, form, ft);

    // Keywords
    if ((flags & SKSE_EXT_KEYWORDS) && movie) {
        uint32_t kw = dynamic_cast_guest(c, form, 0x123b000u, 0x123b0f4u);
        if (kw) skse_gfx_keywords(c, movie, value, kw);
    }

    // ItemInfoData
    if ((flags & SKSE_EXT_ITEM_INFO) && entry) {
        if (guest_fn_present(0x475450u)) {
            uint32_t r = guest_call_thiscall(c, 0x475450u, entry, 0, NULL);
            skse_gfx_number(c, value, "value", (double)(int32_t)r);
        }
        if (guest_fn_present(0x457ec0u)) {
            double w = call_double_cdecl(c, 0x457ec0u, 1, &form);
            skse_gfx_number(c, value, "weight", w);
        }
        uint32_t player = G32(0x1b2e8e4u);
        if (player && guest_fn_present(0x477010u)) {
            uint32_t args[2] = { player, 1u };
            int owned = guest_call_thiscall(c, 0x477010u, entry, 2, args) & 255;
            skse_gfx_number(c, value, "isStolen", owned ? 0.0 : 1.0);
        }
    }

    // CraftDisenchantData
    if ((flags & SKSE_EXT_DISENCHANT) && entry) {
        uint32_t ench = 0u;
        uint32_t ench_comp = dynamic_cast_guest(c, form, 0x123b000u, 0x123babcu);
        if (ench_comp) ench = G32(ench_comp + 4u);
        if (!ench) {
            uint32_t list = G32(entry + 4u);
            for (int i = 0; list && i < 4096; i++, list = G32(list + 4u)) {
                uint32_t xlist = G32(list);
                if (!xlist) break;
                uint32_t x_ench = extra_find(c, xlist, 0x9Bu);
                if (x_ench) {
                    ench = G32(x_ench + 8u);
                    if (ench) break;
                }
            }
        }
        if (ench && G32(ench + 0x24u))
            skse_gfx_string_unmanaged(c, value, "effectName", G32(ench + 0x24u));
    }

    // Uniquely identify the inventory/favorites item (classic SKSE signed SInt32 value).
    if ((flags & SKSE_EXT_ITEM_ID) && entry) {
        uint32_t id = skse_item_id(c, entry);
        skse_gfx_number(c, value, "itemId", (double)(int32_t)id);
    } else if ((flags & SKSE_EXT_MAGIC_ID) && form) {
        uint32_t id = skse_calc_item_id(c, form, 0);
        skse_gfx_number(c, value, "itemId", (double)(int32_t)id);
    }

    if (skse_trace && (flags & (SKSE_EXT_ITEM_INFO | SKSE_EXT_DISENCHANT | SKSE_EXT_MAGIC_ID)))
        fprintf(stderr, "[skse:inv] form=%08x flags=%x type=%d\n", form, flags, ft);
}

void skse_extend_item(CPU *c, uint32_t value, uint32_t form, uint32_t entry) {
    skse_extend_item_ex(c, value, form, entry, 0, entry ? SKSE_EXT_ITEM_ID : 0);
}
#endif
