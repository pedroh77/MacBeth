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
static unsigned fixture_free_calls;
static void fixture_free(uint32_t addr) {
    fixture_free_calls++;
    assert(addr >= 0x90000 && addr < heap);
}
static unsigned formheap_free_calls;
static uint32_t formheap_free_targets[4];
static uint32_t fixture_formheap_free(uint32_t addr, int nargs, const uint32_t *args) {
    assert(addr == 0x00401030u && nargs == 1 && args);
    assert(formheap_free_calls < 4);
    formheap_free_targets[formheap_free_calls++] = args[0];
    return 0;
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

static unsigned render_calls;
static uint32_t render_this(uint32_t addr, uint32_t obj, int count, const uint32_t *args) {
    switch (render_calls++) {
    case 0:
        assert(addr == 0x875e40 && obj == 100 && count == 2);
        assert(args[0] == 20 && args[1] == 21 && rds8(0x12023d4));
        break;
    case 1:
        assert(addr == 0xb97550 && obj == 200 && count == 6);
        assert(args[0] == 4 && args[1] == 300 && args[2] == 21 && args[3] == 21);
        assert(!args[4] && args[5] == 1);
        break;
    case 2:
        assert(addr == 0x875fd0 && obj == 100 && count == 4 && !rds8(0x12023d4));
        for (int i = 0; i < 4; i++) assert(args[i] == 20u + i);
        break;
    default: assert(0);
    }
    return 0;
}

static void test_render_fixes(void) {
    uint32_t node = fixture_alloc(0x98);
    for (int i = 0; i < 3; i++) {
        wrsf(node + 0x58 + 4*i, -i - 1);
        wrsf(node + 0x8c + 4*i, i + 100);
    }
    fme_viewmodel_shake = 1;
    assert(!fme_center_viewmodel(node));
    wrs8(0x11de9d1, 1);
    assert(fme_center_viewmodel(node));
    assert(!fme_center_viewmodel(node));
    assert(fme_align_viewmodel(node));
    fme_restore_viewmodel(node + 4);
    for (int i = 0; i < 3; i++) {
        assert(!rdsf(node + 0x58 + 4*i));
        assert(!rdsf(node + 0x8c + 4*i));
    }
    fme_restore_viewmodel(node);
    assert(!fme_align_viewmodel(node));
    for (int i = 0; i < 3; i++) {
        assert(rdsf(node + 0x58 + 4*i) == -i - 1);
        assert(rdsf(node + 0x8c + 4*i) == i + 100);
    }
    fme_viewmodel_shake = 0;
    wrs8(0x11de9d1, 0);

    uint32_t args = fixture_alloc(24), sky = fixture_alloc(0xc0);
    uint32_t from = fixture_alloc(4), to = fixture_alloc(4), colors = fixture_alloc(16);
    uint32_t current = fixture_alloc(0x180), outgoing = fixture_alloc(0x180);
    wrs32(0x11dea20, sky);
    wrs32(sky + 0x10, current);
    wrs32(sky + 0x14, outgoing);
    wrs32(current + 0x168, 11);
    wrs32(current + 0x17c, 12);
    wrs32(outgoing + 0x168, 21);
    wrs32(outgoing + 0x17c, 22);
    wrs32(to, 5);
    wrs32(args, colors);
    wrs32(args + 4, current);
    wrs32(args + 16, from);
    wrs32(args + 20, to);
    assert(fme_emittance_weather(outgoing) == outgoing);
    assert(fme_emittance_weather(0) == current);
    assert(fme_emittance_colors(sky, args));
    assert(rds32(colors) == 11 && rds32(colors + 4) == 12);
    assert(rds32(colors + 8) == 21 && rds32(colors + 12) == 22);
    wrs32(sky + 0x14, 0);
    assert(fme_emittance_colors(sky, args) && rds32(colors + 12) == 12);
    wrs32(to, 6);
    assert(!fme_emittance_colors(sky, args));
    emittance_weather = 0;

    uint32_t shader = fixture_alloc(0x34), material = fixture_alloc(0x44);
    assert(!fme_emittance_material(shader, material));
    wrs32(shader + 0x24, 0x20000000);
    wrsf(shader + 0x28, 1.5f);
    wrsf(shader + 0x30, -9.f);
    wrsf(material + 0x40, .5f);
    for (int i = 0; i < 3; i++) wrsf(sky + 0x3c + 9*12 + 4*i, i + 1);
    assert(fme_emittance_material(shader, material));
    assert(rdsf(0x1202010) == .5f && rdsf(0x1202014) == 1.f);
    assert(rdsf(0x1202018) == 1.5f && rdsf(0x120201c) == 1.f);
    wrsf(shader + 0x30, 30.f);
    assert(fme_emittance_material(shader, 0) && rdsf(0x1202010) == 1.f);
    wrs32(0x11dea20, 0);
    assert(!fme_emittance_material(shader, material));

    const FMEInterface *old = fx;
    FMEInterface api = {.call_this = render_this};
    fx = &api;
    for (unsigned i = 0; i < 4; i++) wrs32(args + 4*i, 20 + i);
    wrs32(0x11f91ac, 200);
    wrs32(0x11f4748, 300);
    fme_render_dof(100, args);
    assert(!render_calls);
    wrs8(0x12023d4, 1);
    fme_render_dof(100, args);
    fme_render_image_space(100, args);
    assert(render_calls == 3 && rds8(0x12023d4));
    wrs8(0x12023d4, 0);
    wrs32(0x11f91ac, 0);
    wrs32(0x11f4748, 0);
    fx = old;
}

static void fixture_log(const char *fmt, ...) { (void)fmt; }

static void test_native_profile(void) {
    const FMEInterface *old = fx;
    FMEInterface api = {.log = fixture_log};
    fx = &api;
    const char *file = "MacBethVNV.ini", *alpha = "../NVSE/Plugins/FART.ini";
    const char *plugins[] = {"ML Utilities Checker.esm", "d20Fixes.esm", "d20Consistency.esm"};
    const char *settings[] = {file, alpha, stewie_path};
    for (int i = 0; i < 3; ++i) snprintf(ini_loaded[nloaded++], 128, "%s", settings[i]);
    uint32_t dh = fixture_alloc(0x228);
    wrs32(0x11c3f2c, dh);
    for (int i = 0; i < 3; ++i) {
        uint32_t plugin = fixture_alloc(0x50);
        strcpy(gp(plugin + 0x20), plugins[i]);
        wrs32(dh + 0x21c + i * 4, plugin);
    }
    wrs32(dh + 0x218, 2);
    fme_load_native_fixes();
    assert(!fme_zlib_update && !fme_alpha_blend && !fme_vats_lag);
    wrs32(dh + 0x218, 3);
    fme_load_native_fixes();
    assert(fme_zlib_update && fme_alpha_blend && fme_tex_effect && fme_patch_particles && fme_vats_lag);
    strcpy(ini_find(alpha, "Main", "bForcePatchParticles", 1)->val, "0");
    strcpy(ini_find(file, "Fixes", "zlibUpdate", 1)->val, "0");
    fme_load_native_fixes();
    assert(!fme_zlib_update && fme_alpha_blend && fme_tex_effect && !fme_patch_particles);
    strcpy(ini_find(file, "Fixes", "AlphaFixes", 1)->val, "0");
    fme_load_native_fixes();
    assert(!fme_alpha_blend && !fme_tex_effect && !fme_patch_particles);
    wrs32(0x11c3f2c, 0);
    fme_load_native_fixes();
    for (int i = 0; i < 3; ++i) fme_clear_ini(settings[i]);
    fx = old;
}

static uint32_t as_particles(uint32_t fn, uint32_t obj, int n, const uint32_t *args) {
    assert(obj && !n && !args && fn == 0x410000);
    return obj;
}

static void test_alpha_fixes(void) {
    uint32_t shader = fixture_alloc(0x30), alpha = fixture_alloc(0x20);
    wrsf(shader + 0x28, .5f);
    wrsf(shader + 0x2c, 1.f);
    assert(fme_blend_required(shader, 0));
    wrs32(shader + 0x24, 8);
    assert(!fme_blend_required(shader, alpha));
    wrs16(alpha + 0x18, 1);
    assert(fme_blend_required(shader, alpha) && !fme_blend_required(0, alpha));
    wrsf(shader + 0x2c, .5f);
    assert(fme_blend_required(shader, 0));

    const FMEInterface *old = fx;
    FMEInterface api = {.call_this = as_particles};
    fx = &api;
    uint32_t pass = fixture_alloc(4), geo = fixture_alloc(0xac), vt = fixture_alloc(0x34);
    wrs32(0x11f91e0, pass);
    wrs32(pass, geo);
    wrs32(geo, vt);
    wrs32(geo + 0xa8, shader);
    wrs32(shader + 0x24, 1u << 22);
    assert(!fme_suppress_tmsaa());
    fme_tex_effect = 1;
    assert(fme_suppress_tmsaa());
    fme_tex_effect = 0;
    fme_patch_particles = 1;
    assert(!fme_suppress_tmsaa());
    wrs32(vt + 0x30, 0x410000);
    assert(fme_suppress_tmsaa());
    fme_patch_particles = 0;
    wrs32(0x11f91e0, 0);
    fx = old;
}

static void test_native_fixes(void) {
    uint32_t manager = fixture_alloc(0x24c), buffer = fixture_alloc(16);
    wrs32(0x11ddf38, manager);
    wrs32(buffer + 8, 100);
    wrs32(buffer + 12, 16);
    assert(fme_actor_cause_count(buffer, 2) == 2 && rds32(buffer + 12) == 16);
    fme_actor_cause = 1;
    wrs8(manager + 0x248, 7);
    assert(!fme_actor_cause_count(buffer, 2) && rds32(buffer + 12) == 96);
    wrs8(manager + 0x248, 8);
    wrs32(buffer + 12, 16);
    assert(fme_actor_cause_count(buffer, UINT32_MAX) == UINT32_MAX);
    assert(fme_actor_cause_count(buffer, 3) == 3 && rds32(buffer + 12) == 16);
    assert(!fme_actor_cause_count(buffer, 2) && rds32(buffer + 12) == 100);
    wrs32(buffer + 12, 101);
    assert(fme_actor_cause_count(buffer, 1) == 1 && rds32(buffer + 12) == 101);
    fme_actor_cause = 0;
    wrs32(0x11ddf38, 0);

    uint32_t hud = fixture_alloc(0x244);
    wrs32(0x11d96c0, hud);
    assert(!fme_weapon_timer_site(hud + 0x224));
    fme_weapon_timer = 1;
    assert(fme_weapon_timer_site(hud + 0x224));
    assert(!fme_weapon_timer_site(0x11f6394));
    assert(!fme_weapon_timer_site(hud + 0x228));
    wrs32(0x11d96c0, 0);
    assert(!fme_weapon_timer_site(hud + 0x224));
    fme_weapon_timer = 0;

    uint32_t menu = fixture_alloc(0xfc);
    assert(!fme_vats_refresh(menu));
    wrs8(menu + 0xf8, 1);
    assert(fme_vats_refresh(menu));

    uint32_t flash = fixture_alloc(0x14), light = fixture_alloc(0x34);
    wrs32(flash + 0x10, light);
    wrs8(light + 0x30, 0xa0);
    fme_sync_muzzle_light(flash);
    assert(rds8(light + 0x30) == 0xa0);
    fme_muzzle_light = 1;
    fme_sync_muzzle_light(flash);
    assert(rds8(light + 0x30) == 0xa1);
    wrs8(flash, 1);
    fme_sync_muzzle_light(flash);
    assert(rds8(light + 0x30) == 0xa0);
    fme_muzzle_light = 0;

    fme_real_hold = 1;
    assert(fme_hold_elapsed(2., .25f, .5f) == 2.25);
    assert(fme_hold_elapsed(2., .25f, 0.f) == 2.);
    fme_real_hold = 0;

    uint32_t victim = fixture_alloc(0x6c), process = fixture_alloc(0x244);
    uint32_t hit = fixture_alloc(0x34);
    wrs32(victim + 0x68, process);
    wrs32(process + 0x240, hit);
    wrs32(hit + 0x30, 0x123450);
    fme_kill_source = 1;
    assert(fme_hit_weapon(victim) == 0x123450);
    wrs32(process + 0x28, 2);
    assert(!fme_hit_weapon(victim));
    fme_kill_source = 0;
}

static void rm_rf(const char *path) {
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", path);
    system(cmd);
}
static void write_text_file(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}
static void mkdir_p(const char *path) {
    char cmd[1024];
    snprintf(cmd, sizeof cmd, "mkdir -p '%s'", path);
    system(cmd);
}

static void test_vnv_phase1(void) {
    const FMEInterface *old_fx = fx;
    FMEInterface api = {.log = fixture_log};
    fx = &api;
    extern char vfs_test_root[1024];
    const char *td = getenv("TMPDIR");
    if (!td || !td[0]) td = "/tmp";
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s/fmevnvXXXXXX", td);
    assert(mkdtemp(tmp));
    snprintf(vfs_test_root, sizeof vfs_test_root, "%s", tmp);
    char old_rt[1024];
    snprintf(old_rt, sizeof old_rt, "%s", rt_game_dir);
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", tmp);

    /* 1. SaveCachedIniFile */
    assert(fme_plugin_has("SaveCachedIniFile"));
    assert(fme_plugin_has("SaveCachedIni"));
    IniVal *v = ini_find("../NVSE/Plugins/test_save.ini", "Sec", "Key", 1);
    snprintf(v->val, 256, "%s", "hello");
    assert(fme_save_ini("../NVSE/Plugins/test_save.ini") == 1);
    {
        char p[1500];
        snprintf(p, sizeof p, "%s/Data/NVSE/Plugins/test_save.ini", tmp);
        FILE *f = fopen(p, "rb");
        assert(f);
        fclose(f);
    }
    fme_clear_ini("../NVSE/Plugins/test_save.ini");
    ini_load("../NVSE/Plugins/test_save.ini");
    {
        IniVal *r = ini_find("../NVSE/Plugins/test_save.ini", "Sec", "Key", 0);
        assert(r && !strcmp(r->val, "hello"));
        assert(!strcmp(fme_cached_string(NULL, "Sec:Key", "..\\NVSE\\Plugins\\test_save", ""), "hello"));
        assert(!strcmp(fme_cached_string(NULL, "Sec:Key", "../NVSE/Plugins/../test_save", "blocked"), "blocked"));
        assert(!strcmp(fme_cached_string(NULL, "Sec:Key", "../NVSE/Plugins/test_save.dll", "blocked"), "blocked"));
    }
    fme_clear_ini("../NVSE/Plugins/test_save.ini");

    /* 2. Stewie Tweaks override loading */
    mkdir_p(tmp); /* base */
    {
        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/NVSE/Plugins/Tweaks/INIs", tmp);
        mkdir_p(d);
        snprintf(p, sizeof p, "%s/Data/NVSE/Plugins/nvse_stewie_tweaks.ini", tmp);
        write_text_file(p, "[Tweaks]\nFoo=1\nBar=base\n");
        snprintf(p, sizeof p, "%s/a.ini", d);
        write_text_file(p, "[Tweaks]\nBar=a\nBaz=a\n");
        snprintf(p, sizeof p, "%s/z.ini", d);
        write_text_file(p, "[Tweaks]\nBar=z\n");
    }
    stewie_overrides_loaded = 0;
    fme_clear_ini(stewie_path);
    ini_load_stewie();
    {
        IniVal *foo = ini_find(stewie_path, "Tweaks", "Foo", 0);
        IniVal *bar = ini_find(stewie_path, "Tweaks", "Bar", 0);
        IniVal *baz = ini_find(stewie_path, "Tweaks", "Baz", 0);
        assert(foo && !strcmp(foo->val, "1"));
        assert(bar && !strcmp(bar->val, "z")); /* z.ini wins over a.ini and base */
        assert(baz && !strcmp(baz->val, "a"));
    }
    /* also verify fme_tweak_value path */
    fme_clear_ini(stewie_path);
    stewie_overrides_loaded = 0;
    {
        char key[64];
        snprintf(key, sizeof key, "Bar:Tweaks");
        double dv = fme_tweak_value(key);
        assert(dv == 0.0); /* "z" is not a number but we care override happened; use numeric check below */
    }
    fme_clear_ini(stewie_path);
    /* numeric override check */
    {
        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/NVSE/Plugins/Tweaks/INIs", tmp);
        snprintf(p, sizeof p, "%s/Data/NVSE/Plugins/nvse_stewie_tweaks.ini", tmp);
        write_text_file(p, "[Tweaks]\nNum=1\n");
        snprintf(p, sizeof p, "%s/a.ini", d);
        write_text_file(p, "[Tweaks]\nNum=2\n");
        snprintf(p, sizeof p, "%s/z.ini", d);
        write_text_file(p, "[Tweaks]\nNum=3\n");
        stewie_overrides_loaded = 0;
        fme_clear_ini(stewie_path);
        char key[64];
        snprintf(key, sizeof key, "Num:Tweaks");
        double dv = fme_tweak_value(key);
        assert(dv == 3.0);
    }
    fme_clear_ini(stewie_path);
    stewie_overrides_loaded = 0;

    /* 3. UIO conditions / injection / expansion */
    /* setup fake plugin list with no plugins so plugin checks are false */
    {
        uint32_t dh = fixture_alloc(0x400);
        memset(gp(dh), 0, 0x400);
        wrs32(0x011c3f2cu, dh);
        wrs32(dh + 0x218, 1);
        wrs32(dh + 0x21c, 0);
    }
    /* condition eval */
    assert(uio_cond_eval("true") == 1);
    assert(uio_cond_eval("false") == 0);
    assert(uio_cond_eval("!darnui") == 1);
    assert(uio_cond_eval("vui+ || darn") == 0);
    assert(uio_cond_eval("true && false") == 0);
    assert(uio_cond_eval("true && true") == 1);
    assert(uio_cond_eval("false || true") == 1);
    /* #file exists */
    {
        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/Menus/ySI", tmp);
        mkdir_p(d);
        /* absent */
        assert(uio_cond_eval("#..\\ySI\\ySI.xml") == 0);
        snprintf(p, sizeof p, "%s/ySI.xml", d);
        write_text_file(p, "<rect />\n");
        assert(uio_cond_eval("#..\\ySI\\ySI.xml") == 1);
    }

    /* prefabs_read parsing: comments, ::Menu::Elem targeting, condition */
    {
        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/uio/public", tmp);
        mkdir_p(d);
        snprintf(p, sizeof p, "%s/test.txt", d);
        write_text_file(p,
            "; comment line\n"
            "MyPrefab.xml::SleepWaitMenu::SWM_MainRect\n"
            "true\n"
            "Other.xml::SomeMenu\n"
            "false\n");
        nprefabs = -1;
        free(prefabs); prefabs = NULL; prefab_capacity = 0;
        snprintf(p, sizeof p, "%s/Data/uio/settings.ini", tmp);
        write_text_file(p, "\xef\xbb\xbf[General]\nbDebugMode=1\n");
        fme_clear_ini("../uio/settings.ini");
        prefabs_read();
        assert(uio_debug_mode && nprefabs >= 1);
        fme_clear_ini("../uio/settings.ini");
        int found = 0;
        for (int i = 0; i < nprefabs; i++) {
            if (!strcasecmp(prefabs[i].menu, "SleepWaitMenu") && !strcasecmp(prefabs[i].prefab, "MyPrefab.xml")) {
                found = 1;
                assert(!strcmp(prefabs[i].elem, "SWM_MainRect"));
            }
            assert(strcasecmp(prefabs[i].prefab, "Other.xml") != 0);
        }
        assert(found);
    }

    /* xml injection into named element, ignoring comments and nested rects */
    {
        const char *xml =
            "<menu>\n"
            "<!-- <rect name=\"SWM_MainRect\"> fake </rect> -->\n"
            "<rect name=\"SWM_MainRect\">\n"
            "  <rect name=\"inner\"></rect>\n"
            "</rect>\n"
            "</menu>\n";
        size_t out_len = 0;
        char *out = fme_xml_inject_into(xml, strlen(xml), "SWM_MainRect", "<image name=\"injected\" />", strlen("<image name=\"injected\" />"), &out_len);
        assert(out);
        const char *pos = strstr(out, "<image name=\"injected\" />");
        assert(pos);
        /* should be before the closing of SWM_MainRect (the real one), after inner */
        const char *inner_close = strstr(out, "<rect name=\"inner\"></rect>");
        assert(inner_close);
        assert(pos > inner_close);
        /* and before final </menu> */
        const char *menu_close = strstr(out, "</menu>");
        assert(pos < menu_close);
        /* ensure only one injection */
        assert(strstr(pos + 1, "<image name=\"injected\" />") == NULL);
        free(out);
    }

    /* @Prefabs/... expansion into includes */
    {
        /* create prefab target and a parent include */
        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/menus/prefabs/MCM", tmp);
        mkdir_p(d);
        snprintf(p, sizeof p, "%s/OptionRect.xml", d);
        write_text_file(p, "<rect name=\"OptionRect\"><rect name=\"title\"></rect></rect>\n");
        snprintf(p, sizeof p, "%s/TitleAddon.xml", d);
        write_text_file(p, "<text name=\"added\">ok</text>\n");

        /* reset prefabs and add an @prefab rule */
        nprefabs = -1;
        free(prefabs); prefabs = NULL; prefab_capacity = 0;
        /* manually add rule: @Prefabs/MCM/OptionRect.xml::title */
        prefabs = (Prefab *)calloc(1, sizeof(Prefab));
        prefab_capacity = 1;
        nprefabs = 1;
        snprintf(prefabs[0].prefab, sizeof prefabs[0].prefab, "MCM/TitleAddon.xml");
        snprintf(prefabs[0].menu, sizeof prefabs[0].menu, "@Prefabs/MCM/OptionRect.xml");
        snprintf(prefabs[0].elem, sizeof prefabs[0].elem, "title");

        const char *xml = "<menu name=\"StartMenu\"><include src=\"MCM\\OptionRect.xml\"/></menu>";
        size_t out_len = 0; int applied = 0;
        char *out = fme_xml_expand_at(NULL, xml, strlen(xml), NULL, 0, &out_len, &applied);
        assert(out);
        assert(applied);
        assert(strstr(out, "<text name=\"added\">ok</text>") != NULL);
        /* injected inside title */
        const char *added = strstr(out, "<text name=\"added\">ok</text>");
        const char *title = strstr(out, "<rect name=\"title\">");
        const char *title_close = strstr(out, "</rect></rect>"); /* inner title closes then outer */
        assert(title && added && title_close);
        assert(added > title && added < title_close);
        free(out);
    }

    /* Fragment prefab (VUI+/settings.xml shape, no trailing newline) with empty elem */
    {
        const char *frag =
            "<!-- comment -->\n"
            "<_VUI+DialogMaxHeight> 230 </_VUI+DialogMaxHeight>\n"
            "<_VUI+VWratio> 1 </_VUI+VWratio>\n"
            "<include src=\"VUI+\\fonts.xml\" />";
        const char *payload = "<_VUI+VWratio> 0 </_VUI+VWratio>";
        size_t out_len = 0;
        char *out = fme_xml_inject_into(frag, strlen(frag), "", payload, strlen(payload), &out_len);
        assert(out);
        assert(strstr(out, "<_VUI+DialogMaxHeight> 230 </_VUI+DialogMaxHeight>") != NULL);
        const char *orig_vw = strstr(out, "<_VUI+VWratio> 1 </_VUI+VWratio>");
        const char *new_vw = strstr(out, "\n<_VUI+VWratio> 0 </_VUI+VWratio>\n");
        assert(orig_vw && new_vw && new_vw > orig_vw);
        free(out);

        char d[1500], p[1500];
        snprintf(d, sizeof d, "%s/Data/menus/prefabs/VUI+", tmp);
        mkdir_p(d);
        snprintf(p, sizeof p, "%s/settings.xml", d);
        write_text_file(p, frag);
        snprintf(p, sizeof p, "%s/fonts.xml", d);
        write_text_file(p, "<_VUI+DialogFont> 7 </_VUI+DialogFont>\n");
        snprintf(d, sizeof d, "%s/Data/menus/prefabs/Test", tmp);
        mkdir_p(d);
        snprintf(p, sizeof p, "%s/VUI+VW.xml", d);
        write_text_file(p, payload);

        nprefabs = 1;
        memset(&prefabs[0], 0, sizeof prefabs[0]);
        snprintf(prefabs[0].prefab, sizeof prefabs[0].prefab, "Test/VUI+VW.xml");
        snprintf(prefabs[0].menu, sizeof prefabs[0].menu, "@Prefabs/VUI+/settings.xml");
        prefabs[0].elem[0] = 0;

        const char *menu_xml = "<menu name=\"HUDMainMenu\"><include src=\"VUI+\\settings.xml\"/></menu>";
        int applied = 0;
        out = fme_xml_expand_at(NULL, menu_xml, strlen(menu_xml), NULL, 0, &out_len, &applied);
        assert(out && applied);
        assert(strstr(out, "<_VUI+DialogMaxHeight> 230 </_VUI+DialogMaxHeight>") != NULL);
        orig_vw = strstr(out, "<_VUI+VWratio> 1 </_VUI+VWratio>");
        const char *font = strstr(out, "<_VUI+DialogFont> 7 </_VUI+DialogFont>");
        new_vw = strstr(out, "\n<_VUI+VWratio> 0 </_VUI+VWratio>\n");
        assert(orig_vw && font && new_vw && new_vw > orig_vw && new_vw > font);
        free(out);
    }

    /* Single-root named container prefab with empty elem: inject inside root */
    {
        const char *xml = "<rect name=\"Box\"><width>10</width></rect>\n";
        const char *payload = "<height>20</height>";
        size_t out_len = 0;
        char *out = fme_xml_inject_into(xml, strlen(xml), "", payload, strlen(payload), &out_len);
        assert(out);
        const char *ins = strstr(out, "<height>20</height>");
        const char *close = strstr(out, "</rect>");
        assert(ins && close && ins < close);
        free(out);
    }

    /* Multiple sibling named containers with empty elem: append after last */
    {
        const char *xml = "<rect name=\"A\"></rect>\n<rect name=\"B\"></rect>\n";
        const char *payload = "<_extra>1</_extra>";
        size_t out_len = 0;
        char *out = fme_xml_inject_into(xml, strlen(xml), "", payload, strlen(payload), &out_len);
        assert(out);
        const char *last_rect = strstr(out, "<rect name=\"B\"></rect>");
        const char *ins = strstr(out, "<_extra>1</_extra>");
        assert(last_rect && ins && ins > last_rect);
        free(out);
    }

    /* cleanup */
    wrs32(0x011c3f2cu, 0);
    nprefabs = -1;
    free(prefabs); prefabs = NULL; prefab_capacity = 0;
    fme_clear_ini("../NVSE/Plugins/test_save.ini");
    fme_clear_ini(stewie_path);
    stewie_overrides_loaded = 0;
    assert(!nini && !nloaded);
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", old_rt);
    vfs_test_root[0] = 0;
    rm_rf(tmp);
    fx = old_fx;
}

static int auxmap_has_key(Arr *a, const char *key) {
    for (uint32_t i = 0; i < a->n; i++)
        if (a->el[i].v.type == V_STR && a->el[i].v.s && !strcmp(a->el[i].v.s, key)) return 1;
    return 0;
}

static void test_vnv_phase2a(void) {
    const char *names[] = {
        "ReleaseButton", "IsHostilesNearby", "IsAiming", "IsBlockingOrAiming", "GetSleepWaitMenuState",
        "GetJohnnyPatch", "GetStringSetting", "IsBaseForm", "SetGlobalVariable", "SetValueAlt", "ClickMenuTile",
        "SetScriptDisabled", "GetStringUIDimensions", "ListAddArray", "RunScriptSnippet", "GFFM",
        "AuxStringMapArrayGetSize", "AuxStringMapGetSize",
        "AuxStringMapArrayGetValueType", "AuxStringMapGetType",
        "AuxStringMapArrayGetFloat", "AuxStringMapGetFlt",
        "AuxStringMapArrayGetRef", "AuxStringMapGetRef",
        "AuxStringMapArrayGetString", "AuxStringMapGetStr",
        "AuxStringMapArrayGetKeys", "AuxStringMapGetKeys",
        "AuxStringMapArrayGetAsArray", "AuxStringMapGetAsArr",
        "AuxStringMapArraySetFromArray", "AuxStringMapSetFromArr",
        "AuxStringMapArraySetFloat", "AuxStringMapSetFlt",
        "AuxStringMapArraySetRef", "AuxStringMapSetRef",
        "AuxStringMapArraySetString", "AuxStringMapSetStr",
        "AuxStringMapArrayEraseKey", "AuxStringMapEraseKey",
        "AuxStringMapArrayDestroy", "AuxStringMapDestroy",
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) assert(fme_plugin_has(names[i]));
    extern const char *fme_str_get(uint32_t id);
    FMECall c = {.this_obj = 0x30000};
    double r;
    memset(args_fixture, 0, sizeof args_fixture);

    wrs32(0x011da920u, 0);
    c_get_sleep_wait_menu_state(&c, &r);
    assert(r == 0);
    uint32_t menu = fixture_alloc(0x50);
    wrs32(0x011da920u, menu);
    wrs8(menu + 0x45, 0);
    c_get_sleep_wait_menu_state(&c, &r);
    assert(r == 1);
    wrs8(menu + 0x45, 1);
    c_get_sleep_wait_menu_state(&c, &r);
    assert(r == 2);
    wrs32(0x011da920u, 0);
    assert(!rds32(0x011da920u));

    args_fixture[0].u = 1;
    c_get_johnny_patch(&c, &r);
    assert(r == 1);
    args_fixture[0].u = 8;
    c_get_johnny_patch(&c, &r);
    assert(r == 1);
    args_fixture[0].u = 99;
    c_get_johnny_patch(&c, &r);
    assert(r == 0);

    uint32_t form = fixture_alloc(0x40);
    wrs8(form + 4, 40);
    args_fixture[0].type = FME_PARAM_OBJECT_REF;
    args_fixture[0].u = form;
    c_is_base_form(&c, &r);
    assert(r == 1);
    wrs8(form + 4, 58);
    c_is_base_form(&c, &r);
    assert(r == 0);
    wrs8(form + 4, 59);
    c_is_base_form(&c, &r);
    assert(r == 0);
    wrs8(form + 4, 60);
    c_is_base_form(&c, &r);
    assert(r == 0);

    memset(args_fixture, 0, sizeof args_fixture);
    wrs8(form + 4, 6);
    wrsf(form + 0x24, 0);
    args_fixture[0].u = form;
    args_fixture[1].f = 42.5f;
    c_set_global_variable(&c, &r);
    assert(rdsf(form + 0x24) == 42.5f);

    uint32_t ow = fixture_alloc(16), oh = fixture_alloc(16), ol = fixture_alloc(16);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, "abcd");
    args_fixture[1].u = 0;
    args_fixture[2].f = 50.0f;
    args_fixture[3].u = ow;
    args_fixture[4].u = oh;
    args_fixture[5].u = ol;
    c_get_string_ui_dimensions(&c, &r);
    assert(r == 1);
    assert(fabs(rdsd(ow + 8) - 20.0) < 1e-9);
    assert(fabs(rdsd(oh + 8) - 10.0) < 1e-9);
    assert(fabs(rdsd(ol + 8) - 4.0) < 1e-9);

    const char *map = "Phase2AMap";
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "fKey");
    args_fixture[2].f = 6.5f;
    args_fixture[3].type = FME_PARAM_ABSENT;
    c_auxsmap_setflt(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "FKEY");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getflt(&c, &r);
    assert(r == 6.5);
    c_auxsmap_type(&c, &r);
    assert(r == AUX_FLOAT);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_size(&c, &r);
    assert(r == 1);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "sKey");
    strcpy(args_fixture[2].s, "hello");
    args_fixture[3].type = FME_PARAM_ABSENT;
    c_auxsmap_setstr(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "sKey");
    strcpy(args_fixture[2].s, "bye");
    args_fixture[3].type = FME_PARAM_ABSENT;
    c_auxsmap_setstr(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "sKey");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getstr(&c, &r);
    assert(strcmp(fme_str_get((uint32_t)r), "bye") == 0);
    c_auxsmap_type(&c, &r);
    assert(r == AUX_STR);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "rKey");
    wrs32(form + 12, 0x00abcdefu);
    args_fixture[2].u = form;
    args_fixture[3].type = FME_PARAM_ABSENT;
    c_auxsmap_setref(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "rKey");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getref(&c, &r);
    uint32_t ref_id;
    memcpy(&ref_id, &r, 4);
    assert(ref_id == 0x00abcdefu);
    c_auxsmap_type(&c, &r);
    assert(r == AUX_REF);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_size(&c, &r);
    assert(r == 3);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "missing");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_type(&c, &r);
    assert(r == 0);
    c_auxsmap_getflt(&c, &r);
    assert(r == 0);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    strcpy(args_fixture[1].s, "FKEY");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_erase(&c, &r);
    assert(r == 1);
    c_auxsmap_erase(&c, &r);
    assert(r == 0);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_size(&c, &r);
    assert(r == 2);

    c_auxsmap_keys(&c, &r);
    uint32_t key_arr_id = (uint32_t)r;
    Arr *key_arr = fme_arr(key_arr_id);
    assert(key_arr && key_arr->kind == ARR_ARRAY && key_arr->n == 2);
    assert(auxmap_has_key(key_arr, "sKey") && auxmap_has_key(key_arr, "rKey"));
    fme_arr_destroy(key_arr_id);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_asarr(&c, &r);
    uint32_t as_arr_id = (uint32_t)r;
    Arr *as_arr = fme_arr(as_arr_id);
    assert(as_arr && as_arr->kind == ARR_STRINGMAP && as_arr->n == 2);
    Val k = {.type = V_STR, .s = "sKey"};
    Val *v = fme_arr_get(as_arr_id, &k);
    assert(v && v->type == V_STR && !strcmp(v->s, "bye"));
    k.s = "rKey";
    v = fme_arr_get(as_arr_id, &k);
    assert(v && v->type == V_FORM && v->form == 0x00abcdefu);
    fme_arr_destroy(as_arr_id);

    uint32_t src = fme_arr_new(ARR_STRINGMAP, 0xff);
    k = (Val){.type = V_STR, .s = "num"};
    Val sv = {.type = V_NUM, .n = 12.5};
    fme_arr_set(src, &k, &sv);
    k = (Val){.type = V_STR, .s = "ref"};
    sv = (Val){.type = V_FORM, .form = 0x12345678u};
    fme_arr_set(src, &k, &sv);
    k = (Val){.type = V_STR, .s = "str"};
    sv = (Val){.type = V_STR, .s = "world"};
    fme_arr_set(src, &k, &sv);
    const char *map2 = "Phase2AFromArr";
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    args_fixture[1].u = src;
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_fromarr(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_size(&c, &r);
    assert(r == 3);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    strcpy(args_fixture[1].s, "num");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getflt(&c, &r);
    assert(r == 12.5);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    strcpy(args_fixture[1].s, "ref");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getref(&c, &r);
    memcpy(&ref_id, &r, 4);
    assert(ref_id == 0x12345678u);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    strcpy(args_fixture[1].s, "str");
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_auxsmap_getstr(&c, &r);
    assert(strcmp(fme_str_get((uint32_t)r), "world") == 0);
    fme_arr_destroy(src);

    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_destroy(&c, &r);
    assert(r == 2);
    c_auxsmap_size(&c, &r);
    assert(r == 0);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, map2);
    args_fixture[1].type = FME_PARAM_ABSENT;
    c_auxsmap_destroy(&c, &r);
    assert(r == 3);
    assert(naux_smap == 0);
    wrs32(0x011da920u, 0);
    memset(args_fixture, 0, sizeof args_fixture);
}

