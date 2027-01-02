#ifdef WITH_SKSE
// Skyrim Classic 1.9.32.0.8. All addresses below refer to the translated guest.
#include "skse.h"
#include <limits.h>
#include <unistd.h>

int skse_active, skse_trace;
extern _Atomic int skse_extended;
extern void skse_active_effects_reset(void);
extern const char *skse_extra_display_name(CPU *c, uint32_t form, uint32_t extra_list);
static _Thread_local char sidecar[PATH_MAX];

static void trace_sanitize(const char *src, char *dst, size_t cap) {
    if (!cap) return;
    if (!src) src = "";
    size_t i = 0;
    for (; src[i] && i + 1u < cap; i++) {
        char ch = src[i];
        if (ch == '"') ch = '\'';
        else if (ch == '\r' || ch == '\n') ch = ' ';
        dst[i] = ch;
    }
    dst[i] = '\0';
}

static const char *trace_form_name(uint32_t form) {
    if (!form) return "";
    uint32_t ft = MEM[form + 0x12u];
    uint32_t off = 0x18u;
    switch (ft) {
        case 26: case 27: case 41: case 42: case 30: case 46: case 52:
        case 22: case 23: case 21:
            off = 0x24u;
            break;
        default:
            break;
    }
    uint32_t name_ptr = G32(form + off);
    const char *s = name_ptr ? GSTR(name_ptr) : NULL;
    return s ? s : "";
}

static uint32_t find_item_movie(void) {
    static const char *const menus[] = {
        "InventoryMenu", "BarterMenu", "ContainerMenu", "GiftMenu"
    };
    for (size_t i = 0; i < sizeof menus / sizeof menus[0]; i++) {
        uint32_t menu = skse_find_menu(menus[i]);
        if (menu) {
            uint32_t view = G32(menu + 8u);
            if (view) return view;
        }
    }
    return 0u;
}

static float trace_f32(uint32_t addr) {
    float v;
    memcpy(&v, MEM + addr, 4);
    return v;
}

static uint32_t trace_extra_get_type(CPU *c, uint32_t node) {
    if (!node) return 0xFFFFFFFFu;
    uint32_t vt = G32(node);
    if (!vt) return 0xFFFFFFFFu;
    switch (vt) {
    case 0x010791B8u: return 0x24u;
    case 0x010791F8u: return 0x25u;
    case 0x01079528u: return 0x99u;
    case 0x01079318u: return 0x9Bu;
    case 0x01079258u: return 0x49u;
    case 0x010791E8u: return 0x3Du;
    case 0x01079D4Cu: return 0x15u;
    default: break;
    }
    if (vt >= 0x00400000u && vt < 0x02000000u) {
        uint32_t fn = G32(vt + 4u);
        if (fn >= 0x00400000u && fn < 0x02000000u && MEM[fn])
            return guest_call_thiscall(c, fn, node, 0, NULL);
    }
    return 0xFFFFFFFFu;
}

static uint32_t trace_find_extra(CPU *c, uint32_t list, uint32_t type) {
    if (!list) return 0u;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = MEM[presence + (type >> 3)];
        if ((bits & (uint8_t)(1u << (type & 7u))) == 0) return 0u;
    }
    uint32_t node = G32(list);
    for (int i = 0; i < 64 && node; i++) {
        if (trace_extra_get_type(c, node) == type) return node;
        node = G32(node + 4u);
    }
    return 0u;
}

static int trace_list_has_extra(CPU *c, uint32_t list, uint32_t type) {
    if (!list) return 0;
    uint32_t presence = G32(list + 4u);
    if (presence) {
        uint8_t bits = MEM[presence + (type >> 3)];
        return (bits & (uint8_t)(1u << (type & 7u))) != 0;
    }
    uint32_t node = G32(list);
    for (int i = 0; i < 64 && node; i++) {
        if (trace_extra_get_type(c, node) == type) return 1;
        node = G32(node + 4u);
    }
    return 0;
}

