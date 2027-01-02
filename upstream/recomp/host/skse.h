#pragma once
#include "script_bridge.h"
#include <stdio.h>
#include <stdlib.h>

extern uint32_t skse_registry;
extern int skse_active, skse_trace;
void skse_init(void);
void skse_hook(CPU *, uint32_t, uint32_t, uint32_t);
void skse_papyrus(CPU *, uint32_t);
int skse_papyrus_is_implemented(const char *owner, const char *name);
uint32_t skse_get_mod_by_name(uint32_t guest_name);
void skse_movie(CPU *, uint32_t);
void skse_translate(CPU *, uint32_t);
void skse_translate_deferred(CPU *);
void skse_extend_item(CPU *, uint32_t, uint32_t, uint32_t);
enum { SKSE_EXT_KEYWORDS=1, SKSE_EXT_ITEM_INFO=2, SKSE_EXT_DISENCHANT=4, SKSE_EXT_ITEM_ID=8, SKSE_EXT_MAGIC_ID=16 };
uint32_t skse_find_menu(const char *name);
uint32_t skse_item_id(CPU *, uint32_t entry);
uint32_t skse_calc_item_id(CPU *, uint32_t form, uint32_t extra_list);
const char *skse_extra_display_name(CPU *, uint32_t form, uint32_t extra_list);
void skse_extend_item_ex(CPU *, uint32_t value, uint32_t form, uint32_t entry, uint32_t movie, unsigned flags);
void skse_gfx_string_unmanaged(CPU *, uint32_t value, const char *key, uint32_t guest_str);
void skse_gfx_keywords(CPU *, uint32_t movie, uint32_t value, uint32_t keyword_form);
void skse_extend_alchemy_categories(CPU *, uint32_t effect_array, uint32_t args, uint32_t num_args);
void skse_events_init(CPU *);
void skse_event_register(CPU *,const char *,uint64_t,const char *,const char *,int);
void skse_send_mod(CPU *,const char *,const char *,float,uint32_t);
void skse_events_reset(void);
void skse_events_io(FILE *,int);
uint32_t skse_ui(CPU *,const char *,const uint32_t *);
void skse_ui_flush(CPU *);
void skse_layout_enchanting(CPU *, uint32_t);
uint32_t skse_favorites(CPU *,const char *,uint32_t,const uint32_t *);
int32_t skse_base_container_count(CPU *,uint32_t,uint32_t);
uint32_t skse_actor_base_container(CPU *,uint32_t);
uint32_t skse_base_container_form(CPU *,uint32_t,uint32_t);
int32_t skse_item_total_count(CPU *,uint32_t,uint32_t);
uint32_t skse_intern(CPU *,const char *);
void skse_pack_form(CPU *,uint32_t,uint32_t);
int skse_last_key(int);
void skse_last_control(int,char *,size_t);
int skse_mapped_key(CPU *,const char *,int,int);
const char *skse_mapped_control(CPU *,int);
void skse_allow_text(CPU *,int);
void skse_open_menu(CPU *,const char *,int);
static inline uint32_t skse_string(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s) + 1;
    uint32_t p = gmalloc((uint32_t)n);
    memcpy(MEM + p, s, n);
    return p;
}
static inline uint32_t skse_virtual(CPU *c, uint32_t obj, int slot, int n, const uint32_t *args) {
    return guest_call_thiscall(c, G32(G32(obj) + 4 * slot), obj, n, args);
}