static void test_vnv_phase2b(void) {
    const char *names[] = {
        "GetBaseActorValueAlt", "GetLevelUpMenuPoints", "GetEquippedItemRefs", "GetEquippedWeaponRef",
        "GetCalculatedEquippedWeight", "GetCalculatedItemValue", "GetArmorEffectiveDT", "GetArmorEffectiveDR",
        "GetAddictionEffect", "GetAddictionChance", "GetIngestibleFlag",
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) assert(fme_plugin_has(names[i]));

    FMECall c = {0};
    double r;
    memset(args_fixture, 0, sizeof args_fixture);

    wrs32(0x011d9fdcu, 0);
    c_get_level_up_menu_points(&c, &r);
    assert(r == 0);
    uint32_t menu = fixture_alloc(0x60);
    wrs32(0x011d9fdcu, menu);
    wrs32(menu + 0x54, 15);
    wrs32(menu + 0x5c, 4);
    wrs32(menu + 0x58, 1);
    args_fixture[0].u = 0;
    c_get_level_up_menu_points(&c, &r);
    assert(r == 11);
    args_fixture[0].u = 1;
    c_get_level_up_menu_points(&c, &r);
    assert(r == 1);

    uint32_t item = fixture_alloc(0x100), spell = fixture_alloc(0x20);
    wrs8(item + 4, 47);
    wrs32(item + 0xbc, 0x04);
    wrs32(item + 0xc0, spell);
    wrs32(spell + 0xc, 0x000abcde);
    wrsf(item + 0xc4, 0.25f);
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = item;
    args_fixture[1].u = 0x04;
    c_get_addiction_effect(&c, &r);
    uint32_t id;
    memcpy(&id, &r, 4);
    assert(id == 0x000abcde);
    c_get_addiction_chance(&c, &r);
    assert(fabs(r - 0.25) < 1e-6);
    c_get_ingestible_flag(&c, &r);
    assert(r == 1);
    args_fixture[1].u = 0x02;
    c_get_ingestible_flag(&c, &r);
    assert(r == 0);

    uint32_t armor = fixture_alloc(0x180);
    wrs8(armor + 4, 24);
    wrsf(armor + 0x17c, 12.0f);
    wrs16(armor + 0x178, 1500);
    c.this_obj = armor;
    c_get_armor_effective_dt(&c, &r);
    assert(fabs(r - 12.0) < 1e-6);
    c_get_armor_effective_dr(&c, &r);
    assert(fabs(r - 15.0) < 1e-6);

    wrs32(0x011d9fdcu, 0);
    c.this_obj = 0;
    memset(args_fixture, 0, sizeof args_fixture);
}

extern int fme_is_main_menu(void);

static void test_vnv_load_persistence_and_arrays(void) {
    FMECall c = {0};
    double r;
    memset(args_fixture, 0, sizeof args_fixture);

    uint32_t ctrl_script = fixture_alloc(16), stop_keep = fixture_alloc(16), stop_flush = fixture_alloc(16);
    uint32_t timer_owner = fixture_alloc(16), desc_form = fixture_alloc(0x80), desc = fixture_alloc(16);
    wrs8(ctrl_script + 4, 0x11);
    wrs32(ctrl_script + 12, 0x0a000001);
    wrs8(stop_keep + 4, 0x11);
    wrs32(stop_keep + 12, 0x0a000002);
    wrs8(stop_flush + 4, 0x11);
    wrs32(stop_flush + 12, 0x0a000003);
    wrs8(timer_owner + 4, 0x11);
    wrs32(timer_owner + 12, 0x0a000004);
    wrs8(desc_form + 4, 49);
    wrs8(desc_form + 0x7c, 1);
    wrs32(desc_form + 0x6c, desc);

    // JIP CONTROL_DOWN handler survives LoadGame/NewGame.
    args_fixture[0].u = ctrl_script;
    args_fixture[1].u = 1;
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_control_down(&c, &r);
    assert(r == 1 && nvhandlers[CONTROL_DOWN] == 1);

    // JohnnyGuitar STOP handler with flags=0 persists; flags=1 (eFlag_FlushOnLoad) flushes.
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = 1;
    args_fixture[1].u = stop_keep;
    args_fixture[2].u = 0;
    args_fixture[3].u = 0;
    c_stop_quest(&c, &r);
    assert(r == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = 1;
    args_fixture[1].u = stop_flush;
    args_fixture[2].u = 1;
    args_fixture[3].u = 0;
    c_stop_quest(&c, &r);
    assert(r == 1 && nvhandlers[STOP] == 2);

    // SetFormDescription is a session-level form edit.
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = desc_form;
    args_fixture[1].type = FME_PARAM_STRING;
    strcpy(args_fixture[1].s, "persistent text");
    for (int i = 2; i < 22; i++) args_fixture[i].type = FME_PARAM_ABSENT;
    c_set_description(&c, &r);
    assert(r == 1);
    assert(fme_description_text(desc) &&
           !strcmp((const char *)gp(fme_description_text(desc)), "persistent text"));

    // Timer handlers persist; active timers do not.
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = 1;
    args_fixture[1].u = timer_owner;
    args_fixture[2].type = FME_PARAM_STRING;
    strcpy(args_fixture[2].s, "TestLoadTimer");
    args_fixture[3].u = timer_owner;
    c_timer_handler(&c, &r);
    assert(r == 1 && ntimer_handlers == 1);
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].type = FME_PARAM_STRING;
    strcpy(args_fixture[0].s, "TestLoadTimer");
    args_fixture[1].type = FME_PARAM_FLOAT;
    args_fixture[1].f = 5;
    args_fixture[2].u = 7;
    args_fixture[3].u = timer_owner;
    c_timer_start(&c, &r);
    assert(r == 1 && ntimers == 1);

    // InsertNode entry survives, but its applied flag resets for freshly loaded models.
    memset(&nodes[0], 0, sizeof nodes[0]);
    nodes[0].id = 0x0a000005;
    snprintf(nodes[0].name, sizeof nodes[0].name, "LoadNode");
    nodes[0].applied = 0x1234;
    nnodes = 1;

    vqueue(CONTROL_DOWN, 0, 0, -1, 1, vnum(0), vnum(0), vnum(0));
    assert(npending == 1);
    controls_down = 1;
    nlater = 1;
    emittance_weather = 0x1234;

    vnv_reset();

    assert(nvhandlers[CONTROL_DOWN] == 1);
    assert(atomic_load(&listeners) & (1u << CONTROL_DOWN));
    assert(nvhandlers[STOP] == 1);
    assert(vh[STOP][0].script == FORM_ID(stop_keep));
    assert(atomic_load(&listeners) & (1u << STOP));
    assert(fme_description_text(desc) &&
           !strcmp((const char *)gp(fme_description_text(desc)), "persistent text"));
    assert(ntimer_handlers == 1);
    assert(npending == 0 && ntimers == 0 && controls_down == 0);
    assert(nnodes == 1 && nodes[0].applied == 0);
    assert(nlater == 0 && emittance_weather == 0);

    // Clean up the test registrations.
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = ctrl_script;
    args_fixture[1].u = 0;
    args_fixture[2].type = FME_PARAM_ABSENT;
    c_control_down(&c, &r);
    assert(nvhandlers[CONTROL_DOWN] == 0 && !(atomic_load(&listeners) & (1u << CONTROL_DOWN)));
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = 0;
    args_fixture[1].u = stop_keep;
    args_fixture[2].u = 0;
    args_fixture[3].u = 0;
    c_stop_quest(&c, &r);
    assert(nvhandlers[STOP] == 0 && !(atomic_load(&listeners) & (1u << STOP)));
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = 0;
    args_fixture[1].u = timer_owner;
    args_fixture[2].type = FME_PARAM_STRING;
    strcpy(args_fixture[2].s, "TestLoadTimer");
    args_fixture[3].u = timer_owner;
    c_timer_handler(&c, &r);
    assert(ntimer_handlers == 0);
    memset(args_fixture, 0, sizeof args_fixture);
    args_fixture[0].u = desc_form;
    args_fixture[1].type = FME_PARAM_STRING;
    args_fixture[1].s[0] = 0;
    for (int i = 2; i < 22; i++) args_fixture[i].type = FME_PARAM_ABSENT;
    c_set_description(&c, &r);
    assert(!fme_description_text(desc));
    nnodes = 0;

    // Transition-based reference counting for nested arrays.
    uint32_t parent = fme_arr_new(ARR_ARRAY, 0xff), child = fme_arr_new(ARR_ARRAY, 0xff);
    assert(parent && child && fme_arr(parent)->refs == 0 && fme_arr(child)->refs == 0);
    fme_arr_retain(child);
    assert(fme_arr(child)->refs == 1);
    Val cv = {.type = V_ARR, .arr = child};
    Val key = {.type = V_NUM, .n = 0};
    assert(fme_arr_set(parent, &key, &cv));
    assert(fme_arr(child)->refs == 2);
    Val nv = {.type = V_NUM, .n = 5};
    assert(fme_arr_set(parent, &key, &nv));
    assert(fme_arr(child)->refs == 1);
    fme_arr_push(parent, &cv);
    assert(fme_arr(child)->refs == 2);
    Val key1 = {.type = V_NUM, .n = 1};
    assert(fme_arr_erase(parent, &key1));
    assert(fme_arr(child)->refs == 1);
    fme_arr_release(child);
    assert(!fme_arr(child));
    fme_arr_destroy(parent);
    assert(!fme_arr(parent));

    // Self-assignment never frees a live array.
    uint32_t self = fme_arr_new(ARR_ARRAY, 0xff);
    fme_arr_retain(self);
    Val selfv = {.type = V_ARR, .arr = self};
    Val sk = {.type = V_NUM, .n = 0};
    assert(fme_arr_set(self, &sk, &selfv));
    assert(fme_arr(self)->refs == 2);
    assert(fme_arr_set(self, &sk, &selfv));
    assert(fme_arr(self) && fme_arr(self)->refs == 2);
    assert(fme_arr_erase(self, &sk));
    assert(fme_arr(self) && fme_arr(self)->refs == 1);
    fme_arr_release(self);
    assert(!fme_arr(self));

    // Destroyed slots are reused O(1) from free_hint.
    uint32_t a = fme_arr_new(ARR_ARRAY, 0xff), b = fme_arr_new(ARR_ARRAY, 0xff);
    assert(a && b && a != b);
    fme_arr_destroy(a);
    uint32_t reused = fme_arr_new(ARR_ARRAY, 0xff);
    assert(reused == a);
    fme_arr_destroy(b);
    fme_arr_destroy(reused);

    // Co-save loaded arrays are pinned at refs = -1 and never released by refcount.
    uint32_t fme_arr_count(void);
    Arr *fme_arr_put(uint32_t id, int kind, uint8_t mod);
    uint32_t pinned_id = fme_arr_count() + 1;
    Arr *pinned = fme_arr_put(pinned_id, ARR_ARRAY, 0xff);
    assert(pinned && pinned->refs == -1);
    fme_arr_retain(pinned_id);
    fme_arr_release(pinned_id);
    assert(fme_arr(pinned_id) == pinned);
    fme_arr_destroy(pinned_id);
    assert(!fme_arr(pinned_id));

    // MenuMode 4 is JIP's title-screen test: Loading, Start and HUDMain must all be visible.
    uint32_t visibility = 0x011f308fu;
    for (uint32_t state = 0; state < 8; state++) {
        wrs8(visibility + 0x3ecu, state & 1u);          // HUDMain
        wrs8(visibility + 0x3efu, (state >> 1) & 1u);   // Loading
        wrs8(visibility + 0x3f5u, (state >> 2) & 1u);   // Start
        assert(fme_is_main_menu() == (state == 7));
    }
    wrs8(visibility + 0x3ecu, 0);
    wrs8(visibility + 0x3efu, 0);
    wrs8(visibility + 0x3f5u, 0);
}

static void test_knvse_blend_lockpick_and_single_time(void) {
    extern void fme_knvse_blend_attach(uint32_t b, uint32_t interp, uint32_t seq);
    extern int fme_knvse_blend_detach(uint32_t b, uint32_t idx);
    extern void fme_knvse_blend_update(uint32_t b);
    extern void fme_knvse_blend_smooth(uint32_t b, float time);
    extern void fme_knvse_seq_destroy(uint32_t seq);

    // Test 1: Plain NiControllerSequence (0x01096584, e.g. LockInterface01.NIF)
    // must not be kept fading or smoothed by bBlendSmoothing.
    uint32_t b1 = fixture_alloc(0x40), items1 = fixture_alloc(0x40);
    uint32_t seq_fwd = fixture_alloc(0x80), seq_bwd = fixture_alloc(0x80);
    uint32_t arr_fwd = fixture_alloc(0x20), arr_bwd = fixture_alloc(0x20);
    uint32_t interp1 = fixture_alloc(0x20), interp2 = fixture_alloc(0x20);
    wrs32(b1, 0x0109750cu);
    wrs8(b1 + 0xd, 2);
    wrs8(b1 + 0xe, 1);
    wrs8(b1 + 0xf, 0);
    wrs32(b1 + 0x14, items1);
    wrs32(seq_fwd, 0x01096584u);
    wrs32(seq_fwd + 0x10, 1);
    wrs32(seq_fwd + 0x14, arr_fwd);
    wrs32(arr_fwd, interp1);
    wrs32(seq_bwd, 0x01096584u);
    wrs32(seq_bwd + 0x10, 1);
    wrs32(seq_bwd + 0x14, arr_bwd);
    wrs32(arr_bwd, interp2);

    uint32_t it0 = items1, it1 = items1 + 0x18u;
    wrs32(it0, interp1);
    wrsf(it0 + 4, 1.0f);
    wrsf(it0 + 8, 1.0f);
    wrs8(it0 + 0xc, 0);
    fme_knvse_blend_attach(b1, interp1, seq_fwd);
    fme_knvse_blend_update(b1);
    assert(fme_knvse_blend_detach(b1, 0) == 0);

    wrs8(b1 + 0xe, 2);
    wrs32(it1, interp2);
    wrsf(it1 + 4, 1.0f);
    wrsf(it1 + 8, 0.7f);
    wrs8(it1 + 0xc, 0);
    wrsf(it0 + 8, 0.3f);
    fme_knvse_blend_attach(b1, interp2, seq_bwd);
    fme_knvse_blend_smooth(b1, 0.0f);
    assert(fabsf(rdsf(it0 + 8) - 0.3f) < 1e-6f);
    assert(fabsf(rdsf(it1 + 8) - 0.7f) < 1e-6f);
    fme_knvse_seq_destroy(seq_fwd);
    fme_knvse_seq_destroy(seq_bwd);

    // Test 2: Actor BSAnimGroupSequence (0x0101de3c) syncs m_fSingleTime on detach
    // and decays a fading item even when time stays constant at 0.0f.
    uint32_t b2 = fixture_alloc(0x40), items2 = fixture_alloc(0x40);
    uint32_t aseq1 = fixture_alloc(0x80), aseq2 = fixture_alloc(0x80);
    uint32_t aarr1 = fixture_alloc(0x20), aarr2 = fixture_alloc(0x20);
    uint32_t ainterp1 = fixture_alloc(0x20), ainterp2 = fixture_alloc(0x20);
    wrs32(b2, 0x0109750cu);
    wrs8(b2 + 0xd, 2);
    wrs8(b2 + 0xe, 1);
    wrs8(b2 + 0xf, 0);
    wrs32(b2 + 0x14, items2);
    wrsf(b2 + 0x20, 1.333f);
    wrs32(aseq1, 0x0101de3cu);
    wrs32(aseq1 + 0x10, 1);
    wrs32(aseq1 + 0x14, aarr1);
    wrs32(aarr1, ainterp1);
    wrs32(aseq2, 0x0101de3cu);
    wrs32(aseq2 + 0x10, 1);
    wrs32(aseq2 + 0x14, aarr2);
    wrs32(aarr2, ainterp2);

    uint32_t ait0 = items2, ait1 = items2 + 0x18u;
    wrs32(ait0, ainterp1);
    wrsf(ait0 + 4, 1.0f);
    wrsf(ait0 + 8, 1.0f);
    wrs8(ait0 + 0xc, 0);
    wrsf(ait0 + 0x14, 0.2f);
    fme_knvse_blend_attach(b2, ainterp1, aseq1);
    fme_knvse_blend_update(b2);
    assert(fme_knvse_blend_detach(b2, 0) == 1);
    assert(rds8(ait0 + 0xc) == 0x80u);
    assert(fabsf(rdsf(ait0 + 0x14) - 1.333f) < 1e-6f);

    wrs8(b2 + 0xe, 2);
    wrs32(ait1, ainterp2);
    wrsf(ait1 + 4, 1.0f);
    wrs8(ait1 + 0xc, 0);
    fme_knvse_blend_attach(b2, ainterp2, aseq2);
    for (int i = 0; i < 60; i++) {
        wrsf(ait0 + 8, 0.0f);
        wrsf(ait1 + 8, 1.0f);
        fme_knvse_blend_smooth(b2, 0.0f);
    }
    assert(rdsf(ait0 + 8) < 0.01f);
    fme_knvse_seq_destroy(aseq1);
    fme_knvse_seq_destroy(aseq2);
}
// Only reset between guest lifetimes. The engine retains pointers to RawShader.
static void fme_shader_cache_clear(void) {
    n_loose_shaders = 0;
    n_loose_loaded = 0;
    n_loose_skipped = 0;
    free(loose_shaders);
    loose_shaders = NULL;
    cap_loose_shaders = 0;
}
static void phase3_put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)((v >> 8) & 0xff);
    p[2] = (uint8_t)((v >> 16) & 0xff);
    p[3] = (uint8_t)((v >> 24) & 0xff);
}
static size_t phase3_build_shader(uint8_t *buf, uint16_t hi, uint16_t lo, const char *cname,
                                 uint16_t regidx, int has_ctab) {
    memset(buf, 0, 512);
    phase3_put_le32(buf, ((uint32_t)hi << 16) | lo);
    if (!has_ctab) {
        phase3_put_le32(buf + 4, 0x0000ffffu);
        return 8;
    }
    phase3_put_le32(buf + 4, 0x0000ffffu);   /* patched below after sizes are known */
    memcpy(buf + 8, "CTAB", 4);
    size_t base = 12;
    phase3_put_le32(buf + base + 0, 28);
    phase3_put_le32(buf + base + 12, 1);
    phase3_put_le32(buf + base + 16, 28);
    size_t cinfo = base + 28;
    size_t name_off = 28 + 20;
    phase3_put_le32(buf + cinfo + 0, (uint32_t)name_off);
    buf[cinfo + 6] = (uint8_t)(regidx & 0xff);
    buf[cinfo + 7] = (uint8_t)((regidx >> 8) & 0xff);
    size_t name_pos = base + name_off;
    size_t nl = strlen(cname) + 1;
    memcpy(buf + name_pos, cname, nl);
    size_t name_dwords = (nl + 3) / 4;
    size_t comment_data = 4 + 28 + 20 + name_dwords * 4;
    phase3_put_le32(buf + 4, ((uint32_t)(comment_data / 4) << 16) | 0xFFFEu);
    size_t end_pos = 8 + comment_data;
    phase3_put_le32(buf + end_pos, 0x0000ffffu);
    return end_pos + 4;
}
static size_t phase3_write_shader(const char *dir, const char *name, uint16_t hi, uint16_t lo,
                                  const char *cname, uint16_t regidx, int has_ctab, uint8_t *out) {
    uint8_t buf[512];
    size_t len = phase3_build_shader(buf, hi, lo, cname, regidx, has_ctab);
    char path[1700];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    assert(fwrite(buf, 1, len, f) == len);
    fclose(f);
    if (out) memcpy(out, buf, len);
    return len;
}
static uint32_t phase3_guest_str(const char *s) {
    uint32_t a = fixture_alloc((uint32_t)strlen(s) + 1);
    strcpy((char *)gp(a), s);
    return a;
}