static void trace_player_state(CPU *c, const char *tag) {
    if (!skse_trace) return;
    uint32_t player = G32(0x1b2e8e4u);
    if (!player) return;

    uint32_t pm = G32(player + 0x88u);
    uint32_t left = pm ? G32(pm + 0x68u) : 0u;
    uint32_t right = pm ? G32(pm + 0x6Cu) : 0u;
    uint32_t shout = G32(player + 0x128u);

    uint32_t changes = trace_find_extra(c, player + 0x48u, 0x15u);
    uint32_t data = changes ? G32(changes + 8u) : 0u;
    uint32_t head = data ? G32(data) : 0u;

    uint32_t gold_form = skse_base_container_form(c, player, 0x0000000Fu);
    uint32_t left_extra = 0u, right_extra = 0u;
    uint32_t left_any = 0u, right_any = 0u;
    for (uint32_t node = head, i = 0; node && i < 512; i++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        if (!entry) break;
        uint32_t form = G32(entry);
        if (!form) continue;
        uint32_t form_id = G32(form + 0x0Cu);
        if (form_id == 0x0000000Fu && !gold_form) gold_form = form;
        int want_left = (left && form == left);
        int want_right = (right && form == right);
        if (want_left || want_right) {
            for (uint32_t lnode = G32(entry + 4u), j = 0; lnode && j < 64;
                 j++, lnode = G32(lnode + 4u)) {
                uint32_t xlist = G32(lnode);
                if (!xlist) break;
                if (want_left && !left_any) left_any = xlist;
                if (want_right && !right_any) right_any = xlist;
                if (want_left && !left_extra && trace_list_has_extra(c, xlist, 0x17u))
                    left_extra = xlist;
                if (want_right && !right_extra && trace_list_has_extra(c, xlist, 0x16u))
                    right_extra = xlist;
            }
        }
    }
    int shared_hands = left && right && left == right;
    uint32_t left_x = left_extra ? left_extra
                     : (shared_hands && right_extra) ? right_extra : left_any;
    uint32_t right_x = right_extra ? right_extra
                      : (shared_hands && left_extra) ? left_extra : right_any;
    int left_id = left ? (int)(int32_t)skse_calc_item_id(c, left, left_x) : 0;
    int right_id = right ? (int)(int32_t)skse_calc_item_id(c, right, right_x) : 0;
    uint32_t left_form_id = left ? G32(left + 0x0Cu) : 0u;
    uint32_t right_form_id = right ? G32(right + 0x0Cu) : 0u;
    int gold = gold_form ? (int)skse_item_total_count(c, player, gold_form) : 0;

    fprintf(stderr,
            "[skse:state] tag=%s gold=%d left=%x right=%x shout=%x leftId=%d rightId=%d leftFormId=%08x rightFormId=%08x\n",
            tag ? tag : "", gold, left, right, shout, left_id, right_id,
            left_form_id, right_form_id);

    uint32_t shown[256];
    unsigned item_lines = 0;
    for (uint32_t node = head, i = 0; node && i < 512 && item_lines < 256;
         i++, node = G32(node + 4u)) {
        uint32_t entry = G32(node);
        if (!entry) break;
        uint32_t form = G32(entry);
        if (!form) continue;
        int32_t count = skse_base_container_count(c, player, form) + (int32_t)G32(entry + 8u);
        uint32_t form_id = G32(form + 0x0Cu);
        int worn = 0, worn_left = 0, hotkey = 0, enchanted = 0;
        int tempered = 0, renamed = 0;
        int64_t special_count = 0;
        int plain_worn = 0, plain_worn_left = 0;
        for (uint32_t lnode = G32(entry + 4u), j = 0; lnode && j < 64;
             j++, lnode = G32(lnode + 4u)) {
            uint32_t xlist = G32(lnode);
            if (!xlist) break;
            int xworn = trace_list_has_extra(c, xlist, 0x16u);
            int xworn_left = trace_list_has_extra(c, xlist, 0x17u);
            int xench = trace_list_has_extra(c, xlist, 0x9Bu);
            int xtemp = trace_list_has_extra(c, xlist, 0x25u);
            if (!worn && xworn) worn = 1;
            if (!worn_left && xworn_left) worn_left = 1;
            if (!hotkey && trace_list_has_extra(c, xlist, 0x49u)) hotkey = 1;
            if (!enchanted && xench) enchanted = 1;
            if (!tempered && xtemp) tempered = 1;
            if (!renamed && trace_list_has_extra(c, xlist, 0x99u)) renamed = 1;
            uint32_t count_node = trace_find_extra(c, xlist, 0x24u);
            int32_t xc = count_node ? (int32_t)G32(count_node + 8u) : 1;
            if (xench || xtemp) {
                special_count += xc;
                const char *raw_name = skse_extra_display_name(c, form, xlist);
                if (!raw_name || !*raw_name) raw_name = trace_form_name(form);
                char namebuf[256];
                trace_sanitize(raw_name, namebuf, sizeof namebuf);
                fprintf(stderr,
                        "[skse:instance] formId=%08x itemId=%d equipped=%d worn=%d wornLeft=%d tempered=%d enchanted=%d name=\"%s\"\n",
                        form_id, (int32_t)skse_calc_item_id(c,form,xlist),
                        xworn || xworn_left, xworn, xworn_left, xtemp, xench, namebuf);
            } else {
                if (xworn) plain_worn = 1;
                if (xworn_left) plain_worn_left = 1;
            }
        }
        if ((tempered || enchanted) && count > special_count) {
            int plain_count = (int)(count - special_count);
            int plain_id = (int32_t)skse_calc_item_id(c, form, 0u);
            char plain_name[256];
            trace_sanitize(trace_form_name(form), plain_name, sizeof plain_name);
            fprintf(stderr,
                    "[skse:instance:plain] formId=%08x itemId=%d count=%d equipped=%d worn=%d wornLeft=%d name=\"%s\"\n",
                    form_id, plain_id, plain_count,
                    plain_worn || plain_worn_left, plain_worn, plain_worn_left,
                    plain_name);
        }
        int is_gold = form_id == 0x0000000Fu;
        int stackable = count > 1;
        if ((form_id >> 24) == 0xFFu) {
            char dyn_name[256];
            trace_sanitize(trace_form_name(form), dyn_name, sizeof dyn_name);
            fprintf(stderr,
                    "[skse:state:item] form=%08x formId=%08x count=%d worn=%d wornLeft=%d equipped=%d hotkey=%d favorited=%d enchanted=%d tempered=%d renamed=%d gold=%d stackable=%d name=\"%s\"\n",
                    form, form_id, count, worn, worn_left, worn || worn_left,
                    hotkey, hotkey, enchanted, tempered, renamed, is_gold, stackable,
                    dyn_name);
        } else {
            fprintf(stderr,
                    "[skse:state:item] form=%08x formId=%08x count=%d worn=%d wornLeft=%d equipped=%d hotkey=%d favorited=%d enchanted=%d tempered=%d renamed=%d gold=%d stackable=%d\n",
                    form, form_id, count, worn, worn_left, worn || worn_left,
                    hotkey, hotkey, enchanted, tempered, renamed, is_gold, stackable);
        }
        shown[item_lines++] = form;
    }

    // A zero delta can remove the change entry entirely, e.g. when restoring
    // the actor's original iron sword before tempering it.
    uint32_t base = skse_actor_base_container(c, player);
    uint32_t rows = base ? G32(base + 4u) : 0;
    uint32_t size = base ? G32(base + 8u) : 0;
    for (uint32_t i = 0; rows && i < size && i < 1024 && item_lines < 256; i++) {
        uint32_t row = G32(rows + i * 4u);
        uint32_t form = row ? G32(row + 4u) : 0;
        if (!form) continue;
        unsigned j = 0;
        while (j < item_lines && shown[j] != form) j++;
        if (j != item_lines) continue;
        int count = skse_item_total_count(c, player, form);
        uint32_t id = G32(form + 0x0cu);
        if ((id >> 24) == 0xFFu) {
            char dyn_name[256];
            trace_sanitize(trace_form_name(form), dyn_name, sizeof dyn_name);
            fprintf(stderr,
                    "[skse:state:item] form=%08x formId=%08x count=%d worn=0 wornLeft=0 equipped=0 hotkey=0 favorited=0 enchanted=0 tempered=0 renamed=0 gold=%d stackable=%d name=\"%s\"\n",
                    form, id, count, id == 0xfu, count > 1, dyn_name);
        } else {
            fprintf(stderr,
                    "[skse:state:item] form=%08x formId=%08x count=%d worn=0 wornLeft=0 equipped=0 hotkey=0 favorited=0 enchanted=0 tempered=0 renamed=0 gold=%d stackable=%d\n",
                    form, id, count, id == 0xfu, count > 1);
        }
        shown[item_lines++] = form;
    }

    uint32_t effect_list = 0u;
    uint32_t mt_vt = G32(player + 0x54u);
    if (mt_vt && G32(mt_vt + 7u * 4u))
        effect_list = skse_virtual(c, player + 0x54u, 7, 0, NULL);
    unsigned effect_count = 0;
    for (uint32_t node = effect_list, i = 0; node && i < 4096; i++, node = G32(node + 4u)) {
        if (G32(node)) effect_count++;
    }
    fprintf(stderr, "[skse:state:eff] count=%u\n", effect_count);
    unsigned effect_shown = 0;
    for (uint32_t node = effect_list, i = 0; node && i < 4096 && effect_shown < 16;
         i++, node = G32(node + 4u)) {
        uint32_t e = G32(node);
        if (!e) continue;
        float duration = trace_f32(e + 0x4Cu);
        float elapsed = trace_f32(e + 0x48u);
        float magnitude = trace_f32(e + 0x50u);
        uint32_t form_id = 0u;
        uint32_t effect_item = G32(e + 0x34u);
        if (effect_item) {
            uint32_t mgef = G32(effect_item + 0x0Cu);
            if (mgef) form_id = G32(mgef + 0x0Cu);
        }
        if (!form_id) {
            uint32_t item = G32(e + 0x30u);
            if (item) form_id = G32(item + 0x0Cu);
        }
        fprintf(stderr,
                "[skse:state:eff] duration=%.2f elapsed=%.2f magnitude=%.2f formId=%08x\n",
                duration, elapsed, magnitude, form_id);
        effect_shown++;
    }
}

