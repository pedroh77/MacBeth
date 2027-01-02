#ifdef WITH_SKSE
// Native Papyrus functions for SkyUI. Signatures use the VM's literal types,
// 'o' for Form references, 'e' for EquipSlot and uppercase for arrays.
#include "skse.h"
#include <ctype.h>
#include <math.h>

uint32_t skse_registry;
static uint32_t form_class, spell_class, equip_class;
typedef struct { const char *owner, *name, *signature; } Native;
#define UI_TYPE(T,t,a) {"UI","Get" T,t "ss"}, {"UI","Set" T,"vss" t}, \
    {"UI","Invoke" T,"vss" t}, {"UI","Invoke" T "A","vss" a}
static const Native functions[] = {
    {"Math","LeftShift","iii"}, {"Math","RightShift","iii"},
    {"Math","LogicalAnd","iii"}, {"Math","LogicalOr","iii"},
    {"Math","LogicalXor","iii"}, {"Math","LogicalNot","ii"}, {"Math","Log","ff"},
    {"SKSE","GetVersion","i"}, {"SKSE","GetVersionMinor","i"},
    {"SKSE","GetVersionBeta","i"}, {"SKSE","GetVersionRelease","i"},
    {"SKSE","GetPluginVersion","is"},
    {"Form","GetType","i"}, {"Form","GetName","s"},
    {"Form","RegisterForMenu","vs"}, {"Form","UnregisterForMenu","vs"},
    {"Form","UnregisterForAllMenus","v"}, {"Form","RegisterForKey","vi"},
    {"Form","UnregisterForKey","vi"}, {"Form","UnregisterForAllKeys","v"},
    {"Form","RegisterForModEvent","vss"}, {"Form","UnregisterForModEvent","vs"},
    {"Form","UnregisterForAllModEvents","v"}, {"Form","SendModEvent","vssf"},
    {"Utility","GetINIInt","is"}, {"Utility","GetINIFloat","fs"},
    {"Utility","GetINIBool","bs"}, {"Utility","GetINIString","ss"},
    {"StringUtil","Substring","ssii"}, {"StringUtil","Find","issi"},
    {"StringUtil","GetLength","is"},
    {"Input","GetMappedKey","isi"}, {"Input","GetMappedControl","si"},
    {"UI","IsMenuOpen","bs"}, UI_TYPE("Int","i","I"), UI_TYPE("String","s","S"),
    UI_TYPE("Float","f","F"), UI_TYPE("Bool","b","B"),
    {"Actor","GetEquippedObject","oi"}, {"Actor","GetEquippedItemId","ii"},
    {"Actor","GetWornForm","oi"}, {"Actor","GetWornItemId","ii"},
    {"Actor","EquipItemById","voiibb"}, {"Actor","EquipItemEx","voibb"},
    {"Actor","UnequipItemEx","voib"}, {"Game","IsObjectFavorited","bo"},
    {"Armor","GetSlotMask","i"}, {"Weapon","GetWeaponType","i"},
    {"Weapon","GetEquipType","e"}, {"Spell","GetEquipType","e"},
    {"Book","GetSkill","i"}, {"Book","GetSpell","p"},
    {"Book","IsRead","b"}, {"Book","IsTakeable","b"},
    {"Game","GetModByName","is"},
};
#define COUNT (sizeof functions / sizeof functions[0])

int skse_papyrus_is_implemented(const char *owner, const char *name) {
    if (!owner || !name) return 0;
    for (unsigned i = 0; i < COUNT; i++) {
        if (!strcasecmp(functions[i].owner, owner) && !strcasecmp(functions[i].name, name))
            return 1;
    }
    return 0;
}

static uint32_t vmtype(char type) {
    switch (type) {
    case 's': return 2; case 'i': return 3; case 'f': return 4; case 'b': return 5;
    case 'S': return 12; case 'I': return 13; case 'F': return 14; case 'B': return 15;
    case 'o': return form_class; case 'e': return equip_class;
    case 'p': return spell_class;
    default: return 0;
    }
}