// Optional, read-only package audit. Each invocation starts with a fresh guest.
// Only the VFS sees the staged files. Direct reads from rt_game_dir must fail.
void test_vnv_render_profile(const char *root) {
    extern char vfs_test_root[1024];
    assert(strlen(root) < sizeof vfs_test_root);
    strcpy(vfs_test_root, root);
    strcpy(rt_game_dir, "/__vnv_render_test__");
    FMEInterface api = {.log = fixture_log, .extract_args = fixture_args};
    fx = &api;
    assert(fme_shader_loader_active());
    fme_load_native_fixes();
    assert(fme_opt_patch("bIgnoreDTDRFix") && fme_opt_patch("bQttSelect"));
    assert(fme_opt_patch("uWMChanceMax") == 60);
    assert(jg_patch[3] && jg_patch[4] && jg_patch[5] && jg_patch[6] && jg_patch[7]);
    assert(fme_alpha_blend && fme_tex_effect && fme_patch_particles);
    assert(fme_third_person_aim_blend == 100 && fme_hnvse_merge_regions);
    assert(itr_quick_close);
    assert(fme_cached_ini(NULL, "General:bConsoleScrollWheelSupport", "..\\NVSE\\Plugins\\improved_console", 0) == 1);
    if (fme_local_map_res) {
        assert(fme_local_map_res == 512 && fme_moonlight_phase);
        assert(!strcmp(fme_cached_string(NULL, "ControlNode:name", "../NVSE/Plugins/DiaMoveNVSE.ini", ""),
                       "Bip01 NonAccum"));
    }
    printf("map %d\n", fme_local_map_size());
    char dir[1200];
    snprintf(dir, sizeof dir, "%s/Data/Shaders/Loose", rt_game_dir);
    DIR *d = opendir(dir);
    assert(d);
    struct dirent *e;
    uint32_t name = fixture_alloc(256);
    while ((e = readdir(d))) {
        const char *ext = strrchr(e->d_name, '.');
        if (!ext || (strcasecmp(ext, ".pso") && strcasecmp(ext, ".vso"))) continue;
        assert(strlen(e->d_name) < 256);
        strcpy(gp(name), e->d_name);
        uint32_t raw = fme_shader_get(name);
        assert(fme_shader_get(name) == raw);
        if (!raw) continue;
        char path[1500];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "rb");
        assert(f);
        uint32_t len = rds32(raw + 0x100);
        assert(!strcmp(gp(raw), e->d_name));
        for (uint32_t i = 0; i < len; ++i) assert(fgetc(f) == rds8(raw + 0x104 + i));
        assert(fgetc(f) == EOF && !ferror(f));
        fclose(f);
        printf("loaded %s\n", e->d_name);
    }
    closedir(d);
    printf("skipped %d\n", n_loose_skipped);
}

static void test_vnv_phase3_configs_and_shaders(void) {
    const FMEInterface *old_fx = fx;
    FMEInterface api = {.log = fixture_log, .extract_args = fixture_args};
    fx = &api;
    extern double fme_plugin_version(const char *);
    char old_rt[1024];
    snprintf(old_rt, sizeof old_rt, "%s", rt_game_dir);
    uint32_t old_dh = rds32(0x011c3f2cu);
    const char *td = getenv("TMPDIR");
    if (!td || !td[0]) td = "/tmp";
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s/fmevnv3XXXXXX", td);
    assert(mkdtemp(tmp));
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", tmp);
    extern char vfs_test_root[1024];
    char old_vfs[1024];
    snprintf(old_vfs, sizeof old_vfs, "%s", vfs_test_root);
    snprintf(vfs_test_root, sizeof vfs_test_root, "%s", tmp);
    char dir[1700], path[1700];
    snprintf(dir, sizeof dir, "%s/Data/NVSE/Plugins", tmp);
    mkdir_p(dir);
    snprintf(dir, sizeof dir, "%s/Data/config", tmp);
    mkdir_p(dir);
    snprintf(dir, sizeof dir, "%s/Data/Config", tmp);
    mkdir_p(dir);
    snprintf(dir, sizeof dir, "%s/Data/Shaders/Loose", tmp);
    mkdir_p(dir);
    char loose_dir[1700];
    snprintf(loose_dir, sizeof loose_dir, "%s/Data/Shaders/Loose", tmp);

    /* (a) JIP LN jip_nvse.ini [GamePatches] and canonical optional-patch names. */
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/jip_ln_nvse.ini", tmp);
    write_text_file(path, "[Patches]\nbIgnoreDTDRFix=0\nuWMChanceMax=60\nuWMChanceMin=10\n");
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/jip_nvse.ini", tmp);
    write_text_file(path,
                    "\xef\xbb\xbf[GamePatches]\nuWMChanceMax=55\nuWMChanceMin=invalid\nbIgnoreDTDRFix=1\nbQttSelectShortKeys=1\nbSneakBoundingBoxFix=1\n"
                    "bEnableBigGunsSkill=1\nbProjImpactDmgFix=1\n");
    opt_patches_loaded = 0;
    const char *opt_on[] = {"bIgnoreDTDRFix", "bQttSelectShortKeys", "bQttSelect",
                            "bEnableBigGuns", "bEnableBigGunsSkill", "bSneakBoundingBoxFix",
                            "bProjImpactDmgFix"};
    FMECall c = {.this_obj = 0x30000};
    double r;
    for (size_t i = 0; i < sizeof opt_on / sizeof opt_on[0]; i++) {
        assert(fme_opt_patch(opt_on[i]) == 1);
        memset(args_fixture, 0, sizeof args_fixture);
        strcpy(args_fixture[0].s, opt_on[i]);
        c_getoptionalpatch(&c, &r);
        assert(r == 1);
    }
    assert(fme_opt_patch("uWMChanceMax") == 55);
    assert(fme_opt_patch("uWMChanceMin") == 10);
    assert(fme_opt_patch("bEnableFO3Repair") == 0);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, "bEnableFO3Repair");
    c_getoptionalpatch(&c, &r);
    assert(r == 0);

    /* (b) JohnnyGuitar.ini [MAIN] patches. */
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/JohnnyGuitar.ini", tmp);
    write_text_file(path,
                    "[MAIN]\nbFixFleeing=1\nbFixItemStackCount=1\nbFixNPCShootingAngle=0\n"
                    "bNoMuzzleFlashCooldown=1\nbReset3rdPersonCamera=0\nbJIPFixes=1\n"
                    "bMultipleAddItemMessages=1\niFPSLimitLoadScreen=40\n"
                    "bFixDeathVoicelines=1\nbRemovePlayerPainExpression=1\n");
    jg_patches_loaded = 0;
    fme_clear_ini("../NVSE/Plugins/JohnnyGuitar.ini");
    const int expected_jg[9] = {0, 1, 0, 1, 1, 0, 1, 0, 1};
    for (int id = 1; id <= 8; id++) {
        memset(args_fixture, 0, sizeof args_fixture);
        args_fixture[0].u = (uint32_t)id;
        c_get_johnny_patch(&c, &r);
        assert((int)r == expected_jg[id]);
    }
    assert(fme_jg_add_messages == 1 && fme_jg_load_interval == 25);
    assert(jg_death_voice == 1 && jg_no_pain == 1);

    write_text_file(path, "[MAIN]\nbJIPFixes=0\n");
    jg_patches_loaded = 0;
    jg_patches_init();
    assert(jg_patch[3] && jg_patch[4] && jg_patch[5] && !jg_patch[6] && !jg_patch[8]);
    assert(fme_jg_add_messages == 0 && fme_jg_load_interval == 0);
    assert(jg_death_voice == 0 && jg_no_pain == 0);
    assert(!unlink(path));
    jg_patches_loaded = 0;
    jg_patches_init();
    assert(jg_patch[1] && !jg_patch[3] && !jg_patch[4] && !jg_patch[5] && jg_patch[8]);

    /* Startup log cleanup must not run again on a mid-session MCM reload. */
    snprintf(path, sizeof path, "%s/Data/Config/itr-nvse.ini", tmp);
    write_text_file(path, "[Tweaks]\nbConsoleLogCleaner=1\nbMessageBoxQuickClose=1\n");
    snprintf(path, sizeof path, "%s/fnv_console.log", tmp);
    write_text_file(path, "old");
    itr_startup();
    assert(itr_quick_close && access(path, F_OK) != 0);
    write_text_file(path, "current");
    assert(fme_reload_itr() && access(path, F_OK) == 0);
    snprintf(path, sizeof path, "%s/Data/Config/itr-nvse.ini", tmp);
    write_text_file(path, "[Tweaks]\nbConsoleLogCleaner=0\n");

    /* (c) Recovered native plugin configurations. */
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/HighResLocalMaps.ini", tmp);
    write_text_file(path, "[Main]\niResScale=1\n");
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/FART.ini", tmp);
    write_text_file(path, "[Main]\nbAlphaBlendFix=1\nbTexEffectFix=0\nbForcePatchParticles=1\n");
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/LOD Fixes.ini", tmp);
    write_text_file(path, "[Main]\nbUseSpecular=0\n");
    snprintf(path, sizeof path, "%s/Data/config/ThirdPersonAimFix.ini", tmp);
    write_text_file(path, "[Main]\niBlend=85\n");
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/hNVSE.ini", tmp);
    write_text_file(path, "[Main]\nbMergeRegionLists=1\n");
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/MoonlightNVSE.ini", tmp);
    write_text_file(path, "[Main]\nbMoonPhaseBrightness=1\n");
    const char *clear_names[] = {
        "../NVSE/Plugins/JohnnyGuitar.ini", "../NVSE/Plugins/HighResLocalMaps.ini",
        "../NVSE/Plugins/FART.ini", "../NVSE/Plugins/LOD Fixes.ini", "ThirdPersonAimFix.ini",
        "../NVSE/Plugins/hNVSE.ini", "../NVSE/Plugins/MoonlightNVSE.ini",
        "../NVSE/Plugins/ShowOffNVSE.ini", "../NVSE/Plugins/CloudUpgrade.ini",
        "../NVSE/Plugins/BetterCaravan.ini", "MacBethVNV.ini", "itr-nvse.ini",
    };
    for (size_t i = 0; i < sizeof clear_names / sizeof clear_names[0]; i++) fme_clear_ini(clear_names[i]);
    wrs32(0x011c3f2cu, 0);
    early_render_loaded = 0;
    fme_load_native_fixes();
    assert(fme_local_map_res == 512);
    assert(fme_alpha_blend == 1 && fme_tex_effect == 0 && fme_patch_particles == 1);
    assert(fme_third_person_aim_blend == 85);
    assert(fme_hnvse_merge_regions == 1 && fme_moonlight_phase == 1);
    assert(fme_lod_use_specular == 0);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, "HighResLocalMaps.dll");
    c_isdllloaded(&c, &r);
    assert(r == 1);

    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/HighResLocalMaps.ini", tmp);
    write_text_file(path, "[Main]\niResScale=2\n");
    fme_clear_ini("../NVSE/Plugins/HighResLocalMaps.ini");
    early_render_loaded = 0;
    fme_load_native_fixes();
    assert(fme_local_map_res == 1024);
    snprintf(path, sizeof path, "%s/Data/Config/MacBethVNV.ini", tmp);
    write_text_file(path, "[Fixes]\nHighResLocalMaps=0\n");
    fme_clear_ini("MacBethVNV.ini");
    early_render_loaded = 0;
    fme_load_native_fixes();
    assert(fme_local_map_res == 0);

    /* (d) Loose shader loader and compatibility checks. */
    fme_shader_loader = 1;
    fme_lod_flicker_fix = 0;
    fme_allow_unsafe_shaders = 0;
    fme_shader_cache_clear();
    uint8_t expected[512];
    size_t glen = phase3_write_shader(loose_dir, "GDECAL.pso", 0xffff, 0x0300, "DecalMap", 0, 1, expected);
    uint32_t gname = phase3_guest_str("GDECAL.pso");
    uint32_t g = fme_shader_get(gname);
    assert(g);
    assert(!strcmp((const char *)gp(g), "GDECAL.pso"));
    assert(rds32(g + 0x100u) == glen);
    assert(!memcmp(gp(g + 0x104u), expected, glen));
    assert(fme_shader_get(gname) == g);
    assert(fme_shader_get(phase3_guest_str("gdecal.PSO")) == g && n_loose_loaded == 1);

    phase3_write_shader(loose_dir, "ISDOF.pso", 0xffff, 0x0300, "DepthParams", 0, 1, NULL);
    uint32_t isdof = phase3_guest_str("ISDOF.pso");
    fme_shader_cache_clear();
    fme_allow_unsafe_shaders = 0;
    assert(fme_shader_get(isdof) == 0);
    fme_allow_unsafe_shaders = 1;
    fme_shader_cache_clear();
    assert(fme_shader_get(isdof) != 0);
    fme_allow_unsafe_shaders = 0;

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "SLS2003.pso", 0xffff, 0x0300, "LandLODSpec", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("SLS2003.pso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "NOLIGHT000.vso", 0xfffe, 0x0300, "Size", 41, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("NOLIGHT000.vso")) == 0);

    /* Tightened compatibility classification for DLL-dependent shaders. */
    fme_allow_unsafe_shaders = 0;
    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "SKY.pso", 0xffff, 0x0102, NULL, 0, 0, NULL);
    uint32_t sky = phase3_guest_str("SKY.pso");
    fme_lod_flicker_fix = 0;
    assert(fme_shader_get(sky) == 0);
    fme_shader_cache_clear();
    fme_lod_flicker_fix = 1;
    assert(fme_shader_get(sky) != 0);
    phase3_write_shader(loose_dir, "LOD21.pso", 0xffff, 0x0201, NULL, 0, 0, NULL);
    assert(fme_shader_get(phase3_guest_str("LOD21.pso")) != 0);
    phase3_write_shader(loose_dir, "BAD21.vso", 0xfffe, 0x0201, NULL, 0, 0, NULL);
    assert(!fme_shader_get(phase3_guest_str("BAD21.vso")));

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "SLS2092.pso", 0xffff, 0x0300, "LandSpec", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("SLS2092.pso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "SLS2002.vso", 0xfffe, 0x0300, "EyePosition", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("SLS2002.vso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "NOLIGHTTEXSOFT.pso", 0xffff, 0x0300, "DepthConstants", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("NOLIGHTTEXSOFT.pso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "NOLIGHTTEX.pso", 0xffff, 0x0300, NULL, 0, 0, NULL);
    assert(fme_shader_get(phase3_guest_str("NOLIGHTTEX.pso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "NOLIGHT016.vso", 0xfffe, 0x0300, "WorldViewProjMatrix", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("NOLIGHT016.vso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "ISHDRBLENDINSHADER.pso", 0xffff, 0x0300, "HDRParam", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("ISHDRBLENDINSHADER.pso")) != 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "DISTLOD2002.vso", 0xfffe, 0x0200, NULL, 0, 0, NULL);
    uint32_t dist = phase3_guest_str("DISTLOD2002.vso");
    fme_lod_flicker_fix = 0;
    assert(fme_shader_get(dist) == 0);
    fme_shader_cache_clear();
    fme_lod_flicker_fix = 1;
    assert(fme_shader_get(dist) != 0);

    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("../evil.pso")) == 0);
    assert(fme_shader_get(phase3_guest_str("dir\\evil.pso")) == 0);
    assert(fme_shader_get(phase3_guest_str("COLON:evil.pso")) == 0);
    snprintf(path, sizeof path, "%s/BADMAGIC.pso", loose_dir);
    write_text_file(path, "BADMAGIC");
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("BADMAGIC.pso")) == 0);

    /* Structural bytecode validation, including in unsafe mode. */
    fme_lod_flicker_fix = 1;
    fme_allow_unsafe_shaders = 0;
    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "WRONGSTAGE.vso", 0xffff, 0x0300, "StageConst", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("WRONGSTAGE.vso")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "UNKNOWN.fxo", 0xffff, 0x0300, "UnknownExt", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("UNKNOWN.fxo")) == 0);

    fme_shader_cache_clear();
    phase3_write_shader(loose_dir, "MixEd.PsO", 0xffff, 0x0300, "MixedCase", 0, 1, NULL);
    assert(fme_shader_get(phase3_guest_str("MixEd.PsO")) != 0);

    uint8_t bad[512];
    size_t badlen = phase3_build_shader(bad, 0xffff, 0x0300, "NoEnd", 0, 1);
    phase3_put_le32(bad + badlen - 4, 0);
    snprintf(path, sizeof path, "%s/NOEND.pso", loose_dir);
    FILE *bf = fopen(path, "wb");
    assert(bf);
    assert(fwrite(bad, 1, badlen, bf) == badlen);
    fclose(bf);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("NOEND.pso")) == 0);

    badlen = phase3_build_shader(bad, 0xffff, 0x0300, "BadCtab", 0, 1);
    phase3_put_le32(bad + 12 + 16, 0x0000ffffu); /* ConstantInfo offset out of range */
    snprintf(path, sizeof path, "%s/BADCTAB.pso", loose_dir);
    bf = fopen(path, "wb");
    assert(bf);
    assert(fwrite(bad, 1, badlen, bf) == badlen);
    fclose(bf);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("BADCTAB.pso")) == 0);

    badlen = phase3_build_shader(bad, 0xffff, 0x0300, "NoTerm", 0, 1);
    for (size_t i = 0; i < 8; i++) bad[60 + i] = 'X'; /* clobber NUL and padding */
    snprintf(path, sizeof path, "%s/NOTERM.pso", loose_dir);
    bf = fopen(path, "wb");
    assert(bf);
    assert(fwrite(bad, 1, badlen, bf) == badlen);
    fclose(bf);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("NOTERM.pso")) == 0);

    memset(bad, 0, sizeof bad);
    phase3_put_le32(bad, 0xffff0300u);
    phase3_put_le32(bad + 4, (10u << 16) | 0xfffeu);
    phase3_put_le32(bad + 8, 0x0000ffffu);
    snprintf(path, sizeof path, "%s/TRUNCCTAB.pso", loose_dir);
    bf = fopen(path, "wb");
    assert(bf);
    assert(fwrite(bad, 1, 12, bf) == 12);
    fclose(bf);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("TRUNCCTAB.pso")) == 0);

    fme_allow_unsafe_shaders = 1;
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("BADMAGIC.pso")) == 0);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("BADCTAB.pso")) == 0);
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("NOEND.pso")) == 0);
    fme_allow_unsafe_shaders = 0;

    /* (e) Native LODFlickerFix Reverse-Z helpers. */
    assert(fme_lff_zfunc(2) == 5);
    assert(fme_lff_zfunc(4) == 7);
    assert(fme_lff_zfunc(5) == 2);
    assert(fme_lff_zfunc(7) == 4);
    assert(fme_lff_zfunc(3) == 3);
    assert(fme_lff_zfunc(8) == 8);
    uint32_t renderer = fixture_alloc(0xa00), frustum = fixture_alloc(0x100);
    const float nearf = 10.0f, farf = 1000.0f, fn = farf - nearf;
    wrsf(frustum + 0x14u, farf);
    fme_lod_flicker_fix = 1;
    wrsf(renderer + 0x9e8u, 1.0f / fn);
    wrsf(renderer + 0x9f8u, -nearf / fn);
    fme_lff_proj_ortho(renderer, frustum);
    assert(fabsf(rdsf(renderer + 0x9e8u) - (-1.0f / fn)) < 1e-5f);
    assert(fabsf(rdsf(renderer + 0x9f8u) - (farf / fn)) < 1e-5f);
    wrsf(renderer + 0x9e8u, 0.0f);
    wrsf(renderer + 0x9f8u, -(nearf * farf) / fn);
    fme_lff_proj_persp(renderer, frustum);
    assert(fabsf(rdsf(renderer + 0x9e8u) - (-nearf / fn)) < 1e-5f);
    assert(fabsf(rdsf(renderer + 0x9f8u) - (nearf * farf / fn)) < 1e-5f);

    /* (f) Plugin version and IsDLLLoaded gates. */
    fme_shader_loader = 1;
    assert(fme_plugin_version("Fallout Shader Loader") == 140);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, "Fallout Shader Loader.dll");
    c_isdllloaded(&c, &r);
    assert(r == 1);
    fme_shader_loader = 0;
    assert(fme_plugin_version("Fallout Shader Loader") == -1);
    memset(args_fixture, 0, sizeof args_fixture);
    strcpy(args_fixture[0].s, "Fallout Shader Loader.dll");
    c_isdllloaded(&c, &r);
    assert(r == 0);
    fme_local_map_res = 512;
    assert(fme_plugin_version("HighResLocalMaps") == 12);
    fme_local_map_res = 0;
    assert(fme_plugin_version("HighResLocalMaps") == -1);

    /* (g) Lazy early render config init before fme_load_native_fixes(). */
    snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/HighResLocalMaps.ini", tmp);
    write_text_file(path, "[Main]\niResScale=1\n");
    snprintf(path, sizeof path, "%s/Data/Config/MacBethVNV.ini", tmp);
    write_text_file(path, "[Fixes]\n");
    early_render_loaded = 0;
    fme_shader_loader = 0;
    fme_local_map_res = 0;
    fme_lod_flicker_fix = 0;
    fme_shader_cache_clear();
    assert(fme_plugin_version("HighResLocalMaps") == 12);
    assert(fme_local_map_size() == 512);
    assert(fme_shader_loader == 1);
    assert(fme_shader_get(phase3_guest_str("GDECAL.pso")) != 0);

    early_render_loaded = 0;
    fme_shader_loader = 0;
    fme_shader_cache_clear();
    assert(fme_shader_get(phase3_guest_str("GDECAL.pso")) != 0);

    write_text_file(path, "[Fixes]\nLODFlickerFix=1\n");
    early_render_loaded = 0;
    // The presentation thread may query depth before guest initialization.
    assert(!fme_render_depth_reversed() && !early_render_loaded);
    assert(fme_lff_active() && fme_render_depth_reversed());
    write_text_file(path, "[Fixes]\nShaderLoader=0\nLODFlickerFix=1\nHighResLocalMaps=0\n");
    early_render_loaded = 0;
    assert(fme_plugin_version("Fallout Shader Loader") == -1);
    assert(!fme_lff_active() && !fme_render_depth_reversed() && !fme_local_map_size());
    assert(!fme_shader_get(gname));

    /* Cleanup scratch state and caches. */
    for (size_t i = 0; i < sizeof clear_names / sizeof clear_names[0]; i++) fme_clear_ini(clear_names[i]);
    fme_clear_ini("../NVSE/Plugins/nvse_stewie_tweaks.ini");
    fme_shader_cache_clear();
    opt_patches_loaded = 0;
    n_opt_patches = 0;
    jg_patches_loaded = 0;
    memset(jg_patch, 0, sizeof jg_patch);
    uio_debug_mode = 0;
    fme_shader_loader = 0;
    fme_lod_flicker_fix = 0;
    fme_allow_unsafe_shaders = 0;
    fme_local_map_res = 0;
    early_render_loaded = 0;
    fme_third_person_aim_blend = -1;
    fme_lod_use_specular = 0;
    fme_hnvse_merge_regions = 0;
    fme_moonlight_phase = 0;
    fme_alpha_blend = 0;
    fme_tex_effect = 0;
    fme_patch_particles = 0;
    fme_zlib_update = 0;
    stewie_overrides_loaded = 0;
    wrs32(0x011c3f2cu, old_dh);
    snprintf(vfs_test_root, sizeof vfs_test_root, "%s", old_vfs);
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", old_rt);
    rm_rf(tmp);
    fx = old_fx;
}

static uint32_t p4_merge_ex, p4_merge_extra, p4_merge_new;
static uint32_t p4_merge_added[8];
static unsigned p4_merge_added_n, p4_merge_get_calls, p4_merge_add_calls;
static uint32_t p4_merge_this(uint32_t fn, uint32_t obj, int count, const uint32_t *args) {
    if (fn == 0x410220) {
        assert(obj == p4_merge_extra && count == 1 && args && args[0] == 4);
        p4_merge_get_calls++;
        return p4_merge_ex;
    }
    assert(fn == 0x4f6600);
    assert(obj == p4_merge_new && count == 1 && args);
    p4_merge_add_calls++;
    assert(p4_merge_added_n < 8);
    p4_merge_added[p4_merge_added_n++] = args[0];
    return 0;
}
static int p4_vats_mode;
static unsigned p4_vats_calls;
static uint32_t p4_aim_this(uint32_t fn, uint32_t obj, int count, const uint32_t *args) {
    assert(fn == 0x44ddc0 && obj == 0x11f2250 && count == 0 && args == NULL);
    p4_vats_calls++;
    return (uint32_t)p4_vats_mode;
}
static uint32_t p4_team_fn, p4_team_attacker, p4_team_ret;
static unsigned p4_team_calls;
static uint32_t p4_diff_this(uint32_t fn, uint32_t obj, int count, const uint32_t *args) {
    assert(fn == p4_team_fn && obj == p4_team_attacker && count == 0 && args == NULL);
    p4_team_calls++;
    return p4_team_ret;
}

static uint32_t combat_ref, combat_ammo, combat_process, combat_destroyed[3];
static unsigned combat_refreshes, combat_rolls, combat_deletes, combat_dying_arg;
static uint32_t combat_call(uint32_t fn, int n, const uint32_t *args) {
    if (fn == 0x771700) {
        assert(n == 1 && args[0] == 1);
        combat_refreshes++;
        return 0;
    }
    if (fn == 0x476c00) {
        assert(!n && !args);
        return 0x123400;
    }
    return fixture_formheap_free(fn, n, args);
}
static uint32_t combat_this(uint32_t fn, uint32_t self, int n, const uint32_t *args) {
    if (fn == 0x123410) {
        assert(self == combat_process && !n && !args);
        return combat_ammo;
    }
    assert(n == 1 && args);
    if (fn == 0xaa5230) {
        static const uint32_t rolls[] = {30, 31, 0};
        assert(self == 0x123400 && args[0] == 100 && combat_rolls < 3);
        return rolls[combat_rolls++];
    }
    if (fn == 0x123420) {
        assert(self == combat_ref);
        combat_dying_arg = args[0];
        return 1;
    }
    assert(fn == 0x9c8870 && args[0] == 1 && combat_deletes < 3);
    combat_destroyed[combat_deletes++] = self;
    return 0;
}