static void version(CPU *c) {
    uint32_t console = G32(0x1b10b58);
    if (console) {
        uint32_t msg = skse_string("MacBeth SKSE 1.7.3 (SkyUI subset, release 48)");
        guest_call_thiscall(c, 0x8486f0, console, 2, (uint32_t[]){msg,0});
        gfree(msg);
    }
    trace_player_state(c, "console");
    uint32_t out = ARG(c,6);
    if (out) memcpy(MEM+out, &(double){1}, sizeof(double));
    RET(c,1,0);
}

void skse_init(void) {
    const char *mode = getenv("SKYRIM_SCRIPT_EXT");
    if (!mode || !atoi(mode)) return;
    const char *trace = getenv("SKYRIM_TRACE_SKSE");
    skse_trace = trace && atoi(trace) != 0;
    // Reuse the short name of a disabled debug command in the guest console table.
    uint32_t cmd = 0x124d8b8;
    if (!G32(cmd) || strcmp(GSTR(G32(cmd)), "TestHandleManagerWarnAndKillSDM") ||
        G32(cmd+0x18) != 0x9b86f0 || G32(cmd+16)) {
        fprintf(stderr, "[skse] console table mismatch, mode disabled\n");
        return;
    }
    P32(cmd+4, G32(cmd));
    P32(cmd, skse_string("GetSKSEVersion"));
    P32(cmd+0x18,script_thunk_alloc("GetSKSEVersion",version));
    skse_active = 1;
    fprintf(stderr,"[skse] Skyrim Classic, experimental SkyUI 5.1 compatibility enabled\n");
}