uint32_t skse_intern(CPU *c,const char *s) {
    uint32_t str=skse_string(s), ref=gmalloc(4);
    guest_call_thiscall(c,0xa511c0,ref,1,&str);
    uint32_t data=G32(ref);
    gfree(ref); gfree(str);
    return data;
}

static uint32_t lookup_class(CPU *c,uint32_t type) {
    uint32_t out=gmalloc(4);
    skse_virtual(c,skse_registry,10,2,(uint32_t[]){type,out});
    uint32_t info=G32(out);
    gfree(out);
    return info; // Registry lifetime.
}

static uint64_t handle_of(uint32_t value) {
    if (!value || G32(value)<16 || !G32(value+4)) return 0;
    uint64_t h;
    memcpy(&h,MEM+G32(value+4)+16,8);
    return h;
}

static uint32_t resolve(CPU *c,uint64_t h,uint32_t type) {
    uint32_t policy=G32(0x1ba7008);
    if (!h || !policy) return 0;
    uint32_t args[]={type,(uint32_t)h,(uint32_t)(h>>32)};
    if (!(skse_virtual(c,policy,1,3,args)&255)) return 0;
    return skse_virtual(c,policy,8,3,args);
}

static void pack_object(CPU *c,uint32_t out,uint32_t obj,uint32_t info,uint32_t type) {
    P32(out,0); P32(out+4,0);
    uint32_t policy=G32(0x1ba7008);
    if (!obj || !info || !policy) return;
    // The policy returns a 64-bit handle in EDX:EAX.
    CPU saved=*c;
    uint32_t sp=(REG(c,R_ESP)-96)&~15u;
    P32(sp,HOST_EXIT_THUNK); P32(sp+4,type); P32(sp+8,obj);
    SETREG(c,R_ECX,policy); SETREG(c,R_ESP,sp);
    rt_call(c,G32(G32(policy)+16));
    uint32_t lo=REG(c,R_EAX), hi=REG(c,R_EDX);
    *c=saved;
    uint32_t id=gmalloc(4);
    if (!(skse_virtual(c,skse_registry,0x1b,4,(uint32_t[]){lo,hi,G32(info+4),id})&255)) {
        if ((skse_virtual(c,skse_registry,0x14,2,(uint32_t[]){info+4,id})&255) && G32(id)) {
            uint32_t bind=skse_virtual(c,skse_registry,0x2e,0,NULL);
            guest_call_thiscall(c,0xc2bcd0,bind,3,(uint32_t[]){id,lo,hi});
        }
    }
    if (G32(id)) { P32(out,info); P32(out+4,G32(id)); }
    gfree(id);
}
void skse_pack_form(CPU *c,uint32_t out,uint32_t form) {
    pack_object(c,out,form,form_class,0);
}

uint32_t skse_setting(CPU *c,uint32_t name) {
    uint32_t out=gmalloc(4), result=0;
    const uint32_t lists[]={0x1b97f14,0x1b8faf8};
    for (int i=0; i<2 && !result; i++) {
        uint32_t list=G32(lists[i]);
        if (list && (guest_call_thiscall(c,0x5263e0,list,2,(uint32_t[]){name,out})&255))
            result=G32(out);
    }
    gfree(out);
    return result;
}

