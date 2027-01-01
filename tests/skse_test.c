// Synthetic 32-bit guest. No game files or mod downloads required.
#include "skse.h"
#include <assert.h>
#include <math.h>
#include <unistd.h>

void skse_input_event(uint32_t code, const char *control, int down);
extern void skse_active_effects_reset(void);
uint8_t *MEM;
int rt_has_fn(uint32_t addr) { return 0; }
static uint32_t top = 0x2000000;
static int calls, events, items;
static int sink_dispatches;
static uint64_t dispatched_handles[16];
static int dispatched_count;
static uint32_t test_menu_disp, test_input_disp, test_menu_sink, test_input_sink;
static uint32_t test_translator;
static int test_stream_valid;
static const char *test_loose_path;
static char test_loose_rel[256];
static char test_resource_path[256];
uint32_t gmalloc(uint32_t size) {
    uint32_t addr = top;
    top += (size + 15) & ~15u;
    assert(top < 0x3000000);
    return addr;
}
void gfree(uint32_t addr) { (void)addr; }
void host_vfs_resolve_read(const char *rel, char *out, size_t n) {
    if (rel) snprintf(test_loose_rel, sizeof test_loose_rel, "%s", rel);
    if (test_loose_path && rel && n) snprintf(out, n, "%s", test_loose_path);
    else if (n) out[0] = 0;
}
void rt_trap(CPU *c, int code, uint32_t addr) { abort(); }

static void translation_get_state(CPU *c) {
    RET(c, test_translator, 1);
}

static void translation_cached_wide(CPU *c) {
    uint32_t out = ARG(c, 0), in = ARG(c, 1);
    char text[256];
    size_t n = 0;
    while (n + 1u < sizeof text) {
        uint16_t ch = (uint16_t)(MEM[in + 2u * n] |
                                 ((uint16_t)MEM[in + 2u * n + 1u] << 8));
        if (!ch) break;
        assert(ch < 0x80u);
        text[n++] = (char)ch;
    }
    text[n] = '\0';
    P32(out, skse_string(text));
    RET(c, 0, 2);
}

static int equip_calls, unequip_calls;
static uint32_t eq_actor, eq_item, eq_extra, eq_count, eq_slot, eq_prevent, eq_sound;
static uint32_t uq_actor, uq_item, uq_extra, uq_count, uq_slot;
static int32_t test_item_value;
static double test_item_weight;
static int test_owned;
static double rec_value, rec_weight, rec_isStolen, rec_itemId;
static int has_value, has_weight, has_isStolen, has_itemId;
static char rec_effectName[128], rec_spellName[128];
static int has_effectName, has_spellName;
static uint32_t alchemy_handler;

typedef struct { uint32_t obj, to_rtti; } CastPair;
static CastPair cast_pairs[16];
static int cast_count;
static void add_cast(uint32_t obj, uint32_t to_rtti) {
    assert(cast_count < (int)(sizeof cast_pairs / sizeof cast_pairs[0]));
    cast_pairs[cast_count].obj = obj;
    cast_pairs[cast_count].to_rtti = to_rtti;
    cast_count++;
}

typedef struct { uint32_t id, ptr; } FormPair;
static FormPair form_pairs[32];
static int form_count;
static void add_form(uint32_t id, uint32_t ptr) {
    assert(form_count < (int)(sizeof form_pairs / sizeof form_pairs[0]));
    form_pairs[form_count].id = id;
    form_pairs[form_count].ptr = ptr;
    form_count++;
}
static uint32_t lookup_form(uint32_t id) {
    for (int i = 0; i < form_count; i++)
        if (form_pairs[i].id == id) return form_pairs[i].ptr;
    return 0;
}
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
static void set_presence(uint32_t presence, uint32_t type) {
    MEM[presence + (type >> 3)] |= (uint8_t)(1u << (type & 7u));
}
static void reset_gfx_records(void) {
    rec_value = rec_weight = rec_isStolen = rec_itemId = 0.0;
    has_value = has_weight = has_isStolen = has_itemId = 0;
    rec_effectName[0] = rec_spellName[0] = '\0';
    has_effectName = has_spellName = 0;
}
static double gfx_numeric(uint32_t v) {
    uint32_t type = G32(v + 4) & 15u;
    if (type == 3u) {
        double d;
        memcpy(&d, MEM + v + 8, sizeof d);
        return d;
    }
    if (type == 2u) return MEM[v + 8] ? 1.0 : 0.0;
    return 0.0;
}
static void gfx_string(uint32_t v, char *dst, size_t cap, int *seen) {
    uint32_t type = G32(v + 4) & 15u;
    const char *s = NULL;
    if (type == 4u) {
        uint32_t p = G32(v + 8);
        if (p) s = GSTR(p);
    }
    if (s) {
        strncpy(dst, s, cap - 1u);
        dst[cap - 1u] = '\0';
    } else {
        dst[0] = '\0';
    }
    *seen = 1;
}

void rt_call(CPU *c, uint32_t addr) {
    if (addr >= SCRIPT_THUNK_BASE && addr < SCRIPT_THUNK_END) {
        rt_script_call(c,addr);
    } else if (addr==0xa511c0) {
        P32(REG(c,R_ECX),ARG(c,0));
        RET(c,REG(c,R_ECX),1);
    } else if (addr==0xa511b0) {
        P32(REG(c,R_ECX),0);
        RET(c,0,0);
    } else if (addr==0xf51dae) {
        uint32_t obj=ARG(c,0), to_rtti=ARG(c,3), result=0;
        for (int i=0;i<cast_count;i++)
            if (cast_pairs[i].obj==obj && cast_pairs[i].to_rtti==to_rtti) {
                result=obj;
                break;
            }
        RET(c,result,0);
    } else if (addr==0x475450) {
        RET(c,(uint32_t)test_item_value,0);
    } else if (addr==0x457ec0) {
        memcpy(c->r+4352,&test_item_weight,sizeof test_item_weight);
        RET(c,0,0);
    } else if (addr==0x477010) {
        RET(c,test_owned ? 1u : 0u,2);
    } else if (addr==0x451a30) {
        RET(c,lookup_form(ARG(c,0)),0);
    } else if (addr==0x428ca0) {
        uint32_t text=REG(c,R_ECX);
        RET(c,G32(text+0x1c),2);
    } else if (addr==0x6ef3e0) {
        eq_actor=ARG(c,0); eq_item=ARG(c,1); eq_extra=ARG(c,2);
        eq_count=ARG(c,3); eq_slot=ARG(c,4); eq_sound=ARG(c,5);
        eq_prevent=ARG(c,6);
        equip_calls++;
        RET(c,0,9);
    } else if (addr==0x6ee560) {
        uq_actor=ARG(c,0); uq_item=ARG(c,1); uq_extra=ARG(c,2);
        uq_count=ARG(c,3); uq_slot=ARG(c,4);
        unequip_calls++;
        RET(c,0,10);
    } else if (addr==0x920d20) {
        const char *key=GSTR(ARG(c,1));
        uint32_t v=ARG(c,2);
        if (!strcmp(key,"weaponType")) {
            double n;
            memcpy(&n,MEM+v+8,8);
            assert(n==3);
            items++;
        } else if (!strcmp(key,"ExtendAlchemyCategories")) {
            uint32_t fn_object=G32(v+8);
            assert(fn_object);
            alchemy_handler=G32(fn_object+4);
        } else if (!strcmp(key,"value")) {
            rec_value=gfx_numeric(v); has_value=1;
        } else if (!strcmp(key,"weight")) {
            rec_weight=gfx_numeric(v); has_weight=1;
        } else if (!strcmp(key,"isStolen")) {
            rec_isStolen=gfx_numeric(v); has_isStolen=1;
        } else if (!strcmp(key,"itemId")) {
            rec_itemId=gfx_numeric(v); has_itemId=1;
        } else if (!strcmp(key,"effectName")) {
            gfx_string(v,rec_effectName,sizeof rec_effectName,&has_effectName);
        } else if (!strcmp(key,"spellName")) {
            gfx_string(v,rec_spellName,sizeof rec_spellName,&has_spellName);
        }
        RET(c,1,4);
    } else if (addr==0x922660) {
        RET(c,0,2);
    } else if (addr==0x920ef0) {
        RET(c,1,2);
    } else if (addr==0x921da0) {
        RET(c,1,2);
    } else if (addr==0x922ed0) {
        RET(c,1,6);
    } else if (addr==0x6e3e30) {
        uint32_t disp=REG(c,R_ECX), sink=ARG(c,0);
        if (disp==test_menu_disp) test_menu_sink=sink;
        else if (disp==test_input_disp) test_input_sink=sink;
        RET(c,0,0);
    } else if (addr==0xac6790) {
        const char *p=GSTR(ARG(c,0));
        snprintf(test_resource_path,sizeof test_resource_path,"%s",p?p:"");
        RET(c,0,3);
    } else if (addr==0xac6400) {
        RET(c,test_stream_valid ? 1u : 0u,0);
    } else if (addr==0xac6410) {
        RET(c,0,2);
    } else if (addr==0xac69b0) {
        RET(c,0,0);
    } else if (addr==0xa51800) {
        translation_cached_wide(c);
    } else assert(0 && "unexpected call");
}