static void test_vnv_combat(void) {
    const FMEInterface *saved = fx;
    FMEInterface api = {.call = combat_call, .call_this = combat_this};
    fx = &api;
    uint32_t weapon = fixture_alloc(0x104), vt = fixture_alloc(0x230);
    combat_ref = fixture_alloc(0x70);
    combat_ammo = fixture_alloc(12);
    combat_process = fixture_alloc(4);
    wrs32(combat_ref, vt);
    wrs8(combat_ref + 4, 59);
    wrs32(vt + 0x22c, 0x123420);
    wrs32(vt + 0x14c, 0x123410);
    wrs32(combat_process, vt);
    wrs8(weapon + 0x102, 3);
    combat_rolls = 0;
    assert(fme_casing_count(weapon, combat_ref, 30) == 1 && combat_rolls == 1); // no process
    wrs32(combat_ref + 0x68, combat_process);
    wrs32(combat_ammo + 4, UINT32_MAX);
    assert(!fme_casing_count(weapon, combat_ref, 100));
    wrs32(combat_ammo + 4, 0);
    assert(!fme_casing_count(weapon, combat_ref, 100));
    assert(combat_rolls == 1);
    combat_rolls = 0;
    wrs32(combat_ammo + 4, 2);
    assert(fme_casing_count(weapon, combat_ref, 30) == 1 && combat_rolls == 2);
    combat_rolls = 0;
    wrs32(combat_ammo + 4, 10);
    assert(fme_casing_count(weapon, combat_ref, 30) == 2 && combat_rolls == 3);

    uint32_t old_pc = player(), pc = fixture_alloc(0xe1c);
    wrs32(FNV_PLAYER_PTR, pc);
    combat_refreshes = 0;
    fme_killcam_mask = 0;
    fme_killcam_refresh();
    assert(!combat_refreshes);
    fme_killcam_mask = 0x48;
    assert(fme_killcam_visibility(0xff) == 0xff);
    wrsf(pc + 0xe18, 2.0f);
    fme_killcam_refresh();
    assert(fme_killcam_visibility(0xff) == 0xb7);
    fme_killcam_mask = 0x08;
    assert(fme_killcam_visibility(0xff) == 0xf7);
    fme_killcam_mask = 0x40;
    assert(fme_killcam_visibility(0x41) == 1);
    wrsf(pc + 0xe18, 0);
    fme_killcam_refresh();
    assert(combat_refreshes == 2 && fme_killcam_visibility(0x41) == 0x41);

    uint32_t list = fixture_alloc(16);
    wrs32(pc + 0xd48, list);
    wrs32(list, list + 8);
    wrs32(list + 8, combat_ref);
    int old_left = fake_down[42], old_right = fake_down[54];
    fme_vats_shift_filter = fme_vats_hide_friendly = 0;
    fme_fake_key(54, 0);
    fme_fake_key(42, 1);
    assert(!fme_vats_skip_friendly(combat_ref));
    fme_vats_shift_filter = 1;
    assert(fme_vats_skip_friendly(combat_ref));
    wrs8(list + 12, 1);
    assert(!fme_vats_skip_friendly(combat_ref));
    wrs8(list + 12, 0);
    fme_fake_key(42, 0);
    assert(!fme_vats_skip_friendly(combat_ref));
    fme_vats_hide_friendly = 1;
    assert(fme_vats_skip_friendly(combat_ref));
    fme_fake_key(54, 1);
    assert(!fme_vats_skip_friendly(combat_ref));
    fme_fake_key(42, old_left);
    fme_fake_key(54, old_right);
    wrs32(FNV_PLAYER_PTR, old_pc);

    uint32_t head = 0x11f2250, target = 0x11f21cc;
    uint32_t old_head = rds32(head), old_next = rds32(head + 4);
    uint32_t old_mode = rds32(head + 8), old_target = rds32(target);
    uint32_t nodes[5] = {head}, actions[5];
    for (int i = 0; i < 5; i++) {
        actions[i] = fixture_alloc(0x28);
        if (i) {
            nodes[i] = fixture_alloc(8);
            wrs32(nodes[i - 1] + 4, nodes[i]);
        }
        wrs32(nodes[i], actions[i]);
        wrs32(actions[i] + 0xc, i == 3 ? weapon : combat_ref);
        wrs32(actions[i] + 0x10, i == 2 ? 5 : UINT32_MAX);
    }
    combat_dying_arg = 2;
    fme_vats_stop_follow = fme_vats_stop_burst = 0;
    assert(!fme_vats_target_dead(actions[0], 1) && !fme_vats_target_dead(actions[0], 0));
    assert(combat_dying_arg == 2);
    fme_vats_stop_follow = 1;
    assert(!fme_vats_target_dead(0, 1) && !fme_vats_target_dead(actions[3], 1));
    assert(fme_vats_target_dead(actions[0], 1) && combat_dying_arg == 1);
    assert(!fme_vats_target_dead(actions[0], 0));
    fme_vats_stop_burst = 1;
    assert(fme_vats_target_dead(actions[0], 0) && combat_dying_arg == 0);

    combat_deletes = formheap_free_calls = 0;
    wrs32(head + 8, 4);
    wrs32(target, combat_ref);
    fme_vats_dequeue_disarm = 0;
    fme_vats_disarm(combat_ref);
    fme_vats_dequeue_disarm = 1;
    fme_vats_disarm(weapon);
    wrs32(head + 8, 0);
    fme_vats_disarm(combat_ref);
    assert(!combat_deletes && !formheap_free_calls);
    wrs32(head + 8, 4);
    fme_vats_disarm(combat_ref);
    assert(combat_deletes == 3 && combat_destroyed[0] == actions[0] &&
           combat_destroyed[1] == actions[1] && combat_destroyed[2] == actions[4]);
    assert(formheap_free_calls == 2 && formheap_free_targets[0] == nodes[1] &&
           formheap_free_targets[1] == nodes[2]);
    assert(rds32(head) == actions[2] && rds32(head + 4) == nodes[3]);
    assert(rds32(nodes[3]) == actions[3] && !rds32(nodes[4]));
    formheap_free_calls = 0;
    wrs32(head, old_head);
    wrs32(head + 4, old_next);
    wrs32(head + 8, old_mode);
    wrs32(target, old_target);
    fx = saved;
}

static uint32_t itr_menu, itr_entry, itr_process;
static unsigned itr_parts, itr_lookups, itr_invalidations;
static uint32_t itr_combat_this(uint32_t fn, uint32_t self, int n, const uint32_t *args) {
    assert(n == 1 && args);
    if (fn == 0x900780) {
        assert(self == itr_process && itr_invalidations < 2);
        assert(args[0] == (itr_invalidations ? 18 : 76));
        itr_invalidations++;
        return 0;
    }
    assert(self == itr_menu);
    if (fn == 0x7f3c90) {
        assert(args[0] == rds32(0x11f21cc));
        itr_lookups++;
        return itr_entry;
    }
    assert(fn == 0x7f1290 && itr_parts < 2);
    uint32_t node = rds32(itr_entry) + 8;
    if (itr_parts) node = rds32(node + 4);
    assert(args[0] == node && rdsf(rds32(node) + 0x24) == 1.0f);
    assert(rds8(rds32(node) + 0x2d) == 1);
    // Model the floating result and check the previous result was consumed.
    assert(rt_cpu()->top == 0);
    rt_cpu()->top = 7;
    itr_parts++;
    return 0;
}

static void test_vnv_combat_fixes(void) {
    const FMEInterface *saved = fx;
    FMEInterface api = {.call_this = itr_combat_this};
    fx = &api;
    uint32_t actor = fixture_alloc(0x70);
    itr_process = fixture_alloc(0x30);
    itr_invalidations = 0;
    wrs32(actor + 0x68, itr_process);
    fme_itr_armor_dtdr_fix = 1;
    fme_itr_reset_armor(0);
    fme_itr_reset_armor(actor); // no form ID
    wrs32(actor + 0xc, 0x1234);
    wrs32(actor + 0x68, 0);
    fme_itr_reset_armor(actor);
    wrs32(actor + 0x68, itr_process);
    wrs32(itr_process + 0x28, 1);
    fme_itr_reset_armor(actor);
    wrs32(itr_process + 0x28, 0);
    fme_itr_armor_dtdr_fix = 0;
    fme_itr_reset_armor(actor);
    assert(!itr_invalidations);
    fme_itr_armor_dtdr_fix = 1;
    fme_itr_reset_armor(actor);
    assert(itr_invalidations == 2);

    fme_itr_combat_item_timer_fix = 0;
    assert(!fme_itr_keep_stimpak_delay(0x9dab66, 0));
    fme_itr_combat_item_timer_fix = 1;
    assert(fme_itr_keep_stimpak_delay(0x9dab66, 0));
    assert(!fme_itr_keep_stimpak_delay(0x9dab66, 1));
    assert(!fme_itr_keep_stimpak_delay(0x9dab65, 0));

    uint32_t missile = fixture_alloc(0xd0), base = fixture_alloc(0x68);
    wrs32(missile + 0x20, base);
    fme_jip_proj_impact_dmg = 0;
    assert(!fme_jip_skip_missile_flag(missile, 1));
    fme_jip_proj_impact_dmg = 1;
    wrs16(base + 0x60, 2); // explosive, no pinning flag
    assert(fme_jip_skip_missile_flag(missile, 1));
    wrs16(base + 0x60, 0x102);
    assert(!fme_jip_skip_missile_flag(missile, 1));
    assert(fme_jip_skip_missile_flag(missile, 0x100)); // only the low byte is the bool
    wrs32(missile + 0x20, 0);
    assert(fme_jip_skip_missile_flag(missile, 1));

    uint32_t old_target = rds32(0x11f21cc);
    uint32_t target = fixture_alloc(16), next = fixture_alloc(8);
    uint32_t part1 = fixture_alloc(0x30), part2 = fixture_alloc(0x30);
    itr_menu = fixture_alloc(4);
    itr_entry = fixture_alloc(4);
    itr_parts = itr_lookups = 0;
    wrs32(itr_entry, target);
    wrs32(target + 8, part1);
    wrs32(target + 12, next);
    wrs32(next, part2);
    wrsf(part1 + 0x24, .25f);
    wrs32(0x11f21cc, actor);
    fme_itr_vats_projectile_fix = 0;
    fme_itr_vats_projectile(itr_menu);
    fme_itr_vats_projectile_fix = 1;
    wrs32(0x11f21cc, 0);
    fme_itr_vats_projectile(itr_menu);
    assert(!itr_lookups);
    wrs32(0x11f21cc, actor);
    fme_itr_vats_projectile(itr_menu);
    assert(itr_lookups == 1 && !itr_parts && rdsf(part1 + 0x24) == .25f);
    wrs32(target + 4, 2);
    void fme_macbeth_thread_bind(CPU *, uint32_t, uint32_t);
    CPU cpu = {0};
    fme_macbeth_thread_bind(&cpu, 0, 1);
    fme_itr_vats_projectile(itr_menu);
    assert(itr_lookups == 2 && itr_parts == 2 && cpu.top == 0);
    fme_macbeth_thread_bind(NULL, 0, 0);
    wrs32(0x11f21cc, old_target);
    fx = saved;
}

static void itr_test_write_sized(const char *path, long size) {
    FILE *f = fopen(path, "wb");
    assert(f);
    if (size > 0) {
        assert(fseek(f, size - 1, SEEK_SET) == 0);
        assert(fputc('x', f) != EOF);
    }
    fclose(f);
}

static uint32_t itr_owner_door, itr_owner_cell, itr_owner_extra, itr_owner_explicit;
static unsigned itr_owner_owner_calls, itr_owner_extra_calls;
static uint32_t itr_owner_this(uint32_t fn, uint32_t self, int n, const uint32_t *args) {
    if (fn == 0x567790) {
        assert(self == itr_owner_door && n == 0 && !args);
        itr_owner_owner_calls++;
        return itr_owner_explicit;
    }
    assert(fn == 0x410220 && self == itr_owner_cell + 0x28 && n == 1 && args && args[0] == 0x21);
    itr_owner_extra_calls++;
    return itr_owner_extra;
}

static uint32_t itr_lock_ref, itr_lock_player, itr_lock_ret;
static unsigned itr_lock_calls;
static uint32_t itr_lock_this(uint32_t fn, uint32_t self, int n, const uint32_t *args) {
    assert(fn == 0x5785e0 && self == itr_lock_ref && n == 2 && args);
    assert(args[0] == itr_lock_player && args[1] == 1);
    itr_lock_calls++;
    return itr_lock_ret;
}

static uint32_t itr_door_ref, itr_door_base;
static uint32_t itr_door_as_node = 0x710001, itr_door_refresh_fn = 0x710002;
static uint32_t itr_door_move_state, itr_door_blocked, itr_door_base_blocked;
static uint32_t itr_door_lookup_id, itr_door_lookup_ret;
static unsigned itr_door_move_calls, itr_door_gate_calls, itr_door_node_calls;
static unsigned itr_door_refresh_calls;
static uint32_t itr_door_refreshed[16];
static uint32_t itr_door_call(uint32_t fn, int n, const uint32_t *args) {
    assert(fn == 0x47b250 && n == 1 && args && args[0] == itr_door_ref);
    itr_door_move_calls++;
    return itr_door_move_state;
}
static uint32_t itr_door_this(uint32_t fn, uint32_t self, int n, const uint32_t *args) {
    assert(n == 0 && !args);
    if (fn == 0x568e50) {
        assert(self == itr_door_ref);
        itr_door_gate_calls++;
        return itr_door_blocked;
    }
    if (fn == 0x518080) {
        assert(self == itr_door_base);
        itr_door_gate_calls++;
        return itr_door_base_blocked;
    }
    if (fn == itr_door_as_node) {
        assert(self >= 0x90000 && self < heap);
        itr_door_node_calls++;
        return 1;
    }
    assert(fn == itr_door_refresh_fn && self >= 0x90000 && self < heap);
    assert(itr_door_refresh_calls < sizeof itr_door_refreshed / sizeof *itr_door_refreshed);
    itr_door_refreshed[itr_door_refresh_calls++] = self;
    return 0;
}
static uint32_t itr_door_lookup(uint32_t id) {
    assert(id == itr_door_lookup_id);
    return itr_door_lookup_ret;
}

static void itr_test_node(uint32_t node, uint32_t node_vt, uint32_t col, uint32_t body,
                          uint32_t body_vt, uint32_t hk, uint32_t children, unsigned count) {
    wrs32(node, node_vt);
    wrs32(node + 0x1c, col);
    wrs32(col + 0x10, body);
    wrs32(body, body_vt);
    wrs32(body + 8, hk);
    wrs32(node + 0xa0, children);
    wrs16(node + 0xa6, (uint16_t)count);
}

static void test_vnv_itr_ownership(void) {
    const FMEInterface *saved = fx;
    uint32_t door = fixture_alloc(0x70), cell = fixture_alloc(0x50);
    uint32_t actor = fixture_alloc(0x24), base = fixture_alloc(0x64);
    uint32_t extra = fixture_alloc(0x10), owner = fixture_alloc(0x10);
    uint32_t rank_other = fixture_alloc(4), rank_owner = fixture_alloc(4);
    uint32_t node1 = fixture_alloc(8), node2 = fixture_alloc(8);
    wrs32(door + 0x40, cell);
    wrs8(cell + 0x26, 5);
    wrs32(actor + 0x20, base);
    wrs32(base + 0x5c, rank_other);
    wrs32(base + 0x60, node1);
    wrs32(base + 0xc, 0xABC);
    wrs32(extra + 0xc, owner);
    wrs32(owner + 0xc, 0xABC);
    wrs8(owner + 4, 35);
    itr_owner_door = door;
    itr_owner_cell = cell;
    itr_owner_extra = extra;
    itr_owner_explicit = 0;
    itr_owner_owner_calls = itr_owner_extra_calls = 0;

    FMEInterface owner_api = {.call_this = itr_owner_this};
    fx = &owner_api;
    fme_itr_door_ownership = 0;
    assert(!fme_itr_foreign_door(door, actor));
    assert(!itr_owner_owner_calls && !itr_owner_extra_calls);

    fme_itr_door_ownership = 1;
    itr_owner_explicit = 1;
    assert(!fme_itr_foreign_door(door, actor));
    assert(itr_owner_owner_calls == 1 && !itr_owner_extra_calls);
    itr_owner_explicit = 0;

    wrs32(door + 0x40, 0);
    assert(!fme_itr_foreign_door(door, actor));
    assert(itr_owner_owner_calls == 2 && !itr_owner_extra_calls);
    wrs32(door + 0x40, cell);
    wrs8(cell + 0x26, 4);
    assert(!fme_itr_foreign_door(door, actor));
    assert(itr_owner_owner_calls == 3 && !itr_owner_extra_calls);
    wrs8(cell + 0x26, 5);

    assert(!fme_itr_foreign_door(door, actor));
    assert(itr_owner_owner_calls == 4 && itr_owner_extra_calls == 1);
    wrs32(owner + 0xc, 0xDEF);
    assert(fme_itr_foreign_door(door, actor));
    assert(itr_owner_owner_calls == 5 && itr_owner_extra_calls == 2);

    wrs8(owner + 4, 8);
    wrs32(rank_other, owner + 4);
    wrs32(rank_owner, owner);
    wrs32(node1, rank_other);
    wrs32(node1 + 4, node2);
    wrs32(node2, rank_owner);
    wrs32(node2 + 4, 0);
    assert(!fme_itr_foreign_door(door, actor));
    assert(itr_owner_extra_calls == 3);
    wrs32(rank_owner, rank_other);
    assert(fme_itr_foreign_door(door, actor));
    assert(itr_owner_extra_calls == 4);
    wrs32(node1 + 4, 0);
    assert(fme_itr_foreign_door(door, actor));
    assert(itr_owner_extra_calls == 5);

    FMEInterface lock_api = {.call_this = itr_lock_this};
    fx = &lock_api;
    uint32_t old_player = rds32(FNV_PLAYER_PTR);
    itr_lock_ref = fixture_alloc(0x70);
    itr_lock_player = fixture_alloc(0x50);
    itr_lock_calls = 0;
    wrs32(FNV_PLAYER_PTR, itr_lock_player);
    fme_itr_lockpick_karma = 0;
    itr_lock_ret = 1;
    assert(!fme_itr_owned_lock(itr_lock_ref) && !itr_lock_calls);
    fme_itr_lockpick_karma = 1;
    assert(!fme_itr_owned_lock(0) && !itr_lock_calls);
    assert(fme_itr_owned_lock(itr_lock_ref) == 1 && itr_lock_calls == 1);
    itr_lock_ret = 0x100;
    assert(!fme_itr_owned_lock(itr_lock_ref) && itr_lock_calls == 2);
    itr_lock_ret = 0x101;
    assert(fme_itr_owned_lock(itr_lock_ref) == 1 && itr_lock_calls == 3);
    itr_lock_ret = 0xff;
    assert(fme_itr_owned_lock(itr_lock_ref) == 1 && itr_lock_calls == 4);
    wrs32(FNV_PLAYER_PTR, 0);
    itr_lock_ret = 1;
    assert(!fme_itr_owned_lock(itr_lock_ref) && itr_lock_calls == 4);
    wrs32(FNV_PLAYER_PTR, old_player);
    fx = saved;
}

static void test_vnv_itr_door_collision(void) {
    const FMEInterface *saved = fx;
    uint32_t door = fixture_alloc(0x70), base = fixture_alloc(8), data = fixture_alloc(0x18);
    uint32_t cell = fixture_alloc(8), pc = fixture_alloc(0x48);
    uint32_t root = fixture_alloc(0xac), child_off = fixture_alloc(0xac), child_on = fixture_alloc(0xac);
    uint32_t children = fixture_alloc(8), node_vt = fixture_alloc(0x10), body_vt = fixture_alloc(0xc8);
    uint32_t col[3], body[3], hk[3];
    for (int i = 0; i < 3; i++) {
        col[i] = fixture_alloc(0x14);
        body[i] = fixture_alloc(0xc);
        hk[i] = fixture_alloc(0x30);
    }
    itr_door_ref = door;
    itr_door_base = base;
    itr_door_lookup_id = 0x1234;
    itr_door_lookup_ret = door;
    wrs32(node_vt + 0xc, itr_door_as_node);
    wrs32(body_vt + 0xc4, itr_door_refresh_fn);
    wrs32(children, child_off);
    wrs32(children + 4, child_on);
    itr_test_node(root, node_vt, col[0], body[0], body_vt, hk[0], children, 2);
    itr_test_node(child_off, node_vt, col[1], body[1], body_vt, hk[1], 0, 0);
    itr_test_node(child_on, node_vt, col[2], body[2], body_vt, hk[2], 0, 0);
    wrs8(hk[0] + 0x2d, 0x05);
    wrs8(hk[1] + 0x2d, 0x43);
    wrs8(hk[2] + 0x2d, 0x00);
    wrs32(door + 0x20, base);
    wrs8(base + 4, 28);
    wrs32(door + 0x64, data);
    wrs32(data + 0x14, root);
    wrs32(door + 0x40, cell);
    wrs32(door + 0xc, itr_door_lookup_id);
    wrsf(door + 0x30, 0);
    wrsf(door + 0x34, 0);
    wrs32(pc + 0x40, cell);
    wrsf(pc + 0x30, 1);
    wrsf(pc + 0x34, 1);
    uint32_t old_player = rds32(FNV_PLAYER_PTR);
    wrs32(FNV_PLAYER_PTR, pc);

    FMEInterface api = {.call = itr_door_call, .call_this = itr_door_this,
                        .lookup_form = itr_door_lookup};
    fx = &api;
    itr_door_blocked = itr_door_base_blocked = 0;
    itr_door_move_state = 2;
    itr_door_move_calls = itr_door_gate_calls = itr_door_node_calls = 0;
    itr_door_refresh_calls = 0;
    fme_itr_door_pinch = 0;
    fme_itr_door_open(door);
    assert(!itr_door_count && !itr_door_gate_calls && !itr_door_move_calls);

    fme_itr_door_pinch = 1;
    itr_door_move_state = 0;
    fme_itr_door_open(door);
    assert(!itr_door_count && itr_door_move_calls == 1 && itr_door_gate_calls == 2);
    assert(!itr_door_refresh_calls);
    assert(rds8(hk[0] + 0x2d) == 0x05 && rds8(hk[1] + 0x2d) == 0x43 &&
           rds8(hk[2] + 0x2d) == 0x00);

    itr_door_move_state = 2;
    itr_door_blocked = 1;
    fme_itr_door_open(door);
    assert(!itr_door_count && itr_door_gate_calls == 3 && itr_door_move_calls == 1);
    itr_door_blocked = 0;
    itr_door_base_blocked = 1;
    fme_itr_door_open(door);
    assert(!itr_door_count && itr_door_gate_calls == 5 && itr_door_move_calls == 1);
    itr_door_base_blocked = 0;

    itr_door_move_state = 2;
    itr_door_move_calls = itr_door_gate_calls = itr_door_node_calls = 0;
    itr_door_refresh_calls = 0;
    fme_itr_door_open(door);
    assert(itr_door_count == 1);
    assert(itr_doors[0].id == itr_door_lookup_id && itr_doors[0].root == root);
    assert(itr_doors[0].count == 2 && itr_doors[0].bodies[0] == hk[0] &&
           itr_doors[0].bodies[1] == hk[2]);
    for (unsigned i = 0; i < itr_doors[0].count; i++)
        assert(itr_doors[0].bodies[i] >= 0x90000 && itr_doors[0].bodies[i] < heap);
    assert(rds8(hk[0] + 0x2d) == 0x45 && rds8(hk[1] + 0x2d) == 0x43 &&
           rds8(hk[2] + 0x2d) == 0x40);
    assert(itr_door_refresh_calls == 2);
    assert(itr_door_refreshed[0] == body[0] && itr_door_refreshed[1] == body[2]);
    assert(itr_door_node_calls == 3);

    itr_door_move_state = 4;
    itr_door_move_calls = itr_door_node_calls = itr_door_refresh_calls = 0;
    itr_door_update(0);
    assert(itr_door_count == 1 && itr_door_move_calls == 1 && !itr_door_refresh_calls);
    assert(itr_door_node_calls == 3);
    assert(rds8(hk[0] + 0x2d) == 0x45 && rds8(hk[1] + 0x2d) == 0x43 &&
           rds8(hk[2] + 0x2d) == 0x40);

    itr_doors[0].until = now_s() - 1.0;
    itr_door_move_calls = itr_door_node_calls = itr_door_refresh_calls = 0;
    itr_door_update(0);
    assert(!itr_door_count && !itr_door_move_calls);
    assert(rds8(hk[0] + 0x2d) == 0x05 && rds8(hk[1] + 0x2d) == 0x43 &&
           rds8(hk[2] + 0x2d) == 0x00);
    assert(itr_door_refresh_calls == 2);
    assert(itr_door_refreshed[0] == body[0] && itr_door_refreshed[1] == body[2]);

    itr_door_move_state = 2;
    itr_door_move_calls = itr_door_gate_calls = itr_door_node_calls = 0;
    itr_door_refresh_calls = 0;
    fme_itr_door_open(door);
    assert(itr_door_count == 1 && itr_door_refresh_calls == 2);
    itr_door_move_state = 0;
    itr_door_move_calls = itr_door_node_calls = itr_door_refresh_calls = 0;
    itr_door_update(0);
    assert(!itr_door_count && itr_door_move_calls == 1);
    assert(rds8(hk[0] + 0x2d) == 0x05 && rds8(hk[1] + 0x2d) == 0x43 &&
           rds8(hk[2] + 0x2d) == 0x00);
    assert(itr_door_refresh_calls == 2);
    assert(itr_door_refreshed[0] == body[0] && itr_door_refreshed[1] == body[2]);

    wrs32(FNV_PLAYER_PTR, old_player);
    fx = saved;
}

static uint32_t itr_post_fns[4];
static unsigned itr_post_calls;
static uint32_t itr_post_call(uint32_t fn, int n, const uint32_t *args) {
    assert(n == 0 && !args && itr_post_calls < 4);
    itr_post_fns[itr_post_calls++] = fn;
    return 0;
}

static void test_vnv_itr_save_and_music(void) {
    const FMEInterface *saved = fx;
    const char *td = getenv("TMPDIR");
    if (!td || !td[0]) td = "/tmp";
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s/fmevnvitrXXXXXX", td);
    assert(mkdtemp(tmp));
    const char *old_saves = getenv("FNV_SAVES_DIR");
    char *saved_saves = old_saves ? strdup(old_saves) : NULL;
    assert(!old_saves || saved_saves);
    assert(setenv("FNV_SAVES_DIR", tmp, 1) == 0);

    char path[1200], out[128];
    snprintf(path, sizeof path, "%s/bytes.fos", tmp);
    itr_test_write_sized(path, 700);
    snprintf(path, sizeof path, "%s/kb.fos", tmp);
    itr_test_write_sized(path, 1536);
    snprintf(path, sizeof path, "%s/mb.fos", tmp);
    itr_test_write_sized(path, 1572864);
    snprintf(path, sizeof path, "%s/noext.fos", tmp);
    itr_test_write_sized(path, 42);

    assert(itr_save_title("bytes.fos", "Bytes", out, sizeof out));
    assert(!strcmp(out, "Bytes - 700 B"));
    assert(itr_save_title("kb.fos", "KB", out, sizeof out));
    assert(!strcmp(out, "KB - 1.5 KB"));
    assert(itr_save_title("mb.fos", "MB", out, sizeof out));
    assert(!strcmp(out, "MB - 1.5 MB"));
    assert(itr_save_title("noext", "NoExt", out, sizeof out));
    assert(!strcmp(out, "NoExt - 42 B"));
    char exact[sizeof "Bytes - 700 B"];
    assert(itr_save_title("bytes.fos", "Bytes", exact, sizeof exact));
    assert(!strcmp(exact, "Bytes - 700 B"));
    assert(!itr_save_title("bytes.fos", "Bytes", exact, sizeof exact - 1));
    char tiny[8];
    assert(!itr_save_title("bytes.fos", "Bytes", tiny, sizeof tiny));
    assert(!itr_save_title("missing.fos", "Missing", out, sizeof out));
    assert(!itr_save_title("../escape.fos", "Escape", out, sizeof out));
    assert(!itr_save_title("sub/escape.fos", "Escape", out, sizeof out));
    assert(!itr_save_title("sub\\escape.fos", "Escape", out, sizeof out));
    assert(!itr_save_title("C:escape.fos", "Escape", out, sizeof out));
    assert(!itr_save_title(NULL, "Bytes", out, sizeof out));
    assert(!itr_save_title("bytes.fos", "", out, sizeof out));

    FMEInterface api = {.call = itr_post_call};
    fx = &api;
    fme_itr_music_reset = 0;
    itr_post_calls = 0;
    fme_itr_post_load();
    assert(!itr_post_calls);
    fme_itr_music_reset = 1;
    fme_itr_post_load();
    assert(itr_post_calls == 3);
    assert(itr_post_fns[0] == 0x8304a0 && itr_post_fns[1] == 0x8304c0 &&
           itr_post_fns[2] == 0x830660);
    FMEInterface empty_api = {0};
    fx = &empty_api;
    itr_post_calls = 0;
    fme_itr_post_load();
    assert(!itr_post_calls);

    if (saved_saves) {
        assert(setenv("FNV_SAVES_DIR", saved_saves, 1) == 0);
        free(saved_saves);
    } else {
        assert(unsetenv("FNV_SAVES_DIR") == 0);
    }
    rm_rf(tmp);
    fx = saved;
}

static unsigned jg_drop_calls, jg_voice_calls;
static uint32_t jg_drop_fn, jg_drop_actor, jg_voice_fn;
static uint32_t jg_drop_args[8][5];
static uint32_t jg_voice_ret;
static uint32_t jg_test_call_this(uint32_t fn, uint32_t obj, int nargs, const uint32_t *args) {
    if (fn == 0x954610) {
        assert(nargs == 5 && args && jg_drop_calls < 8);
        jg_drop_fn = fn;
        jg_drop_actor = obj;
        memcpy(jg_drop_args[jg_drop_calls], args, 5 * sizeof(uint32_t));
        jg_drop_calls++;
        return 0;
    }
    assert(nargs == 0 && !args);
    jg_voice_fn = fn;
    jg_voice_calls++;
    return jg_voice_ret;
}