static uint32_t dispatch(CPU *c,const Native *n,uint64_t handle,const uint32_t *a) {
    const char *fn=n->name;
    if (!strcmp(n->owner,"Game") && !strcmp(fn,"GetModByName"))
        return skse_get_mod_by_name(a[0]);
    const char *str=a[0] && n->signature[1]=='s' ? GSTR(a[0]) : "";
#define IS(x) (!strcmp(fn,x))
    if (IS("LeftShift")) return a[1]<32 ? a[0]<<a[1] : 0;
    if (IS("RightShift")) return a[1]<32 ? a[0]>>a[1] : 0;
    if (IS("LogicalAnd")) return a[0]&a[1];
    if (IS("LogicalOr")) return a[0]|a[1];
    if (IS("LogicalXor")) return a[0]^a[1];
    if (IS("LogicalNot")) return ~a[0];
    if (IS("Log")) {
        float f; uint32_t bits;
        memcpy(&f,a,4); f=logf(f); memcpy(&bits,&f,4);
        return bits;
    }
    if (IS("GetVersion")) return 1;
    if (IS("GetVersionMinor")) return 7;
    if (IS("GetVersionBeta")) return 3;
    if (IS("GetVersionRelease")) return 48;
    if (IS("GetPluginVersion")) return UINT32_MAX;
    if (!strcmp(n->owner,"UI")) return skse_ui(c,fn,a);
    if (IS("GetLength")) return (uint32_t)strlen(str);
    if (IS("Substring")) {
        size_t len=strlen(str);
        if (a[1]>=len) return skse_intern(c,"");
        size_t remain=len-a[1];
        char *copy=strndup(str+a[1],a[2] && a[2]<remain ? a[2] : remain);
        uint32_t result=skse_intern(c,copy);
        free(copy);
        return result;
    }
    if (IS("Find")) {
        const char *ndl = a[1] ? GSTR(a[1]) : "";
        size_t hlen = strlen(str), nlen = strlen(ndl);
        int32_t start = (int32_t)a[2];
        if (start < 0) start = 0;
        if ((size_t)start >= hlen || nlen > hlen - (size_t)start) return UINT32_MAX;
        for (size_t i = (size_t)start; i + nlen <= hlen; i++) {
            size_t j = 0;
            while (j < nlen && tolower((unsigned char)str[i + j]) == tolower((unsigned char)ndl[j])) j++;
            if (j == nlen) return (uint32_t)i;
        }
        return UINT32_MAX;
    }
    if (IS("GetMappedKey")) return skse_mapped_key(c,str,(int)a[1],0);
    if (IS("GetMappedControl")) return skse_intern(c,skse_mapped_control(c,(int)a[0]));
    if (!strcmp(n->owner,"Utility")) {
        uint32_t s=skse_setting(c,a[0]);
        if (!s || !G32(s+8)) return 0;
        char kind=*GSTR(G32(s+8));
        if (IS("GetINIString")) return skse_intern(c,kind=='s' ? GSTR(G32(s+4)) : "");
        return kind==n->signature[0] ? G32(s+4) : 0;
    }
    if (strstr(fn,"egisterFor")) {
        skse_event_register(c,fn,handle,str,a[1]?GSTR(a[1]):"",(int)a[0]);
        return 0;
    }
    uint32_t self=resolve(c,handle,!strcmp(n->owner,"Actor") ? 62 : 0);
    if (!strcmp(n->owner,"Book")) {
        if (!self || MEM[self+0x12u]!=27) return 0;
        uint8_t flags=MEM[self+0x94u];
        if (IS("IsRead")) return (flags&0x08u)!=0;
        if (IS("IsTakeable")) return (flags&0x02u)==0;
        if (IS("GetSpell")) return (flags&0x04u) ? G32(self+0x98u) : 0;
        if (IS("GetSkill")) return (!(flags&0x04u) && (flags&0x01u)) ? G32(self+0x98u) : 0;
        return 0;
    }
    if (IS("SendModEvent")) {
        float num; memcpy(&num,a+2,4);
        skse_send_mod(c,str,a[1]?GSTR(a[1]):"",num,self); return 0;
    }
    if (IS("GetType")) return self ? MEM[self+18] : 0;
    if (IS("GetName")) {
        uint32_t full=self ? guest_call_cdecl(c,0xf51dae,5,(uint32_t[]){self,0,0x123b000,0x123b0d8,0}) : 0;
        return skse_intern(c,full ? GSTR(G32(full+4)) : "");
    }
    if (IS("GetSlotMask")) return self ? G32(self+0xe4) : 0;
    if (IS("GetWeaponType")) return self ? MEM[self+0xf1] : 0;
    if (IS("GetEquipType")) return self ? G32(self+(MEM[self+18]==41 ? 0x7c : 0x54)) : 0;
    return skse_favorites(c,fn,self,a);
#undef IS
}

