#ifdef WITH_SKSE
// GFxValue is 16 bytes with 4-byte packing in the guest. Callbacks retain
// only process-lifetime handlers. Movies own all of their managed values.
#include "skse.h"
#include <pthread.h>
#include <stdatomic.h>

static const char *const names[]={
    "ExtendData","ForceContainerCategorization","GetLastKeycode","GetLastControl",
    "GetMappedKey","AllowTextInput","OpenMenu","CloseMenu","SendModEvent","Log",
    "GetINISetting","SetINISetting","RequestActivePlayerEffects",
    "EnableMapMenuMouseWheel","ShowOnMap","StartRemapMode","ExtendAlchemyCategories"
};
enum { N = sizeof names / sizeof names[0] };
static uint32_t handlers[N];
static pthread_once_t once=PTHREAD_ONCE_INIT;
_Atomic int skse_categories, skse_extended, skse_map_wheel;
static _Atomic int skse_alchemy_cats;
static _Atomic uint32_t remap;
extern uint32_t skse_find_menu(const char *name);
extern uint32_t skse_setting(CPU *,uint32_t);

static void release(CPU *c,uint32_t v) {
    if ((G32(v+4)&64) && G32(v))
        guest_call_thiscall(c,0x922660,G32(v),2,(uint32_t[]){v,G32(v+8)});
    memset(MEM+v,0,16);
}

static int member(CPU *c,uint32_t obj,const char *key,uint32_t v) {
    if (!G32(obj) || !G32(obj+8)) return 0;
    uint32_t s=skse_string(key);
    int ok=guest_call_thiscall(c,0x920d20,G32(obj),4,(uint32_t[]){G32(obj+8),s,v,(G32(obj+4)&15)==8})&255;
    gfree(s);
    return ok;
}

static void number(uint32_t v,double n) {
    P32(v+4,3);
    memcpy(MEM+v+8,&n,8);
}

void skse_gfx_number(CPU *c,uint32_t value,const char *key,double n) {
    uint32_t v=gmalloc(16);
    number(v,n); member(c,value,key,v); gfree(v);
}
void skse_gfx_bool(CPU *c,uint32_t value,const char *key,int flag) {
    uint32_t v=gmalloc(16);
    P32(v+4,2); P32(v+8,!!flag); member(c,value,key,v); gfree(v);
}
void skse_gfx_string_unmanaged(CPU *c,uint32_t value,const char *key,uint32_t guest_str) {
    if (!guest_str) return;
    uint32_t v=gmalloc(16);
    P32(v+4,4); P32(v+8,guest_str); P32(v+12,0);
    member(c,value,key,v); gfree(v);
}
void skse_gfx_keywords(CPU *c,uint32_t movie,uint32_t value,uint32_t kw_form) {
    if (!c || !movie || !kw_form || !G32(movie)) return;
    uint32_t num=G32(kw_form+8),arr=G32(kw_form+4);
    if (!arr || !num || num>1024) return;
    uint32_t obj=gmalloc(16);
    skse_virtual(c,movie,13,4,(uint32_t[]){obj,0,0,0});
    for (uint32_t i=0;i<num;i++) {
        uint32_t kw=G32(arr+4*i);
        if (!kw) continue;
        uint32_t sptr=G32(kw+0x14);
        if (!sptr) continue;
        const char *s=GSTR(sptr);
        if (s && *s) skse_gfx_bool(c,obj,s,1);
    }
    member(c,value,"keywords",obj);
    release(c,obj);
    gfree(obj);
}
void skse_extend_alchemy_categories(CPU *c,uint32_t effect_array,uint32_t args,uint32_t num_args) {
    if (!c || !skse_alchemy_cats || !effect_array || !args || num_args<4 || num_args>1024) return;
    unsigned changed=0;
    for (uint32_t i=4,cur=effect_array;i<num_args;i+=3,cur+=8) {
        uint32_t new_flag=0;
        uint32_t fid=G32(cur);
        uint32_t form=0;
        if (fid && MEM[0x451a30u])
            form=guest_call_cdecl(c,0x451a30u,1,&fid);
        if (form && MEM[form+0x12u]==18) {
            uint32_t archetype=G32(form+0x78u);
            int detrimental=(G32(form+0x38u)&4)!=0;
            switch (archetype) {
            case 0: case 5: case 34: // ValueMod, DualValueMod, PeakValueMod
                new_flag=detrimental ? 4u : 2u;
                break;
            case 4: case 3: case 11: case 27: case 28: case 29: case 2:
                // Absorb, CureDisease, Invisibility, CureParalysis, CureAddiction, CurePoison, Dispel
                new_flag=2u;
                break;
            case 8: case 6: case 7: case 21: // Frenzy, Calm, Demoralize, Paralysis
                new_flag=4u;
                break;
            default:
                new_flag=8u;
                break;
            }
        }
        uint32_t v=args+i*16u;
        if ((G32(v+4u)&15u)==3u) {
            number(v,(double)new_flag);
            changed++;
        }
    }
    if (skse_trace && num_args>3)
        fprintf(stderr,"[skse:gfx] ExtendAlchemyCategories args=%u updated=%u\n",num_args,changed);
}
static const char *string_arg(uint32_t v) {
    if (!v || (G32(v+4)&15)!=4) return "";
    uint32_t p=G32(v+8);
    if (p && (G32(v+4)&64)) p=G32(p);
    return p ? GSTR(p) : "";
}
static double numeric(uint32_t v) {
    double d=0;
    if (v && (G32(v+4)&15)==3) memcpy(&d,MEM+v+8,8);
    if (v && (G32(v+4)&15)==2) d=MEM[v+8]!=0;
    return d;
}