static void test_vnv_jip_jg_handlers(void) {
    const FMEInterface *old_fx = fx;
    uint32_t old_heap = heap, old_player = rds32(FNV_PLAYER_PTR);
    char old_rt[1024];
    snprintf(old_rt, sizeof old_rt, "%s", rt_game_dir);
    char old_opt_patches[sizeof opt_patches];
    memcpy(old_opt_patches, opt_patches, sizeof opt_patches);
    int old_n_opt = n_opt_patches, old_opt_loaded = opt_patches_loaded;
    int old_jg_patch[9];
    memcpy(old_jg_patch, jg_patch, sizeof jg_patch);
    int old_jg_loaded = jg_patches_loaded;
    int old_jg_interval = fme_jg_load_interval, old_jg_msgs = fme_jg_add_messages;
    int old_jg_voice = jg_death_voice, old_jg_pain = jg_no_pain;
    float old_jg_seconds = jg_death_seconds, old_jg_prev = jg_previous_distance;
    uint32_t old_jip_shape = jip_shape_ref;
    float old_jip_standing[5][4];
    memcpy(old_jip_standing, jip_standing, sizeof jip_standing);
    int old_jip_crouched = jip_crouched;
    uint32_t old_jip_owner = jip_time.owner;
    double old_jip_hour = jip_time.hour, old_jip_days = jip_time.days;
    uint8_t old_fake[256];
    memcpy(old_fake, fake_down, sizeof fake_down);
    uint16_t old_cam_window = rds16(0x11e07b8);
    float old_cam_limit = rdsf(0x11cd56c), old_cam_distance = rdsf(0x11e0b5c);

    FMEInterface api = {.log = fixture_log, .call_this = jg_test_call_this};
    fx = &api;
    rt_game_dir[0] = 0;
    opt_patches_loaded = 0;
    n_opt_patches = 0;
    opt_patches_init();
    memset(fake_down, 0, sizeof fake_down);
    uint32_t pc = fixture_alloc(0x700);

    /* JIP fme_jip_clock: inactive, cumulative tiny steps at high day, rollover, external hour. */
    {
        uint32_t globals = fixture_alloc(0x30), g[6];
        for (int i = 0; i < 6; i++) {
            g[i] = fixture_alloc(0x30);
            wrs32(globals + 4 * i, g[i]);
        }
        wrsf(g[0] + 0x24, 2281.f);
        wrsf(g[1] + 0x24, 11.f);
        wrsf(g[2] + 0x24, 31.f);
        wrsf(g[3] + 0x24, 10.f);
        wrsf(g[4] + 0x24, 200000.f);
        wrsf(g[5] + 0x24, 3600.f);
        jip_time.owner = globals;
        jip_time.hour = 10.0;
        jip_time.days = 200000.0;
        float before_hour = rdsf(g[3] + 0x24), before_days = rdsf(g[4] + 0x24);
        assert(!fme_opt_patch("bGameDaysPassedFix"));
        assert(fme_jip_clock(globals, 1.f) == 0);
        assert(jip_time.owner == 0);
        assert(rdsf(g[3] + 0x24) == before_hour && rdsf(g[4] + 0x24) == before_days);
        opt_patch_set_raw("bGameDaysPassedFix", 1);
        for (int i = 0; i < 5000; i++) assert(fme_jip_clock(globals, .001f) == 1);
        assert(fabsf(rdsf(g[3] + 0x24) - 15.f) < .001f);
        assert(fabsf(rdsf(g[4] + 0x24) - 200000.625f) <= .02f);
        assert(fabs(jip_time.hour - 15.0) < .001 && fabs(jip_time.days - 200000.625) < .001);
        assert(!fme_jip_clock(0, 1.f));

        jip_time.owner = 0;
        wrsf(g[0] + 0x24, 2281.f);
        wrsf(g[1] + 0x24, 11.f);
        wrsf(g[2] + 0x24, 31.f);
        wrsf(g[3] + 0x24, 23.5f);
        wrsf(g[4] + 0x24, 200000.f);
        wrs32(globals + 0x18, 7);
        assert(fme_jip_clock(globals, 2.f) == 1);
        assert(rdsf(g[0] + 0x24) == 2282.f && rdsf(g[1] + 0x24) == 0.f);
        assert(rdsf(g[2] + 0x24) == 1.f && rdsf(g[3] + 0x24) == 1.5f);
        assert(rds32(globals + 0x18) == 8);

        wrsf(g[3] + 0x24, 12.25f);
        wrsf(g[4] + 0x24, 200000.75f);
        assert(fme_jip_clock(globals, .75f) == 1);
        assert(fabsf(rdsf(g[3] + 0x24) - 13.f) < 1e-4f);
        float expect_days = (float)(200000.0 + (12.25 + .75) / 24.0);
        assert(fabsf(rdsf(g[4] + 0x24) - expect_days) <= .02f);
        // SetGameHour uses 24 + hour to request an earlier hour tomorrow.
        wrsf(g[3] + 0x24, 26.f);
        assert(fme_jip_clock(globals, 0));
        assert(rdsf(g[3] + 0x24) == 2.f && rdsf(g[2] + 0x24) == 2.f);

    }

    /* JIP fme_jip_needs: inactive, then clamping and clearing all three deltas. */
    {
        const float vals[3] = {10.f, 50.f, 2.f}, deltas[3] = {-25.f, 5.f, 9.f};
        for (int i = 0; i < 3; i++) {
            wrsf(pc + 0x5d4 + 4 * i, vals[i]);
            wrsf(pc + 0x49c + 4 * i, deltas[i]);
        }
        assert(!fme_opt_patch("bHardcoreNeedsFix"));
        fme_jip_needs(pc);
        for (int i = 0; i < 3; i++) {
            assert(rdsf(pc + 0x5d4 + 4 * i) == vals[i]);
            assert(rdsf(pc + 0x49c + 4 * i) == deltas[i]);
        }
        opt_patch_set_raw("bHardcoreNeedsFix", 1);
        fme_jip_needs(pc);
        assert(rdsf(pc + 0x5d4) == 0.f && rdsf(pc + 0x5d8) == 55.f && rdsf(pc + 0x5dc) == 11.f);
        for (int i = 0; i < 3; i++) assert(rdsf(pc + 0x49c + 4 * i) == 0.f);
    }

    /* JIP fme_jip_modulate: inactive, then base flag bit 0x20. */
    {
        uint32_t ref = fixture_alloc(0x30), base = fixture_alloc(0x10);
        wrs32(ref + 0x20, base);
        wrs8(base + 9, 0);
        assert(!fme_opt_patch("bVoiceModulationFix"));
        assert(fme_jip_modulate(ref) == 0);
        opt_patch_set_raw("bVoiceModulationFix", 1);
        assert(fme_jip_modulate(ref) == 1 && fme_jip_modulate(0) == 0);
        wrs8(base + 9, 0x20);
        assert(fme_jip_modulate(ref) == 0);
        wrs8(base + 9, 0xdf);
        assert(fme_jip_modulate(ref) == 1);
        wrs8(base + 9, 0xff);
        assert(fme_jip_modulate(ref) == 0);
        wrs32(ref + 0x20, 0);
        assert(fme_jip_modulate(ref) == 0);
    }

    /* JIP fme_jip_quantity: inactive, then Ctrl priority over Shift. */
    {
        assert(!fme_opt_patch("bQttSelect"));
        fme_fake_key(29, 1);
        fme_fake_key(42, 1);
        assert(fme_jip_quantity(5) == 0);
        fme_fake_key(157, 1);
        assert(fme_jip_quantity(5) == 0);
        opt_patch_set_raw("bQttSelect", 1);
        assert(fme_jip_quantity(5) == 1 && fme_jip_quantity(0) == 0);
        fme_fake_key(29, 0);
        assert(fme_jip_quantity(5) == 1);
        fme_fake_key(157, 0);
        assert(fme_jip_quantity(5) == 5);
        fme_fake_key(42, 0);
        fme_fake_key(54, 1);
        assert(fme_jip_quantity(5) == 5);
        fme_fake_key(54, 0);
        assert(fme_jip_quantity(5) == 0);
        fme_fake_key(29, 1);
        fme_fake_key(54, 1);
        assert(fme_jip_quantity(5) == 1);
        fme_fake_key(29, 0);
        fme_fake_key(54, 0);
        assert(fme_jip_quantity(-1) == 0);
    }

    /* JIP fme_jip_sneak: fake shape/standing vertices roundtrip, negatives untouched. */
    {
        uint32_t movement = fixture_alloc(0xa0), shape_ref = fixture_alloc(4);
        uint32_t shape = fixture_alloc(0x10), data = fixture_alloc(0x44);
        uint32_t vertices = fixture_alloc(0xf0);
        wrs32(shape_ref, shape);
        wrs32(shape + 8, data);
        wrs32(data + 0x40, vertices);
        wrs32(pc + 0x190, movement);
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 4; j++) {
                float z = (float)(i * 4 + j) - 7.f;
                jip_standing[i][j] = z;
                wrsf(vertices + 0x20 + i * 0x30 + j * 4, z);
            }
        jip_shape_ref = shape_ref;
        jip_crouched = 0;
        wrs32(movement + 0x94, 0x400);
        assert(!fme_opt_patch("bSneakBoundingBoxFix"));
        fme_jip_sneak(pc);
        assert(jip_crouched == 0);
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 4; j++)
                assert(rdsf(vertices + 0x20 + i * 0x30 + j * 4) == jip_standing[i][j]);
        opt_patch_set_raw("bSneakBoundingBoxFix", 1);
        fme_jip_sneak(pc);
        assert(jip_crouched == 1);
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 4; j++) {
                float z = jip_standing[i][j];
                assert(rdsf(vertices + 0x20 + i * 0x30 + j * 4) == (z >= 0 ? z - 6 : z));
            }
        wrs32(movement + 0x94, 0);
        fme_jip_sneak(pc);
        assert(jip_crouched == 0);
        for (int i = 0; i < 5; i++)
            for (int j = 0; j < 4; j++)
                assert(rdsf(vertices + 0x20 + i * 0x30 + j * 4) == jip_standing[i][j]);
    }

    /* JohnnyGuitar fleeing/fix-angle, split drop, pain, death timer, camera. */
    {
        memset(jg_patch, 0, sizeof jg_patch);
        jg_patch[3] = 0;
        assert(fme_jg_flee(0x1234) == 1);
        jg_patch[3] = 1;
        assert(fme_jg_flee(0) == 1 && fme_jg_flee(0x1234) == 0);
        jg_patch[5] = 0;
        assert(!fme_jg_fix_angle());
        jg_patch[5] = 1;
        assert(fme_jg_fix_angle());

        uint32_t actor = fixture_alloc(0x340), stack = fixture_alloc(0x20);
        wrs32(stack, 0x1111);
        wrs32(stack + 4, 0x2222);
        wrs32(stack + 8, 30007);
        wrs32(stack + 12, 0x3333);
        wrs32(stack + 16, 0x4444);
        jg_drop_calls = 0;
        jg_patch[4] = 0;
        fme_jg_split_drop(actor, stack);
        assert(jg_drop_calls == 0 && rds32(stack + 8) == 30007);
        jg_patch[4] = 1;
        fme_jg_split_drop(actor, stack);
        assert(jg_drop_calls == 3 && rds32(stack + 8) == 7);
        for (unsigned k = 0; k < 3; k++) {
            assert(jg_drop_fn == 0x954610 && jg_drop_actor == actor);
            assert(jg_drop_args[k][0] == 0x1111 && jg_drop_args[k][1] == 0x2222);
            assert(jg_drop_args[k][2] == 10000);
            assert(jg_drop_args[k][3] == 0x3333 && jg_drop_args[k][4] == 0x4444);
        }
        wrs32(stack + 8, 10000);
        jg_drop_calls = 0;
        fme_jg_split_drop(actor, stack);
        assert(jg_drop_calls == 0 && rds32(stack + 8) == 10000);

        wrs32(FNV_PLAYER_PTR, pc);
        uint32_t other = fixture_alloc(0x20);
        jg_no_pain = 0;
        assert(!fme_jg_no_pain(pc));
        jg_no_pain = 1;
        assert(fme_jg_no_pain(pc) && !fme_jg_no_pain(other) && !fme_jg_no_pain(0));

        uint32_t topic = fixture_alloc(0x110), voice = fixture_alloc(0xb4);
        uint32_t vt = fixture_alloc(0x280);
        wrs32(actor, vt);
        wrs32(vt + 0x27c, 0x954611);
        wrs32(topic + 0x108, 1);
        wrsf(actor + 0x330, 3.5f);
        wrs32(voice + 0x94, topic);
        wrs32(voice + 0xb0, 0);
        jg_voice_ret = voice;
        jg_voice_calls = 0;
        jg_death_voice = 0;
        assert(fme_jg_death_timer(actor, topic, 42.0) == 42.0 && jg_voice_calls == 0);
        jg_death_voice = 1;
        jg_death_seconds = 10.f;
        assert(fme_jg_death_timer(actor, topic, 42.0) == -1.0);
        assert(jg_voice_calls == 1 && jg_voice_fn == 0x954611);
        wrs32(topic + 0x108, 2);
        assert(fme_jg_death_timer(actor, topic, 42.0) == -1.0);
        wrs32(voice + 0xb0, topic);
        assert(fme_jg_death_timer(actor, topic, 42.0) == 13.5);
        wrs32(voice + 0xb0, 0);
        wrs32(topic + 0x108, 0);
        assert(fme_jg_death_timer(actor, topic, 42.0) == 13.5);

        wrs32(FNV_PLAYER_PTR, pc);
        wrs16(0x11e07b8, 0);
        wrs8(pc + 0x64d, 0);
        jg_patch[7] = 1;
        jg_previous_distance = 0;
        wrsf(0x11cd56c, 100.f);
        wrsf(0x11e0b5c, 90.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 90.f && jg_previous_distance == 90.f);
        wrsf(0x11e0b5c, 150.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 90.f);
        jg_previous_distance = 0;
        wrsf(0x11cd56c, 50.f);
        wrsf(0x11e0b5c, 70.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 50.f);
        wrsf(0x11e0b5c, 40.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 40.f && jg_previous_distance == 40.f);
        wrsf(0x11e0b5c, 80.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 40.f);
        jg_patch[7] = 0;
        wrsf(0x11e0b5c, 80.f);
        jg_camera_frame();
        assert(rdsf(0x11e0b5c) == 80.f);
    }

    wrs16(0x11e07b8, old_cam_window);
    wrsf(0x11cd56c, old_cam_limit);
    wrsf(0x11e0b5c, old_cam_distance);
    wrs32(FNV_PLAYER_PTR, old_player);
    memcpy(fake_down, old_fake, sizeof fake_down);
    memcpy(opt_patches, old_opt_patches, sizeof opt_patches);
    n_opt_patches = old_n_opt;
    opt_patches_loaded = old_opt_loaded;
    memcpy(jg_patch, old_jg_patch, sizeof jg_patch);
    jg_patches_loaded = old_jg_loaded;
    fme_jg_load_interval = old_jg_interval;
    fme_jg_add_messages = old_jg_msgs;
    jg_death_voice = old_jg_voice;
    jg_no_pain = old_jg_pain;
    jg_death_seconds = old_jg_seconds;
    jg_previous_distance = old_jg_prev;
    jip_shape_ref = old_jip_shape;
    memcpy(jip_standing, old_jip_standing, sizeof jip_standing);
    jip_crouched = old_jip_crouched;
    jip_time.owner = old_jip_owner;
    jip_time.hour = old_jip_hour;
    jip_time.days = old_jip_days;
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", old_rt);
    heap = old_heap;
    fx = old_fx;
}

static void test_vnv_itr_handlers(void) {
    const FMEInterface *old_fx = fx;
    uint32_t old_heap = heap, old_player = rds32(FNV_PLAYER_PTR);
    int old_ownership = fme_itr_door_ownership, old_pinch = fme_itr_door_pinch;
    int old_karma = fme_itr_lockpick_karma, old_music = fme_itr_music_reset;
    unsigned old_count = itr_door_count;
    ItrDoor old_doors[16];
    memcpy(old_doors, itr_doors, sizeof itr_doors);
    itr_door_count = 0;
    test_vnv_itr_ownership();
    test_vnv_itr_door_collision();
    test_vnv_itr_save_and_music();
    assert(!itr_door_count);
    memcpy(itr_doors, old_doors, sizeof itr_doors);
    itr_door_count = old_count;
    wrs32(FNV_PLAYER_PTR, old_player);
    fme_itr_door_ownership = old_ownership;
    fme_itr_door_pinch = old_pinch;
    fme_itr_lockpick_karma = old_karma;
    fme_itr_music_reset = old_music;
    heap = old_heap;
    fx = old_fx;
}

static uint32_t last_menu_action;
static uint32_t test_menu_action(uint32_t addr, int nargs, const uint32_t *args) {
    assert(!nargs && !args);
    last_menu_action = addr;
    return 0;
}

static void test_vnv_menu_options(void) {
    const FMEInterface *saved = fx;
    FMEInterface api = {.call = test_menu_action};
    uint32_t saved_heap = heap, menu = fixture_alloc(0x1ac);
    uint32_t old_menu = rds32(0x11daac0), old_scale = rds32(0x11ac3a0);
    fx = &api;
    wrs32(0x11daac0, menu);
    assert(fme_no_name_limit && unlocked_zones && fme_cancel_opposites && fme_fast_title == 3);
    assert(fme_instant_continue() && last_menu_action == 0x7d3190);
    wrs32(menu + 0x1a8, 8);
    assert(!fme_load_selected(menu) && !fme_skip_load_back());
    wrs32(menu + 0x1a8, 0x2000);
    assert(!fme_load_selected(menu) && !fme_skip_load_back());
    wrs32(menu + 0x1a8, 1);
    assert(!fme_load_selected(menu) && last_menu_action == 0x7d3190);
    wrs32(menu + 0x1a8, 0);
    assert(fme_load_selected(menu) && last_menu_action == 0x7d3470 && fme_skip_load_back());
    wrsf(0x11ac3a0, .5f);
    assert(fabs(fme_sleep_wait_elapsed(.15) - 1) < .00001);
    wrsf(0x11ac3a0, 0);
    assert(isfinite(fme_sleep_wait_elapsed(.15)));
    assert(jg_chem_duration && fme_jip_skip_chem(menu, menu));
    for (int type = 10; type <= 11; type++) {
        wrs8(menu + 0xa0, type);
        assert(!fme_jip_skip_chem(menu, menu));
    }
    wrs32(0x11daac0, old_menu);
    wrs32(0x11ac3a0, old_scale);
    fx = saved;
    heap = saved_heap;
}

static uint32_t sw_av_owner, sw_actor, sw_proc, sw_wi, sw_weapon, sw_menu;
static uint32_t sw_cc, sw_expected_cc, sw_pkg;
static double sw_agi_value;
static unsigned sw_agi_calls, sw_cc_calls, sw_pkg_calls, sw_disarm_calls;
static unsigned sw_wi_calls, sw_unequip_calls, sw_menu_calls;
static uint32_t sw_topic_actor, sw_topic_w, sw_unequip_args[6];
static unsigned sw_topic_calls;

static uint32_t stewie_test_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0x66ef50) {
        assert(self == sw_av_owner && count == 1 && args && args[0] == 5);
        sw_agi_calls++;
        memcpy(rt_cpu()->r + 4352, &sw_agi_value, sizeof sw_agi_value);
        return 0;
    }
    if (fn == 0x123460) {
        assert(self == sw_actor && count == 0 && !args);
        sw_cc_calls++;
        return sw_cc;
    }
    if (fn == 0x123490) {
        assert(self == sw_proc && count == 0 && !args);
        sw_pkg_calls++;
        return sw_pkg;
    }
    if (fn == 0x97f6d0) {
        assert(self == sw_expected_cc && count == 1 && args && args[0] == 0);
        sw_disarm_calls++;
        return 0;
    }
    if (fn == 0x123470) {
        assert(self == sw_proc && count == 0 && !args);
        sw_wi_calls++;
        return sw_wi;
    }
    if (fn == 0x88c790) {
        assert(self == sw_actor && count == 6 && args);
        for (int i = 0; i < 6; i++) sw_unequip_args[i] = args[i];
        sw_unequip_calls++;
        return 0;
    }
    assert(fn == 0x123480 && self == sw_menu && count == 2 && args);
    assert(args[0] == 7 && args[1] == 0);
    sw_menu_calls++;
    return 0;
}

static uint32_t stewie_test_call(uint32_t addr, int count, const uint32_t *args) {
    assert(addr == 0x8d5cb0 && count == 2 && args);
    sw_topic_calls++;
    sw_topic_actor = args[0];
    sw_topic_w = args[1];
    return 0;
}

static void test_vnv_stewie_fixes_handlers(void) {
    const FMEInterface *saved = fx;
    uint32_t saved_heap = heap;
    uint32_t old_pc = rds32(0x11dea3c), old_clock = rds32(0x11f63a8);
    uint32_t old_menu = rds32(0x11d9fdc);
    int old_downloads = fme_remove_downloads, old_min_dist = fme_no_min_companion_dist;
    int old_strength = fme_strength_all_throwables, old_jams = fme_reload_jams_agility;
    int old_agi_speed = fme_agi_move_speed, old_agi_player = fme_agi_move_player;
    int old_agi_npcs = fme_agi_move_npcs, old_frags = fme_hidden_frags;
    int old_fall = fme_npc_limb_fall_dmg, old_xp = fme_no_xp_in_combat;
    int old_disarm = fme_no_disarm_companions, old_skill = fme_skip_skill_menu_opt;
    double old_agi_mult = fme_agi_move_mult;
    uint32_t old_xp_delay = fme_combat_xp_delay_ms, old_last_xp = fme_last_combat_xp_ms;

    FMEInterface api = {.call_this = stewie_test_this, .call = stewie_test_call};
    fx = &api;
    uint32_t pc = fixture_alloc(0x700);
    uint32_t actor = fixture_alloc(0x1a0);
    wrs32(0x11dea3c, pc);

    /* 5. Agility scales movement speed for the player and NPCs independently. */
    {
        fme_agi_move_speed = 0;
        fme_agi_move_player = fme_agi_move_npcs = 1;
        fme_agi_move_mult = 0.02;
        sw_agi_calls = 0;
        assert(fme_agility_move_speed(pc + 0xa4, 1.5) == 1.5);
        assert(!sw_agi_calls);
        fme_agi_move_speed = 1;
        void fme_macbeth_thread_bind(CPU *, uint32_t, uint32_t);
        CPU cpu = {0};
        fme_macbeth_thread_bind(&cpu, 0, 1);
        sw_av_owner = pc + 0xa4;
        sw_agi_value = 8.0;
        double v = fme_agility_move_speed(sw_av_owner, 0.2);
        assert(fabs(v - 0.2 * (1.0 + 3.0 * 0.02)) < 1e-9 && sw_agi_calls == 1);
        sw_av_owner = actor;
        sw_agi_value = 3.0;
        v = fme_agility_move_speed(sw_av_owner, 0.2);
        assert(fabs(v - 0.2 * (1.0 - 2.0 * 0.02)) < 1e-9 && sw_agi_calls == 2);
        assert(cpu.top == 2);
        fme_agi_move_player = 0;
        assert(fme_agility_move_speed(pc + 0xa4, 0.4) == 0.4 && sw_agi_calls == 2);
        sw_av_owner = actor;
        sw_agi_value = 5.0;
        assert(fabs(fme_agility_move_speed(actor, 0.4) - 0.4) < 1e-9 && sw_agi_calls == 3);
        fme_agi_move_player = 1;
        fme_agi_move_npcs = 0;
        assert(fme_agility_move_speed(actor, 0.4) == 0.4 && sw_agi_calls == 3);
        sw_av_owner = pc + 0xa4;
        sw_agi_value = 7.0;
        assert(fabs(fme_agility_move_speed(pc + 0xa4, 0.5) - 0.5 * 1.04) < 1e-9 && sw_agi_calls == 4);
        assert(fme_agility_move_speed(0, 0.7) == 0.7 && sw_agi_calls == 4);
        fme_macbeth_thread_bind(NULL, 0, 0);
        fme_agi_move_speed = 0;
    }

    /* 6. Hidden fragments: quest items rejected, explosive projectile flags accepted. */
    {
        uint32_t weap = fixture_alloc(0x130), proj = fixture_alloc(0x70);
        wrs32(weap + 0x118, proj);
        wrs32(weap + 8, 0);
        wrs16(proj + 0x60, 2);
        fme_hidden_frags = 0;
        assert(!fme_hidden_frags_valid(weap));
        fme_hidden_frags = 1;
        assert(fme_hidden_frags_valid(weap));
        wrs16(proj + 0x60, 0);
        assert(!fme_hidden_frags_valid(weap));
        wrs16(proj + 0x60, 3);
        assert(fme_hidden_frags_valid(weap));
        wrs32(weap + 8, 0x400);
        assert(!fme_hidden_frags_valid(weap));
        wrs32(weap + 8, 0x100);
        assert(fme_hidden_frags_valid(weap));
        wrs32(weap + 0x118, 0);
        assert(!fme_hidden_frags_valid(weap));
        assert(!fme_hidden_frags_valid(0));
        wrs32(weap + 0x118, proj);
        wrs16(proj + 0x60, 2);
        fme_hidden_frags = 0;
        assert(!fme_hidden_frags_valid(weap));
    }

    /* 7. NPC fall sound flags switch from 2D (bit 0) to 3D (bit 1), never for the player. */
    {
        uint32_t esp = fixture_alloc(0x20);
        wrs32(esp + 4, 0x1234);
        wrs32(esp + 8, 0x11);
        fme_npc_limb_fall_dmg = 0;
        fme_npc_fall_sound_flags(actor, esp);
        assert(rds32(esp + 8) == 0x11);
        fme_npc_limb_fall_dmg = 1;
        fme_npc_fall_sound_flags(actor, esp);
        assert(rds32(esp + 8) == 0x12 && rds32(esp + 4) == 0x1234);
        wrs32(esp + 8, 1);
        fme_npc_fall_sound_flags(actor, esp);
        assert(rds32(esp + 8) == 2);
        wrs32(esp + 8, 0x13);
        fme_npc_fall_sound_flags(pc, esp);
        assert(rds32(esp + 8) == 0x13);
        fme_npc_fall_sound_flags(0, esp);
        assert(rds32(esp + 8) == 0x13);
        fme_npc_fall_sound_flags(actor, 0);
        fme_npc_fall_sound_flags(actor, 0x10);
        assert(rds32(esp + 8) == 0x13);
        fme_npc_limb_fall_dmg = 0;
    }

    /* 8. Hide the XP bar during combat and keep it hidden for the configured delay. */
    {
        wrs32(0x11f63a8, 1000);
        wrs8(pc + 0xdf0, 1);
        wrs8(pc + 0xdf1, 0);
        wrs32(0x11dea3c, pc);
        fme_combat_xp_delay_ms = 3000;
        fme_last_combat_xp_ms = 0;
        fme_no_xp_in_combat = 0;
        assert(!fme_hide_xp_in_combat());
        fme_no_xp_in_combat = 1;
        assert(fme_hide_xp_in_combat() && fme_last_combat_xp_ms == 1000);
        wrs8(pc + 0xdf1, 1);
        wrs32(0x11f63a8, 2000);
        assert(fme_hide_xp_in_combat() && fme_last_combat_xp_ms == 1000);
        wrs8(pc + 0xdf1, 0);
        wrs8(pc + 0xdf0, 0);
        wrs32(0x11f63a8, 4000);
        assert(!fme_hide_xp_in_combat()); // exactly 3000ms after combat: bar returns
    }

    /* 8b. Verify delay boundary and vnv_reset clearing the latch. */
    {
        wrs32(0x11f63a8, 500);
        wrs8(pc + 0xdf0, 1);
        wrs8(pc + 0xdf1, 0);
        fme_no_xp_in_combat = 1;
        fme_combat_xp_delay_ms = 3000;
        fme_last_combat_xp_ms = 0;
        assert(fme_hide_xp_in_combat() && fme_last_combat_xp_ms == 500);
        wrs8(pc + 0xdf0, 0);
        wrs32(0x11f63a8, 3500); // exactly 3000ms later
        assert(!fme_hide_xp_in_combat());
        wrs32(0x11f63a8, 3499);
        assert(fme_hide_xp_in_combat());
        wrs32(0x11f63a8, 500); // same ms is within the delay
        assert(fme_hide_xp_in_combat());
        wrs32(0x11f63a8, 100); // wrap-around is not within the delay
        assert(!fme_hide_xp_in_combat());
        vnv_reset();
        assert(fme_last_combat_xp_ms == 0);
        wrs32(0x11f63a8, 500);
        assert(!fme_hide_xp_in_combat());
        fme_no_xp_in_combat = 0;
    }

    /* 9. Companion disarm protection and weapon-broken callbacks. */
    {
        uint32_t vt = fixture_alloc(0x430), pvt = fixture_alloc(0x230);
        uint32_t proc = fixture_alloc(8), wi = fixture_alloc(12);
        uint32_t weapon = fixture_alloc(0x10), cc = fixture_alloc(0x28);
        uint32_t pkg = fixture_alloc(0x28);
        sw_actor = actor;
        sw_proc = proc;
        sw_wi = wi;
        sw_weapon = weapon;
        wrs32(actor, vt);
        wrs32(vt + 0x428, 0x123460);
        wrs32(actor + 0x68, proc);
        wrs32(proc, pvt);
        wrs32(pvt + 0x148, 0x123470);
        wrs32(pvt + 0x22c, 0x123490);
        wrs32(wi + 8, weapon);
        wrs32(pkg + 0x20, 0x12);
        wrs8(actor + 0x18d, 0);
        fme_no_disarm_companions = 0;
        assert(!fme_no_disarm_companion(actor) && !fme_no_disarm_companion(pc));
        assert(!fme_companion_weapon_broke(actor));
        fme_no_disarm_companions = 1;
        wrs8(pc + 0x18d, 1);
        assert(!fme_no_disarm_companion(actor));
        assert(fme_no_disarm_companion(pc));
        wrs8(actor + 0x18d, 1);
        assert(fme_no_disarm_companion(actor));
        assert(!fme_no_disarm_companion(0));
        sw_cc = cc;
        sw_expected_cc = cc;
        sw_cc_calls = sw_pkg_calls = sw_disarm_calls = sw_wi_calls = sw_unequip_calls = 0;
        sw_topic_calls = 0;
        assert(fme_companion_weapon_broke(actor) == 1);
        assert(sw_cc_calls == 1 && sw_disarm_calls == 1 && sw_topic_calls == 1);
        assert(sw_topic_actor == actor && sw_topic_w == 8 && sw_wi_calls == 1);
        assert(sw_unequip_calls == 1);
        static const uint32_t expect_unequip[6] = {0, 1, 0, 1, 0, 1};
        assert(sw_unequip_args[0] == weapon);
        for (int i = 1; i < 6; i++) assert(sw_unequip_args[i] == expect_unequip[i]);
        // No weapon currently equipped: still suppress disarm/topic, skip unequip.
        wrs32(wi + 8, 0);
        sw_cc_calls = sw_pkg_calls = sw_disarm_calls = sw_wi_calls = sw_unequip_calls = 0;
        sw_topic_calls = 0;
        assert(fme_companion_weapon_broke(actor) == 1);
        assert(sw_cc_calls == 1 && sw_disarm_calls == 1 && sw_topic_calls == 1);
        assert(sw_wi_calls == 1 && sw_unequip_calls == 0);
        // Source-semantics fallback when the virtual GetCombatController returns null.
        wrs32(wi + 8, weapon);
        sw_cc = 0;
        sw_expected_cc = pkg;
        sw_pkg = pkg;
        wrs8(actor + 0x104, 1);
        sw_cc_calls = sw_pkg_calls = sw_disarm_calls = sw_wi_calls = sw_unequip_calls = 0;
        sw_topic_calls = 0;
        assert(fme_companion_weapon_broke(actor) == 1);
        assert(sw_cc_calls == 1 && sw_pkg_calls == 1);
        assert(sw_disarm_calls == 1 && sw_topic_calls == 1 && sw_wi_calls == 1 && sw_unequip_calls == 1);
        // Wrong package type and no isInCombat flag skip the package path.
        wrs32(pkg + 0x20, 0x10);
        sw_disarm_calls = sw_cc_calls = sw_pkg_calls = 0;
        assert(fme_companion_weapon_broke(actor) == 1);
        assert(sw_cc_calls == 1 && sw_pkg_calls == 1 && sw_disarm_calls == 0);
        wrs8(actor + 0x104, 0);
        sw_pkg_calls = 0;
        assert(fme_companion_weapon_broke(actor) == 1 && sw_pkg_calls == 0);
        wrs32(pkg + 0x20, 0x12);
        // Non-teammate is not protected.
        fme_no_disarm_companions = 0;
        assert(!fme_companion_weapon_broke(actor));
        fme_no_disarm_companions = 1;
        wrs8(actor + 0x18d, 0);
        assert(!fme_companion_weapon_broke(actor));
        wrs8(actor + 0x18d, 1);
    }

    /* 10. Skip skill menu only when skill points are zero and perks are available. */
    {
        uint32_t menu = fixture_alloc(0xc8), vt = fixture_alloc(0x10);
        sw_menu = menu;
        wrs32(menu, vt);
        wrs32(vt + 0x0c, 0x123480);
        wrs32(0x11d9fdc, menu);
        wrs32(menu + 0x5c, 0);
        wrs32(menu + 0xc4, 1);
        sw_menu_calls = 0;
        fme_skip_skill_menu_opt = 0;
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 0);
        fme_skip_skill_menu_opt = 1;
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 1);
        wrs32(menu + 0x5c, 1);
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 1);
        wrs32(menu + 0x5c, 0);
        wrs32(menu + 0xc4, 0);
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 1);
        wrs32(menu + 0x5c, 1);
        wrs32(menu + 0xc4, 1);
        wrs32(vt + 0x0c, 0);
        fme_skip_skill_menu(menu);
        wrs32(vt + 0x0c, 0x123480);
        wrs32(menu + 0x5c, 0);
        fme_skip_skill_menu(0);
        assert(sw_menu_calls == 1);
        wrs32(menu, 0);
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 1);
        FMEInterface no_call = {.call = stewie_test_call};
        fx = &no_call;
        fme_skip_skill_menu(menu);
        fx = &api;
        assert(sw_menu_calls == 1);
        wrs32(menu, vt);
        fme_skip_skill_menu(menu);
        assert(sw_menu_calls == 2);
    }

    fme_remove_downloads = old_downloads;
    fme_no_min_companion_dist = old_min_dist;
    fme_strength_all_throwables = old_strength;
    fme_reload_jams_agility = old_jams;
    fme_agi_move_speed = old_agi_speed;
    fme_agi_move_player = old_agi_player;
    fme_agi_move_npcs = old_agi_npcs;
    fme_agi_move_mult = old_agi_mult;
    fme_hidden_frags = old_frags;
    fme_npc_limb_fall_dmg = old_fall;
    fme_no_xp_in_combat = old_xp;
    fme_combat_xp_delay_ms = old_xp_delay;
    fme_last_combat_xp_ms = old_last_xp;
    fme_no_disarm_companions = old_disarm;
    fme_skip_skill_menu_opt = old_skill;
    wrs32(0x11dea3c, old_pc);
    wrs32(0x11f63a8, old_clock);
    wrs32(0x11d9fdc, old_menu);
    heap = saved_heap;
    fx = saved;
}

