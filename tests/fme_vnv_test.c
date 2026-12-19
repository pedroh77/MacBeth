// Build as the JIP translation unit in the bridge test so the synthetic guest
// tests below exercise the same handlers registered by the in-app scanner.
#include <assert.h>
#include "fme_jip.c"

static uint32_t heap = 0x90000;
static uint32_t fixture_alloc(uint32_t len) {
    uint32_t data = heap;
    heap += (len + 7) & ~7u;
    assert(heap < 0xa0000);
    memset(gp(data), 0, len);
    return data;
}
static void fixture_free(uint32_t addr) {
    assert(addr >= 0x90000 && addr < heap);
}
static FMEArg args_fixture[22];
static int fixture_args(const FMECall *c, FMEArg *out, int count) {
    (void)c;
    assert(count <= 22);
    memcpy(out, args_fixture, count * sizeof *out);
    return 1;
}

static uint32_t called, receiver, av, amount;
static uint32_t fixture_this(uint32_t addr, uint32_t obj, int count, const uint32_t *argv) {
    assert(count == 3);
    called = addr;
    receiver = obj;
    av = argv[0];
    amount = argv[1];
    return 0;
}

static void test_native_utilities(void) {
    extern double fme_plugin_version(const char *);
    assert(fme_plugin_version("JIP LN NVSE") == 57.3);
    assert(fme_plugin_version("ui organizer plugin") == -1);
    nprefabs = 0;
    assert(fme_plugin_version("ui organizer plugin") == 230);
    nprefabs = -1;
    assert(fme_plugin_version("unknown") == -1);
    // No timing or signal handlers are installed by the bridge fixture.
    assert(fme_plugin_version("NVTF") == -1);
    assert(fme_plugin_version("CrashLogger") == -1);

    uint32_t list = fixture_alloc(16), node = fixture_alloc(12), second = fixture_alloc(12);
    uint32_t firstTile = fixture_alloc(48), secondTile = fixture_alloc(48), name = fixture_alloc(16);
    strcpy(gp(name), "MM_Button");
    wrs32(list + 4, node);
    wrs32(node + 8, firstTile);
    wrs32(node, second);
    wrs32(second + 8, secondTile);
    assert(!itr_only_button(list));
    wrs32(secondTile + 0x20, name);
    assert(itr_only_button(list) == secondTile);
    wrs32(firstTile + 0x20, name);
    assert(!itr_only_button(list));
}

// A player can acquire a new first-person model without changing the
// third-person model. Count GetAsNiNode calls while searching each tree.
static uint32_t visited[4];
static unsigned visits;
static uint32_t visit_tree(uint32_t fn, uint32_t node, int count, const uint32_t *args) {
    assert(fn == 0x123450 && count == 0 && visits < 4);
    visited[visits++] = node;
    return 0;
}

static void test_player_model_refresh(void) {
    uint32_t vt = fixture_alloc(16), third = fixture_alloc(192);
    uint32_t first = fixture_alloc(192), replacement = fixture_alloc(192);
    wrs32(vt + 12, 0x123450);
    wrs32(third, vt);
    wrs32(first, vt);
    wrs32(replacement, vt);
    NodeRequest request = {.name = "^##trm", .target = "Bip01 Translate"};
    refresh_player_node(&request, third, 0);
    assert(visits == 2 && visited[0] == third && visited[1] == third);
    refresh_player_node(&request, third, first);
    assert(visits == 4 && visited[2] == first && visited[3] == first);
    visits = 0;
    refresh_player_node(&request, third, first);
    assert(visits == 0);
    refresh_player_node(&request, third, replacement);
    assert(visits == 2 && visited[0] == replacement);
}