static void capture_state_trace(CPU *c, char *out, size_t cap) {
    fflush(stderr);
    int saved = dup(STDERR_FILENO);
    FILE *tmp = tmpfile();
    assert(saved >= 0 && tmp);
    assert(dup2(fileno(tmp), STDERR_FILENO) >= 0);
    int old_trace = skse_trace;
    skse_trace = 1;
    SETREG(c, R_EAX, 0);
    skse_hook(c, 0x8d6b79, 0, 0);
    fflush(stderr);
    skse_trace = old_trace;
    assert(dup2(saved, STDERR_FILENO) >= 0);
    close(saved);
    rewind(tmp);
    size_t n = fread(out, 1, cap - 1, tmp);
    out[n] = '\0';
    fclose(tmp);
}

static void movie(CPU *c) {
    assert(!strcmp(GSTR(ARG(c,0)),"_root.test"));
    uint32_t v=ARG(c,2);
    double n;
    memcpy(&n,MEM+v+8,8);
    assert(G32(v+4)==3 && n==42);
    assert(ARG(c,3)==(calls ? 2 : 1));
    calls++;
    RET(c,1,4);
}

static void queued(CPU *c) {
    assert(ARG(c,0)==77 && ARG(c,1)==4);
    assert(!strcmp(GSTR(G32(ARG(c,2))),"OnSetting"));
    events++;
    RET(c,1,4);
}

static void queued_any(CPU *c) {
    assert(dispatched_count < (int)(sizeof dispatched_handles / sizeof dispatched_handles[0]));
    dispatched_handles[dispatched_count++] =
        (uint64_t)ARG(c,0) | ((uint64_t)ARG(c,1) << 32);
    sink_dispatches++;
    RET(c,1,4);
}

static void gfx_slot13(CPU *c) {
    uint32_t dst=ARG(c,0);
    P32(dst,0x100); P32(dst+4,0); P32(dst+8,0x200); P32(dst+12,0);
    RET(c,1,4);
}
static void gfx_slot15(CPU *c) {
    uint32_t fn=ARG(c,0), handler=ARG(c,1);
    uint32_t obj=gmalloc(8);
    P32(fn,0x300); P32(fn+4,0); P32(fn+8,obj); P32(fn+12,0);
    P32(obj,0x400); P32(obj+4,handler);
    RET(c,1,3);
}
static void gfx_slot17(CPU *c) {
    uint32_t dst=ARG(c,0);
    P32(dst,0x100); P32(dst+4,0); P32(dst+8,0x200); P32(dst+12,0);
    RET(c,1,2);
}