/* ---- Phase 4 batch 2 Stewie Tweaks: handler fixtures ----------------------------------------- */

static uint32_t b2_water_actor, b2_water_mover, b2_water_flags;
static double b2_water_depth;
static unsigned b2_water_deep_calls;
static uint32_t b2_water_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0x1110a1) {
        assert(self == b2_water_mover && count == 0 && !args);
        return b2_water_flags;
    }
    assert(fn == 0x885560 && self == b2_water_actor && count == 2 && args);
    b2_water_deep_calls++;
    memcpy(rt_cpu()->r + 4352, &b2_water_depth, sizeof b2_water_depth);
    return 0;
}

static uint32_t b2_breath_proc;
static float b2_breath_cur, b2_breath_set;
static int b2_breath_sets, b2_breath_gets;
static uint32_t b2_breath_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    assert(self == b2_breath_proc);
    if (fn == 0x2220a1) {
        assert(count == 1 && args);
        memcpy(&b2_breath_set, args, 4);
        b2_breath_sets++;
        return 0;
    }
    assert(fn == 0x2220a2 && count == 0 && !args);
    b2_breath_gets++;
    double d_ = b2_breath_cur;
    memcpy(rt_cpu()->r + 4352, &d_, sizeof d_);
    return 0;
}

static uint32_t b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction, b2_ls_base;
static int b2_ls_reacts;
static uint32_t b2_ls_roll;
static float b2_ls_chance;
static unsigned b2_ls_react_calls, b2_ls_roll_calls, b2_ls_entry_calls;
static uint32_t b2_ls_entry_n, b2_ls_entry_args[6];
static uint32_t b2_ls_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0x9c3930) {
        assert(self == b2_ls_proj && count == 3 && args);
        assert(args[0] == b2_ls_target && args[1] == b2_ls_source && args[2] == b2_ls_faction);
        b2_ls_react_calls++;
        return (uint32_t)b2_ls_reacts;
    }
    assert(fn == 0xaa5230 && self == 0x123400 && count == 1 && args && args[0] == 100);
    b2_ls_roll_calls++;
    return b2_ls_roll;
}
static uint32_t b2_ls_call(uint32_t addr, int count, const uint32_t *args) {
    if (addr == 0x476c00) {
        assert(count == 0 && !args);
        return 0x123400;
    }
    assert(addr == 0x5e58f0 && count >= 3 && count <= 5 && args);
    assert(args[0] == 4 && args[1] == rds32(0x11dea3c) && args[2] == b2_ls_base);
    b2_ls_entry_calls++;
    b2_ls_entry_n = (uint32_t)count;
    for (int i = 0; i < count; i++) b2_ls_entry_args[i] = args[i];
    wrsf(args[count - 1], b2_ls_chance);
    return 0;
}

static uint32_t b2_rs_pc, b2_rs_weap, b2_rs_ammo, b2_rs_extra, b2_rs_ic, b2_rs_worn, b2_rs_first;
static int b2_rs_count;
static unsigned b2_rs_select_calls;
static uint32_t b2_rs_should;
static uint32_t b2_rs_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0x410220) {
        assert(count == 1 && args);
        if (self == b2_rs_pc + 0x44) {
            assert(args[0] == 0x15);
            return b2_rs_extra;
        }
        assert(self == b2_rs_worn);
        return args[0] == 0x16 ? b2_rs_worn : 0;
    }
    if (fn == 0x4c8f30) {
        assert(self == b2_rs_ic && count == 1 && args && (args[0] == b2_rs_ammo || args[0] == b2_rs_first));
        return (uint32_t)b2_rs_count;
    }
    assert(fn == 0x9462c0 && self == b2_rs_pc && count == 2 && args);
    b2_rs_select_calls++;
    b2_rs_should = args[0];
    return 0;
}

static uint32_t b2_vats_pc, b2_vats_ig, b2_vats_damage_fn;
static int b2_vats_menu_state, b2_vats_mouse_right;
static unsigned b2_vats_force_end_calls, b2_vats_unclick_calls, b2_vats_damage_calls;
static uint32_t b2_vats_damage_bits;
static void b2_vats_mouse(uint8_t out[8]) {
    memset(out, 0, 8);
    out[1] = (uint8_t)b2_vats_mouse_right;
}
static uint32_t b2_vats_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0xa24660) {
        assert(self == b2_vats_ig && count == 2 && args && args[0] == 0x0e && args[1] == 1);
        return (uint32_t)b2_vats_menu_state;
    }
    if (fn == 0x93e770) {
        assert(self == b2_vats_pc && count == 2 && args && args[0] == 2 && args[1] == 0);
        b2_vats_force_end_calls++;
        return 0;
    }
    if (fn == b2_vats_damage_fn) {
        assert(self == b2_vats_pc && count == 1 && args);
        b2_vats_damage_calls++;
        b2_vats_damage_bits = args[0];
        return 0;
    }
    assert(fn == 0x9c88a0 && self == 0x11f2250u && count == 2 && args && args[0] == 0x16);
    b2_vats_unclick_calls++;
    wrs32(0x11f2250u, 0);
    return 0;
}

static uint32_t b2_stuck_proj, b2_stuck_pc, b2_stuck_cam;
static int b2_stuck_screen;
static double b2_stuck_rot;
static unsigned b2_stuck_rot_calls, b2_stuck_kill_calls;
static uint32_t b2_stuck_this(uint32_t fn, uint32_t self, int count, const uint32_t *args) {
    if (fn == 0x3340a1) {
        assert(self == b2_stuck_pc && count == 1 && args && args[0] == 0);
        b2_stuck_rot_calls++;
        memcpy(rt_cpu()->r + 4352, &b2_stuck_rot, sizeof b2_stuck_rot);
        return 0;
    }
    if (fn == 0xa6fc50) {
        assert(self == b2_stuck_cam && count == 4 && args);
        return (uint32_t)b2_stuck_screen;
    }
    assert(fn == 0x9bc8f0 && self == b2_stuck_proj && count == 0 && !args);
    b2_stuck_kill_calls++;
    return 0;
}

static void test_vnv_stewie_batch2_handlers(void) {
    const FMEInterface *saved_fx = fx;
    uint32_t saved_heap = heap;
    uint32_t old_pc = rds32(0x11dea3c);
    int old_partial = fme_partial_reloads, old_water = fme_run_slower_water;
    int old_breath = fme_slow_breath, old_light = fme_lightstep_companions;
    int old_swap = fme_reload_no_ammo_swap, old_vats = fme_vats_exit_key;
    int old_lvl = fme_delay_levelup, old_rep = fme_delay_reputation;
    int old_stuck = fme_keep_stuck_proj, old_pascr = fme_pa_no_screen_blood;
    int old_blood = fme_armor_no_blood_decals, old_vati = fme_vats_exit_instant;
    int old_bmeter = fme_breath_meter_out;
    double old_brate = fme_breath_regain_rate, old_wade = fme_wading_mult;
    uint32_t old_recent = fme_recent_combat_ms;
    int old_under = fme_breath_underwater, old_vmp = fme_vats_menu_pressed, old_vcl = fme_vats_controller_lt;
    uint32_t old_tcl = rds8(0x11c3c0d);
    void (*old_mouse)(uint8_t *) = fme_mouse_buttons;
    uint8_t old_ep[16], old_timer[0xe0], old_input[0x30];
    memcpy(old_ep, gp(FNV_ENTRYPOINT_TABLE + 16u * 4u), 16);
    memcpy(old_timer, gp(0x11f2250u), sizeof old_timer);
    memcpy(old_input, gp(0x11f35a8u), 0x30);
    uint32_t old_sg = rds32(0x11deb7cu), old_ms = rds32(0x11f6394u + 0x14u);
    uint32_t old_sec = rds32(0x11f6394u + 0x0cu);
    uint32_t old_gmst = rds32(0x11cd158u + 4u);

    uint32_t pc = fixture_alloc(0x700);
    wrs32(0x11dea3c, pc);

    /* Water: wading penalty and the water-state cached-speed clear. */
    {
        int old_tclv = rds8(0x11c3c0d);
        FMEInterface api = {.call_this = b2_water_this};
        fx = &api;
        uint32_t vt = fixture_alloc(0x30);
        b2_water_actor = pc;
        b2_water_mover = fixture_alloc(4);
        wrs32(pc + 0x190, b2_water_mover);
        wrs32(b2_water_mover, vt);
        wrs32(vt + 0x20, 0x1110a1);
        wrs8(pc + 0x14c, 1);
        wrsf(pc + 0x38, 0.35f);
        wrs32(pc + 0x40, 0x1234);
        wrs8(0x11c3c0d, 0);
        fme_run_slower_water = 1;
        fme_wading_mult = 0.5;
        b2_water_flags = 0;
        b2_water_depth = 0.35;
        CPU cpu = {0};
        void fme_macbeth_thread_bind(CPU *, uint32_t, uint32_t);
        fme_macbeth_thread_bind(&cpu, 0, 1);
        b2_water_deep_calls = 0;
        double v = fme_water_move_speed(pc + 0xa4, 2.0);
        assert(fabs(v - 1.5) < 1e-6 && b2_water_deep_calls == 1);
        assert(fme_water_move_speed(pc + 0xa4, 0.0) == 0.0);
        assert(fme_water_move_speed(pc + 0xa4, -2.0) == 0.0);
        assert(b2_water_deep_calls == 1);
        fme_run_slower_water = 0;
        assert(fme_water_move_speed(pc + 0xa4, 2.0) == 2.0 && b2_water_deep_calls == 1);
        fme_run_slower_water = 1;
        wrs8(pc + 0x14c, 0);
        assert(fme_water_move_speed(pc + 0xa4, 2.0) == 2.0 && b2_water_deep_calls == 1);
        wrs8(pc + 0x14c, 1);
        b2_water_flags = 0x800;
        assert(fme_water_move_speed(pc + 0xa4, 2.0) == 2.0 && b2_water_deep_calls == 1);
        b2_water_flags = 0;
        wrs8(0x11c3c0d, 1);
        assert(fme_water_move_speed(pc + 0xa4, 2.0) == 2.0 && b2_water_deep_calls == 1);
        wrs8(0x11c3c0d, 0);
        wrs32(pc + 0x190, 0);
        assert(fme_water_move_speed(pc + 0xa4, 2.0) == 2.0 && b2_water_deep_calls == 1);
        wrs32(pc + 0x190, b2_water_mover);
        fme_macbeth_thread_bind(NULL, 0, 0);
        wrs8(0x11c3c0d, old_tclv);

        uint32_t actor = fixture_alloc(0x1a0), proc = fixture_alloc(8), data = fixture_alloc(0x50);
        wrs32(actor + 0x68, proc);
        wrs32(proc + 0x2c, data);
        wrs32(data + 0x44, 0xffff);
        wrs8(actor + 0x14c, 0);
        fme_water_state(actor, 1);
        assert(rds8(actor + 0x14c) == 1 && rds32(data + 0x44) == 0xcfff);
        fme_water_state(actor, 0);
        assert(rds8(actor + 0x14c) == 0 && rds32(data + 0x44) == 0xcfff);
        wrs32(data + 0x44, 0xffff);
        fme_water_state(actor, 0);
        assert(rds32(data + 0x44) == 0xffff);
        fme_water_state(0, 1);
    }

    /* Slow breath regen and the out-of-water breath meter. */
    {
        FMEInterface api = {.call_this = b2_breath_this};
        fx = &api;
        uint32_t proc = fixture_alloc(0x40), vt = fixture_alloc(0x310);
        b2_breath_proc = proc;
        wrs32(proc, vt);
        wrs32(vt + 0x2fc, 0x2220a1);
        wrs32(vt + 0x300, 0x2220a2);
        wrsf(0x11f6394u + 0x0c, 0.25f);
        fme_slow_breath = 1;
        fme_breath_regain_rate = 0.2;
        CPU cpu = {0};
        void fme_macbeth_thread_bind(CPU *, uint32_t, uint32_t);
        fme_macbeth_thread_bind(&cpu, 0, 1);
        b2_breath_gets = b2_breath_sets = 0;
        b2_breath_cur = 1.0f;
        fme_slow_breath_apply(proc, pc, 2.0f);
        assert(b2_breath_gets == 1 && b2_breath_sets == 1 && fabsf(b2_breath_set - 1.1f) < 1e-5f);
        wrs8(pc + 0x14c, 1);
        fme_breath_underwater = 1;
        b2_breath_cur = 2.0f;
        fme_slow_breath_apply(proc, pc, 2.0f);
        assert(b2_breath_sets == 1 && fme_breath_underwater == 0);
        b2_breath_cur = 1.95f;
        fme_slow_breath_apply(proc, pc, 2.0f);
        assert(b2_breath_sets == 2 && b2_breath_set == 2.0f);
        b2_breath_gets = b2_breath_sets = 0;
        fme_slow_breath_apply(proc, pc + 0x100, 1.5f);
        assert(b2_breath_gets == 0 && b2_breath_sets == 1 && b2_breath_set == 1.5f);
        fme_slow_breath = 0;
        fme_slow_breath_apply(proc, pc, 1.5f);
        assert(b2_breath_sets == 1);
        fme_slow_breath = 1;
        fme_macbeth_thread_bind(NULL, 0, 0);

        uint32_t buf = fixture_alloc(0x200), bp = buf + 0x80;
        fme_breath_underwater = 0;
        wrs8(bp - 0x11, 0);
        wrd(bp - 0x3c, 0.5);
        assert(fme_breath_show(bp) == 0);
        wrs8(bp - 0x11, 1);
        assert(fme_breath_show(bp) == 1 && fme_breath_underwater == 1);
        wrs8(bp - 0x11, 0);
        wrd(bp - 0x3c, 1.0);
        assert(fme_breath_show(bp) == 0);
        wrd(bp - 0x3c, 0.999);
        assert(fme_breath_show(bp) == 1);
    }

    /* LightStepAffectsCompanions: the mine reaction reroll. */
    {
        FMEInterface api = {.call_this = b2_ls_this, .call = b2_ls_call};
        fx = &api;
        b2_ls_proj = fixture_alloc(0x100);
        b2_ls_target = fixture_alloc(0x1a0);
        b2_ls_source = fixture_alloc(8);
        b2_ls_faction = fixture_alloc(8);
        b2_ls_base = fixture_alloc(0x20);
        wrs32(b2_ls_proj + 0x20, b2_ls_base);
        wrs8(FNV_ENTRYPOINT_TABLE + 16u * 4u + 4u, 2);   // one filter besides the actor
        wrs8(FNV_ENTRYPOINT_TABLE + 16u * 4u + 0x0cu, 0);
        fme_lightstep_companions = 1;
        wrs32(b2_ls_proj + 0xc8, 0);
        wrs8(b2_ls_target + 0x18d, 1);
        b2_ls_react_calls = b2_ls_roll_calls = b2_ls_entry_calls = 0;
        b2_ls_reacts = 0;
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 0);
        assert(b2_ls_react_calls == 1 && b2_ls_entry_calls == 0);
        b2_ls_reacts = 1;
        wrs8(b2_ls_target + 0x18d, 0);
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 1);
        assert(b2_ls_entry_calls == 0);
        wrs8(b2_ls_target + 0x18d, 1);
        wrs32(b2_ls_proj + 0xc8, 0x4000);
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 0);
        assert(b2_ls_entry_calls == 0);
        wrs32(b2_ls_proj + 0xc8, 0);
        b2_ls_chance = 50.0f;
        b2_ls_roll = 49;
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 1);
        assert(b2_ls_entry_calls == 1 && b2_ls_roll_calls == 1 && b2_ls_entry_n == 4);
        assert(b2_ls_entry_args[0] == 4 && b2_ls_entry_args[2] == b2_ls_base);
        assert(rds32(b2_ls_proj + 0xc8) == 0);
        b2_ls_roll = 50;
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 0);
        assert(rds32(b2_ls_proj + 0xc8) == 0x4000);
        wrs32(b2_ls_proj + 0xc8, 0);
        b2_ls_chance = 100.0f;
        b2_ls_roll = 100;
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 0);
        wrs32(b2_ls_proj + 0xc8, 0);
        fme_lightstep_companions = 0;
        assert(fme_lightstep_mine(b2_ls_proj, b2_ls_target, b2_ls_source, b2_ls_faction) == 0);
    }

    /* ReloadingWithNoAmmoSwapsAmmoTypes: the SelectDefaultAmmo path. */
    {
        FMEInterface api = {.call_this = b2_rs_this};
        fx = &api;
        b2_rs_pc = fixture_alloc(0x700);
        wrs8(b2_rs_pc + 4, 59);   // ACHR reference so each_worn reads its inventory
        b2_rs_weap = fixture_alloc(0x120);
        b2_rs_ammo = fixture_alloc(0x20);
        b2_rs_extra = fixture_alloc(0x10);
        b2_rs_ic = fixture_alloc(0x10);
        b2_rs_worn = fixture_alloc(0x10);
        wrs32(b2_rs_extra + 0x0c, b2_rs_ic);
        wrs8(b2_rs_ammo + 4, 41);   // TESAmmo
        wrs8(b2_rs_weap + 4, 40);   // TESObjectWEAP (for the equipped-item slot lookup)
        wrs32(b2_rs_weap + 0xa8, b2_rs_ammo);
        b2_rs_count = 1;
        wrsf(b2_rs_pc + 0xd50, 5.0f);
        wrsf(0x11cd158u + 4u, 1.0f);
        fme_reload_no_ammo_swap = 1;
        b2_rs_select_calls = 0;
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 1 && b2_rs_should == 1);
        assert(rdsf(b2_rs_pc + 0xd50) == 0.0f);
        wrsf(b2_rs_pc + 0xd50, 0.5f);
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 2 && b2_rs_should == 0);
        assert(rdsf(b2_rs_pc + 0xd50) == 0.5f);
        b2_rs_count = 0;
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 2);
        b2_rs_count = 1;
        wrs32(b2_rs_weap + 0xa8, 0);
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 3);   // a weapon with no ammo form has ammo
        wrs32(b2_rs_weap + 0xa8, b2_rs_ammo);

        // Rock-It Launcher: a list whose first item is not a TESAmmo.
        uint32_t list = fixture_alloc(0x20), first = fixture_alloc(0x10);
        b2_rs_first = first;
        wrs8(list + 4, 85);
        wrs32(list + 0x18, first);
        wrs8(first + 4, 24);
        wrs32(b2_rs_weap + 0xa8, list);
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 3);

        // A list of one TESAmmo is a normal ammo list.
        wrs8(first + 4, 41);
        wrs32(first + 0x18, 0);
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 4);
        wrs32(b2_rs_weap + 0xa8, b2_rs_ammo);

        // The option gate: with the tweak off the helper is a no-op.
        fme_reload_no_ammo_swap = 0;
        wrsf(b2_rs_pc + 0xd50, 5.0f);
        fme_reload_swap_ammo_weapon(b2_rs_pc, b2_rs_weap);
        assert(b2_rs_select_calls == 4);
    }

    /* bVatsExitKey: capture the MenuMode/LT state and the killcam update actions. */
    {
        FMEInterface api = {.call_this = b2_vats_this};
        fx = &api;
        b2_vats_pc = fixture_alloc(0x700);
        b2_vats_ig = fixture_alloc(0x1ba0);
        uint32_t vt = fixture_alloc(0x340);
        wrs32(b2_vats_pc, vt);
        b2_vats_damage_fn = 0x3330a1;
        wrs32(vt + 0x33c, b2_vats_damage_fn);
        wrs32(0x11dea3c, b2_vats_pc);
        wrs32(0x11f35ccu, b2_vats_ig);
        wrs8(0x11f35a8u + 6, 0);
        b2_vats_menu_state = 1;
        fme_vats_exit_key = 1;
        fme_vats_exit_instant = 1;
        b2_vats_mouse_right = 0;
        wrsf(b2_vats_pc + 0xe18, 0.0f);
        assert(fme_vats_exit_store(b2_vats_pc) == 0);
        assert(fme_vats_menu_pressed == 1 && fme_vats_controller_lt == 0);
        wrs8(0x11f35a8u + 6, 1);
        wrsf(b2_vats_pc + 0xe18, 0.5f);
        assert(fme_vats_exit_store(b2_vats_pc) == 1);
        assert(fme_vats_controller_lt == 1);
        b2_vats_menu_state = 0;
        assert(!fme_vats_exit_store(b2_vats_pc) || fme_vats_menu_pressed == 0);
        wrs8(0x11f35a8u + 6, 0);
        fme_mouse_buttons = b2_vats_mouse;

        // Clean camera state: no queued action, no kills.
        memset(gp(0x11f2250u), 0, 0x48);
        wrsf(b2_vats_pc + 0xe18, 0.0f);
        wrs32(0x11f2258u, 4);
        wrs16(b2_vats_ig + 0x1b92, 0);
        fme_vats_menu_pressed = 1;
        fme_vats_controller_lt = 0;
        b2_vats_force_end_calls = b2_vats_unclick_calls = b2_vats_damage_calls = 0;
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 1 && (rds16(b2_vats_ig + 0x1b92) & 8));
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 2);
        wrs32(0x11f2258u, 0);
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 2);
        wrs32(0x11f2258u, 4);
        wrsf(b2_vats_pc + 0xe18, 1.0f);
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 2);
        wrsf(b2_vats_pc + 0xe18, 0.0f);
        fme_vats_menu_pressed = 0;
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 2);
        b2_vats_mouse_right = 1;
        fme_vats_exit_callback();
        assert(b2_vats_force_end_calls == 3);
        b2_vats_mouse_right = 0;

        // Non-instant path: one VATS::Unclick empties the list.
        fme_vats_exit_instant = 0;
        wrs32(0x11f2250u, fixture_alloc(0x28));
        fme_vats_menu_pressed = 1;
        b2_vats_unclick_calls = 0;
        fme_vats_exit_callback();
        assert(b2_vats_unclick_calls == 1);
        fme_vats_menu_pressed = 0;

        // Instant path also charges the pending AP and restores Grim Reaper's Sprint kills.
        fme_vats_exit_instant = 1;
        uint32_t target = fixture_alloc(0x28);
        wrs32(0x11f2250u, target);
        wrs32(0x11f2320u, target);
        wrsf(target + 0x20, 5.0f);
        wrs8(target + 6, 0);
        wrs32(0x11f2250u + 0x10u, 1);   // camShot present
        wrs32(0x11f2250u + 0x3c, 0);
        fme_vats_menu_pressed = 1;
        fme_vats_exit_callback();
        assert(b2_vats_damage_calls == 1 && b2_vats_damage_bits == fbits(5.0f));
        fme_mouse_buttons = old_mouse;
    }

    /* DelayPostCombatLevelUp / ReputationPopup: the shared 3 s latch. */
    {
        wrs32(0x11f6394u + 0x14u, 1000);
        wrs8(pc + 0xdf0, 1);
        fme_recent_combat_ms = 0;
        assert(fme_recent_combat(pc) == 1 && fme_recent_combat_ms == 1000);
        wrs8(pc + 0xdf0, 0);
        wrs32(0x11f6394u + 0x14u, 3999);
        assert(fme_recent_combat(pc) == 1);
        wrs32(0x11f6394u + 0x14u, 4000);
        assert(fme_recent_combat(pc) == 0);
        wrs8(pc + 0xdf0, 1);
        wrs32(0x11f6394u + 0x14u, 2000);
        assert(fme_recent_combat(pc) == 1 && fme_recent_combat_ms == 2000);
        wrs8(pc + 0xdf0, 0);
        wrs32(0x11f6394u + 0x14u, 4999);
        assert(fme_recent_combat(pc) == 1);
        wrs32(0x11f6394u + 0x14u, 5000);
        assert(fme_recent_combat(pc) == 0);
        wrs32(0x11f6394u + 0x14u, 100);
        assert(fme_recent_combat(pc) == 0);   // wrap is not "recent"
    }

    /* NoDespawnVisibleStuckProjectiles. */
    {
        FMEInterface api = {.call_this = b2_stuck_this};
        fx = &api;
        b2_stuck_pc = pc;
        b2_stuck_proj = fixture_alloc(0x160);
        wrs32(0x11dea3c, b2_stuck_pc);
        wrs8(pc + 0x64b, 0);
        uint32_t vt = fixture_alloc(0x2c0);
        wrs32(pc, vt);
        wrs32(vt + 0x2bc, 0x3340a1);
        wrsf(pc + 0x30, 0.0f);
        wrsf(pc + 0x34, 0.0f);
        wrsf(b2_stuck_proj + 0x30, 0.0f);
        wrsf(b2_stuck_proj + 0x34, 10.0f);
        wrsf(b2_stuck_proj + 0x158, 0.5f);
        b2_stuck_rot = 0.0;
        b2_stuck_kill_calls = b2_stuck_rot_calls = 0;
        fme_keep_stuck_proj = 1;
        CPU cpu = {0};
        void fme_macbeth_thread_bind(CPU *, uint32_t, uint32_t);
        fme_macbeth_thread_bind(&cpu, 0, 1);
        fme_keep_stuck(b2_stuck_proj);
        assert(rdsf(b2_stuck_proj + 0x158) == 10.0f && b2_stuck_kill_calls == 0);
        assert(b2_stuck_rot_calls == 1);
        wrsf(b2_stuck_proj + 0x34, -10.0f);
        wrsf(b2_stuck_proj + 0x158, 0.5f);
        fme_keep_stuck(b2_stuck_proj);
        assert(b2_stuck_kill_calls == 1 && rdsf(b2_stuck_proj + 0x158) == 0.5f);
        fme_macbeth_thread_bind(NULL, 0, 0);

        // Third person: WorldPtToScreenPt decides.
        wrs8(pc + 0x64b, 1);
        b2_stuck_cam = fixture_alloc(0x10);
        uint32_t sg = fixture_alloc(0x10);
        wrs32(0x11deb7cu, sg);
        wrs32(sg + 0xac, b2_stuck_cam);
        b2_stuck_screen = 1;
        wrsf(b2_stuck_proj + 0x158, 0.5f);
        fme_keep_stuck(b2_stuck_proj);
        assert(rdsf(b2_stuck_proj + 0x158) == 10.0f && b2_stuck_kill_calls == 1);
        b2_stuck_screen = 0;
        wrsf(b2_stuck_proj + 0x158, 0.5f);
        fme_keep_stuck(b2_stuck_proj);
        assert(b2_stuck_kill_calls == 2 && rdsf(b2_stuck_proj + 0x158) == 0.5f);
        fme_keep_stuck_proj = 0;
        fme_keep_stuck(b2_stuck_proj);
        assert(b2_stuck_kill_calls == 2);
        wrs32(0x11deb7cu, old_sg);
    }

    /* PowerArmorPreventsScreenBlood. */
    {
        uint32_t other = fixture_alloc(0x10);
        wrs32(0x11dea3c, pc);
        assert(fme_pa_screen_blood_skip(pc, 0) == 0);
        assert(fme_pa_screen_blood_skip(pc, 1) == 1);
        assert(fme_pa_screen_blood_skip(other, 0) == 1);
        assert(fme_pa_screen_blood_skip(other, 1) == 1);
    }

    /* ArmorPreventsBloodDecals: actor, environment, weapon and the armor-penetrated flag. */
    {
        uint32_t bp = fixture_alloc(0x200) + 0x100;
        uint32_t ebx = fixture_alloc(0x10);
        uint32_t hit = fixture_alloc(0x60);
        wrs32(ebx + 0x0c, hit);
        wrs32(bp - 0x98, 1);
        wrs32(bp - 0x78, 6);
        wrs32(bp - 0x8c, 0xdeadbeef);
        wrs32(hit + 0x58, 0);
        assert(fme_armor_blood_skip(bp, ebx) == 1 && rds32(bp - 0x8c) == 0);
        wrs32(bp - 0x8c, 0xdeadbeef);
        wrs32(hit + 0x58, 0x80000000);
        assert(fme_armor_blood_skip(bp, ebx) == 0 && rds32(bp - 0x8c) == 0xdeadbeef);
        wrs32(bp - 0x78, 5);
        wrs32(hit + 0x58, 0);
        assert(fme_armor_blood_skip(bp, ebx) == 0);
        wrs32(bp - 0x98, 0);
        assert(fme_armor_blood_skip(bp, ebx) == 1);
        assert(fme_armor_blood_env_skip(ebx) == 1);
        wrs32(hit + 0x58, 0x80000000);
        assert(fme_armor_blood_env_skip(ebx) == 0);
        assert(fme_armor_blood_weapon_skip(6, hit) == 0);
        wrs32(hit + 0x58, 0);
        assert(fme_armor_blood_weapon_skip(6, hit) == 1);
        assert(fme_armor_blood_weapon_skip(5, hit) == 0);
        wrs32(hit + 0x58, 0);
        wrsf(hit + 0x14, 5.0f);
        wrs8(hit + 0x5b, 0);
        assert(fme_armor_penetrated(4.0f, hit) == 0);
        assert(rds8(hit + 0x5b) == 0 && rdsf(hit + 0x14) == 5.0f);
        assert(fme_armor_penetrated(5.0f, hit) == 0);
        assert(fme_armor_penetrated(6.0f, hit) == 1);
        assert(rds8(hit + 0x5b) == 0x80 && rdsf(hit + 0x14) == 6.0f);
        assert(rds32(hit + 0x58) == 0x80000000);
    }

    wrs32(0x11dea3c, old_pc);
    wrs8(0x11c3c0d, (uint8_t)old_tcl);
    fme_mouse_buttons = old_mouse;
    fme_partial_reloads = old_partial;
    fme_run_slower_water = old_water;
    fme_slow_breath = old_breath;
    fme_lightstep_companions = old_light;
    fme_reload_no_ammo_swap = old_swap;
    fme_vats_exit_key = old_vats;
    fme_delay_levelup = old_lvl;
    fme_delay_reputation = old_rep;
    fme_keep_stuck_proj = old_stuck;
    fme_pa_no_screen_blood = old_pascr;
    fme_armor_no_blood_decals = old_blood;
    fme_vats_exit_instant = old_vati;
    fme_breath_meter_out = old_bmeter;
    fme_breath_regain_rate = old_brate;
    fme_wading_mult = old_wade;
    fme_recent_combat_ms = old_recent;
    fme_breath_underwater = old_under;
    fme_vats_menu_pressed = old_vmp;
    fme_vats_controller_lt = old_vcl;
    memcpy(gp(FNV_ENTRYPOINT_TABLE + 16u * 4u), old_ep, 16);
    memcpy(gp(0x11f2250u), old_timer, sizeof old_timer);
    memcpy(gp(0x11f35a8u), old_input, 0x30);
    wrs32(0x11deb7cu, old_sg);
    wrs32(0x11f6394u + 0x14u, old_ms);
    wrs32(0x11f6394u + 0x0cu, old_sec);
    wrs32(0x11cd158u + 4u, old_gmst);
    heap = saved_heap;
    fx = saved_fx;
}