static void save_path(const char *name) {
    sidecar[0] = 0;
    const char *dir = getenv("FNV_SAVES_DIR"), *user = getenv("SKYRIM_USER_DIR");
    if (!name || !*name || strpbrk(name,"/\\:") || (!dir && !user)) return;
    int n = snprintf(sidecar,sizeof sidecar,"%s%s/%s.macbeth-skse",
                     dir ? dir : user,dir ? "" : "/My Games/Skyrim/Saves", name);
    if (n < 0 || n >= (int)sizeof sidecar) sidecar[0]=0;
}

static void events_file(int writing) {
    if (!*sidecar) return;
    char tmp[PATH_MAX];
    if (snprintf(tmp,sizeof tmp,"%s.XXXXXX",sidecar) >= (int)sizeof tmp) return;
    int fd = writing ? mkstemp(tmp) : -1;
    FILE *fp = writing ? (fd >= 0 ? fdopen(fd,"wb") : NULL) : fopen(sidecar,"rb");
    if (!fp) {
        if (fd >= 0) { close(fd); unlink(tmp); }
        return;
    }
    if (skse_trace) fprintf(stderr,"[skse] %s registrations %s\n",writing?"saving":"loading",sidecar);
    skse_events_io(fp,writing);
    int failed = ferror(fp);
    if (fclose(fp)) failed=1;
    if (writing && (failed || rename(tmp,sidecar))) unlink(tmp);
}

