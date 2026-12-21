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
        prefabs_read();
        assert(nprefabs >= 1);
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
    fx = old;
}