int main(void) {
    MEM=calloc(1,0x3000000);
    CPU cpu={0};
    CPU *c=&cpu;
    SETREG(c,R_ESP,0x1fff000);
    setenv("SKYRIM_TRACE_SKSE","0",1);
    uint32_t initial_sp=REG(c,R_ESP), initial_eax=REG(c,R_EAX);
    skse_hook(c,0x8d83cb,0,0);
    assert(!skse_active && REG(c,R_ESP)==initial_sp && REG(c,R_EAX)==initial_eax);
    setenv("SKYRIM_SCRIPT_EXT","0",1);
    skse_init();
    assert(!skse_active && !skse_trace);
    setenv("SKYRIM_SCRIPT_EXT","1",1);
    skse_init();
    assert(!skse_active && !skse_trace);
    uint32_t cmd=0x124d8b8;
    P32(cmd,skse_string("TestHandleManagerWarnAndKillSDM")); P32(cmd+24,0x9b86f0);
    skse_init();
    assert(skse_active && !skse_trace && !strcmp(GSTR(G32(cmd)),"GetSKSEVersion"));

    char control[6];
    skse_input_event(23,"Inventory",1);
    skse_input_event(15,NULL,0);
    assert(skse_last_key(1)==23 && skse_last_key(0)==15);
    skse_last_control(1,control,sizeof control);
    assert(!strcmp(control,"Inven"));
    skse_last_control(0,control,sizeof control);
    assert(!*control);

    uint32_t manager=gmalloc(0x120), table=manager+0xa4, slots=gmalloc(16);
    uint32_t menu=gmalloc(16), view=gmalloc(4), vt=gmalloc(128);
    P32(0x12e3548,manager); P32(table+4,1); P32(table+24,slots);
    P32(slots,skse_string("HUD Menu")); P32(slots+4,menu); P32(slots+12,1);
    P32(menu+8,view); P32(view,vt); P32(vt+23*4,script_thunk_alloc("test",movie));
    uint32_t args[]={G32(slots),skse_string("_root.test"),42};
    assert(skse_ui(c,"IsMenuOpen",args));
    skse_ui(c,"InvokeInt",args);
    uint32_t arr=gmalloc(36);
    P32(arr+8,2); P32(arr+20,3); P32(arr+24,42); P32(arr+28,3);
    args[2]=arr;
    skse_ui(c,"InvokeIntA",args);
    P32(arr+24,999);
    assert(!calls);
    skse_ui_flush(c);
    assert(calls==2);
    P32(menu+8,0);
    assert(!skse_ui(c,"IsMenuOpen",args));

    // Destroyed menu drops queued UI operations without invoking the view.
    P32(menu+8,view);
    uint32_t qargs[3]={G32(slots),skse_string("_root.test"),7};
    skse_ui(c,"SetInt",qargs);
    skse_ui(c,"InvokeInt",qargs);
    P32(menu+8,0);
    int before_calls=calls;
    skse_ui_flush(c);
    assert(calls==before_calls);

    uint32_t form=gmalloc(512), value=gmalloc(16);
    MEM[form+18]=41; MEM[form+0xf1]=3;
    P32(value,0x2000); P32(value+4,6); P32(value+8,0x3000);
    skse_extend_item(c,value,form,0);
    assert(items==1);

    // Guest entry points exercised by the synthetic SKSE tests below.
    MEM[0xf51dae]=1;
    MEM[0x475450]=1;
    MEM[0x457ec0]=1;
    MEM[0x477010]=1;
    MEM[0x451a30]=1;
    MEM[0x428ca0]=1;
    MEM[0x6ef3e0]=1;
    MEM[0x6ee560]=1;

    // Fake player, base TESContainer, ExtraContainerChanges and extra lists.
    uint32_t actor=gmalloc(0x200);
    P32(0x1b2e8e4,actor);
    uint32_t base=gmalloc(64);
    P32(actor+0x24,base);
    add_cast(base,0x123f178u);
    uint32_t c_weapon=gmalloc(512);
    MEM[c_weapon+0x12]=41;
    P32(c_weapon+0x0c,0x00012eb7);
    P32(c_weapon+0x24,skse_string("Blade"));
    uint32_t base_only=gmalloc(512);
    MEM[base_only+0x12]=41;
    P32(base_only+0x0c,0x00012eb8);
    P32(base_only+0x24,skse_string("Base Only"));
    uint32_t cont_entries=gmalloc(16);
    uint32_t centry0=gmalloc(16), centry1=gmalloc(16);
    P32(base+4,cont_entries); P32(base+8,2);
    P32(cont_entries,centry0); P32(cont_entries+4,centry1);
    P32(centry0+0,1); P32(centry0+4,c_weapon);
    P32(centry1+0,1); P32(centry1+4,base_only);

    uint32_t xchanges=gmalloc(16);
    P32(xchanges,0x01079D4C);
    P32(actor+0x48,xchanges);
    uint32_t cdata=gmalloc(64);
    P32(xchanges+8,cdata);

    uint32_t armor=gmalloc(512);
    MEM[armor+0x12]=26;
    P32(armor+0x0c,0x000abcde);
    P32(armor+0x24,skse_string("Base Armor"));
    P32(armor+0xe4,0x1);
    uint32_t hotkey_item=gmalloc(512);
    MEM[hotkey_item+0x12]=41;
    P32(hotkey_item+0x0c,0x000abcdf);
    P32(hotkey_item+0x24,skse_string("Hotkey Blade"));

    uint32_t xtA=gmalloc(0x40), xtB=gmalloc(0x40);
    P32(xtA,0x01079528); P32(xtA+0x1c,skse_string("Blade A"));
    P32(xtB,0x01079528); P32(xtB+0x1c,skse_string("Blade B"));
    uint32_t presA=gmalloc(32), presB=gmalloc(32);
    set_presence(presA,0x99); set_presence(presA,0x16);
    set_presence(presB,0x99);
    uint32_t xlistA=gmalloc(0x40), xlistB=gmalloc(0x40);
    P32(xlistA,xtA); P32(xlistA+4,presA);
    P32(xlistB,xtB); P32(xlistB+4,presB);

    uint32_t xtArmor=gmalloc(0x40);
    P32(xtArmor,0x01079528); P32(xtArmor+0x1c,skse_string("Worn Armor"));
    uint32_t presArmor=gmalloc(32);
    set_presence(presArmor,0x99); set_presence(presArmor,0x16);
    uint32_t xlistArmor=gmalloc(0x40);
    P32(xlistArmor,xtArmor); P32(xlistArmor+4,presArmor);

    uint32_t xhot=gmalloc(16);
    P32(xhot,0x01079258);
    uint32_t presHot=gmalloc(32);
    set_presence(presHot,0x49);
    uint32_t xlistHot=gmalloc(0x40);
    P32(xlistHot,xhot); P32(xlistHot+4,presHot);

    uint32_t xnodeA=gmalloc(16), xnodeB=gmalloc(16);
    P32(xnodeA,xlistA); P32(xnodeA+4,xnodeB);
    P32(xnodeB,xlistB); P32(xnodeB+4,0);
    uint32_t xnodeArmor=gmalloc(16);
    P32(xnodeArmor,xlistArmor); P32(xnodeArmor+4,0);
    uint32_t xnodeHot=gmalloc(16);
    P32(xnodeHot,xlistHot); P32(xnodeHot+4,0);

    uint32_t entry_w=gmalloc(16);
    P32(entry_w,c_weapon); P32(entry_w+4,xnodeA); P32(entry_w+8,1);
    uint32_t entry_a=gmalloc(16);
    P32(entry_a,armor); P32(entry_a+4,xnodeArmor); P32(entry_a+8,1);
    uint32_t entry_h=gmalloc(16);
    P32(entry_h,hotkey_item); P32(entry_h+4,xnodeHot); P32(entry_h+8,1);
    uint32_t enode_w=gmalloc(16), enode_a=gmalloc(16), enode_h=gmalloc(16);
    P32(cdata,enode_w);
    P32(enode_w,entry_w); P32(enode_w+4,enode_a);
    P32(enode_a,entry_a); P32(enode_a+4,enode_h);
    P32(enode_h,entry_h); P32(enode_h+4,0);

    uint32_t left_slot=0x1000, right_slot=0x1004, either_slot=0x1008;
    P32(0x12e2560,left_slot); P32(0x12e2564,right_slot);
    P32(0x12e2568,either_slot);
    P32(0x12e5fac,gmalloc(8));
    uint32_t pm=gmalloc(0x80);
    P32(actor+0x88,pm); P32(pm+0x6c,c_weapon);

    uint32_t fav_spell=gmalloc(512);
    MEM[fav_spell+0x12]=22;
    P32(fav_spell+0x0c,0x000abc01);
    P32(fav_spell+0x24,skse_string("Favorite Spell"));
    uint32_t other_spell=gmalloc(512);
    MEM[other_spell+0x12]=22;
    P32(other_spell+0x0c,0x000abc02);
    P32(other_spell+0x24,skse_string("Other Spell"));
    uint32_t fav_entries=gmalloc(16);
    P32(fav_entries,fav_spell);
    uint32_t fav=gmalloc(0x20);
    P32(fav+8,fav_entries); P32(fav+0x10,1);
    P32(0x1b2e39c,fav);

    // (b) Menu-specific item-card data via skse_extend_item_ex.
    uint32_t wform=gmalloc(512);
    MEM[wform+0x12]=41; MEM[wform+0xf1]=3;
    P32(wform+0x0c,0x00012001);
    P32(wform+0x24,skse_string("Test Blade"));
    uint32_t wentry=gmalloc(32);
    P32(wentry,wform);
    uint32_t wval=gmalloc(16);
    P32(wval,0x2000); P32(wval+4,6); P32(wval+8,0x3000);
    test_item_value=321; test_item_weight=7.5; test_owned=0;
    reset_gfx_records();
    skse_extend_item_ex(c,wval,wform,wentry,0,SKSE_EXT_ITEM_INFO|SKSE_EXT_ITEM_ID);
    assert(has_value && rec_value==321.0);
    assert(has_weight && rec_weight==7.5);
    assert(has_isStolen && rec_isStolen==1.0);
    uint32_t expected_wid=crc32_seeded("Test Blade",0x00012001u&0x00FFFFFFu);
    assert(has_itemId && rec_itemId==(double)(int32_t)expected_wid);
    test_owned=1;
    reset_gfx_records();
    skse_extend_item_ex(c,wval,wform,wentry,0,SKSE_EXT_ITEM_INFO|SKSE_EXT_ITEM_ID);
    assert(has_value && rec_value==321.0);
    assert(has_weight && rec_weight==7.5);
    assert(has_isStolen && rec_isStolen==0.0);
    assert(has_itemId && rec_itemId==(double)(int32_t)expected_wid);

    uint32_t eform=gmalloc(512);
    MEM[eform+0x12]=41; MEM[eform+0xf1]=3;
    P32(eform+0x0c,0x00012002);
    P32(eform+0x24,skse_string("Enchanted Blade"));
    uint32_t eentry=gmalloc(32);
    P32(eentry,eform);
    uint32_t ench=gmalloc(0x40);
    P32(ench+0x24,skse_string("Fire Damage"));
    uint32_t xench=gmalloc(16);
    P32(xench,0x01079318); P32(xench+8,ench);
    uint32_t xlistE=gmalloc(16);
    P32(xlistE,xench);
    uint32_t xnodeE=gmalloc(16);
    P32(xnodeE,xlistE); P32(xnodeE+4,0);
    P32(eentry+4,xnodeE);
    uint32_t eval=gmalloc(16);
    P32(eval,0x2000); P32(eval+4,6); P32(eval+8,0x3000);
    reset_gfx_records();
    skse_extend_item_ex(c,eval,eform,eentry,0,SKSE_EXT_DISENCHANT);
    assert(has_effectName && !strcmp(rec_effectName,"Fire Damage"));

    uint32_t spell=gmalloc(512);
    MEM[spell+0x12]=22;
    P32(spell+0x0c,0x00012003);
    P32(spell+0x24,skse_string("Test Spell"));
    uint32_t sval=gmalloc(16);
    P32(sval,0x2000); P32(sval+4,6); P32(sval+8,0x3000);
    reset_gfx_records();
    skse_extend_item_ex(c,sval,spell,0,0,SKSE_EXT_MAGIC_ID);
    assert(has_spellName && !strcmp(rec_spellName,"Test Spell"));
    uint32_t expected_sid=crc32_seeded("Test Spell",0x00012003u&0x00FFFFFFu);
    assert(has_itemId && rec_itemId==(double)(int32_t)expected_sid);

    // (c) Duplicate extra lists, baseCount, equipped slots and favorites.
    uint32_t expected_idA=crc32_seeded("Blade A",0x00012eb7u);
    uint32_t expected_idB=crc32_seeded("Blade B",0x00012eb7u);
    uint32_t expected_base=crc32_seeded("Blade",0x00012eb7u);
    assert(expected_idA!=expected_idB && expected_idA!=expected_base);
    uint32_t loc=1;
    uint32_t equipped_id=skse_favorites(c,"Actor.GetEquippedItemId",actor,&loc);
    assert(equipped_id==expected_idA);

    int before_eq=equip_calls;
    uint32_t eq_args[5]={c_weapon,expected_idB,2u,0u,0u};
    skse_favorites(c,"Actor.EquipItemById",actor,eq_args);
    assert(equip_calls==before_eq+1 && unequip_calls==0);
    assert(eq_actor==actor && eq_item==c_weapon && eq_extra==xlistB);
    assert(eq_slot==left_slot && eq_count==1 && eq_prevent==0 && eq_sound==0);

    before_eq=equip_calls;
    uint32_t bad_args[5]={c_weapon,0x12345678u,2u,0u,0u};
    skse_favorites(c,"Actor.EquipItemById",actor,bad_args);
    assert(equip_calls==before_eq);

    before_eq=equip_calls;
    uint32_t ex_args[4]={base_only,2u,0u,0u};
    skse_favorites(c,"Actor.EquipItemEx",actor,ex_args);
    assert(equip_calls==before_eq+1);
    assert(eq_actor==actor && eq_item==base_only && eq_extra==0);
    assert(eq_slot==left_slot && eq_count==1);

    uint32_t mask=1;
    assert(skse_favorites(c,"Actor.GetWornForm",actor,&mask)==armor);
    uint32_t expected_armor_id=crc32_seeded("Worn Armor",0x000abcdeu&0x00FFFFFFu);
    assert(skse_favorites(c,"Actor.GetWornItemId",actor,&mask)==expected_armor_id);

    uint32_t fav_args[1]={fav_spell};
    assert(skse_favorites(c,"Game.IsObjectFavorited",0,fav_args)==1);
    uint32_t other_args[1]={other_spell};
    assert(skse_favorites(c,"Game.IsObjectFavorited",0,other_args)==0);
    uint32_t hot_args[1]={hotkey_item};
    assert(skse_favorites(c,"Game.IsObjectFavorited",0,hot_args)==1);
    uint32_t nohot_args[1]={armor};
    assert(skse_favorites(c,"Game.IsObjectFavorited",0,nohot_args)==0);

    // (d) Capture ExtendAlchemyCategories handler via a mock GFxMovieView.
    uint32_t mview=gmalloc(4), mvt=gmalloc(256);
    P32(mview,mvt);
    P32(mvt+13*4,script_thunk_alloc("gfx_slot13",gfx_slot13));
    P32(mvt+15*4,script_thunk_alloc("gfx_slot15",gfx_slot15));
    P32(mvt+17*4,script_thunk_alloc("gfx_slot17",gfx_slot17));
    skse_movie(c,mview);
    assert(alchemy_handler);
    uint32_t bool_arg=gmalloc(16);
    P32(bool_arg+4,2); P32(bool_arg+8,1);
    uint32_t param=gmalloc(0x40);
    P32(param+4,mview); P32(param+16,bool_arg); P32(param+20,1);
    uint32_t handler_vt=G32(alchemy_handler);
    assert(handler_vt && G32(handler_vt+4));
    uint32_t param_ptr=param;
    guest_call_thiscall(c,G32(handler_vt+4),alchemy_handler,1,&param_ptr);

    uint32_t eff_ids[5]={0x00013001,0x00013002,0x00013003,0x00013004,0x00013005};
    uint32_t eff_arch[5]={0,0,11,21,30};
    uint32_t eff_flags[5]={0,4,0,0,0};
    uint32_t effect_array=gmalloc(64);
    for (int i=0;i<5;i++) {
        uint32_t ef=gmalloc(0x100);
        MEM[ef+0x12]=18;
        P32(ef+0x0c,eff_ids[i]);
        P32(ef+0x38,eff_flags[i]);
        P32(ef+0x78,eff_arch[i]);
        add_form(eff_ids[i],ef);
        P32(effect_array+8*i,eff_ids[i]);
    }
    uint32_t alchemy_args=gmalloc(20*16);
    for (int i=4;i<19;i+=3) P32(alchemy_args+i*16+4,3);
    skse_extend_alchemy_categories(c,effect_array,alchemy_args,19);
    uint32_t expected_cats[5]={2,4,2,4,8};
    for (int i=0;i<5;i++) {
        uint32_t v=alchemy_args+(4+3*i)*16;
        double d;
        memcpy(&d,MEM+v+8,sizeof d);
        assert(d==(double)expected_cats[i]);
    }

    skse_registry=gmalloc(4); vt=gmalloc(256); P32(skse_registry,vt);
    P32(vt+0x23*4,script_thunk_alloc("queue",queued));
    uint64_t handle=((uint64_t)4<<32)|77;
    for (int i=0;i<2;i++) skse_event_register(c,"RegisterForModEvent",handle,"Setting","OnSetting",0);
    skse_send_mod(c,"Setting","",1,0);
    assert(events==1); // duplicate registration must only invoke once
    events=0;
    FILE *fp=tmpfile(); assert(fp);
    skse_events_io(fp,1); rewind(fp);
    skse_events_reset();
    skse_send_mod(c,"Setting","",1,0); assert(events==0);
    // A truncated sidecar must never install a partial set of registrations.
    FILE *bad=tmpfile(); assert(bad);
    int byte=fgetc(fp), next;
    while ((next=fgetc(fp))!=EOF) {
        fputc(byte,bad);
        byte=next;
    }
    rewind(bad);
    skse_events_io(bad,0); fclose(bad);
    skse_send_mod(c,"Setting","",1,0); assert(events==0);
    rewind(fp);
    skse_events_io(fp,0); fclose(fp);
    skse_send_mod(c,"Setting","abc",1,0); assert(events==1);
    skse_event_register(c,"UnregisterForAll",handle,NULL,NULL,0);
    skse_send_mod(c,"Setting","",1,0); assert(events==1);

    // (e) Case-insensitive mod events and malformed sidecars.
    skse_event_register(c,"RegisterForModEvent",handle,"SkyUI_CaseTest","OnSetting",0);
    skse_send_mod(c,"skyui_casetest","",1,0);
    assert(events==2);
    FILE *casefile=tmpfile(); assert(casefile);
    skse_events_io(casefile,1);
    FILE *trailing=tmpfile(); assert(trailing);
    FILE *corrupt=tmpfile(); assert(corrupt);
    rewind(casefile);
    int ch, first=1;
    while ((ch=fgetc(casefile))!=EOF) {
        fputc(ch,trailing);
        fputc(first ? (ch^0xFF) : ch,corrupt);
        first=0;
    }
    fputc(0xAA,trailing);
    rewind(trailing); rewind(corrupt);
    skse_events_reset();
    skse_events_io(trailing,0);
    fclose(trailing);
    skse_send_mod(c,"SkyUI_CaseTest","",1,0);
    assert(events==2);
    skse_events_reset();
    skse_events_io(corrupt,0);
    fclose(corrupt);
    skse_send_mod(c,"SkyUI_CaseTest","",1,0);
    assert(events==2);
    fclose(casefile);

    // (f) Absolute counts, gold base fallback and hand form identity.
    char trace[8192], hand_ids[128];
    uint32_t gold=gmalloc(512);
    MEM[gold+0x12]=45;
    P32(gold+0x0c,0x0000000f);
    P32(gold+0x24,skse_string("Gold"));
    uint32_t delta_only=gmalloc(512);
    MEM[delta_only+0x12]=41;
    P32(delta_only+0x0c,0x0000beef);
    P32(delta_only+0x24,skse_string("Delta Only"));
    uint32_t centry_gold=gmalloc(16);
    P32(centry_gold+0,140); P32(centry_gold+4,gold);
    P32(cont_entries+8,centry_gold);
    P32(base+8,3);
    assert(skse_base_container_count(c,actor,gold)==140);
    assert(skse_base_container_form(c,actor,0x0000000f)==gold);
    assert(skse_item_total_count(c,actor,gold)==140);

    uint32_t entry_gold=gmalloc(16);
    P32(entry_gold,gold); P32(entry_gold+4,0);
    P32(entry_gold+8,(uint32_t)(int32_t)-106);
    uint32_t enode_gold=gmalloc(16);
    P32(enode_gold,entry_gold); P32(enode_gold+4,0);
    P32(enode_h+4,enode_gold);
    assert(skse_item_total_count(c,actor,gold)==34);
    P32(entry_gold+8,(uint32_t)(int32_t)-200);
    assert(skse_item_total_count(c,actor,gold)==-60);
    P32(entry_gold+8,(uint32_t)(int32_t)-106);

    // Reorder extras so the worn instance is not first; a shared two-handed
    // form must use the real worn list for both hand IDs.
    P32(pm+0x68,c_weapon);
    P32(xnodeA,xlistB);
    P32(xnodeB,xlistA);
    P32(xnodeB+4,0);
    capture_state_trace(c,trace,sizeof trace);
    assert(strstr(trace,"[skse:state] tag=load gold=34 "));
    assert(strstr(trace,"formId=0000000f count=34 "));
    snprintf(hand_ids,sizeof hand_ids,
             "leftId=%d rightId=%d leftFormId=00012eb7 rightFormId=00012eb7",
             (int)(int32_t)expected_idA,(int)(int32_t)expected_idA);
    assert(strstr(trace,hand_ids));

    // Base-only gold: no change entry, absolute count comes from TESContainer.
    P32(enode_h+4,0);
    assert(skse_item_total_count(c,actor,gold)==140);
    capture_state_trace(c,trace,sizeof trace);
    assert(strstr(trace,"[skse:state] tag=load gold=140 "));
    assert(strstr(trace,"formId=0000000f count=140 "));
    assert(strstr(trace,"formId=00012eb8 count=1 "));

    // Delta-only gold: no matching base entry, signed change count is absolute.
    P32(centry_gold+4,delta_only);
    P32(enode_h+4,enode_gold);
    P32(entry_gold+8,25u);
    assert(skse_item_total_count(c,actor,gold)==25);
    capture_state_trace(c,trace,sizeof trace);
    assert(strstr(trace,"[skse:state] tag=load gold=25 "));
    P32(entry_gold+8,(uint32_t)(int32_t)-5);
    assert(skse_item_total_count(c,actor,gold)==-5);
    capture_state_trace(c,trace,sizeof trace);
    assert(strstr(trace,"[skse:state] tag=load gold=-5 "));

    // (g) Input mapping and text input counter.
    uint32_t imgr=gmalloc(0x120), ictx=gmalloc(0x40), ientries=gmalloc(0x40);
    P32(0x12e7458,imgr);
    P32(imgr+0x34,ictx);
    P32(ictx+0,ientries); P32(ictx+4,2); P32(ictx+8,2);
    P32(ientries+0,skse_string("Inventory")); P32(ientries+4,23);
    P32(ientries+0x10,skse_string("Unbound")); P32(ientries+0x14,0xFF);
    assert(skse_mapped_key(c,"Inventory",0,0)==23);
    const char *mapped=skse_mapped_control(c,23);
    assert(mapped && !strcmp(mapped,"Inventory"));
    assert(skse_mapped_key(c,"Unbound",0,0)==-1);
    MEM[imgr+0x98]=0;
    skse_allow_text(c,0);
    assert(MEM[imgr+0x98]==0);
    MEM[imgr+0x98]=0xFF;
    skse_allow_text(c,1);
    assert(MEM[imgr+0x98]==0xFF);

    // (h) Duplicate menu/key registrations dispatch only once.
    uint32_t event_vt=G32(skse_registry);
    P32(event_vt+0x23*4,script_thunk_alloc("queue_any",queued_any));
    uint32_t input_disp=gmalloc(0x40);
    P32(0x1b2e724,input_disp);
    test_menu_disp=manager+0x04;
    test_input_disp=input_disp;
    skse_events_init(c);
    assert(test_menu_sink && test_input_sink);
    uint32_t menu_name=skse_string("DupMenu");
    uint32_t menu_event=gmalloc(8);
    P32(menu_event,menu_name);
    MEM[menu_event+4]=1;
    uint64_t menu_handle=((uint64_t)6<<32)|88;
    skse_event_register(c,"RegisterForMenu",menu_handle,"DupMenu",NULL,0);
    skse_event_register(c,"RegisterForMenu",menu_handle,"DupMenu",NULL,0);
    sink_dispatches=0;
    uint32_t menu_fn=G32(G32(test_menu_sink)+4);
    guest_call_thiscall(c,menu_fn,test_menu_sink,1,&menu_event);
    assert(sink_dispatches==1);

    uint64_t key_handle=((uint64_t)7<<32)|99;
    skse_event_register(c,"RegisterForKey",key_handle,"65","OnKey",65);
    skse_event_register(c,"RegisterForKey",key_handle,"65","OnKey",65);
    uint32_t key_event=gmalloc(0x20);
    P32(key_event+0x0c,0);
    P32(key_event+0x14,65);
    P32(key_event+0x18,1);
    uint32_t key_list=gmalloc(4);
    P32(key_list,key_event);
    sink_dispatches=0;
    uint32_t input_fn=G32(G32(test_input_sink)+4);
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==1);

    // (i) Crafting Menu suppresses only SKIFM_groupAdd key subscribers.
    uint64_t equip_handle=((uint64_t)8<<32)|101;
    uint64_t other_handle=((uint64_t)9<<32)|202;
    skse_event_register(c,"RegisterForModEvent",equip_handle,"skifm_groupadd","OnGroupAdd",0);
    skse_event_register(c,"RegisterForModEvent",other_handle,"OtherEvent","OnOther",0);
    skse_event_register(c,"RegisterForKey",equip_handle,"70","OnKey",70);
    skse_event_register(c,"RegisterForKey",equip_handle,"71","OnKey",71);
    skse_event_register(c,"RegisterForKey",other_handle,"70","OnKey",70);

    P32(key_event+0x14,70); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==2 && dispatched_count==2);
    int saw_equip=0, saw_other=0;
    for (int i=0;i<dispatched_count;i++) {
        if (dispatched_handles[i]==equip_handle) saw_equip=1;
        if (dispatched_handles[i]==other_handle) saw_other=1;
    }
    assert(saw_equip && saw_other);

    uint32_t craft_name=skse_string("Crafting Menu");
    uint32_t craft_event=gmalloc(8);
    P32(craft_event,craft_name);
    MEM[craft_event+4]=1;
    guest_call_thiscall(c,menu_fn,test_menu_sink,1,&craft_event);

    P32(key_event+0x14,70); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==1 && dispatched_count==1);
    assert(dispatched_handles[0]==other_handle);
    assert(skse_last_key(1)==70);

    P32(key_event+0x14,71); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==0 && dispatched_count==0);
    assert(skse_last_key(1)==71);

    MEM[craft_event+4]=0;
    guest_call_thiscall(c,menu_fn,test_menu_sink,1,&craft_event);
    P32(key_event+0x14,70); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==2 && dispatched_count==2);
    P32(key_event+0x14,71); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==1 && dispatched_count==1);
    assert(dispatched_handles[0]==equip_handle);

    MEM[craft_event+4]=1;
    guest_call_thiscall(c,menu_fn,test_menu_sink,1,&craft_event);
    skse_events_reset();
    skse_event_register(c,"RegisterForModEvent",equip_handle,"SKIFM_groupAdd","OnGroupAdd",0);
    skse_event_register(c,"RegisterForKey",equip_handle,"70","OnKey",70);
    P32(key_event+0x14,70); P32(key_event+0x18,1);
    sink_dispatches=0; dispatched_count=0;
    guest_call_thiscall(c,input_fn,test_input_sink,1,&key_list);
    assert(sink_dispatches==1 && dispatched_count==1);
    assert(dispatched_handles[0]==equip_handle);

    // (j) Translation loading with missing and loose fallback resources.
    MEM[0xa51800]=1; MEM[0xac6790]=1; MEM[0xac6400]=1;
    MEM[0xac6410]=1; MEM[0xac69b0]=1; MEM[0x5263e0]=0;
    uint32_t state_bag=gmalloc(0x20), state_vtable=gmalloc(0x20);
    uint32_t get_state=script_thunk_alloc("translation_get_state",translation_get_state);
    P32(state_bag,state_vtable);
    P32(state_vtable+4*3,get_state);
    uint32_t loader=gmalloc(8);
    P32(loader+4,state_bag);
    test_translator=gmalloc(0x40);
    uint32_t tr_table=test_translator+0x14;
    uint32_t tr_entries=gmalloc(8*12);
    uint32_t tr_sentinel=gmalloc(12);
    memset(MEM+tr_entries,0,8*12);
    memset(MEM+tr_sentinel,0,12);
    P32(tr_table+0x04,8); P32(tr_table+0x08,8);
    P32(tr_table+0x0c,0); P32(tr_table+0x10,tr_sentinel);
    P32(tr_table+0x18,tr_entries);

    uint8_t table_before[0x1c], entries_before[8*12], sentinel_before[12];
    memcpy(table_before,MEM+tr_table,sizeof table_before);
    memcpy(entries_before,MEM+tr_entries,sizeof entries_before);
    memcpy(sentinel_before,MEM+tr_sentinel,sizeof sentinel_before);
    test_stream_valid=0;
    test_loose_path=NULL;
    test_loose_rel[0]=test_resource_path[0]='\0';
    skse_translate(c,loader);
    assert(strcmp(test_resource_path,"Interface\\Translations\\SkyUI_ENGLISH.txt")==0);
    assert(strcmp(test_loose_rel,"Interface/Translations/SkyUI_ENGLISH.txt")==0);
    assert(!memcmp(MEM+tr_table,table_before,sizeof table_before));
    assert(!memcmp(MEM+tr_entries,entries_before,sizeof entries_before));
    assert(!memcmp(MEM+tr_sentinel,sentinel_before,sizeof sentinel_before));

    char loose_path[]="/tmp/skse_translation_XXXXXX";
    int loose_fd=mkstemp(loose_path);
    assert(loose_fd>=0);
    FILE *loose_fp=fdopen(loose_fd,"wb");
    assert(loose_fp);
    fputc(0xFF,loose_fp); fputc(0xFE,loose_fp);
    const char *loose_line="$TEST_KEY\tTest Value\n";
    for (const unsigned char *p=(const unsigned char *)loose_line; *p; ++p) {
        fputc(*p,loose_fp);
        fputc(0,loose_fp);
    }
    assert(fclose(loose_fp)==0);
    test_loose_path=loose_path;
    test_loose_rel[0]=test_resource_path[0]='\0';
    skse_translate(c,loader);
    unlink(loose_path);
    assert(strcmp(test_resource_path,"Interface\\Translations\\SkyUI_ENGLISH.txt")==0);
    assert(strcmp(test_loose_rel,"Interface/Translations/SkyUI_ENGLISH.txt")==0);
    assert(G32(tr_table+0x08)==7);
    int tr_found=0;
    for (uint32_t i=0;i<8;i++) {
        uint32_t entry=tr_entries+12*i;
        if (!G32(entry)) continue;
        assert(G32(entry+4));
        assert(!strcmp(GSTR(G32(entry)),"$TEST_KEY"));
        assert(!strcmp(GSTR(G32(entry+4)),"Test Value"));
        tr_found++;
    }
    assert(tr_found==1);
    test_loose_path=NULL;

    // (k) Tempered/enchanted duplicate instance equipping.
    uint32_t tw_form=gmalloc(512);
    MEM[tw_form+0x12]=41;
    P32(tw_form+0x0c,0x00012ec1);
    P32(tw_form+0x24,skse_string("Temper Blade"));
    uint32_t tw_xt=gmalloc(0x40);
    P32(tw_xt,0x01079528); P32(tw_xt+0x1c,skse_string("Temper Blade (Fine)"));
    uint32_t tw_xh=gmalloc(0x40);
    P32(tw_xh,0x010791F8);
    float tw_hp=1.5f; memcpy(MEM+tw_xh+8,&tw_hp,4);
    P32(tw_xt+4,tw_xh);
    uint32_t tw_pres=gmalloc(32);
    set_presence(tw_pres,0x99); set_presence(tw_pres,0x25);
    uint32_t tw_tempered=gmalloc(0x40);
    P32(tw_tempered,tw_xt); P32(tw_tempered+4,tw_pres);
    uint32_t tw_pres_plain=gmalloc(32);
    set_presence(tw_pres_plain,0x16);
    uint32_t tw_plain=gmalloc(0x40);
    P32(tw_plain,0); P32(tw_plain+4,tw_pres_plain);
    uint32_t tw_xn_plain=gmalloc(16), tw_xn_tem=gmalloc(16);
    P32(tw_xn_plain,tw_plain); P32(tw_xn_plain+4,tw_xn_tem);
    P32(tw_xn_tem,tw_tempered); P32(tw_xn_tem+4,0);
    uint32_t tw_entry=gmalloc(16);
    P32(tw_entry,tw_form); P32(tw_entry+4,tw_xn_plain); P32(tw_entry+8,1);

    uint32_t tw2_form=gmalloc(512);
    MEM[tw2_form+0x12]=41;
    P32(tw2_form+0x0c,0x00012ec2);
    P32(tw2_form+0x24,skse_string("Temper Blade Two"));
    uint32_t tw2_xt=gmalloc(0x40);
    P32(tw2_xt,0x01079528);
    P32(tw2_xt+0x1c,skse_string("Temper Blade Two (Fine)"));
    uint32_t tw2_xh=gmalloc(0x40);
    P32(tw2_xh,0x010791F8);
    memcpy(MEM+tw2_xh+8,&tw_hp,4);
    P32(tw2_xt+4,tw2_xh);
    uint32_t tw2_pres=gmalloc(32);
    set_presence(tw2_pres,0x99); set_presence(tw2_pres,0x25);
    set_presence(tw2_pres,0x16);
    uint32_t tw2_worn=gmalloc(0x40);
    P32(tw2_worn,tw2_xt); P32(tw2_worn+4,tw2_pres);
    uint32_t tw2_xn=gmalloc(16);
    P32(tw2_xn,tw2_worn); P32(tw2_xn+4,0);
    uint32_t tw2_entry=gmalloc(16);
    P32(tw2_entry,tw2_form); P32(tw2_entry+4,tw2_xn); P32(tw2_entry+8,1);

    uint32_t ta_form=gmalloc(512);
    MEM[ta_form+0x12]=26;
    P32(ta_form+0x0c,0x00012ec3);
    P32(ta_form+0x24,skse_string("Temper Armor"));
    uint32_t ta_xt=gmalloc(0x40);
    P32(ta_xt,0x01079528);
    P32(ta_xt+0x1c,skse_string("Temper Armor (Fine)"));
    uint32_t ta_xh=gmalloc(0x40);
    P32(ta_xh,0x010791F8);
    memcpy(MEM+ta_xh+8,&tw_hp,4);
    P32(ta_xt+4,ta_xh);
    uint32_t ta_pres=gmalloc(32);
    set_presence(ta_pres,0x99); set_presence(ta_pres,0x25);
    uint32_t ta_tempered=gmalloc(0x40);
    P32(ta_tempered,ta_xt); P32(ta_tempered+4,ta_pres);
    uint32_t ta_pres_plain=gmalloc(32);
    set_presence(ta_pres_plain,0x16);
    uint32_t ta_plain=gmalloc(0x40);
    P32(ta_plain,0); P32(ta_plain+4,ta_pres_plain);
    uint32_t ta_xn_plain=gmalloc(16), ta_xn_tem=gmalloc(16);
    P32(ta_xn_plain,ta_plain); P32(ta_xn_plain+4,ta_xn_tem);
    P32(ta_xn_tem,ta_tempered); P32(ta_xn_tem+4,0);
    uint32_t ta_entry=gmalloc(16);
    P32(ta_entry,ta_form); P32(ta_entry+4,ta_xn_plain); P32(ta_entry+8,1);

    uint32_t enode_tw=gmalloc(16), enode_tw2=gmalloc(16), enode_ta=gmalloc(16);
    P32(enode_gold+4,enode_tw);
    P32(enode_tw,tw_entry); P32(enode_tw+4,enode_tw2);
    P32(enode_tw2,tw2_entry); P32(enode_tw2+4,enode_ta);
    P32(enode_ta,ta_entry); P32(enode_ta+4,0);

    uint32_t tw_id=crc32_seeded("Temper Blade (Fine)",0x00012ec1u);
    int eq_start=equip_calls, uq_start=unequip_calls;
    uint32_t tw_args[5]={tw_form,tw_id,1u,0u,0u};
    skse_favorites(c,"Actor.EquipItemById",actor,tw_args);
    assert(equip_calls==eq_start+1 && unequip_calls==uq_start+1);
    assert(uq_item==tw_form && uq_extra==tw_plain && uq_count==1);
    assert(eq_item==tw_form && eq_extra==tw_tempered && eq_slot==right_slot);

    uint32_t tw2_id=crc32_seeded("Temper Blade Two (Fine)",0x00012ec2u);
    eq_start=equip_calls; uq_start=unequip_calls;
    uint32_t tw2_args[5]={tw2_form,tw2_id,1u,0u,0u};
    skse_favorites(c,"Actor.EquipItemById",actor,tw2_args);
    assert(equip_calls==eq_start && unequip_calls==uq_start);

    uint32_t ta_id=crc32_seeded("Temper Armor (Fine)",0x00012ec3u);
    eq_start=equip_calls; uq_start=unequip_calls;
    uint32_t ta_args[5]={ta_form,ta_id,0u,0u,0u};
    skse_favorites(c,"Actor.EquipItemById",actor,ta_args);
    assert(equip_calls==eq_start+1 && unequip_calls==uq_start+1);
    assert(uq_item==ta_form && uq_extra==ta_plain && uq_count==1);
    assert(eq_item==ta_form && eq_extra==ta_tempered);

    // (l) Load-order remapping in v2 .macbeth-skse sidecars and v1 compatibility.
    {
        uint32_t dh = gmalloc(0xAA0);
        P32(0x012E2CB8u, dh);
        const char *old_names[7] = {
            "Skyrim.esm", "Update.esm", "Dawnguard.esm",
            "HearthFires.esm", "Dragonborn.esm", "SkyUI.esp", "Removed.esp"
        };
        P32(dh + 0x69Cu, 7u);
        for (uint32_t i = 0; i < 7u; ++i) {
            uint32_t mi = gmalloc(0x140);
            strcpy(GSTR(mi + 0x20u), old_names[i]);
            P32(dh + 0x6A0u + i * 4u, mi);
        }

        assert(skse_papyrus_is_implemented("Game", "GetModByName"));
        assert(skse_papyrus_is_implemented("game", "getmodbyname"));
        assert(!skse_papyrus_is_implemented("Game", "GetModByMissing"));
        uint32_t mod_name = gmalloc(260u);
        strcpy(GSTR(mod_name), "skyrim.esm");
        assert(skse_get_mod_by_name(mod_name) == 0u);
        strcpy(GSTR(mod_name), "sKyUi.EsP");
        assert(skse_get_mod_by_name(mod_name) == 5u);
        assert(skse_get_mod_by_name(0u) == 255u);
        GSTR(mod_name)[0] = '\0';
        assert(skse_get_mod_by_name(mod_name) == 255u);
        strcpy(GSTR(mod_name), "Missing.esp");
        assert(skse_get_mod_by_name(mod_name) == 255u);
        assert(skse_get_mod_by_name(0xFFF00000u) == 255u);
        uint32_t removed_mod = G32(dh + 0x6A0u + 6u * 4u);
        memset(GSTR(mod_name), 'x', 260u);
        memset(GSTR(removed_mod + 0x20u), 'x', 260u);
        assert(skse_get_mod_by_name(mod_name) == 255u);
        GSTR(mod_name)[259] = GSTR(removed_mod + 0x20u)[259] = '\0';
        assert(skse_get_mod_by_name(mod_name) == 6u);
        strcpy(GSTR(removed_mod + 0x20u), "Removed.esp");
        uint32_t hole_mod = G32(dh + 0x6A0u + 4u * 4u);
        P32(dh + 0x6A0u + 4u * 4u, 0u);
        strcpy(GSTR(mod_name), "SkyUI.esp");
        assert(skse_get_mod_by_name(mod_name) == 5u);
        P32(dh + 0x6A0u + 4u * 4u, hole_mod);
        assert(skse_get_mod_by_name(mod_name) == 5u);
        P32(0x012E2CB8u, 0u);
        assert(skse_get_mod_by_name(mod_name) == 255u);
        P32(0x012E2CB8u, 0xFFF00000u);
        assert(skse_get_mod_by_name(mod_name) == 255u);
        P32(0x012E2CB8u, dh);
        P32(dh + 0x69Cu, 0u);
        assert(skse_get_mod_by_name(mod_name) == 255u);
        P32(dh + 0x69Cu, 256u);
        assert(skse_get_mod_by_name(mod_name) == 255u);
        P32(dh + 0x69Cu, 7u);

        skse_events_reset();
        uint64_t h_skyui_form  = (0x0000FFFFULL << 32) | 0x05000814u;
        uint64_t h_skyui_alias = (0x00020003ULL << 32) | 0x0500082Au;
        uint64_t h_dg_form     = (0x0000FFFFULL << 32) | 0x02001234u;
        uint64_t h_dyn_form    = (0x0000FFFFULL << 32) | 0xFF000042u;
        uint64_t h_removed     = (0x0000FFFFULL << 32) | 0x06000099u;

        skse_event_register(c, "RegisterForMenu", h_skyui_form, "RemapMenu", NULL, 0);
        skse_event_register(c, "RegisterForMenu", h_removed, "RemapMenu", NULL, 0);
        skse_event_register(c, "RegisterForKey", h_skyui_alias, "72", "OnKey", 72);
        skse_event_register(c, "RegisterForKey", h_dyn_form, "72", "OnKey", 72);
        skse_event_register(c, "RegisterForKey", h_removed, "72", "OnKey", 72);
        skse_event_register(c, "RegisterForControl", h_skyui_form, "RemapCtrl", NULL, 0);
        skse_event_register(c, "RegisterForControl", h_removed, "RemapCtrl", NULL, 0);
        skse_event_register(c, "RegisterForModEvent", h_skyui_alias, "RemapEv", "OnRemap", 0);
        skse_event_register(c, "RegisterForModEvent", h_dg_form, "RemapEv", "OnRemap", 0);
        skse_event_register(c, "RegisterForModEvent", h_removed, "RemapEv", "OnRemap", 0);

        FILE *v2fp = tmpfile();
        assert(v2fp);
        skse_events_io(v2fp, 1);

        // Shift load order: insert 3 new plugins before SkyUI (0x05 -> 0x08),
        // change SkyUI filename casing, keep Dawnguard at 0x02, drop Removed.esp.
        const char *new_names[9] = {
            "Skyrim.esm", "Update.esm", "Dawnguard.esm",
            "HearthFires.esm", "Dragonborn.esm",
            "ExtraA.esp", "ExtraB.esp", "ExtraC.esp", "skyui.esp"
        };
        P32(dh + 0x69Cu, 9u);
        for (uint32_t i = 0; i < 9u; ++i) {
            uint32_t mi = gmalloc(0x140);
            strcpy(GSTR(mi + 0x20u), new_names[i]);
            P32(dh + 0x6A0u + i * 4u, mi);
        }
        strcpy(GSTR(mod_name), "SkyUI.esp");
        assert(skse_get_mod_by_name(mod_name) == 8u);
        strcpy(GSTR(mod_name), "Removed.esp");
        assert(skse_get_mod_by_name(mod_name) == 255u);

        skse_events_reset();
        rewind(v2fp);
        skse_events_io(v2fp, 0);

        uint64_t exp_skyui_form  = (0x0000FFFFULL << 32) | 0x08000814u;
        uint64_t exp_skyui_alias = (0x00020003ULL << 32) | 0x0800082Au;

        // Menu dispatch: only remapped SkyUI form fires, Removed.esp dropped.
        uint32_t rm_name = skse_string("RemapMenu");
        uint32_t rm_ev = gmalloc(8);
        P32(rm_ev, rm_name); MEM[rm_ev + 4] = 1;
        sink_dispatches = 0; dispatched_count = 0;
        guest_call_thiscall(c, menu_fn, test_menu_sink, 1, &rm_ev);
        assert(sink_dispatches == 1 && dispatched_count == 1);
        assert(dispatched_handles[0] == exp_skyui_form);

        // Key + Control dispatch: remapped SkyUI alias + preserved 0xFF dynamic + remapped control.
        uint32_t rc_name = skse_string("RemapCtrl");
        P32(key_event + 0x10, rc_name);
        P32(key_event + 0x14, 72);
        P32(key_event + 0x18, 1);
        sink_dispatches = 0; dispatched_count = 0;
        guest_call_thiscall(c, input_fn, test_input_sink, 1, &key_list);
        assert(sink_dispatches == 3 && dispatched_count == 3);
        int saw_alias = 0, saw_dyn = 0, saw_ctrl = 0;
        for (int i = 0; i < dispatched_count; ++i) {
            if (dispatched_handles[i] == exp_skyui_alias) saw_alias = 1;
            else if (dispatched_handles[i] == h_dyn_form) saw_dyn = 1;
            else if (dispatched_handles[i] == exp_skyui_form) saw_ctrl = 1;
        }
        assert(saw_alias && saw_dyn && saw_ctrl);
        P32(key_event + 0x10, 0);

        // ModEvent dispatch: remapped SkyUI alias + unchanged Dawnguard, Removed.esp dropped.
        sink_dispatches = 0; dispatched_count = 0;
        skse_send_mod(c, "RemapEv", "", 0.0f, 0);
        assert(sink_dispatches == 2 && dispatched_count == 2);
        int saw_mod_alias = 0, saw_mod_dg = 0;
        for (int i = 0; i < dispatched_count; ++i) {
            if (dispatched_handles[i] == exp_skyui_alias) saw_mod_alias = 1;
            else if (dispatched_handles[i] == h_dg_form) saw_mod_dg = 1;
        }
        assert(saw_mod_alias && saw_mod_dg);

        // Malformed v2 sidecars (bad version, 0xFF mod index, duplicate mod index,
        // plugin_count > 255) must be rejected without clobbering live state.
        const uint8_t bad_v3[12] = {
            'V','E','K','S', 3,0,0,0, 0,0,0,0
        };
        const uint8_t bad_pcount[12] = {
            'V','E','K','S', 2,0,0,0, 0,1,0,0 // plugin_count = 256
        };
        const uint8_t bad_ff_idx[] = {
            'V','E','K','S', 2,0,0,0, 1,0,0,0,
            0xFF, 5,0, 'A','.','e','s','p',
            0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,
            'N','E','K','S'
        };
        const uint8_t bad_dup_idx[] = {
            'V','E','K','S', 2,0,0,0, 2,0,0,0,
            5, 5,0, 'A','.','e','s','p',
            5, 5,0, 'B','.','e','s','p',
            0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,
            'N','E','K','S'
        };
        const struct { const uint8_t *buf; size_t len; } bad_v2_cases[] = {
            { bad_v3, sizeof bad_v3 },
            { bad_pcount, sizeof bad_pcount },
            { bad_ff_idx, sizeof bad_ff_idx },
            { bad_dup_idx, sizeof bad_dup_idx },
        };
        for (size_t ci = 0; ci < sizeof bad_v2_cases / sizeof bad_v2_cases[0]; ++ci) {
            FILE *bfp = tmpfile();
            assert(bfp);
            assert(fwrite(bad_v2_cases[ci].buf, 1, bad_v2_cases[ci].len, bfp) ==
                   bad_v2_cases[ci].len);
            rewind(bfp);
            skse_events_io(bfp, 0);
            fclose(bfp);
            // Live remapped registrations must still be intact.
            sink_dispatches = 0; dispatched_count = 0;
            skse_send_mod(c, "RemapEv", "", 0.0f, 0);
            assert(sink_dispatches == 2 && dispatched_count == 2);
        }

        // Legacy v1 sidecar (no plugin table) still loads verbatim.
        const uint8_t v1_sidecar[] = {
            'V','E','K','S', 1,0,0,0,
            0,0,0,0, // 0 menus
            1,0,0,0, // 1 key
            0x14,0x08,0x00,0x05, 0xFF,0xFF,0x00,0x00, // handle 0x0000FFFF05000814
            73,0,0,0, // key 73
            0,0,0,0, // 0 controls
            0,0,0,0, // 0 mods
            'N','E','K','S'
        };
        FILE *v1fp = tmpfile();
        assert(v1fp);
        assert(fwrite(v1_sidecar, 1, sizeof v1_sidecar, v1fp) == sizeof v1_sidecar);
        rewind(v1fp);
        skse_events_reset();
        skse_events_io(v1fp, 0);
        fclose(v1fp);
        P32(key_event + 0x14, 73);
        P32(key_event + 0x18, 1);
        sink_dispatches = 0; dispatched_count = 0;
        guest_call_thiscall(c, input_fn, test_input_sink, 1, &key_list);
        assert(sink_dispatches == 1 && dispatched_count == 1);
        assert(dispatched_handles[0] == h_skyui_form);

        fclose(v2fp);
        P32(0x012E2CB8u, 0u);
    }

    skse_active_effects_reset();

    free(MEM);
    puts("SKSE hooks, mode, input, inventory, UI queue and event save/load passed");
}