static float real32(uint32_t p) {
    float value;
    memcpy(&value,MEM+p,4);
    return value;
}

static unsigned last_effect_count = (unsigned)-1;
void skse_active_effects_reset(void) { last_effect_count = (unsigned)-1; }
static void active_effects(CPU *c,uint32_t movie,uint32_t array) {
    uint32_t player=G32(0x1b2e8e4);
    if (!player || (G32(array+4)&15)!=7 || !G32(array)) return;
    uint32_t node=skse_virtual(c,player+0x54,7,0,NULL);
    unsigned count=0;
    for (unsigned i=0; node && i<4096; i++,node=G32(node+4)) {
        uint32_t e=G32(node);
        if (!e || real32(e+0x4c)<=0 || !G32(e+0x34) || (G32(e+0x54)&0x8000)) continue;
        uint32_t effect=G32(G32(e+0x34)+12);
        if (!effect || (G32(effect+0x38)&0x8000)) continue;
        uint32_t obj=gmalloc(16);
        skse_virtual(c,movie,13,4,(uint32_t[]){obj,0,0,0});
        skse_extend_item(c,obj,effect,0);
        skse_gfx_number(c,obj,"duration",real32(e+0x4c));
        skse_gfx_number(c,obj,"elapsed",real32(e+0x48));
        skse_gfx_number(c,obj,"magnitude",real32(e+0x50));
        skse_gfx_number(c,obj,"id",e);
        guest_call_thiscall(c,0x920ef0,G32(array),2,(uint32_t[]){G32(array+8),obj});
        release(c,obj);
        gfree(obj);
        count++;
    }
    if (skse_trace && count != last_effect_count) {
        fprintf(stderr,"[skse:gfx] RequestActivePlayerEffects count=%u\n",count);
        last_effect_count = count;
    }
}

static void show_marker(CPU *c,uint32_t index) {
    uint32_t menu=skse_find_menu("MapMenu"), strings=G32(0x12e35e0), ui=G32(0x12e35e4);
    if (!menu || !strings || !ui || index>=G32(menu+0x2f8) || !G32(menu+0x2f0)) return;
    uint32_t handle=G32(G32(menu+0x2f0)+32*index+4);
    if (!handle) return;
    uint32_t data=guest_call_cdecl(c,0x547a00,1,(uint32_t[]){strings+0x30});
    if (!data) return;
    P32(data+8,handle);
    guest_call_thiscall(c,0x431b00,ui,3,(uint32_t[]){strings+0x88,0,data});
}

static void set_remap(int active) {
    uint32_t pc=G32(0x12e7454), mc=G32(0x1b10d5c);
    if (pc) MEM[pc+0x40]=active;
    if (mc) MEM[mc+0x42]=active;
}
void skse_finish_remap(CPU *c,int key) {
    uint32_t scope=atomic_exchange(&remap,0);
    if (!scope) return;
    set_remap(0);
    if (key>=0) {
        uint32_t arg=gmalloc(16),name=skse_string("EndRemapMode");
        number(arg,key);
        // Invoke may synchronously send SKICP_keymapChanged back into this bridge.
        if (skse_trace) fprintf(stderr,"[skse:gfx] EndRemapMode key=%d\n",key);
        guest_call_thiscall(c,0x922ed0,G32(scope),6,(uint32_t[]){G32(scope+8),0,name,arg,1,(G32(scope+4)&15)==8});
        gfree(name); gfree(arg);
    }
    release(c,scope); gfree(scope);
}