void skse_hook(CPU *c,uint32_t site,uint32_t view,uint32_t esp) {
    if (!skse_active) return;
    uint32_t sp = REG(c,R_ESP), obj = REG(c,R_EAX);
    switch (site) {
    case 0x8d83cb: skse_papyrus(c,G32(G32(sp))); skse_translate_deferred(c); break;
    case 0x69c82f: skse_events_init(c); skse_translate_deferred(c); break;
    case 0xa5db78: skse_ui_flush(c); break;
    case 0x69d9a7: if (obj) skse_translate(c,obj); break;
    case 0x84fc93: {
        static int hits;
        uint32_t name_ptr=G32(sp+0x0c);
        const char *name=name_ptr ? GSTR(name_ptr) : NULL;
        if (skse_trace && hits<3) {
            fprintf(stderr,"[skse:hook] 84fc93 name=%s effArr=%x args=%x num=%u\n",
                    name?name:"",G32(sp+0x90),G32(sp+0x10),G32(sp+0x14));
            hits++;
        }
        if (name && !strcmp(name,"SetCategoriesList"))
            skse_extend_alchemy_categories(c,G32(sp+0x90),G32(sp+0x10),G32(sp+0x14));
        break;
    }
    case 0x856cdd: // Smithing
    case 0x84e1cd: // Constructible objects
    case 0x84e5e0: { // Alchemy
        static _Thread_local struct { uint32_t dest, data, sub; } craft_stack[8];
        static _Thread_local int craft_depth;
        static int hits[3];
        int hi = site==0x856cdd ? 0 : (site==0x84e1cd ? 1 : 2);
        if (!view) {
            if (craft_depth < 8) {
                craft_stack[craft_depth].dest = G32(sp + 4u);
                craft_stack[craft_depth].data = G32(sp + 8u);
                craft_stack[craft_depth].sub = G32(sp + 12u);
            }
            craft_depth++;
            break;
        }
        if (craft_depth <= 0) break;
        craft_depth--;
        if (craft_depth >= 8) break;
        uint32_t dest = craft_stack[craft_depth].dest;
        uint32_t data = craft_stack[craft_depth].data;
        uint32_t subMenu = craft_stack[craft_depth].sub;
        if (skse_trace && hits[hi]<3) {
            fprintf(stderr,"[skse:hook] %x ext=%d dest=%x data=%x data0=%x sub=%x\n",
                    site,(int)skse_extended,dest,data,data?G32(data):0,subMenu);
            hits[hi]++;
        }
        if (!skse_extended || !dest || !data || !G32(data)) break;
        uint32_t entry=G32(data);
        uint32_t movie=subMenu?G32(subMenu+0x0c):0;
        if (site==0x84e1cd) {
            uint32_t form=G32(entry+0x24);
            if (form) {
                uint32_t tmp=gmalloc(12);
                P32(tmp,form); P32(tmp+4,0); P32(tmp+8,0);
                skse_extend_item_ex(c,dest,form,tmp,movie,SKSE_EXT_KEYWORDS|SKSE_EXT_ITEM_INFO);
                gfree(tmp);
            }
        } else {
            skse_extend_item_ex(c,dest,G32(entry),entry,movie,SKSE_EXT_KEYWORDS|SKSE_EXT_ITEM_INFO);
        }
        break;
    }
    case 0x85c618: // Favorites, inventory entry in ESI
    case 0x85c073: // Favorites, spell in EBP
    case 0x85c346: // Vampire powers
    case 0x84e4f2: { // Enchanting
        if (!view || !skse_extended) break;
        SETREG(c,R_ESP,esp);
        if (site==0x84e4f2) {
            static int ehits;
            uint32_t row=G32(view);
            if (skse_trace && ehits<5) {
                fprintf(stderr,"[skse:hook] 84e4f2 view=%x row=%x ff=%x d10=%x\n",
                        view,row,row?G32(row+8):0,row?G32(row+16):0);
                ehits++;
            }
            if (row) {
                uint32_t ff=G32(row+8);
                uint32_t cm=skse_find_menu("Crafting Menu");
                uint32_t movie=cm?G32(cm+8):0;
                if (movie) skse_layout_enchanting(c,movie);
                uint32_t dest=esp+0x10;
                if (ff&0x4f) {
                    uint32_t entry=G32(row+16);
                    if (entry && G32(entry))
                        skse_extend_item_ex(c,dest,G32(entry),entry,movie,
                                            SKSE_EXT_KEYWORDS|SKSE_EXT_ITEM_INFO|SKSE_EXT_DISENCHANT);
                } else if (ff&0x30) {
                    uint32_t form=G32(row+16);
                    if (form) skse_extend_item_ex(c,dest,form,0,movie,0);
                }
            }
        } else {
            uint32_t fm=skse_find_menu("FavoritesMenu");
            uint32_t movie=fm?G32(fm+8):0;
            if (site==0x85c618)
                skse_extend_item_ex(c,esp+0x20,G32(view),view,movie,
                                    SKSE_EXT_KEYWORDS|SKSE_EXT_ITEM_ID);
            else
                skse_extend_item_ex(c,esp+0x28,view,0,movie,SKSE_EXT_MAGIC_ID);
        }
        SETREG(c,R_ESP,sp);
        break;
    }
    case 0xa60d38:
        // The translator keeps ESP and ESI in locals at this instruction.
        SETREG(c,R_ESP,esp);
        skse_movie(c,view);
        SETREG(c,R_ESP,sp);
        break;
    case 0x8433f9:
    case 0x874329:
        if (obj && skse_extended) {
            uint32_t entry = site == 0x8433f9 ? G32(obj+4) : 0;
            if (site == 0x8433f9 && !entry) break;
            uint32_t form = entry ? G32(entry) : G32(obj+12);
            if (form) {
                if (site==0x8433f9) {
                    skse_extend_item_ex(c,obj+16,form,entry,find_item_movie(),SKSE_EXT_KEYWORDS);
                } else {
                    uint32_t mm=skse_find_menu("MagicMenu");
                    uint32_t movie=mm?G32(mm+8):0;
                    skse_extend_item_ex(c,obj+16,form,0,movie,0);
                }
            }
        }
        break;
    case 0x6816b2: save_path(GSTR(ARG(c,0))); events_file(1); trace_player_state(c,"save"); break;
    case 0x682275: save_path(GSTR(ARG(c,0))); break;
    case 0x8d69a7: case 0x8d6e16: skse_events_reset(); skse_active_effects_reset(); break;
    case 0x8d6b79: if (obj & 255) events_file(0); trace_player_state(c,"load"); break;
    default: break;
    case 0x8d657a: skse_event_register(c,"UnregisterForAll", (uint64_t)ARG(c,1)<<32 | ARG(c,0),NULL,NULL,0); break;
    }
}
#endif // WITH_SKSE