static void test_vnv_phase4_engine_gameplay(void) {
    const FMEInterface *old_fx = fx;
    char old_rt[1024];
    snprintf(old_rt, sizeof old_rt, "%s", rt_game_dir);
    extern char vfs_test_root[1024];
    char old_vfs[1024];
    snprintf(old_vfs, sizeof old_vfs, "%s", vfs_test_root);
    uint32_t old_dh = rds32(0x011c3f2cu);
    uint32_t old_pc = rds32(0x11dea3c), old_scene = rds32(0x11dea0c);
    int old_phase4_loaded = early_phase4_loaded;
    int old_merges = n_hnvse_merges;
    int old_ignore = fme_jip_ignore_dtdr, old_proj = fme_jip_proj_impact_dmg;
    int old_muzzle = fme_jg_no_muzzle_cooldown;
    int old_wa = fme_weightless_worn_armor, old_wp = fme_weightless_worn_pa;
    int old_nd = fme_npc_diff_fix, old_skip = fme_skip_intro_video;
    int old_shift = fme_vats_shift_filter, old_hide = fme_vats_hide_friendly;
    uint32_t old_mask = fme_killcam_mask;
    int old_crouch = fme_crouch_equip, old_burst = fme_burst_casings, old_npc = fme_npc_casings;
    int old_follow = fme_vats_stop_follow, old_stop = fme_vats_stop_burst, old_disarm = fme_vats_dequeue_disarm;
    int old_pm = fme_player_melee_no_scale, old_pr = fme_player_ranged_no_scale;
    int old_kx = fme_itr_kill_actor_xp_fix, old_los = fme_itr_los_crash_fix;
    int old_sm = fme_itr_slowmo_physics_fix;
    int old_vp = fme_itr_vats_projectile_fix, old_ad = fme_itr_armor_dtdr_fix;
    int old_ct = fme_itr_combat_item_timer_fix;
    int old_ss = fme_itr_save_size, old_lk = fme_itr_lockpick_karma;
    int old_dp = fme_itr_door_pinch, old_do = fme_itr_door_ownership, old_mr = fme_itr_music_reset;
    int old_dg = fme_itr_detection_guard, old_pg = fme_itr_pathing_guard;
    int old_ng = fme_itr_navmesh_guard, old_hg = fme_itr_havok_guard;
    int old_blend = fme_third_person_aim_blend, old_hnvse = fme_hnvse_merge_regions;
    int old_downloads = fme_remove_downloads, old_min_dist = fme_no_min_companion_dist;
    int old_strength = fme_strength_all_throwables, old_jams = fme_reload_jams_agility;
    int old_agi_speed = fme_agi_move_speed, old_agi_player = fme_agi_move_player;
    int old_agi_npcs = fme_agi_move_npcs, old_frags = fme_hidden_frags;
    int old_fall = fme_npc_limb_fall_dmg, old_xp = fme_no_xp_in_combat;
    int old_no_disarm = fme_no_disarm_companions, old_skill = fme_skip_skill_menu_opt;
    double old_agi_mult = fme_agi_move_mult;
    uint32_t old_xp_delay = fme_combat_xp_delay_ms, old_last_xp = fme_last_combat_xp_ms;
    int old_b2_partial = fme_partial_reloads, old_b2_water = fme_run_slower_water;
    int old_b2_breath = fme_slow_breath, old_b2_light = fme_lightstep_companions;
    int old_b2_swap = fme_reload_no_ammo_swap, old_b2_vats = fme_vats_exit_key;
    int old_b2_lvl = fme_delay_levelup, old_b2_rep = fme_delay_reputation;
    int old_b2_stuck = fme_keep_stuck_proj, old_b2_pascr = fme_pa_no_screen_blood;
    int old_b2_blood = fme_armor_no_blood_decals, old_b2_vati = fme_vats_exit_instant;
    int old_b2_bmeter = fme_breath_meter_out;
    double old_b2_brate = fme_breath_regain_rate, old_b2_wade = fme_wading_mult;
    uint32_t old_b2_recent = fme_recent_combat_ms;
    int old_b2_under = fme_breath_underwater, old_b2_vmp = fme_vats_menu_pressed;
    int old_b2_vcl = fme_vats_controller_lt;
    test_vnv_itr_handlers();
    test_vnv_jip_jg_handlers();
    test_vnv_stewie_fixes_handlers();
    test_vnv_stewie_batch2_handlers();
    FMEInterface api = {.log = fixture_log, .extract_args = fixture_args};
    fx = &api;
    early_phase4_loaded = 1;
    uint32_t pc = fixture_alloc(0x700);

    /* (a) hNVSE bMergeRegionLists: merge XCLR region lists from the old list into the new. */
    {
        FMEInterface merge_api = {.call_this = p4_merge_this};
        fx = &merge_api;
        uint32_t extra_list = fixture_alloc(16);
        uint32_t new_list = fixture_alloc(16);
        uint32_t old_list = fixture_alloc(32);
        uint32_t ex = fixture_alloc(16);
        uint32_t r1 = fixture_alloc(4), r2 = fixture_alloc(4);
        wrs32(ex + 0x0c, old_list);
        wrs32(old_list + 4, r1);
        wrs32(old_list + 8, old_list + 12);
        wrs32(old_list + 12, r2);
        wrs32(old_list + 16, 0);
        p4_merge_ex = ex;
        p4_merge_extra = extra_list;
        p4_merge_new = new_list;
        p4_merge_added_n = p4_merge_get_calls = p4_merge_add_calls = 0;
        int merges0 = n_hnvse_merges;
        fme_hnvse_merge_regions = 0;
        fme_hnvse_merge_xclr(extra_list, new_list);
        assert(p4_merge_added_n == 0 && p4_merge_get_calls == 0 && n_hnvse_merges == merges0);
        fme_hnvse_merge_regions = 1;
        fme_hnvse_merge_xclr(extra_list, new_list);
        assert(p4_merge_get_calls == 1 && p4_merge_added_n == 2);
        assert(p4_merge_added[0] == r1 && p4_merge_added[1] == r2);
        assert(n_hnvse_merges == merges0 + 1);
        p4_merge_added_n = p4_merge_get_calls = p4_merge_add_calls = 0;
        wrs32(ex + 0x0c, new_list);
        fme_hnvse_merge_xclr(extra_list, new_list);
        assert(p4_merge_get_calls == 1 && p4_merge_added_n == 0 && n_hnvse_merges == merges0 + 1);
        p4_merge_get_calls = 0;
        fme_hnvse_merge_xclr(0, new_list);
        assert(p4_merge_get_calls == 0);
    }

    /* (b) ThirdPersonAimFix iBlend: blend 1st/3rd person aim toward the camera rotation. */
    {
        FMEInterface aim_api = {.call_this = p4_aim_this};
        fx = &aim_api;
        uint32_t yaw = fixture_alloc(4), pitch = fixture_alloc(4);
        wrs32(0x11dea3c, pc);
        wrs8(pc + 0x64b, 1);
        p4_vats_mode = 0;
        p4_vats_calls = 0;
        fme_third_person_aim_blend = 0;
        wrsf(pc + 0x2c, 1.0f);
        wrsf(pc + 0x6e4, 0.5f);
        wrsf(pc + 0x24, -0.4f);
        wrsf(yaw, 0.25f);
        wrsf(pitch, 0.6f);
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(rdsf(yaw) == 0.25f && rdsf(pitch) == 0.6f && p4_vats_calls == 0);
        fme_third_person_aim_blend = 100;
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(fabsf(rdsf(yaw) - 1.5f) < 1e-5f);
        assert(fabsf(rdsf(pitch) + 0.4f) < 1e-5f);
        assert(p4_vats_calls == 1);
        // Wrapping across +/- pi.
        wrsf(pc + 0x2c, -3.1f);
        wrsf(pc + 0x6e4, 0.0f);
        wrsf(pc + 0x24, 0.0f);
        wrsf(yaw, 3.1f);
        wrsf(pitch, 0.0f);
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(fabsf(rdsf(yaw) - 3.1831853f) < 1e-4f);
        assert(fabsf(rdsf(pitch)) < 1e-5f);
        // Midpoint blend.
        wrsf(pc + 0x2c, 1.0f);
        wrsf(pc + 0x6e4, 0.0f);
        wrsf(pc + 0x24, -0.2f);
        wrsf(yaw, 0.2f);
        wrsf(pitch, 0.4f);
        fme_third_person_aim_blend = 50;
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(fabsf(rdsf(yaw) - 0.6f) < 1e-5f);
        assert(fabsf(rdsf(pitch) - 0.1f) < 1e-5f);
        // First person: no blend, no VATS query.
        fme_third_person_aim_blend = 100;
        wrs8(pc + 0x64b, 0);
        wrsf(yaw, 0.2f);
        wrsf(pitch, 0.4f);
        unsigned calls = p4_vats_calls;
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(rdsf(yaw) == 0.2f && rdsf(pitch) == 0.4f && p4_vats_calls == calls);
        wrs8(pc + 0x64b, 1);
        // Non-player shooter.
        uint32_t other = fixture_alloc(0x10);
        fme_third_person_aim_fix(other, yaw, pitch);
        assert(rdsf(yaw) == 0.2f && rdsf(pitch) == 0.4f && p4_vats_calls == calls);
        // VATS playback mode 4.
        p4_vats_mode = 4;
        fme_third_person_aim_fix(pc, yaw, pitch);
        assert(rdsf(yaw) == 0.2f && rdsf(pitch) == 0.4f && p4_vats_calls == calls + 1);
    }

    /* (c) JIP LN bIgnoreDTDRFix. */
    {
        uint32_t hit = fixture_alloc(0x40), weap = fixture_alloc(0x110);
        wrs32(hit + 0x30, weap);
        wrs8(weap + 0x100, 0x08);
        fme_jip_ignore_dtdr = 0;
        assert(!fme_hit_ignores_dtdr(hit));
        fme_jip_ignore_dtdr = 1;
        assert(fme_hit_ignores_dtdr(hit));
        wrs8(weap + 0x100, 0x00);
        assert(!fme_hit_ignores_dtdr(hit));
        assert(!fme_hit_ignores_dtdr(0));
    }

    /* (d) Stewie bWeightlessWornArmor / bWeightlessWornPowerArmor. */
    {
        uint32_t armor = fixture_alloc(0x80), pa = fixture_alloc(0x80);
        wrs8(armor + 0x78, 0x00);
        wrs8(pa + 0x78, 0x20);
        fme_weightless_worn_armor = 0;
        fme_weightless_worn_pa = 0;
        assert(!fme_worn_armor_weightless(armor));
        assert(!fme_worn_armor_weightless(pa));
        fme_weightless_worn_armor = 1;
        assert(fme_worn_armor_weightless(armor));
        assert(fme_worn_armor_weightless(pa));
        fme_weightless_worn_armor = 0;
        fme_weightless_worn_pa = 1;
        assert(!fme_worn_armor_weightless(armor));
        assert(fme_worn_armor_weightless(pa));
        assert(!fme_worn_armor_weightless(0));
    }

    /* (e) Stewie bDifficultyDoesntAffectNPCToNPCDamage. */
    {
        FMEInterface diff_api = {.call_this = p4_diff_this};
        fx = &diff_api;
        uint32_t npc = fixture_alloc(0x20), teammate = fixture_alloc(0x20);
        uint32_t vt1 = fixture_alloc(0x370), vt2 = fixture_alloc(0x370);
        wrs32(0x11dea3c, pc);
        wrs32(npc, vt1);
        wrs32(vt1 + 0x360, 0);
        p4_team_fn = 0x123460;
        p4_team_attacker = teammate;
        wrs32(teammate, vt2);
        wrs32(vt2 + 0x360, p4_team_fn);
        fme_npc_diff_fix = 1;
        assert(fme_skip_npc_difficulty(0, npc) == 1);
        assert(fme_skip_npc_difficulty(1, npc) == 0);
        assert(fme_skip_npc_difficulty(0, pc) == 0);
        assert(fme_skip_npc_difficulty(0, 0) == 0);
        p4_team_calls = 0;
        p4_team_ret = 1;
        assert(fme_skip_npc_difficulty(0, teammate) == 0);
        assert(p4_team_calls == 1);
        p4_team_ret = 0;
        assert(fme_skip_npc_difficulty(0, teammate) == 1);
        assert(p4_team_calls == 2);
        fme_npc_diff_fix = 0;
        assert(fme_skip_npc_difficulty(0, npc) == 0);
    }

    test_vnv_combat();
    test_vnv_combat_fixes();

    /* (e2) Stewie player damage scaling flags. */
    {
        uint32_t npc = fixture_alloc(0x10);
        wrs32(0x11dea3c, pc);
        fme_player_melee_no_scale = 0;
        fme_player_ranged_no_scale = 0;
        assert(!fme_ignore_player_damage_scale(pc, 1));
        assert(!fme_ignore_player_damage_scale(pc, 0));
        fme_player_melee_no_scale = 1;
        assert(fme_ignore_player_damage_scale(pc, 1));
        assert(!fme_ignore_player_damage_scale(pc, 0));
        assert(!fme_ignore_player_damage_scale(npc, 1));
        assert(!fme_ignore_player_damage_scale(0, 1));
        fme_player_melee_no_scale = 0;
        fme_player_ranged_no_scale = 1;
        assert(!fme_ignore_player_damage_scale(pc, 1));
        assert(fme_ignore_player_damage_scale(pc, 0));
        assert(!fme_ignore_player_damage_scale(npc, 0));
        assert(!fme_ignore_player_damage_scale(0, 0));
        fme_player_ranged_no_scale = 0;
    }

    /* (f) itr bKillActorXPFix. */
    {
        uint32_t target = fixture_alloc(0x120);
        wrs32(0x11dea3c, pc);
        fme_itr_kill_actor_xp_fix = 1;
        wrs32(target + 0x108, 2);
        assert(fme_itr_skip_kill_xp(target) == 1);
        wrs32(target + 0x108, 1);
        assert(fme_itr_skip_kill_xp(target) == 1);
        wrs32(target + 0x108, 0);
        assert(fme_itr_skip_kill_xp(target) == 0);
        assert(fme_itr_skip_kill_xp(pc) == 1);
        fme_itr_kill_actor_xp_fix = 0;
        wrs32(target + 0x108, 2);
        assert(fme_itr_skip_kill_xp(target) == 0);
        assert(fme_itr_skip_kill_xp(0) == 0);
    }

    /* (g) itr bGetLineOfSightCrashFix. */
    {
        uint32_t scene = fixture_alloc(4), proc = fixture_alloc(4);
        uint32_t a = fixture_alloc(0x70), b = fixture_alloc(0x70);
        uint32_t cell1 = fixture_alloc(4), cell2 = fixture_alloc(4);
        wrs32(0x11dea3c, pc);
        wrs32(pc + 0x40, cell1);
        wrs32(pc + 0x68, proc);
        wrs32(0x11dea0c, scene);
        wrs32(a + 0x40, cell1);
        wrs32(a + 0x68, proc);
        wrs32(b + 0x40, cell2);
        fme_itr_los_crash_fix = 1;
        assert(fme_itr_los_unsafe(a, b) == 0);
        assert(fme_itr_los_unsafe(pc, b) == 0);
        wrs32(b + 0x40, 0);
        assert(fme_itr_los_unsafe(a, b) == 1);
        wrs32(b + 0x40, cell2);
        wrs32(0x11dea0c, 0);
        assert(fme_itr_los_unsafe(pc, b) == 1);
        wrs32(0x11dea0c, scene);
        wrs32(a + 0x68, 0);
        assert(fme_itr_los_unsafe(a, b) == 1);
        wrs32(a + 0x68, proc);
        assert(fme_itr_los_unsafe(0, b) == 1);
        assert(fme_itr_los_unsafe(a, 0) == 1);
        fme_itr_los_crash_fix = 0;
        wrs32(a + 0x68, 0);
        assert(fme_itr_los_unsafe(a, b) == 0);
    }

    /* (h) INI loading through a temporary game directory. */
    {
        fx = &api;
        const char *td = getenv("TMPDIR");
        if (!td || !td[0]) td = "/tmp";
        char tmp[512];
        snprintf(tmp, sizeof tmp, "%s/fmevnv4XXXXXX", td);
        assert(mkdtemp(tmp));
        snprintf(rt_game_dir, sizeof rt_game_dir, "%s", tmp);
        snprintf(vfs_test_root, sizeof vfs_test_root, "%s", tmp);
        char dir[1700], path[1700];
        snprintf(dir, sizeof dir, "%s/Data/NVSE/Plugins", tmp);
        mkdir_p(dir);
        snprintf(dir, sizeof dir, "%s/Data/Config", tmp);
        mkdir_p(dir);
        snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/hNVSE.ini", tmp);
        write_text_file(path, "[Main]\nbMergeRegionLists=1\n");
        snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/nvse_stewie_tweaks.ini", tmp);
        write_text_file(path,
                        "[Tweaks]\nbSkipIntroVideo=1\nbWeightlessWornArmor=1\n"
                        "bWeightlessWornPowerArmor=1\nbDifficultyDoesntAffectNPCToNPCDamage=1\n"
                        "bShiftIgnoresFriendlyVATS=1\nbHideCrosshairInKillcams=1\nbHideHealthbarInKillcams=1\n"
                        "bCrouchWhileEquippingWeapons=1\nbAmmoBurstCaseCountFix=1\nbNPCsEarnAmmoCasings=1\n"
                        "bVATSStopFollowingDeadTargets=1\nbVATSStopBurstIfTargetDead=1\nbVATSDequeueWeaponShotsOnDisarm=1\n"
                        "bPlayerMeleeDamageIgnoresScale=1\nbPlayerNonMeleeDamageIgnoresScale=1\n"
                        "bInstantContinueButton=1\nbSkipLoadSaveConfirmationPrompt=1\nbFasterTitleMenu=1\n"
                        "bNoPlayerNameLimit=1\nbNoLockEncounterZoneLevels=1\nbLeftAndRightCancelEachOther=1\n"
                        "bFasterSleepWait=1\nbRemoveDownloadsButton=1\nbNoMinCompanionMapDistance=1\n"
                        "bStrengthAffectsAllThrowables=1\nbReloadJamsAffectedByAgility=1\n"
                        "bAgilityScalesMovementSpeed=1\nbHiddenFragsFix=1\nbNPCsTakeLimbFallDamage=1\n"
                        "bNoXPBarInCombat=1\nbNoDisarmCompanions=1\nbSkipSkillMenuIfNoPointsToAssign=1\n"
                        "bPartialReloads=1\nbRunSlowerInWater=1\nbSlowBreathRegen=1\n"
                        "bLightStepAffectsCompanions=1\nbReloadingWithNoAmmoSwapsAmmoTypes=1\n"
                        "bVatsExitKey=1\nbDelayPostCombatLevelUp=1\nbDelayPostCombatReputationPopup=1\n"
                        "bNoDespawnVisibleStuckProjectiles=1\nbPowerArmorPreventsScreenBlood=1\n"
                        "bArmorPreventsBloodDecals=1\n"
                        "[Sleep Wait]\niWaitTimeMS=300\nbDontScaleWithTimescale=1\n"
                        "[Skip Load Confirmation]\nbMainMenuOnly=1\n[Faster Main Menu]\nbSkipLoadScreenWait=1\n"
                        "[VATS]\nbHideFriendliesByDefault=1\n"
                        "[VATS Exit Key]\nbInstantEnd=1\n"
                        "[Water Scales Movement Speed]\nfWadingMovementMult=0.35\n"
                        "[Water Breath]\nfBreathRegainRate=0.15\nbShowBreathMeterOutOfWater=1\n"
                        "[Agility Scales Movement Speed]\nbPlayer=1\nbNPCs=1\nfAgilityMovementSpeedMult=0.02\n"
                        "[Combat XP]\niCombatXPDelayMS=3000\n");
        snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/jip_nvse.ini", tmp);
        write_text_file(path, "[GamePatches]\nbIgnoreDTDRFix=1\nbProjImpactDmgFix=1\n");
        snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/JohnnyGuitar.ini", tmp);
        write_text_file(path, "[MAIN]\nbNoMuzzleFlashCooldown=1\n");
        snprintf(path, sizeof path, "%s/Data/Config/itr-nvse.ini", tmp);
        write_text_file(path,
                        "[Tweaks]\nbKillActorXPFix=1\nbGetLineOfSightCrashFix=1\n"
                        "bSlowMotionPhysicsFix=1\nbVATSProjectileFix=1\n"
                        "bArmorDTDRFix=1\nbCombatItemTimerFix=1\n"
                        "bAltTabMute=1\nbSaveFileSize=1\nbLockpickOwnerKarmaFix=1\n"
                        "bDoorPinchFix=1\nbDoorPackageOwnershipFix=1\nbMusicResetOnLoad=1\n"
                        "bDetectionFollowerCrashFix=1\nbPathingNullActorFix=1\n"
                        "bNavMeshInfoCrashFix=1\nbInitHavokCrashFix=1\n");
        const char *clear_names[] = {
            "../NVSE/Plugins/hNVSE.ini", "../NVSE/Plugins/nvse_stewie_tweaks.ini",
            "../NVSE/Plugins/JohnnyGuitar.ini", "itr-nvse.ini", "MacBethVNV.ini",
            "../NVSE/Plugins/HighResLocalMaps.ini", "../NVSE/Plugins/FART.ini",
            "../NVSE/Plugins/LOD Fixes.ini", "ThirdPersonAimFix.ini",
            "../NVSE/Plugins/MoonlightNVSE.ini", "../NVSE/Plugins/ShowOffNVSE.ini",
            "../NVSE/Plugins/CloudUpgrade.ini", "../NVSE/Plugins/BetterCaravan.ini",
            "../NVSE/Plugins/DiaMoveNVSE.ini", "../NVSE/Plugins/improved_console.ini",
            "../NVSE/Plugins/NVTF.ini",
        };
        for (size_t i = 0; i < sizeof clear_names / sizeof clear_names[0]; i++)
            fme_clear_ini(clear_names[i]);
        fme_hnvse_merge_regions = 0;
        fme_skip_intro_video = 0;
        fme_weightless_worn_armor = fme_weightless_worn_pa = fme_npc_diff_fix = 0;
        fme_player_melee_no_scale = fme_player_ranged_no_scale = 0;
        fme_vats_shift_filter = fme_vats_hide_friendly = fme_killcam_mask = 0;
        fme_crouch_equip = fme_burst_casings = fme_npc_casings = 0;
        fme_vats_stop_follow = fme_vats_stop_burst = fme_vats_dequeue_disarm = 0;
        fme_jip_ignore_dtdr = fme_jip_proj_impact_dmg = fme_jg_no_muzzle_cooldown = 0;
        fme_itr_kill_actor_xp_fix = fme_itr_los_crash_fix = fme_itr_slowmo_physics_fix = 0;
        fme_itr_vats_projectile_fix = fme_itr_armor_dtdr_fix = fme_itr_combat_item_timer_fix = 0;
        fme_itr_save_size = fme_itr_lockpick_karma = fme_itr_door_pinch = 0;
        fme_itr_door_ownership = fme_itr_music_reset = fme_itr_detection_guard = 0;
        fme_itr_pathing_guard = fme_itr_navmesh_guard = fme_itr_havok_guard = 0;
        fme_third_person_aim_blend = -1;
        early_phase4_loaded = 0;
        early_render_loaded = 0;
        opt_patches_loaded = 0;
        n_opt_patches = 0;
        jg_patches_loaded = 0;
        memset(jg_patch, 0, sizeof jg_patch);
        stewie_overrides_loaded = 0;
        wrs32(0x011c3f2cu, 0);
        assert(fme_early_skip_intro() == 1);
        assert(fme_skip_intro_video == 1 && fme_hnvse_merge_regions == 1);
        assert(early_phase4_loaded == 1);
        fme_hnvse_merge_regions = 0;
        fme_skip_intro_video = 0;
        fme_weightless_worn_armor = fme_weightless_worn_pa = fme_npc_diff_fix = 0;
        fme_player_melee_no_scale = fme_player_ranged_no_scale = 0;
        fme_vats_shift_filter = fme_vats_hide_friendly = fme_killcam_mask = 0;
        fme_crouch_equip = fme_burst_casings = fme_npc_casings = 0;
        fme_vats_stop_follow = fme_vats_stop_burst = fme_vats_dequeue_disarm = 0;
        fme_jip_ignore_dtdr = fme_jip_proj_impact_dmg = fme_jg_no_muzzle_cooldown = 0;
        fme_itr_kill_actor_xp_fix = fme_itr_los_crash_fix = fme_itr_slowmo_physics_fix = 0;
        fme_itr_vats_projectile_fix = fme_itr_armor_dtdr_fix = fme_itr_combat_item_timer_fix = 0;
        fme_itr_save_size = fme_itr_lockpick_karma = fme_itr_door_pinch = 0;
        fme_itr_door_ownership = fme_itr_music_reset = fme_itr_detection_guard = 0;
        fme_itr_pathing_guard = fme_itr_navmesh_guard = fme_itr_havok_guard = 0;
        fme_third_person_aim_blend = -1;
        fme_remove_downloads = fme_no_min_companion_dist = fme_strength_all_throwables = 0;
        fme_reload_jams_agility = fme_npc_limb_fall_dmg = fme_hidden_frags = 0;
        fme_no_xp_in_combat = fme_no_disarm_companions = fme_skip_skill_menu_opt = 0;
        fme_agi_move_speed = fme_agi_move_player = fme_agi_move_npcs = 0;
        fme_agi_move_mult = 0;
        fme_combat_xp_delay_ms = fme_last_combat_xp_ms = 0;
        fme_partial_reloads = fme_run_slower_water = fme_slow_breath = fme_lightstep_companions = 0;
        fme_reload_no_ammo_swap = fme_vats_exit_key = fme_delay_levelup = fme_delay_reputation = 0;
        fme_keep_stuck_proj = fme_pa_no_screen_blood = fme_armor_no_blood_decals = 0;
        fme_vats_exit_instant = fme_breath_meter_out = 0;
        fme_breath_regain_rate = fme_wading_mult = 0;
        early_phase4_loaded = 0;
        early_render_loaded = 0;
        opt_patches_loaded = 0;
        n_opt_patches = 0;
        jg_patches_loaded = 0;
        memset(jg_patch, 0, sizeof jg_patch);
        stewie_overrides_loaded = 0;
        for (size_t i = 0; i < sizeof clear_names / sizeof clear_names[0]; i++)
            fme_clear_ini(clear_names[i]);
        fme_load_native_fixes();
        assert(fme_hnvse_merge_regions == 1);
        assert(fme_skip_intro_video == 1);
        assert(fme_weightless_worn_armor == 1 && fme_weightless_worn_pa == 1);
        assert(fme_npc_diff_fix == 1);
        assert(fme_vats_shift_filter && fme_vats_hide_friendly && fme_killcam_mask == 0x48);
        assert(fme_crouch_equip && fme_burst_casings && fme_npc_casings);
        assert(fme_vats_stop_follow && fme_vats_stop_burst && fme_vats_dequeue_disarm);
        assert(fme_player_melee_no_scale == 1 && fme_player_ranged_no_scale == 1);
        assert(fme_remove_downloads == 1 && fme_no_min_companion_dist == 1 &&
               fme_strength_all_throwables == 1 && fme_reload_jams_agility == 1);
        assert(fme_agi_move_speed == 1 && fme_agi_move_player == 1 && fme_agi_move_npcs == 1 &&
               fabs(fme_agi_move_mult - 0.02) < 1e-9);
        assert(fme_hidden_frags == 1 && fme_npc_limb_fall_dmg == 1 && fme_no_xp_in_combat == 1 &&
               fme_combat_xp_delay_ms == 3000 && fme_no_disarm_companions == 1 &&
               fme_skip_skill_menu_opt == 1);
        assert(fme_partial_reloads == 1 && fme_run_slower_water == 1 && fme_slow_breath == 1 &&
               fme_lightstep_companions == 1 && fme_reload_no_ammo_swap == 1 && fme_vats_exit_key == 1 &&
               fme_delay_levelup == 1 && fme_delay_reputation == 1 && fme_keep_stuck_proj == 1 &&
               fme_pa_no_screen_blood == 1 && fme_armor_no_blood_decals == 1);
        assert(fme_vats_exit_instant == 1 && fabs(fme_wading_mult - 0.35) < 1e-9 &&
               fabs(fme_breath_regain_rate - 0.15) < 1e-9 && fme_breath_meter_out == 1);
        assert(fme_jip_ignore_dtdr == 1);
        assert(fme_jip_proj_impact_dmg == 1);
        test_vnv_menu_options();
        assert(fme_jg_no_muzzle_cooldown == 1);
        assert(fme_itr_kill_actor_xp_fix == 1 && fme_itr_los_crash_fix == 1 &&
               fme_itr_slowmo_physics_fix == 1);
        assert(fme_itr_vats_projectile_fix == 1 && fme_itr_armor_dtdr_fix == 1 &&
               fme_itr_combat_item_timer_fix == 1);
        assert(fme_itr_save_size == 1 && fme_itr_lockpick_karma == 1 &&
               fme_itr_door_pinch == 1 && fme_itr_door_ownership == 1 && fme_itr_music_reset == 1 &&
               fme_itr_detection_guard == 1 && fme_itr_pathing_guard == 1 &&
               fme_itr_navmesh_guard == 1 && fme_itr_havok_guard == 1);
        assert(early_phase4_loaded == 1);
        FMECall call = {.this_obj = 0x30000};
        double r = 0;
        memset(args_fixture, 0, sizeof args_fixture);
        strcpy(args_fixture[0].s, "bIgnoreDTDRFix");
        args_fixture[1].u = 0;
        c_setoptionalpatch(&call, &r);
        assert(r == 1 && fme_jip_ignore_dtdr == 0);
        args_fixture[1].u = 1;
        c_setoptionalpatch(&call, &r);
        assert(r == 1 && fme_jip_ignore_dtdr == 1);
        memset(args_fixture, 0, sizeof args_fixture);
        strcpy(args_fixture[0].s, "bprojimpactdmgfix");
        args_fixture[1].u = 0;
        c_setoptionalpatch(&call, &r);
        assert(r == 1 && fme_jip_proj_impact_dmg == 0 && fme_opt_patch("bProjImpactDmgFix") == 0);
        strcpy(args_fixture[0].s, "BPROJIMPACTDMGFIX");
        args_fixture[1].u = 1;
        c_setoptionalpatch(&call, &r);
        assert(r == 1 && fme_jip_proj_impact_dmg == 1 && fme_opt_patch("bProjImpactDmgFix") == 1);
        snprintf(path, sizeof path, "%s/Data/Config/itr-nvse.ini", tmp);
        write_text_file(path,
                        "[Tweaks]\nbVATSProjectileFix=0\nbArmorDTDRFix=0\n"
                        "bCombatItemTimerFix=0\n");
        fme_reload_itr();
        assert(fme_itr_vats_projectile_fix == 0 && fme_itr_armor_dtdr_fix == 0 &&
               fme_itr_combat_item_timer_fix == 0);
        assert(fme_itr_save_size == 0 && fme_itr_lockpick_karma == 0 &&
               fme_itr_door_pinch == 0 && fme_itr_door_ownership == 0 && fme_itr_music_reset == 0 &&
               fme_itr_detection_guard == 0 && fme_itr_pathing_guard == 0 &&
               fme_itr_navmesh_guard == 0 && fme_itr_havok_guard == 0);
        // Batch 2 sub-section defaults (bInstantEnd=1, fWadingMovementMult=0.4,
        // fBreathRegainRate=0.20, bShowBreathMeterOutOfWater=1) with the main switches on.
        snprintf(path, sizeof path, "%s/Data/NVSE/Plugins/nvse_stewie_tweaks.ini", tmp);
        write_text_file(path,
                        "[Tweaks]\nbPartialReloads=1\nbRunSlowerInWater=1\nbSlowBreathRegen=1\n"
                        "bLightStepAffectsCompanions=1\nbReloadingWithNoAmmoSwapsAmmoTypes=1\n"
                        "bVatsExitKey=1\nbDelayPostCombatLevelUp=1\nbDelayPostCombatReputationPopup=1\n"
                        "bNoDespawnVisibleStuckProjectiles=1\nbPowerArmorPreventsScreenBlood=1\n"
                        "bArmorPreventsBloodDecals=1\n");
        fme_clear_ini("../NVSE/Plugins/nvse_stewie_tweaks.ini");
        fme_load_native_fixes();
        assert(fme_partial_reloads == 1 && fme_run_slower_water == 1 && fme_slow_breath == 1 &&
               fme_lightstep_companions == 1 && fme_reload_no_ammo_swap == 1 && fme_vats_exit_key == 1 &&
               fme_delay_levelup == 1 && fme_delay_reputation == 1 && fme_keep_stuck_proj == 1 &&
               fme_pa_no_screen_blood == 1 && fme_armor_no_blood_decals == 1);
        assert(fme_vats_exit_instant == 1 && fabs(fme_wading_mult - 0.4) < 1e-9 &&
               fabs(fme_breath_regain_rate - 0.20) < 1e-9 && fme_breath_meter_out == 1);
        // No such keys: every batch 2 switch defaults to off.
        write_text_file(path, "[Tweaks]\n");
        fme_clear_ini("../NVSE/Plugins/nvse_stewie_tweaks.ini");
        fme_load_native_fixes();
        assert(fme_partial_reloads == 0 && fme_run_slower_water == 0 && fme_slow_breath == 0 &&
               fme_lightstep_companions == 0 && fme_reload_no_ammo_swap == 0 && fme_vats_exit_key == 0 &&
               fme_delay_levelup == 0 && fme_delay_reputation == 0 && fme_keep_stuck_proj == 0 &&
               fme_pa_no_screen_blood == 0 && fme_armor_no_blood_decals == 0);
        for (size_t i = 0; i < sizeof clear_names / sizeof clear_names[0]; i++)
            fme_clear_ini(clear_names[i]);
        rm_rf(tmp);
    }

    opt_patches_loaded = 0;
    n_opt_patches = 0;
    jg_patches_loaded = 0;
    jg_chem_duration = fme_no_name_limit = unlocked_zones = fme_cancel_opposites = fme_fast_title = 0;
    instant_continue = skip_load_confirmation = load_main_only = wait_real_time = 0;
    wait_seconds = 0;
    assert(!fme_instant_continue() && !fme_load_selected(0) && !fme_skip_load_back());
    assert(fme_sleep_wait_elapsed(.125) == .125);
    memset(jg_patch, 0, sizeof jg_patch);
    stewie_overrides_loaded = 0;
    wrs32(0x011c3f2cu, old_dh);
    wrs32(0x11dea3c, old_pc);
    wrs32(0x11dea0c, old_scene);
    early_phase4_loaded = old_phase4_loaded;
    n_hnvse_merges = old_merges;
    fme_jip_ignore_dtdr = old_ignore;
    fme_jip_proj_impact_dmg = old_proj;
    fme_jg_no_muzzle_cooldown = old_muzzle;
    fme_weightless_worn_armor = old_wa;
    fme_weightless_worn_pa = old_wp;
    fme_npc_diff_fix = old_nd;
    fme_vats_shift_filter = old_shift;
    fme_vats_hide_friendly = old_hide;
    fme_killcam_mask = old_mask;
    fme_crouch_equip = old_crouch;
    fme_burst_casings = old_burst;
    fme_npc_casings = old_npc;
    fme_vats_stop_follow = old_follow;
    fme_vats_stop_burst = old_stop;
    fme_vats_dequeue_disarm = old_disarm;
    fme_player_melee_no_scale = old_pm;
    fme_player_ranged_no_scale = old_pr;
    fme_skip_intro_video = old_skip;
    fme_itr_kill_actor_xp_fix = old_kx;
    fme_itr_los_crash_fix = old_los;
    fme_itr_slowmo_physics_fix = old_sm;
    fme_itr_vats_projectile_fix = old_vp;
    fme_itr_armor_dtdr_fix = old_ad;
    fme_itr_combat_item_timer_fix = old_ct;
    fme_itr_save_size = old_ss;
    fme_itr_lockpick_karma = old_lk;
    fme_itr_door_pinch = old_dp;
    fme_itr_door_ownership = old_do;
    fme_itr_music_reset = old_mr;
    fme_itr_detection_guard = old_dg;
    fme_itr_pathing_guard = old_pg;
    fme_itr_navmesh_guard = old_ng;
    fme_itr_havok_guard = old_hg;
    fme_third_person_aim_blend = old_blend;
    fme_hnvse_merge_regions = old_hnvse;
    fme_remove_downloads = old_downloads;
    fme_no_min_companion_dist = old_min_dist;
    fme_strength_all_throwables = old_strength;
    fme_reload_jams_agility = old_jams;
    fme_agi_move_speed = old_agi_speed;
    fme_agi_move_player = old_agi_player;
    fme_agi_move_npcs = old_agi_npcs;
    fme_agi_move_mult = old_agi_mult;
    fme_hidden_frags = old_frags;
    fme_npc_limb_fall_dmg = old_fall;
    fme_no_xp_in_combat = old_xp;
    fme_combat_xp_delay_ms = old_xp_delay;
    fme_last_combat_xp_ms = old_last_xp;
    fme_no_disarm_companions = old_no_disarm;
    fme_skip_skill_menu_opt = old_skill;
    fme_partial_reloads = old_b2_partial;
    fme_run_slower_water = old_b2_water;
    fme_slow_breath = old_b2_breath;
    fme_lightstep_companions = old_b2_light;
    fme_reload_no_ammo_swap = old_b2_swap;
    fme_vats_exit_key = old_b2_vats;
    fme_delay_levelup = old_b2_lvl;
    fme_delay_reputation = old_b2_rep;
    fme_keep_stuck_proj = old_b2_stuck;
    fme_pa_no_screen_blood = old_b2_pascr;
    fme_armor_no_blood_decals = old_b2_blood;
    fme_vats_exit_instant = old_b2_vati;
    fme_breath_meter_out = old_b2_bmeter;
    fme_breath_regain_rate = old_b2_brate;
    fme_wading_mult = old_b2_wade;
    fme_recent_combat_ms = old_b2_recent;
    fme_breath_underwater = old_b2_under;
    fme_vats_menu_pressed = old_b2_vmp;
    fme_vats_controller_lt = old_b2_vcl;
    snprintf(vfs_test_root, sizeof vfs_test_root, "%s", old_vfs);
    snprintf(rt_game_dir, sizeof rt_game_dir, "%s", old_rt);
    fx = old_fx;
}