static void invoke(CPU *c) {
    uint32_t id=G32(REG(c,R_ECX)+8), p=ARG(c,0);
    uint32_t r=G32(p),view=G32(p+4),a=G32(p+16),n=G32(p+20);
    if (id>=N || !n || !a) { RET(c,0,1); return; }
    const char *str=string_arg(a);
    int b=numeric(a)!=0;
    if (skse_trace && id!=2 && id!=3 && id!=4 && id!=12)
        fprintf(stderr,"[skse:gfx] %s %s b=%d\n",names[id],str,b);
    switch (id) {
    case 12: active_effects(c,view,a); break;
    case 13: skse_map_wheel=b; break;
    case 14: show_marker(c,(uint32_t)numeric(a)); break;
    case 15: if (G32(a) && (G32(a+4)&64)) {
        skse_finish_remap(c,-1);
        uint32_t scope=gmalloc(16);
        memcpy(MEM+scope,MEM+a,16);
        guest_call_thiscall(c,0x921da0,G32(scope),2,(uint32_t[]){scope,G32(scope+8)});
        set_remap(1);
        atomic_store(&remap,scope);
    } break;
    case 16: skse_alchemy_cats=b; break;
    case 0: skse_extended=b; break;
    case 1: skse_categories=b; break;
    case 2: if (r) number(r,skse_last_key(b)); break;
    case 3: if (r) {
        char buf[128]; skse_last_control(b,buf,sizeof buf);
        uint32_t s=skse_string(buf);
        skse_virtual(c,view,11,2,(uint32_t[]){r,s}); gfree(s);
    } break;
    case 4: if (r && n>=3) number(r,skse_mapped_key(c,str,(int)numeric(a+16),(int)numeric(a+32))); break;
    case 5: skse_allow_text(c,b); break;
    case 6: case 7: skse_open_menu(c,str,id==6); break;
    case 8: {
        uint32_t form=0;
        if (n>=4) {
            uint32_t fid=(uint32_t)numeric(a+48);
            if (fid) form=guest_call_cdecl(c,0x451a30,1,&fid);
        }
        if (skse_trace && !strncmp(str,"SKIFM_",6))
            fprintf(stderr,"[skse:group] %s group=%d formId=%08x str=%s\n",str,
                    n>=3 ? (int)numeric(a+32) : -1,form ? G32(form+12) : 0,
                    n>=2 ? string_arg(a+16) : "");
        skse_send_mod(c,str,n>=2 ? string_arg(a+16) : "",n>=3 ? (float)numeric(a+32) : 0,form);
        break;
    }
    case 10: case 11: {
        uint32_t name=skse_string(str), setting=skse_setting(c,name);
        gfree(name);
        if (!setting || !G32(setting+8)) break;
        char type=*GSTR(G32(setting+8));
        if (type!='i' && type!='b' && type!='f') break;
        if (id==11 && n>=2) {
            double d=numeric(a+16);
            if (type=='f') memcpy(MEM+setting+4,&(float){(float)d},4);
            else P32(setting+4,(int32_t)d);
        } else if (id==10 && r) {
            float f; memcpy(&f,MEM+setting+4,4);
            number(r,type=='f' ? f : (int32_t)G32(setting+4));
        }
        break;
    }
    }
    RET(c,0,1);
}
static void make_handlers(void) {
    uint32_t vt=gmalloc(8);
    P32(vt,0x859490); P32(vt+4,script_thunk_alloc("SKSE.GFx",invoke));
    for (int i=0;i<N;i++) {
        uint32_t h=handlers[i]=gmalloc(12);
        P32(h,vt); P32(h+4,1); P32(h+8,i);
    }
}

void skse_movie(CPU *c,uint32_t view) {
    if (!view) return;
    pthread_once(&once,make_handlers);
    uint32_t g=gmalloc(48),obj=g+16,fn=g+32,s=skse_string("_global");
    if (skse_virtual(c,view,17,2,(uint32_t[]){g,s})&255) {
        skse_virtual(c,view,13,4,(uint32_t[]){obj,0,0,0});
        for (unsigned i=0;i<N;i++) {
            skse_virtual(c,view,15,3,(uint32_t[]){fn,handlers[i],0});
            member(c,obj,names[i],fn);
            release(c,fn);
        }
        int ok=member(c,g,"skse",obj);
        if (skse_trace || !ok) fprintf(stderr,"[skse] movie %x installed=%d\n",view,ok);
        release(c,obj);
    }
    release(c,g); gfree(g); gfree(s);
}
#endif // WITH_SKSE