static void has_callback(CPU *c) { RET(c,1,0); }
static void run(CPU *c) {
    uint32_t idx=G32(REG(c,R_ECX)+0x2c), state=ARG(c,4), out=ARG(c,3);
    if (idx>=COUNT || !out || !state) { RET(c,0,5); return; }
    const Native *n=&functions[idx];
    uint32_t args[5]={0}, list=G32(state);
    if (skse_trace) fprintf(stderr,"[skse:vm] %s.%s\n",n->owner,n->name);
    if (n->signature[1]) {
        uint32_t offset=guest_call_thiscall(c,0xc3a620,list,1,&state);
        for (unsigned i=0; n->signature[i+1]; i++) {
            uint32_t v=guest_call_thiscall(c,0xc3ac40,list,3,(uint32_t[]){state,i,offset});
            if (v) args[i]=n->signature[i+1]=='o' ? resolve(c,handle_of(v),0) : G32(v+4);
        }
    }
    uint32_t result=dispatch(c,n,handle_of(ARG(c,0)),args);
    guest_call_thiscall(c,0xc328e0,out,0,NULL);
    char t=n->signature[0];
    if (t=='o') skse_pack_form(c,out,result);
    else if (t=='e') pack_object(c,out,result,equip_class,120);
    else if (t=='p') pack_object(c,out,result,spell_class,22);
    else { P32(out,vmtype(t)); P32(out+4,result); }
    RET(c,1,5);
}

void skse_papyrus(CPU *c,uint32_t reg) {
    if (!reg || reg==skse_registry) return;
    skse_registry=reg;
    form_class=lookup_class(c,0);
    spell_class=lookup_class(c,22);
    uint32_t equip_name=skse_string("EquipSlot");
    skse_virtual(c,reg,8,2,(uint32_t[]){120,equip_name});
    gfree(equip_name);
    equip_class=lookup_class(c,120);
    uint32_t vt=gmalloc(23*4);
    memcpy(MEM+vt,MEM+0x114a6b0,21*4);
    P32(vt+84,script_thunk_alloc("SKSE.HasCallback",has_callback));
    P32(vt+88,script_thunk_alloc("SKSE.Run",run));
    for (unsigned i=0; i<COUNT; i++) {
        const Native *n=&functions[i];
        uint32_t len=(uint32_t)strlen(n->signature)-1;
        uint32_t obj=guest_call_thiscall(c,0xa48d60,0x1b418b0,3,(uint32_t[]){48,0,0});
        uint32_t name=skse_string(n->name), owner=skse_string(n->owner);
        int global=strcmp(n->owner,"Form") && strcmp(n->owner,"Actor") &&
                   strcmp(n->owner,"Armor") && strcmp(n->owner,"Weapon") &&
                   strcmp(n->owner,"Spell") && strcmp(n->owner,"Book");
        guest_call_thiscall(c,0xc46c00,obj,4,(uint32_t[]){name,owner,global,len});
        P32(obj,vt); P32(obj+0x2c,i); P32(obj+0x14,vmtype(n->signature[0]));
        for (unsigned j=0; j<len; j++) P32(G32(obj+0x18)+8*j+4,vmtype(n->signature[j+1]));
        skse_virtual(c,reg,0x17,1,&obj);
        skse_virtual(c,reg,0x19,3,(uint32_t[]){owner,name,1});
        gfree(name); gfree(owner);
    }
    fprintf(stderr,"[skse] registered %zu Papyrus functions (registry %x, Form %x, Spell %x, EquipSlot %x)\n",
            COUNT,reg,form_class,spell_class,equip_class);
}
#endif // WITH_SKSE