extern int fme_compile_line_for_test(uint32_t lb, uint32_t sb, uint16_t op, int expr_cmd);

static uint16_t expr_test_u16(const uint8_t *p) {
    uint16_t v;
    memcpy(&v, p, 2);
    return v;
}

static const uint8_t *expr_test_eval(uint32_t lb, uint32_t sb, const char *text, uint32_t *len) {
    memset(gp(lb), 0, 0x420);
    size_t n = strlen(text);
    assert(n < 0x200);
    memcpy(gp(lb + 0x004), text, n);
    wrs32(lb + 0x204, (uint32_t)n);
    wrs32(lb + 0x208, 0);
    wrs32(lb + 0x410, 0x153a);
    assert(fme_compile_line_for_test(lb, sb, 0x153a, 1));
    uint32_t out = rds32(lb + 0x40c);
    assert(out >= 3);
    const uint8_t *d = gp(lb + 0x20c);
    assert(d[0] == 1);
    uint16_t l = expr_test_u16(d + 1);
    assert(l >= 2 && out == (uint32_t)l + 1);
    *len = (uint32_t)l - 2;
    return d + 3;
}

static uint32_t expr_test_x_end(const uint8_t *e, uint32_t len, uint16_t op, int nargs) {
    assert(len >= 8 && e[0] == 'X');
    assert(expr_test_u16(e + 3) == op);
    assert(e[7] == (uint8_t)nargs);
    uint16_t l = expr_test_u16(e + 5);
    assert(l >= 2);
    uint32_t end = 5u + l;
    assert(end <= len);
    return end;
}

static void test_vnv_expr_compile_precedence(void) {
    uint32_t saved_heap = heap;
    uint32_t lb = fixture_alloc(0x420), sb = fixture_alloc(0x100);
    uint32_t v0 = fixture_alloc(0x20), v1 = fixture_alloc(0x20);
    uint32_t n0 = fixture_alloc(8);
    uint32_t s0 = fixture_alloc(16), s1 = fixture_alloc(16);
    strcpy(gp(s0), "aEntry");
    strcpy(gp(s1), "iNotify");
    wrs32(v0, 1);
    wrs8(v0 + 0x10, 3);
    wrs32(v0 + 0x18, s0);
    wrs32(v1, 2);
    wrs8(v1 + 0x10, 1);
    wrs32(v1 + 0x18, s1);
    wrs32(sb + 0x3c, v0);
    wrs32(sb + 0x40, n0);
    wrs32(n0, v1);
    wrs32(n0 + 4, 0);

    static const struct {
        uint16_t op;
        const char *name;
    } cmds[] = {
        {0x153a, "eval"}, {0x155d, "ar_HasKey"}, {0x1550, "ar_Size"}, {0x1568, "ar_Map"}, {0x1567, "ar_List"},
    };
    uint8_t saved[sizeof cmds / sizeof cmds[0]][40];
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        uint32_t e = 0x21000000u + 40u * (uint32_t)(cmds[i].op - 0x1000);
        memcpy(saved[i], gp(e), 40);
        size_t n = strlen(cmds[i].name) + 1;
        uint32_t name = fixture_alloc((uint32_t)n);
        memcpy(gp(name), cmds[i].name, n);
        memset(gp(e), 0, 40);
        wrs32(e, name);
        wrs32(e + 0x18, 1);
    }

    uint32_t len, xe, pos;
    const uint8_t *e;

    e = expr_test_eval(lb, sb, "Ar_HasKey aEntry \"notify\" && aEntry[\"notify\"] == 1", &len);
    xe = expr_test_x_end(e, len, 0x155d, 2);
    assert(xe < len && e[len - 1] == 2);

    e = expr_test_eval(lb, sb, "ar_Size aEntry == 3", &len);
    xe = expr_test_x_end(e, len, 0x1550, 1);
    assert(xe < len && e[len - 1] == 4);

    const char *maps[] = {"ar_Map \"a\"::1 \"b\"::-2", "ar_Map 33::\"big_guns\", 34::\"energy\""};
    for (size_t m = 0; m < sizeof maps / sizeof maps[0]; m++) {
        e = expr_test_eval(lb, sb, maps[m], &len);
        xe = expr_test_x_end(e, len, 0x1568, 2);
        assert(xe == len);
        pos = 8;
        for (int arg = 0; arg < 2; arg++) {
            assert(pos + 2 <= len);
            uint16_t al = expr_test_u16(e + pos);
            pos += 2;
            assert(al >= 2 && pos + (uint32_t)al - 2 <= len);
            uint32_t plen = (uint32_t)al - 2;
            assert(plen >= 1 && e[pos + plen - 1] == 36);
            pos += plen;
        }
        assert(pos == len);
    }

    e = expr_test_eval(lb, sb, "ar_List 1, -2", &len);
    xe = expr_test_x_end(e, len, 0x1567, 2);
    assert(xe == len);
    pos = 8;
    for (int arg = 0; arg < 2; arg++) {
        assert(pos + 2 <= len);
        uint16_t al = expr_test_u16(e + pos);
        pos += 2;
        assert(al >= 2 && pos + (uint32_t)al - 2 <= len);
        uint32_t plen = (uint32_t)al - 2;
        if (arg == 1) assert(plen >= 1 && e[pos + plen - 1] == 20);
        pos += plen;
    }
    assert(pos == len);

    e = expr_test_eval(lb, sb, "(eval Ar_HasKey aEntry \"notify\" && aEntry[\"notify\"] == 1)", &len);
    xe = expr_test_x_end(e, len, 0x153a, 1);
    assert(xe == len);
    pos = 8;
    uint16_t al = expr_test_u16(e + pos);
    pos += 2;
    assert(al >= 2 && pos + (uint32_t)al - 2 == len);
    uint32_t plen = (uint32_t)al - 2;
    const uint8_t *nested = e + pos;
    xe = expr_test_x_end(nested, plen, 0x155d, 2);
    assert(xe < plen && nested[plen - 1] == 2);

    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        uint32_t entry = 0x21000000u + 40u * (uint32_t)(cmds[i].op - 0x1000);
        memcpy(gp(entry), saved[i], 40);
    }
    heap = saved_heap;
}

void test_vnv_handlers(void) {
    test_vnv_phase1();
    test_render_fixes();
    test_native_fixes();
    test_alpha_fixes();
    test_native_profile();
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

    // Game-owned tList nodes/entries (FormHeap addresses below 0x40000000) must be
    // released through FormHeap_Free when the guest runtime call hook is active.
    wrs32(p + 0x68, 0);
    wrs32(p + 0x6c, 0);
    args_fixture[0].u = q;
    args_fixture[1].u = 4;
    args_fixture[2].u = p;
    c_baseadd(&c, &r);
    args_fixture[0].u = s;
    c_baseadd(&c, &r);
    uint32_t low_entry = rds32(p + 0x68), low_node = rds32(p + 0x6c);
    assert(low_entry && low_entry < 0x40000000u);
    assert(low_node && low_node < 0x40000000u);
    unsigned frees_before = fixture_free_calls;
    formheap_free_calls = 0;
    api.call = fixture_formheap_free;
    args_fixture[0].u = s;
    args_fixture[1].u = 4;
    args_fixture[2].u = p;
    c_baseremove(&c, &r);
    api.call = NULL;
    assert(formheap_free_calls == 2);
    assert((formheap_free_targets[0] == low_entry && formheap_free_targets[1] == low_node) ||
           (formheap_free_targets[0] == low_node && formheap_free_targets[1] == low_entry));
    assert(fixture_free_calls == frees_before);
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
    test_vnv_phase2a();
    test_vnv_phase2b();
    test_vnv_load_persistence_and_arrays();
    test_knvse_blend_lockpick_and_single_time();
    test_vnv_phase3_configs_and_shaders();
    test_vnv_phase4_engine_gameplay();
    test_vnv_expr_compile_precedence();
    fx = old;
}