void test_vnv_handlers(void) {
    test_native_utilities();
    const FMEInterface *old = fx;
    FMEInterface api = {.alloc = fixture_alloc, .free = fixture_free, .extract_args = fixture_args, .call_this = fixture_this};
    fx = &api;
    api.call_this = visit_tree;
    test_player_model_refresh();
    api.call_this = fixture_this;
    FMECall c = {.this_obj = 0x30000};
    double r;
    uint32_t p = 0x40000, q = 0x50000, s = 0x60000;
    CPU cpu = {.esp = 0x80000};
    wrs32(cpu.esp + 4, 0);
    wrs32(cpu.esp + 8, p);
    wrs32(cpu.esp + 16, q);
    wrs8(p + 4, 24);
    wrs8(p + 0x78, 0x80);
    condition_tramp(&cpu, (uintptr_t)armor_class);
    assert(cpu.eax == 1 && rdsd(q) == 3);
    wrs8(p + 0x78, 8);
    condition_tramp(&cpu, (uintptr_t)armor_class);
    assert(rdsd(q) == 2);
    assert(!in_faction_list(0, p) && !spell_target(0, p) && !radiation_level(0, 0));
    wrs8(p + 4, 0x33);
    wrs16(p + 0x60, 0x400);
    args_fixture[0].u = p;
    args_fixture[1].u = 1;
    args_fixture[2].u = 1;
    c_set_projectile_flag(&c, &r);
    c_projectile_flag(&c, &r);
    assert(r == 1 && rds16(p + 0x60) == 0x402);
    args_fixture[1].u = 16;
    c_set_projectile_flag(&c, &r);
    assert(rds16(p + 0x60) == 0x402);
    wrs8(q + 4, 0x51);
    wrs32(q + 12, 0x12345678);
    args_fixture[1].u = q;
    c_set_proj_expl(&c, &r);
    c_get_proj_expl(&c, &r);
    uint32_t id;
    memcpy(&id, &r, 4);
    assert(id == 0x12345678);
    args_fixture[1].u = 0;
    c_set_proj_expl(&c, &r);
    assert(!rds32(p + 0x84));

    args_fixture[0].u = 32;
    wrs32(c.this_obj + 8, 0x420);
    c_change_ref_flag(&c, &r);
    assert(rds32(c.this_obj + 8) == 0x400);
    c_ref_flag(&c, &r);
    assert(r == 0);

    wrs32(FNV_PLAYER_PTR, c.this_obj);
    wrs32(c.this_obj, 0x70000);
    wrs32(0x703a8, 0x123000);
    args_fixture[0].u = 150;
    c_exact_xp(&c, &r);
    assert(called == 0x123000 && receiver == c.this_obj && av == 24 && amount == 150);
    wrs32(FNV_PLAYER_PTR, 0);

    snprintf(ini_loaded[nloaded++], 128, "d20Fixes.ini");
    strcpy(ini_find("d20Fixes.ini", "Tweaks", "enabled", 1)->val, "0");
    assert(fme_cached_ini(&c, "tweaks:Enabled ", "d20Fixes.ini", 1) == 0);
    assert(fme_cached_ini(&c, "tweaks:absent", "d20Fixes.ini", 1.25) == 1.25);
    assert(fme_clear_ini("D20FIXES.ini") && !nini && !nloaded);
    assert(!fme_clear_ini("d20Fixes.ini"));

    strcpy(args_fixture[0].s, "*HealthBuff");
    args_fixture[1].u = q;
    args_fixture[2].u = p;
    wrs32(p + 12, 101);
    c_map_set_ref(&c, &r);
    args_fixture[1].u = p;
    c_map_ref(&c, &r);
    memcpy(&id, &r, 4);
    assert(id == 0x12345678);
    c_map_drop(&c, &r);
    c_map_type(&c, &r);
    assert(!r);

    wrs8(s + 4, 0x11);
    wrs32(s + 12, 99);
    wrs8(q + 4, 71);
    wrs8(p + 4, 71);
    args_fixture[0].u = 1;
    args_fixture[1].u = s;
    args_fixture[2].u = 0;
    args_fixture[3].u = q;
    c_complete(&c, &r);
    c_complete(&c, &r);
    fme_quest_event(p, 1);
    fme_quest_event(q, 0);
    assert(!npending);
    fme_quest_event(q, 1);
    assert(npending == 1 && pending[0].script == 99 && pending[0].args[0].form == 0x12345678);
    args_fixture[0].u = 0;
    c_complete(&c, &r);
    fme_quest_event(q, 1);
    assert(npending == 1);
    vnv_reset();
    assert(!npending);
    // Embedded list heads survive removal, including when there is a successor.
    memset(args_fixture, 0, sizeof args_fixture);
    wrs8(p + 4, 42);
    wrs32(p + 0x68, 0);
    wrs32(p + 0x6c, 0);
    args_fixture[0].u = q;
    args_fixture[1].u = 4;
    args_fixture[2].u = p;
    c_baseadd(&c, &r);
    args_fixture[0].u = s;
    c_baseadd(&c, &r);
    c_baseremove(&c, &r);
    args_fixture[0].u = q;
    args_fixture[1].u = p;
    c_basecount(&c, &r);
    assert(r == 4 && !rds32(p + 0x6c));
    args_fixture[1].u = 4;
    c_baseremove(&c, &r);
    assert(!rds32(p + 0x68));

    wrs8(p + 4, 0x34);
    wrs8(q + 4, 0x34);
    uint32_t first = fixture_alloc(12), second = fixture_alloc(12);
    wrs32(first, q);
    wrs32(second, p);
    wrs32(p + 0x34, first);
    wrs32(q + 0x34, second);
    args_fixture[0].u = p;
    args_fixture[1].u = s;
    c_level_has(&c, &r);
    assert(!r); // cycle
    wrs32(second, s);
    c_level_has(&c, &r);
    assert(r == 1);
    args_fixture[1].u = 0;
    args_fixture[2].u = 14;
    c_level_set(&c, &r);
    c_level_get(&c, &r);
    assert(r == 14);
    args_fixture[1].u = q;
    c_level_remove(&c, &r);
    assert(r == 1 && !rds32(p + 0x34));

    wrs8(p + 4, 85);
    wrs32(p + 0x18, q);
    wrs32(p + 0x1c, 0);
    strcpy(args_fixture[1].s, "HazardsFire");
    c_assign_keyword(&c, &r);
    c_assign_keyword(&c, &r);
    assert(keywords && keywords->count == 1);
    wrs8(c.this_obj + 4, 58);
    wrs32(c.this_obj + 0x20, q);
    args_fixture[0].u = c.this_obj;
    strcpy(args_fixture[1].s, "hazardsfire");
    c_has_keyword(&c, &r);
    assert(r == 1);
    uint32_t body = 0xb0000, prop = 0xb1000, node = 0xb2000;
    wrs32(body + 0x78, prop);
    wrs32(body + 0x7c, 1);
    wrs32(prop, 0x11f4280);
    wrs32(prop + 8, node);
    wrs32(node, 0x10a8f90);
    wrs32(node + 0xcc, c.this_obj);
    assert(contact_match(body, c.this_obj) && !contact_match(body, s));

    memset(args_fixture, 0, sizeof args_fixture);
    wrs8(p + 4, 0x35);
    wrs32(p + 12, 0x0123);
    wrs32(q + 12, 0x0456);
    wrs32(0x11dea20, node);
    wrs32(node + 0x10, p);
    wrs32(node + 0x14, q);
    c_current_weather(&c, &r);
    memcpy(&id, &r, 4);
    assert(id == 0x0123);
    c_outgoing_weather(&c, &r);
    memcpy(&id, &r, 4);
    assert(id == 0x0456);
    wrs32(0x11dea20, 0);
    wrs8(p + 0xe0, 255);
    args_fixture[0].u = p;
    args_fixture[1].u = 4;
    c_weather_trait(&c, &r);
    assert(r == 1);
    wrs8(p + 4, 0x53);
    args_fixture[1].u = 21;
    args_fixture[2].f = 127.5;
    c_image_trait(&c, &r);
    assert(rdsf(p + 0x18 + 4 * 21) == .5f);
    wrs8(p + 4, 0x62);
    args_fixture[1].u = 1;
    c_disable_message(&c, &r);
    assert(fme_message_disabled(p) && !fme_message_disabled(q));
    args_fixture[1].u = 0;
    c_disable_message(&c, &r);
    assert(!fme_message_disabled(p));

    wrs8(p + 4, 70);
    wrs8(q + 4, 69);
    wrs32(p + 0x50, q);
    args_fixture[0].u = s;
    args_fixture[1].u = 1;
    args_fixture[2].u = q;
    c_on_topic(&c, &r);
    fme_vnv_dialog(p, 0);
    assert(npending == 1 && pending[0].args[0].form == FORM_ID(q));
    wrs8(q + 4, 71);
    args_fixture[3].u = 100;
    c_on_stage(&c, &r);
    uint32_t stage = fixture_alloc(8);
    wrs8(stage, 99);
    fme_vnv_stage(q, stage);
    assert(npending == 1);
    wrs8(stage, 100);
    fme_vnv_stage(q, stage);
    assert(npending == 2 && pending[1].args[1].n == 100);
    wrs8(q + 4, 49);
    c_on_note(&c, &r);
    fme_vnv_note(q);
    assert(npending == 3);
    vnv_reset();

    double angles[3];
    nif_rotate(node, .25, -.4, .5, 0);
    nif_angles(node, 0, angles);
    assert(fabs(angles[0] * M_PI / 180 - .25) < 1e-6);
    assert(fabs(angles[1] * M_PI / 180 + .4) < 1e-6);
    assert(fabs(angles[2] * M_PI / 180 - .5) < 1e-6);
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].f = .5;
    strcpy(args_fixture[1].s, "Quint");
    args_fixture[2].u = 1;
    c_easing(&c, &r);
    assert(r == .96875);
    memset(args_fixture, 0, sizeof args_fixture);
    wrs32(c.this_obj + 12, 20);
    strcpy(args_fixture[0].s, "*_EM_Fall");
    args_fixture[1].f = .5;
    args_fixture[2].u = 1038;
    c_timer_start(&c, &r);
    timer_tick(.25, .125, 1);
    c_timer_left(&c, &r);
    assert(r == .5);
    timer_tick(.25, .125, 0);
    c_timer_left(&c, &r);
    assert(r == .25);
    c_elapsed(&c, &r);
    assert(r == .25);
    c_duration(&c, &r);
    assert(r == .5);
    timer_tick(.25, .125, 0);
    c_timer_left(&c, &r);
    assert(r == -1);
    vnv_reset();
    memset(args_fixture, 0, sizeof args_fixture);
    wrs8(p + 4, 0x76);
    wrs32(p + 0x18, 425);
    args_fixture[0].u = p;
    c_read_threshold(&c, &r);
    assert(r == 425);
    wrs8(p + 4, 40);
    args_fixture[0].u = 21;
    args_fixture[1].u = 1;
    args_fixture[2].u = p;
    c_weapon_bit(&c, &r);
    args_fixture[1].u = p;
    c_read_weapon_bit(&c, &r);
    assert(r == 1 && (rds32(p + 0x12c) & 0x2000));
    args_fixture[0].f = 3;
    args_fixture[1].f = 0;
    args_fixture[2].f = 6;
    args_fixture[3].f = 5;
    args_fixture[4].f = 25;
    c_remap(&c, &r);
    assert(r == 15);
    extern char *fme_translate(const char *);
    char *translated = fme_translate(
        "scn TestRunner\nbegin GameMode\n"
        "/* first line\n not a command */\n"
        "GetCameraMovement (float dx) (float dy)\n"
        "if eval (float amount = 1) > 0\n"
        "CallWhile (begin function {}\nPrint \"/* text */\"\nend) ({} => amount > 0)\n"
        "endif\nend\n");
    assert(strstr(translated, "float dx") && strstr(translated, "GetCameraMovement dx dy"));
    assert(strstr(translated, "float amount") && strstr(translated, "(amount = 1)"));
    assert(!strstr(translated, "not a command") && !strstr(translated, ":=>"));
    assert(strstr(translated, "CallWhile (\x04") && strstr(translated, "=> amount"));
    free(translated);
    // A known signature lets conditional camera code compile, but the scanner
    // must keep reporting these renderer commands as unavailable.
    extern const char *fme_optional_signature(const char *);
    assert(fme_optional_signature("ProjectExtraCamera") && !fme_plugin_has("ProjectExtraCamera"));
    assert(!fme_optional_signature("UnknownCommand"));
    // UII and the JAM grab helpers compile additional scripts after loading.
    assert(fme_plugin_has("GetAvailablePerks"));
    assert(fme_plugin_has("SetJohnnyOnCrosshairEventHandler"));
    assert(fme_plugin_has("SetOnCrosshairEventHandler"));
    memset(args_fixture, 0, sizeof args_fixture);
    wrs8(s + 4, 0x11);
    wrs32(s + 12, 0xfd000010);
    args_fixture[0].u = 1;
    args_fixture[1].u = s;
    for (int i = 2; i < 5; i++) args_fixture[i].type = FME_PARAM_ABSENT;
    c_crosshair_event(&c, &r);
    c_crosshair_event(&c, &r);
    assert(nvhandlers[CROSSHAIR] == 1);
    vqueue(CROSSHAIR, 0, q, 42, 1, vform(q), vnum(0), vnum(0));
    assert(npending == 1 && pending[0].script == 0xfd000010 && pending[0].args[0].form == FORM_ID(q));
    args_fixture[0].u = 0;
    c_crosshair_event(&c, &r);
    assert(!nvhandlers[CROSSHAIR]);
    vnv_reset();
    fx = old;
}
