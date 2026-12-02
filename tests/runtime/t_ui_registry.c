// The UI registry (runtime/ui/shell/registry/registry.c) and the plugins' "ui" extension (runtime/plugin/ui_ext.c, the ABI of
// runtime/plugin/mkw_ui.h), built alone by test_ui_registry.py with the rest of the runtime stubbed below: the limits
// and the validation of what a plugin passes, registrations coming and going, the build pass and its events, a
// canvas's checked triangles, the extension's lookup (also from a plugin API table that ends before `extension`), the
// start screen's load point (only enabled mods, only libraries whose file names the export) and, with the platform's
// real plat_guard_run (-DT_REAL_GUARD: win32_mem.c + win32_jmp.c, or linux_mem.c + linux_share.c), faults in a build, a canvas's draw
// and mkw_ui_init, in a process that never called mem_init: the start screen's situation.
// Usage: t_ui_registry game|launcher [MOD_DIR]   Prints "ok" and exits 0, else the failed check. MOD_DIR (game): a
// folder with an empty i18n folder in it, where the catalogs of a made-up mod are written and read through
// runtime/plugin/mod_text.c: the lookup, the chain of languages, a change of language, files and entries that break a
// rule, the limits, MkwUiApi.text / format, the builder's tr / trf and registrations with a *_key.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mkw_ui.h"
#include "mod_text.h"
#include "registry.h"
#include "registry_tex.h"
#include "ui_ext.h"
#include "platform/platform.h"

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) { printf("failed: %s (line %d)\n", #c, __LINE__); return 1; }                                        \
    } while (0)

// ---- the runtime around the two files
static int locks;   // held now: a callback of a plugin's must see 0
void plat_mutex_lock(PlatMutex *m) { (void)m; locks++; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; locks--; }
uint64_t plat_now_ns(void) { static uint64_t t; return t += 1000; }
#ifndef T_REAL_GUARD
int plat_guard_run(void (*fn)(void *arg), void *arg, PlatCrash *why) { (void)why; fn(arg); return 1; }
#elif !defined(_WIN32)
void alt_stack(void) {}   // linux.c's signal stack for the thread: the handler runs on the thread's own here
#endif

static int logged;
static char last_log[1024];
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap);
    va_end(ap);
    logged++;
}
const char rt_port_version[] = "0.0.0-test";
// the menu languages, one pointer each as the runtime's own (ui_text.c's rows)
static const char L_EN[] = "en", L_PT_BR[] = "pt-BR", L_PT[] = "pt", L_DE[] = "de", L_FR[] = "fr", L_IT[] = "it", L_JA[] = "ja",
                  L_ES[] = "es", L_NL[] = "nl", L_ZH[] = "zh-Hant";
static const char *lang_now = L_EN;
const char *menu_lang(void) { return lang_now; }
static const char *mods_list = "";
const char *cfg_get(const char *name) { return !strcmp(name, "MKW_MODS") ? mods_list : NULL; }
const char *cfg_game_dir(void) { return "game"; }
void player_active_dir(const char *base, char *out, size_t cap) { snprintf(out, cap, "%s/players/2", base); }
void player_name(const char *dir, char *out) { (void)dir; strcpy(out, "Tester"); }
static char set_dir[256], set_key[64], set_value[64];
int mod_settings_get(const char *dir, const char *mod, const char *key, char *out, size_t cap) {
    (void)mod;
    if (strcmp(dir, set_dir) || strcmp(key, set_key)) return 0;
    snprintf(out, cap, "%s", set_value);
    return 1;
}
int mod_settings_set(const char *dir, const char *mod, const char *key, const char *value) {
    (void)mod;
    snprintf(set_dir, sizeof set_dir, "%s", dir);
    snprintf(set_key, sizeof set_key, "%s", key);
    snprintf(set_value, sizeof set_value, "%s", value ? value : "");
    return 1;
}
uint32_t plugin_texture_create(int w, int h, const uint8_t *rgba, int row_bytes, int flags) {
    (void)rgba, (void)row_bytes, (void)flags;
    return (uint32_t)(w * 1000 + h);
}
int plugin_texture_update(uint32_t handle, const uint8_t *rgba, int row_bytes) { (void)handle, (void)rgba, (void)row_bytes; return 1; }
void plugin_texture_destroy(uint32_t handle) { (void)handle; }
// what the entries added within version 1 reach of the system
static char made_dir[512], opened_url[2200], clip[4200];
static int steam_console, url_opens = 1;
void plat_file_mkdir_p(const char *path) { snprintf(made_dir, sizeof made_dir, "%s", path); }
int cfg_steam_console(void) { return steam_console; }
int plat_open_url(const char *url) { snprintf(opened_url, sizeof opened_url, "%s", url); return url_opens; }
int plat_clipboard_set(const char *utf8) { snprintf(clip, sizeof clip, "%s", utf8); return 1; }

// The start screen's mods: alpha (enabled, a.lib exports mkw_ui_init), beta (enabled, b.lib has no UI), gamma (not
// enabled until later; its file names the export), crash (its mkw_ui_init faults), liar (its file names the export without exporting it).
static int opened_a, opened_b, opened_g, opened_crash, opened_liar, inits_a, closes_a;
static const MkwUiApi *api_a;
static void a_closed(void *user) { (void)user; closes_a++; }
static int a_ui_init(const MkwUiApi *ui, uint32_t version, const char **message) {
    (void)message;
    if (locks || version != MKW_UI_VERSION || ui->size != sizeof *ui || ui->host != MKW_UI_HOST_LAUNCHER) return 9;
    api_a = ui;
    inits_a++;
    ui->on_close(ui->ctx, a_closed, NULL);
    MkwUiHomeItem h = {.size = sizeof h, .kind = MKW_UI_HOME_SIDEBAR, .id = "ghosts", .title = "Ghosts", .badge = 3};
    return ui->home_item(ui->ctx, &h) ? 0 : 8;
}
static int crash_ui_init(const MkwUiApi *ui, uint32_t version, const char **message) {
    (void)ui, (void)version, (void)message;
    *(volatile int *)(uintptr_t)8 = 1;
    return 0;
}
static int declining_ui_init(const MkwUiApi *ui, uint32_t version, const char **message) {
    (void)ui, (void)version;
    *message = "not this build";
    return 3;
}
static int has(const char *s, const char *part) { return strstr(s, part) != NULL; }
int plat_dir_exists(const char *path) { return (has(path, "/mods/") && has(path, "/plugin")) || !strcmp(path, made_dir); }
int plat_file_list(const char *dir, const char *ext, int (*cb)(const char *name, void *ctx), void *ctx) {
    (void)ext;
    const char *name = has(dir, "/alpha/") ? "a.lib" : has(dir, "/beta/") ? "b.lib" : has(dir, "/gamma/") ? "g.lib"
                     : has(dir, "/crash/") ? "c.lib" : has(dir, "/liar/") ? "l.lib" : has(dir, "/no/") ? "n.lib" : NULL;
    return name ? cb(name, ctx), 1 : 0;
}
// A mod's catalogs are real files (test_text writes them); everything else is a made-up library.
static int reads_i18n;
int64_t plat_file_size(const char *path) {
    FILE *f = has(path, "/i18n/") ? fopen(path, "rb") : NULL;
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    if (has(path, "/i18n/")) {
        reads_i18n++;
        int64_t n = plat_file_size(path);
        FILE *f = n > 0 ? fopen(path, "rb") : NULL;
        uint8_t *b = f ? malloc((size_t)n + 1) : NULL;
        if (b && fread(b, 1, (size_t)n, f) != (size_t)n) free(b), b = NULL;
        if (f) fclose(f);
        if (b) b[n] = 0, *size = (uint64_t)n;
        return b;
    }
    static const char with[] = "MZ..\0other_export\0mkw_ui_init\0mkw_plugin_init", without[] = "MZ..\0mkw_ui_init_not\0xmkw_ui_ini";
    int yes = !has(path, "b.lib");
    uint8_t *b = malloc(sizeof with);
    memcpy(b, yes ? with : without, yes ? sizeof with : sizeof without);
    *size = yes ? sizeof with : sizeof without;
    return b;
}
void *plat_lib_open(const char *path) {
    opened_a += has(path, "a.lib"), opened_b += has(path, "b.lib"), opened_g += has(path, "g.lib");
    opened_crash += has(path, "c.lib"), opened_liar += has(path, "l.lib");
    return (void *)path;   // the "library" is its path
}
void *plat_lib_sym(void *lib, const char *name) {
    if (strcmp(name, "mkw_ui_init")) return NULL;
    const char *path = lib;
    return has(path, "a.lib") ? (void *)a_ui_init : has(path, "c.lib") ? (void *)crash_ui_init
         : has(path, "n.lib") ? (void *)declining_ui_init : NULL;
}

// ---- the registry alone
static void noop_build(const MkwUiBuilder *b, void *user) { (void)b, (void)user; }

static UiReg page_of(uint32_t owner, const char *id) {
    UiReg r = {.owner = owner, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_SIDEBAR_CONTENT};
    snprintf(r.id, sizeof r.id, "%s", id);
    return r;
}

static int test_registrations(void) {
    const char *why = NULL;
    UiReg out[UI_REGS], r, got;

    CHECK(ui_id_ok("a") && ui_id_ok("options/hud:1.x_-") && !ui_id_ok("") && !ui_id_ok(NULL) && !ui_id_ok("a b"));
    CHECK(!ui_id_ok("0123456789012345678901234567890123456789012345678901234567890123"));   // 64
    CHECK(ui_id_ok("012345678901234567890123456789012345678901234567890123456789012"));     // 63
    char cut[8];
    CHECK(ui_str_copy(cut, sizeof cut, "abcdef\xc3\xa9z") == 6 && !strcmp(cut, "abcdef"));   // no half character
    CHECK(ui_str_copy(cut, sizeof cut, "a\tb\x01\xff\xc3") == 6 && !strcmp(cut, "a b ??"));
    CHECK(ui_str_copy(cut, sizeof cut, NULL) == 0 && !cut[0]);

    // an owner must be open; the runtime's own (0) always is
    r = page_of(1, "options");
    CHECK(!ui_reg_set(&r, &why) && why && has(why, "closed"));
    CHECK(ui_reg_owner_open(1, "alpha") && ui_reg_owner_open(2, "beta") && !ui_reg_owner_open(0, "x") &&
          !ui_reg_owner_open(UI_OWNERS, "x"));
    uint32_t v0 = ui_reg_version();
    uint32_t s1 = ui_reg_set(&r, &why);
    CHECK(s1 && !why && ui_reg_version() != v0);

    // validation: each refused with a reason, nothing registered
    UiReg bad = r;
    bad.id[0] = 0;
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, strcpy(bad.id, "has space");
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, bad.kind = 99;
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, bad.owner = UI_OWNERS;
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, bad.variant = 7;
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, bad.variant = MKW_UI_LAYOUT_CONTENT, strcpy(bad.id, "nobuild");   // a content page without build
    CHECK(!ui_reg_set(&bad, &why) && why);
    bad = r, bad.flags = 0x80;
    CHECK(!ui_reg_set(&bad, &why) && why);
    UiReg nav = {.owner = 1, .kind = MKW_UI_NAV_ITEM, .build = noop_build};
    strcpy(nav.id, "hud"), strcpy(nav.parent, "missing"), strcpy(nav.title, "HUD");
    CHECK(!ui_reg_set(&nav, &why) && has(why, "page"));
    strcpy(nav.parent, "options");
    nav.build = NULL;
    CHECK(!ui_reg_set(&nav, &why) && why);
    nav.build = noop_build;
    UiReg tab = {.owner = 1, .kind = MKW_UI_TAB, .variant = MKW_UI_TAB_OVERLAY};
    strcpy(tab.id, "replays"), strcpy(tab.title, "Replays");
    CHECK(!ui_reg_set(&tab, &why) && why);   // neither a page nor build
    UiReg toast = {.owner = 1, .kind = MKW_UI_TOAST, .seconds = -1};
    strcpy(toast.id, "t"), strcpy(toast.title, "T");
    CHECK(!ui_reg_set(&toast, &why) && why);
    bad = r, strcpy(bad.id, "core:settings");   // a page of the runtime's own is named so
    CHECK(!ui_reg_set(&bad, &why) && has(why, "core:"));
    bad = r, bad.icon_kind = MKW_UI_ICON_AVATAR + 1;
    CHECK(!ui_reg_set(&bad, &why) && why);
    // a welcome step: a page of the plugin's, known flags, two per plugin; set again with DONE it is the same one
    UiReg wel = {.owner = 1, .kind = MKW_UI_WELCOME, .variant = MKW_UI_WELCOME_REQUIRED};
    strcpy(wel.id, "consent");
    CHECK(!ui_reg_set(&wel, &why) && has(why, "page"));
    strcpy(wel.page, "core:settings");
    CHECK(!ui_reg_set(&wel, &why) && why);
    strcpy(wel.page, "welcome"), wel.variant = 8;
    CHECK(!ui_reg_set(&wel, &why) && has(why, "flags"));
    wel.variant = MKW_UI_WELCOME_REQUIRED;
    uint32_t sw = ui_reg_set(&wel, &why);
    wel.variant |= MKW_UI_WELCOME_DONE;
    CHECK(sw && ui_reg_set(&wel, &why) == sw && ui_reg_get(sw, &got) && got.variant == 3 && got.rev == 2);
    strcpy(wel.id, "tips");
    CHECK(ui_reg_set(&wel, &why));
    strcpy(wel.id, "third");
    CHECK(!ui_reg_set(&wel, &why) && has(why, "too many"));
    CHECK(ui_reg_list(MKW_UI_WELCOME, 1, NULL, out, UI_REGS) == 2 && ui_reg_remove(1, MKW_UI_WELCOME, "tips") == 1 &&
          ui_reg_remove(1, MKW_UI_ANY, "consent") == 1);
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, UI_REGS) == 1);

    // an update keeps the serial and counts; an unterminated title is cut, never read past
    r.variant = MKW_UI_LAYOUT_SIDEBAR_CONTENT;
    memset(r.title, 'x', sizeof r.title);
    CHECK(ui_reg_set(&r, &why) == s1 && ui_reg_get(s1, &got) && got.rev == 2 && strlen(got.title) == UI_TITLE_MAX - 1);

    // sidebar entries: by order, then age; the same id in another page is another entry
    for (int i = 0; i < 3; i++) {
        snprintf(nav.id, sizeof nav.id, "n%d", i);
        nav.order = i == 2 ? -5 : 10;
        CHECK(ui_reg_set(&nav, &why));
    }
    r = page_of(1, "other");
    CHECK(ui_reg_set(&r, &why));
    strcpy(nav.parent, "other"), strcpy(nav.id, "n0");
    CHECK(ui_reg_set(&nav, &why));
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, 1, "options", out, UI_REGS) == 3);
    CHECK(!strcmp(out[0].id, "n2") && !strcmp(out[1].id, "n0") && !strcmp(out[2].id, "n1"));
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, 1, NULL, out, UI_REGS) == 4 && ui_reg_list(MKW_UI_NAV_ITEM, 2, NULL, out, UI_REGS) == 0);
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, 1, NULL, out, 2) == 2);

    // dynamic: one entry by "page/entry", a page with its entries, an id of any kind
    CHECK(ui_reg_remove(1, MKW_UI_NAV_ITEM, "options/n1") == 1 && ui_reg_remove(1, MKW_UI_NAV_ITEM, "options/n1") == 0);
    CHECK(ui_reg_remove(2, MKW_UI_ANY, "options") == 0);   // another owner's
    CHECK(ui_reg_remove(1, MKW_UI_PAGE, "options") == 3 && !ui_reg_get(s1, &got));
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, 1, NULL, out, UI_REGS) == 1 && !strcmp(out[0].parent, "other"));
    CHECK(ui_reg_remove(1, MKW_UI_ANY, "other") == 2);

    // limits per owner: one plugin cannot take another's room
    for (int i = 0; i < UI_OWNER_PAGES + 1; i++) {
        char id[16];
        snprintf(id, sizeof id, "p%d", i);
        r = page_of(1, id);
        CHECK((ui_reg_set(&r, &why) != 0) == (i < UI_OWNER_PAGES));
    }
    CHECK(has(why, "too many"));
    r = page_of(2, "p0");
    CHECK(ui_reg_set(&r, &why));
    strcpy(nav.parent, "p0");
    for (int i = 0; i < UI_OWNER_NAVS + 1; i++) {
        snprintf(nav.id, sizeof nav.id, "n%d", i);
        CHECK((ui_reg_set(&nav, &why) != 0) == (i < UI_OWNER_NAVS));
    }
    // toasts: the newest replaces the oldest; the same id replaces in place
    toast.seconds = 4;
    uint32_t first = 0, last = 0;
    for (int i = 0; i < UI_OWNER_TOASTS + 2; i++) {
        snprintf(toast.id, sizeof toast.id, "toast:%d", i);
        last = ui_reg_set(&toast, &why);
        CHECK(last);
        if (!i) first = last;
    }
    CHECK(ui_reg_list(MKW_UI_TOAST, 1, NULL, out, UI_REGS) == UI_OWNER_TOASTS && !ui_reg_get(first, &got));
    CHECK(!strcmp(out[0].id, "toast:2") && out[UI_OWNER_TOASTS - 1].serial == last);
    strcpy(toast.title, "again");
    CHECK(ui_reg_set(&toast, &why) == last && ui_reg_get(last, &got) && !strcmp(got.title, "again"));
    CHECK(ui_reg_remove_serial(last) && !ui_reg_remove_serial(last));

    // an owner closed: everything of it goes, the other's stays; open again starts empty
    ui_reg_owner_close(1);
    CHECK(ui_reg_owner_state(1) == UI_OWNER_CLOSED);
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, UI_REGS) == 1 && out[0].owner == 2);
    CHECK(ui_reg_list(MKW_UI_TOAST, UI_OWNER_ANY, NULL, out, UI_REGS) == 0);
    r = page_of(1, "late");
    CHECK(!ui_reg_set(&r, &why));
    ui_reg_owner_close(2);
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, UI_REGS) == 0);

    // the runtime's own owner is not limited per kind; the table is what bounds it
    int n = 0;
    for (; n < UI_REGS + 5; n++) {
        char id[16];
        snprintf(id, sizeof id, "core%d", n);
        r = page_of(UI_OWNER_CORE, id);
        r.kind = MKW_UI_HOME_ITEM, r.variant = MKW_UI_HOME_CARD, strcpy(r.title, "t");
        if (!ui_reg_set(&r, &why)) break;
    }
    CHECK(n == UI_REGS && why);
    for (int i = 0; i < n; i++) {
        char id[16];
        snprintf(id, sizeof id, "core%d", i);
        CHECK(ui_reg_remove(UI_OWNER_CORE, MKW_UI_HOME_ITEM, id) == 1);
    }
    CHECK(!locks);
    return 0;
}

// ---- the build pass
static struct {
    int toggle, choice, pressed, action, item, activated, text_changed, range_changed, late;
    double range;
    char text[32];
    const MkwUiBuilder *b;
    int flood, big, open_list;
} B;

static void demo_build(const MkwUiBuilder *b, void *user) {
    static const char *const names[] = {"Low", "Medium", "High"};
    static const char *const acts[] = {"Watch", "Delete"}, *const six[] = {"1", "2", "3", "4", "5", "6"};
    if (locks || user != &B) abort();
    B.b = b;
    b->section(b, "HUD");
    b->text(b, MKW_UI_TONE_WARN, "A paragraph\nof two lines");
    b->row_toggle(b, "hud", "Show the HUD", "Keep the HUD in the replays", &B.toggle);
    b->row_choice(b, "quality", "Quality", NULL, names, 3, &B.choice);
    B.range_changed = b->row_range(b, "volume", "Volume", NULL, 0, 100, 5, "%.0f %%", &B.range);
    B.text_changed = b->row_text(b, "name", "Name", "Your name", B.text, sizeof B.text, MKW_INPUT_DIGITS);
    b->disabled(b, 1);
    B.action = b->row_action(b, "folder", "Save folder", "Not set", NULL);
    b->disabled(b, 0);
    B.pressed = b->button(b, "apply", "Apply", MKW_UI_BUTTON_PRIMARY);
    b->list_begin(b, "ghosts", "No ghosts here");
    B.item = b->list_item(b, "f1", "Ana", "1:02.3", &(MkwUiIcon){MKW_UI_ICON_NAMED, 0, "person"}, 2, acts, 2);
    b->list_item(b, "f2", "Bo", NULL, NULL, 0, six, 6);   // more actions than an item takes: the first 4
    // left open on purpose: the pass closes it
    B.activated = b->was_activated(b, "apply");
    for (int i = 0; i < B.flood; i++) b->text(b, 0, "x");
    if (B.big) {
        static char big[4000];
        memset(big, 'y', sizeof big - 1);
        for (int i = 0; i < 100; i++) b->text(b, 0, big);
    }
}

static void bad_build(const MkwUiBuilder *b, void *user) {
    static const char *const many[UI_CHOICES + 1] = {"a"};
    int v = 0, on = 0;
    double d = 0;
    char buf[8] = "x";
    (void)user;
    b->row_toggle(b, "has space", "bad id", NULL, &on);
    b->row_toggle(b, NULL, "no id", NULL, &on);
    b->row_toggle(b, "nullvalue", "no value", NULL, NULL);
    b->row_choice(b, "c", "too many", NULL, many, UI_CHOICES + 1, &v);
    b->row_choice(b, "c0", "none", NULL, many, 0, &v);
    b->row_range(b, "r", "empty range", NULL, 5, 5, 1, NULL, &d);
    b->row_text(b, "t", "no room", NULL, buf, 1, 0);
    b->list_item(b, "li", "outside a list", NULL, NULL, 0, NULL, 0);
    b->canvas(b, "cv", 10, 10, NULL, NULL);
    b->list_end(b);   // without a begin
    // what is taken, with what was wrong put right
    b->row_range(b, "fmt", "a format that reads a string", NULL, 0, 1, 0, "%s", &d);
    b->spacer(b, -3);
}

static int test_build(void) {
    const char *why = NULL;
    int n = 0;
    UiReg r = {.owner = 3, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_CONTENT, .build = demo_build, .user = &B};
    strcpy(r.id, "demo");
    CHECK(ui_reg_owner_open(3, "builder"));
    uint32_t s = ui_reg_set(&r, &why);
    CHECK(s);
    UiPass *p = ui_pass_new();
    CHECK(p);
    UiBuildInfo info = {.host = MKW_UI_HOST_GAME, .scale = 1.5f, .opened = 1, .language = "pt-BR", .profile_name = "Ana"};
    B.choice = 1, B.range = 250, strcpy(B.text, "12");
    CHECK(ui_reg_build(p, s + 1000, &info) == UI_BUILD_GONE);
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK);
    CHECK(B.b->size == sizeof(MkwUiBuilder) && B.b->host == MKW_UI_HOST_GAME && B.b->opened == 1 &&
          !strcmp(B.b->language, "pt-BR") && !strcmp(B.b->profile_name, "Ana"));
    const UiItem *it = ui_pass_items(p, &n);
    CHECK(n == 12 && !ui_pass_dropped(p) && ui_pass_build_ns(p) > 0);
    CHECK(it[0].kind == UI_ITEM_SECTION && !strcmp(it[0].label, "HUD") && !it[0].id[0]);
    CHECK(it[1].kind == UI_ITEM_TEXT && it[1].style == MKW_UI_TONE_WARN && strchr(it[1].label, '\n'));
    CHECK(it[2].kind == UI_ITEM_TOGGLE && !strcmp(it[2].id, "hud") && it[2].ivalue == 0 && !strcmp(it[2].desc, "Keep the HUD in the replays"));
    CHECK(it[3].kind == UI_ITEM_CHOICE && it[3].n_names == 3 && it[3].ivalue == 1 && !strcmp(it[3].names[2], "High") && !it[3].desc[0]);
    CHECK(it[4].kind == UI_ITEM_RANGE && it[4].num == 100 && it[4].lo == 0 && it[4].hi == 100 && it[4].step == 5 &&
          !strcmp(it[4].fmt, "%.0f %%"));   // 250 shown as the range's end
    CHECK(it[5].kind == UI_ITEM_TEXT_FIELD && !strcmp(it[5].value, "12") && it[5].ivalue == (int)sizeof B.text - 1 &&
          it[5].style == MKW_INPUT_DIGITS && !strcmp(it[5].desc, "Your name"));
    CHECK(it[6].kind == UI_ITEM_ACTION && (it[6].flags & UI_ITEMF_DISABLED) && !strcmp(it[6].value, "Not set"));
    CHECK(it[7].kind == UI_ITEM_BUTTON && !(it[7].flags & UI_ITEMF_DISABLED) && it[7].style == MKW_UI_BUTTON_PRIMARY);
    CHECK(it[8].kind == UI_ITEM_LIST_BEGIN && it[8].ivalue == 2 && !strcmp(it[8].value, "No ghosts here"));
    CHECK(it[9].kind == UI_ITEM_LIST_ITEM && (it[9].flags & UI_ITEMF_IN_LIST) && it[9].icon_kind == MKW_UI_ICON_NAMED &&
          !strcmp(it[9].icon, "person") && it[9].ivalue == 2 && it[9].n_names == 2 && !strcmp(it[9].names[1], "Delete"));
    CHECK(it[10].kind == UI_ITEM_LIST_ITEM && it[10].n_names == UI_ACTIONS);
    CHECK(it[11].kind == UI_ITEM_LIST_END);   // closed by the pass
    CHECK(!B.pressed && !B.action && !B.item && !B.activated && !B.text_changed && !B.range_changed);

    // what the player did comes back in the next build, once
    ui_reg_event(s, "hud", UI_EV_VALUE, 1, 0, NULL);
    ui_reg_event(s, "quality", UI_EV_VALUE, 2, 0, NULL);
    ui_reg_event(s, "volume", UI_EV_VALUE, 0, 35, NULL);
    ui_reg_event(s, "name", UI_EV_VALUE, 0, 0, "0123456789012345678901234567890123456789");   // longer than the plugin's buffer
    ui_reg_event(s, "apply", UI_EV_ACTIVATE, 0, 0, NULL);
    ui_reg_event(s, "f1", UI_EV_ACTIVATE, 2, 0, NULL);        // its second action
    ui_reg_event(s, "bad id", UI_EV_ACTIVATE, 0, 0, NULL);    // not an id: dropped
    ui_reg_event(s + 1000, "apply", UI_EV_ACTIVATE, 0, 0, NULL);   // no such content: dropped
    info.opened = 0;
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK);
    it = ui_pass_items(p, &n);
    CHECK(B.toggle == 1 && it[2].ivalue == 1 && B.choice == 2 && it[3].ivalue == 2);
    CHECK(B.range_changed && B.range == 35 && it[4].num == 35);
    CHECK(B.text_changed && strlen(B.text) == sizeof B.text - 1 && !strcmp(it[5].value, B.text));
    CHECK(B.pressed == 1 && B.activated == 1 && B.item == 3 && !B.action && B.b->opened == 0);
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK);
    CHECK(!B.pressed && !B.activated && !B.item && !B.text_changed && B.toggle == 1);
    // a value outside what the row takes is not applied
    ui_reg_event(s, "quality", UI_EV_VALUE, 7, 0, NULL);
    ui_reg_event(s, "volume", UI_EV_VALUE, 0, 1e9, NULL);
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK && B.choice == 2 && B.range == 35);
    // events of a content that left the screen are forgotten
    ui_reg_event(s, "apply", UI_EV_ACTIVATE, 0, 0, NULL);
    ui_reg_events_drop(s);
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK && !B.pressed);
    // more events than a pass takes, and than the registry keeps: the build still runs
    for (int i = 0; i < UI_EVENTS * 2; i++) ui_reg_event(s, "apply", UI_EV_ACTIVATE, 0, 0, NULL);
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK && B.pressed);

    // the builder outside its build does nothing
    B.b->text(B.b, 0, "late");
    CHECK(!B.b->button(B.b, "apply", "late", 0));
    it = ui_pass_items(p, &n);
    CHECK(n == 12);

    // limits: 512 descriptors, the list still closed; 64 KiB of text
    B.flood = 2 * UI_PASS_ITEMS;
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK);
    it = ui_pass_items(p, &n);
    CHECK(n == UI_PASS_ITEMS && it[n - 1].kind == UI_ITEM_LIST_END && ui_pass_dropped(p) == 2 * UI_PASS_ITEMS - (UI_PASS_ITEMS - 12));
    B.flood = 0, B.big = 1;
    CHECK(ui_reg_build(p, s, &info) == UI_BUILD_OK);
    it = ui_pass_items(p, &n);
    CHECK(n > 12 && n < 12 + 100 && ui_pass_dropped(p) == 12 + 100 - n && it[n - 1].kind == UI_ITEM_LIST_END);
    CHECK(strlen(it[11].label) == UI_STRING_MAX - 1);   // a paragraph is cut at 1023 bytes
    B.big = 0;

    // what a build may not pass is left out and counted
    UiReg bad = r;
    strcpy(bad.id, "bad"), bad.build = bad_build;
    uint32_t sb = ui_reg_set(&bad, &why);
    CHECK(sb && ui_reg_build(p, sb, &info) == UI_BUILD_OK);
    it = ui_pass_items(p, &n);
    CHECK(n == 2 && ui_pass_dropped(p) == 9);
    CHECK(it[0].kind == UI_ITEM_RANGE && !strcmp(it[0].fmt, "%g") && it[0].step > 0 && it[1].kind == UI_ITEM_SPACER && it[1].h == 0);

    // removed while shown: the next build says so and the pass is empty
    CHECK(ui_reg_remove(3, MKW_UI_PAGE, "demo") == 1 && ui_reg_build(p, s, &info) == UI_BUILD_GONE);
    ui_pass_items(p, &n);
    CHECK(n == 0 && !locks);
    ui_pass_free(p);
    ui_reg_owner_close(3);
    return 0;
}

// ---- the descriptors added within version 1
static struct {
    int item, name_changed, code_changed, asked, ask_calls, ask_on;
    char name[17], code[9];
} E;

static void extra_build(const MkwUiBuilder *b, void *user) {
    static const char *const acts[] = {"Watch"}, *const yes[] = {"Delete", "Keep"};
    (void)user;
    b->list_begin(b, "laps", NULL);
    MkwUiListItem li = {.size = sizeof li, .flags = MKW_UI_BUSY, .id = "ana", .title = "Ana", .detail = "1:02.3",
                        .subtitle = "Best lap", .icon = {MKW_UI_ICON_AVATAR, 9, "Ana"}, .badge = 1,
                        .tone = MKW_UI_TONE_OK, .actions = acts, .n_actions = 1};
    E.item = b->list_item2(b, &li);
    li.size = 8;   // a struct that ends before the title
    b->list_item2(b, &li);
    b->list_item2(b, NULL);
    b->list_end(b);
    MkwUiTextRule rule = {.size = sizeof rule, .flags = MKW_INPUT_NAME, .min_chars = 3, .max_chars = 16, .rule = "3 to 16"};
    E.name_changed = b->row_text2(b, "name", "Name", NULL, E.name, sizeof E.name, &rule);
    E.code_changed = b->row_text(b, "code", "Code", NULL, E.code, sizeof E.code, MKW_INPUT_CODE);
    b->progress(b, "Replay", 0.25f, "25 %", MKW_UI_TONE_OK);
    b->progress(b, "Download", -1, NULL, 99);
    b->progress(b, "Over", 7, NULL, 0);
    if (E.ask_on) E.asked = b->ask(b, "del", "Delete this profile?", "It cannot be undone.", yes, 2, MKW_UI_BUTTON_DANGER), E.ask_calls++;
    b->ask(b, "bad", "No answers", NULL, yes, 0, 0);
    b->document(b, "guide");
    b->document(b, "has space");
}

static int answers, answered = 99;
static char answered_id[UI_ID_MAX];
static void on_answer(void *user, const char *id, int32_t answer) {
    if (locks) abort();
    *(int *)user += 1;
    answered = answer;
    snprintf(answered_id, sizeof answered_id, "%s", id);
}

// The host's textures for the registrations made here: create hands out fake_next, so hold() makes owner the holder of
// a given handle (a descriptor or a canvas names only its own owner's textures).
static uint32_t fake_next, fake_destroyed;
static uint32_t fake_create(int w, int h, const uint8_t *rgba, int row_bytes, int flags) {
    (void)w, (void)h, (void)rgba, (void)row_bytes, (void)flags;
    return fake_next;
}
static int fake_update(uint32_t t, const uint8_t *rgba, int row_bytes) { (void)t, (void)rgba, (void)row_bytes; return 1; }
static void fake_destroy(uint32_t t) { fake_destroyed = t; }
static const UiTextures fake_textures = {fake_create, fake_update, fake_destroy};
static uint32_t hold(uint32_t owner, uint32_t handle) {
    ui_reg_set_textures(&fake_textures);
    fake_next = handle;
    return ui_tex_create(owner, 1, 1, NULL, 4, 0);
}

static int test_textures(void) {
    CHECK(ui_reg_owner_open(5, "a") && ui_reg_owner_open(6, "b"));
    CHECK(hold(5, 50) == 50 && hold(6, 60) == 60 && ui_tex_count(5) == 1);
    CHECK(ui_tex_own(5, 50) == 50 && ui_tex_own(6, 50) == 0 && ui_tex_own(UI_OWNER_CORE, 50) == 50);
    CHECK(!ui_tex_update(6, 50, NULL, 4) && ui_tex_update(5, 50, NULL, 4));   // only its holder updates it
    fake_destroyed = 0;
    ui_tex_destroy(6, 50);
    CHECK(fake_destroyed == 0 && ui_tex_own(5, 50) == 50);                       // nor destroys it
    CHECK(!ui_tex_create(5, 8192, 8192, NULL, 8192 * 4, 0));                    // past one mod's bytes
    CHECK(!ui_tex_create(5, 0, 4, NULL, 0, 0) && !ui_tex_create(0, 4, 4, NULL, 16, 0));
    for (uint32_t i = 1; i < UI_TEX_PER_OWNER; i++) CHECK(hold(5, 100 + i) == 100 + i);
    CHECK(ui_tex_count(5) == UI_TEX_PER_OWNER && hold(5, 999) == 0);            // past one mod's count
    fake_next = 0;
    CHECK(!ui_tex_create(6, 4, 4, NULL, 16, 0) && ui_tex_count(6) == 1);       // the host refused: no slot kept
    ui_reg_owner_close(5);                                                       // its textures go with its UI
    CHECK(ui_tex_count(5) == 0 && fake_destroyed && ui_tex_own(5, 50) == 0 && ui_tex_count(6) == 1);
    ui_reg_owner_close(6);
    CHECK(ui_tex_count(6) == 0);
    return 0;
}

static int test_extras(void) {
    const char *why = NULL;
    int n = 0;
    CHECK(MKW_INPUT_NAME == 4 && MKW_INPUT_CODE == 8 && !(MKW_INPUT_NAME & (MKW_INPUT_PASSWORD | MKW_INPUT_DIGITS)));
    CHECK(ui_reg_owner_open(3, "extras") && ui_reg_owner_open(4, "other") && hold(3, 9) == 9);
    UiReg r = {.owner = 3, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_CONTENT, .build = extra_build};
    strcpy(r.id, "extras");
    uint32_t s = ui_reg_set(&r, &why);
    UiPass *p = ui_pass_new();
    CHECK(s && p);
    strcpy(E.name, "Ana"), E.ask_on = 1;
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && ui_pass_owner(p) == 3);
    const UiItem *it = ui_pass_items(p, &n);
    CHECK(n == 10 && ui_pass_dropped(p) == 4);   // two items without a title, a question without answers, a bad document id
    CHECK(it[1].kind == UI_ITEM_LIST_ITEM && it[1].icon_kind == MKW_UI_ICON_AVATAR && it[1].texture == 9 &&
          !strcmp(it[1].icon, "Ana") && !strcmp(it[1].desc, "Best lap") && !strcmp(it[1].value, "1:02.3") &&
          it[1].style == MKW_UI_TONE_OK && (it[1].flags & UI_ITEMF_BUSY) && !(it[1].flags & UI_ITEMF_DISABLED) &&
          it[1].n_names == 1 && it[0].ivalue == 1);
    CHECK(it[3].kind == UI_ITEM_TEXT_FIELD && it[3].style == MKW_INPUT_NAME && it[3].lo == 3 && it[3].hi == 16 &&
          !strcmp(it[3].fmt, "3 to 16") && it[3].ivalue == 16);
    CHECK(it[4].kind == UI_ITEM_TEXT_FIELD && it[4].style == MKW_INPUT_CODE && it[4].lo == 0 && it[4].hi == 8 && !it[4].fmt[0]);
    CHECK(it[5].kind == UI_ITEM_PROGRESS && it[5].num == 0.25 && it[5].style == MKW_UI_TONE_OK && !strcmp(it[5].value, "25 %"));
    CHECK(it[6].kind == UI_ITEM_PROGRESS && it[6].num == -1 && it[6].style == MKW_UI_TONE_NORMAL && it[7].num == 1);
    CHECK(it[8].kind == UI_ITEM_ASK && !strcmp(it[8].id, "del") && it[8].n_names == 2 && !strcmp(it[8].names[1], "Keep") &&
          it[8].style == MKW_UI_BUTTON_DANGER && !strcmp(it[8].value, "It cannot be undone.") && !E.asked);
    CHECK(it[9].kind == UI_ITEM_DOCUMENT && !strcmp(it[9].id, "guide"));

    // a name takes only its characters and no more than its rule says; a code's letters become capitals
    ui_reg_event(s, "name", UI_EV_VALUE, 0, 0, "Mar\xc3\xad" "a Jos\xc3\xa9" "_-99!0123456789abcdef");
    ui_reg_event(s, "code", UI_EV_VALUE, 0, 0, "ab-12 cd.9zzzz");
    ui_reg_event(s, "ana", UI_EV_ACTIVATE, 1, 0, NULL);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && E.name_changed && E.code_changed && E.item == 2);
    CHECK(!strcmp(E.name, "MaraJos_-9901234") && strlen(E.name) == 16 && !strcmp(E.code, "AB12CD9Z"));

    // a question: answered once (the build after it no longer lists it), dismissed as -1, an answer it has not as -1
    ui_reg_event(s, "del", UI_EV_ACTIVATE, 0, 0, NULL);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && E.asked == 1);
    it = ui_pass_items(p, &n);
    CHECK(n == 9 && it[8].kind == UI_ITEM_DOCUMENT);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && E.asked == 0);
    ui_pass_items(p, &n);
    CHECK(n == 10);
    ui_reg_event(s, "del", UI_EV_ACTIVATE, -1, 0, NULL);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && E.asked == -1);
    ui_reg_event(s, "del", UI_EV_ACTIVATE, 5, 0, NULL);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_OK && E.asked == -1);
    ui_pass_free(p);

    // documents: kept by owner and id, cut at 256 KiB and at a character, each set a new revision
    static char big[UI_DOC_MAX + 100];
    char *copy;
    uint32_t rev = 0, rev2 = 0;
    CHECK(!ui_reg_doc_rev(3, "guide") && !ui_reg_doc_copy(3, "guide", &rev));
    CHECK(ui_reg_doc_set(3, "guide", "# Replays\n\nWe keep\x01nothing.XXXX", 27, &why));   // len, not the NUL, ends it
    rev = ui_reg_doc_rev(3, "guide");
    copy = ui_reg_doc_copy(3, "guide", &rev2);
    CHECK(rev && rev2 == rev && copy && !strcmp(copy, "# Replays\n\nWe keep nothing.") && !ui_reg_doc_rev(4, "guide"));
    free(copy);
    memset(big, 'a', sizeof big - 1);
    memcpy(big + UI_DOC_MAX - 1, "\xc3\xa9", 2);   // a character across the limit goes whole
    CHECK(ui_reg_doc_set(3, "guide", big, sizeof big - 1, &why) && ui_reg_doc_rev(3, "guide") != rev);
    copy = ui_reg_doc_copy(3, "guide", NULL);
    CHECK(copy && strlen(copy) == UI_DOC_MAX - 1);
    free(copy);
    CHECK(!ui_reg_doc_set(3, "bad id", "x", 1, &why) && why && !ui_reg_doc_set(9, "x", "x", 1, &why) && has(why, "closed"));
    for (int i = 0; i < UI_OWNER_DOCS; i++) {
        char id[8];
        snprintf(id, sizeof id, "d%d", i);
        CHECK((ui_reg_doc_set(3, id, "x", 1, &why) != 0) == (i < UI_OWNER_DOCS - 1));
    }
    CHECK(has(why, "too many") && ui_reg_doc_set(4, "d0", "other", 5, &why));   // one plugin's limit is not another's
    CHECK(ui_reg_doc_set(3, "d0", NULL, 0, &why) && !ui_reg_doc_rev(3, "d0") && ui_reg_doc_set(3, "d0", NULL, 0, &why));
    CHECK(ui_reg_remove(3, MKW_UI_DOCUMENT, "d1") == 1 && ui_reg_remove(3, MKW_UI_ANY, "guide") == 1 && !ui_reg_doc_rev(3, "guide"));

    // questions: a queue, the oldest first; the same owner and id replaces in place under a new token
    UiAsk a = {.owner = 3, .n_answers = 2, .style = MKW_UI_BUTTON_DANGER, .answer = on_answer, .user = &answers}, got;
    strcpy(a.id, "watch"), strcpy(a.title, "Watch Ana's ghost?"), strcpy(a.answers[0], "Watch"), strcpy(a.answers[1], "Later");
    CHECK(!ui_reg_ask_peek(&got));
    uint32_t t1 = ui_reg_ask(&a, &why);
    CHECK(t1 && ui_reg_ask_peek(&got) && got.token == t1 && !strcmp(got.answers[1], "Later") && got.n_answers == 2);
    strcpy(a.title, "Watch Bo's ghost?");
    uint32_t t2 = ui_reg_ask(&a, &why);
    CHECK(t2 && t2 != t1 && ui_reg_ask_peek(&got) && got.token == t2 && !strcmp(got.title, "Watch Bo's ghost?"));
    UiAsk bad = a;
    bad.n_answers = 0;
    CHECK(!ui_reg_ask(&bad, &why) && why);
    bad = a, bad.n_answers = 5;
    CHECK(!ui_reg_ask(&bad, &why) && why);
    bad = a, bad.title[0] = 0;
    CHECK(!ui_reg_ask(&bad, &why) && why);
    bad = a, bad.owner = 9;
    CHECK(!ui_reg_ask(&bad, &why) && has(why, "closed"));
    strcpy(a.id, "second");
    CHECK(ui_reg_ask(&a, &why));
    strcpy(a.id, "third");
    CHECK(!ui_reg_ask(&a, &why) && has(why, "too many"));
    a.owner = 4;
    uint32_t t4 = ui_reg_ask(&a, &why);
    CHECK(t4 && ui_reg_ask_peek(&got) && got.token == t2);
    CHECK(ui_reg_ask_answer(t1, 0) == 0 && answers == 0);   // replaced: its token names nothing
    CHECK(ui_reg_ask_answer(t2, 1) == 1 && answers == 1 && answered == 1 && !strcmp(answered_id, "watch") && !locks);
    CHECK(ui_reg_ask_answer(t2, 1) == 0 && ui_reg_ask_peek(&got) && !strcmp(got.id, "second"));
    CHECK(ui_reg_remove(3, MKW_UI_ASK, "second") == 1 && ui_reg_ask_peek(&got) && got.token == t4);
    CHECK(ui_reg_ask_answer(t4, 7) == 1 && answered == -1 && answers == 2);   // an answer it has not: dismissed
    // a closed owner's questions and documents go, unanswered
    a.owner = 3, strcpy(a.id, "late");
    CHECK(ui_reg_ask(&a, &why));
    ui_reg_owner_close(3), ui_reg_owner_close(4);
    CHECK(!ui_reg_ask_peek(&got) && !ui_reg_doc_rev(3, "d2") && !ui_reg_doc_rev(4, "d0") && answers == 2 && !locks);
    return 0;
}

// ---- a canvas
static void canvas_draw(const MkwUiCanvas *c, void *user) {
    static const MkwDrawVert v[4] = {{0, 0, 0, 0, ~0u}, {50, 0, 1, 0, ~0u}, {50, 50, 1, 1, ~0u}, {0, 50, 0, 1, ~0u}};
    static const uint16_t idx[9] = {0, 1, 2, 0, 2, 3, 0, 1, 9};
    static const MkwDrawCmd cmd[] = {
        {{-10, -10, 1000, 1000}, 7, 0, 0, 6},   // good; its clip is cut to the box
        {{0, 0, 10, 10}, 7, 0, 6, 3},           // an index outside the vertices
        {{0, 0, 10, 10}, 7, 0, 0, 4},           // not whole triangles
        {{0, 0, 10, 10}, 7, 0, 6, 9},           // past the indices
        {{0, 0, 10, 10}, 7, 4, 0, 3},           // no vertex at its offset
        {{20, 20, 10, 10}, 7, 0, 0, 3},         // an empty clip
        {{5, 5, 30, 30}, 8, 0, 3, 3},           // good
    };
    MkwDrawList l[2] = {{v, idx, cmd, 4, 9, 7}, {v, idx, cmd, 4, 9, 1}};
    if (locks || c->size != sizeof *c || c->width != 200 || c->height != 100) abort();
    *(int *)user += 1;
    c->triangles(c, l, 2);
    c->triangles(c, NULL, 1);
    MkwDrawList huge = {v, idx, cmd, UI_CANVAS_VTX, 9, 1};   // more than a canvas holds: left out, not read
    c->triangles(c, &huge, 1);
}

static void canvas_build(const MkwUiBuilder *b, void *user) {
    b->text(b, 0, "above");
    b->canvas(b, "cam", 0, 120, canvas_draw, user);
    for (int i = 0; i < UI_PASS_CANVASES + 2; i++) b->canvas(b, "more", 10, 10, canvas_draw, user);
}

static int test_canvas(void) {
    const char *why = NULL;
    int n = 0, draws = 0;
    UiReg r = {.owner = 4, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_CONTENT, .build = canvas_build, .user = &draws};
    strcpy(r.id, "cam");
    CHECK(ui_reg_owner_open(4, "canvas") && hold(4, 7) == 7 && hold(4, 8) == 8);
    uint32_t s = ui_reg_set(&r, &why);
    UiPass *p = ui_pass_new();
    CHECK(s && p && ui_reg_build(p, s, NULL) == UI_BUILD_OK);
    const UiItem *it = ui_pass_items(p, &n);
    CHECK(n == 1 + UI_PASS_CANVASES && ui_pass_dropped(p) == 3 && it[1].kind == UI_ITEM_CANVAS && it[1].h == 120);
    UiCanvasDraw d;
    CHECK(ui_reg_canvas(p, 0, 200, 100, 1, 0.016f, &d) == 0);   // not a canvas
    CHECK(ui_reg_canvas(p, 1, 200, 100, 1, 0.016f, &d) == 1 && draws == 1);
    CHECK(d.n_vtx == 8 && d.n_idx == 18 && d.n_cmd == 3);
    CHECK(d.cmd[0].clip[0] == 0 && d.cmd[0].clip[1] == 0 && d.cmd[0].clip[2] == 200 && d.cmd[0].clip[3] == 100);
    CHECK(d.cmd[1].texture == 8 && d.cmd[1].idx_offset == 3 && d.cmd[1].clip[2] == 30);
    CHECK(d.cmd[2].vtx_offset == 4 && d.cmd[2].idx_offset == 9 && d.cmd[2].idx_count == 6);   // the second list, moved
    for (uint32_t c = 0; c < d.n_cmd; c++)
        for (uint32_t i = 0; i < d.cmd[c].idx_count; i++)
            CHECK(d.cmd[c].vtx_offset + d.idx[d.cmd[c].idx_offset + i] < d.n_vtx);
    CHECK(ui_reg_canvas(p, 1, 0, 100, 1, 0.016f, &d) == 0 && draws == 1);   // no box: not drawn
    ui_pass_free(p);
    ui_reg_owner_close(4);
    ui_reg_set_textures(NULL);   // the host sets its own after (ui_ext): none until then
    return 0;
}

// ---- faults (the platform's real guard)
#ifdef T_REAL_GUARD
static int crashes, told;
static void crash_report(const PlatCrash *c) {   // a fault outside a guard: the process's end, as main.c's handler
    printf("failed: unguarded %s at %s+%#llx\n", c->what, c->module ? c->module : "?", (unsigned long long)c->offset);
    fflush(stdout);
    crashes++;
    exit(3);
}
static void fault_told(void *user) { *(int *)user += 1; }
static void faulting_build(const MkwUiBuilder *b, void *user) {
    b->text(b, 0, "before the fault");
    b->list_begin(b, "l", NULL);
    *(volatile int *)user = 1;   // user is a bad address
    b->text(b, 0, "never");
}
static void zero_div_draw(const MkwUiCanvas *c, void *user) {
    volatile int seven = 7, zero = 0;   // both read at run time: 1 / x compiles to compares, without a division
    (void)c;
    *(int *)user = seven / zero;
}
static void canvas_fault_build(const MkwUiBuilder *b, void *user) { b->canvas(b, "c", 10, 10, zero_div_draw, user); }
static void faulting_activate(void *user) { ((void (*)(void))user)(); }   // a call to a wild address

static int test_faults(void) {
    const char *why = NULL;
    int n = 1, sink = 0;
    UiReg out[8];
    UiNotice note;
    UiPass *p = ui_pass_new();
    CHECK(p);
    while (ui_reg_notice_take(&note)) {}

    // a build: the owner's registrations go, the pass is empty, one notice, on_fault once, nothing registered after
    CHECK(ui_reg_owner_open(5, "faulty") && ui_reg_owner_open(6, "healthy"));
    ui_reg_owner_on_fault(5, fault_told, &told);
    UiReg r = {.owner = 5, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_CONTENT, .build = faulting_build, .user = (void *)16};
    strcpy(r.id, "boom");
    uint32_t s = ui_reg_set(&r, &why);
    UiReg tab = {.owner = 5, .kind = MKW_UI_TAB, .variant = MKW_UI_TAB_OVERLAY};
    strcpy(tab.id, "replays"), strcpy(tab.title, "Replays"), strcpy(tab.page, "boom");
    UiReg ok = {.owner = 6, .kind = MKW_UI_PAGE, .variant = MKW_UI_LAYOUT_CONTENT, .build = noop_build};
    strcpy(ok.id, "fine");
    uint32_t s_ok = ui_reg_set(&ok, &why);
    CHECK(s && s_ok && ui_reg_set(&tab, &why));
    ui_reg_event(s, "x", UI_EV_ACTIVATE, 0, 0, NULL);
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_FAULT);
    ui_pass_items(p, &n);
    CHECK(n == 0 && !locks && told == 1);
    CHECK(ui_reg_owner_state(5) == UI_OWNER_FAULTED && ui_reg_owner_state(6) == UI_OWNER_OPEN);
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, 8) == 1 && out[0].owner == 6);
    CHECK(ui_reg_list(MKW_UI_TAB, UI_OWNER_ANY, NULL, out, 8) == 0);
    CHECK(ui_reg_notice_take(&note) && note.owner == 5 && note.kind == UI_NOTICE_FAULT && !strcmp(note.mod, "faulty") &&
          has(note.detail, "build") && !ui_reg_notice_take(&note));
    CHECK(!ui_reg_set(&r, &why) && has(why, "closed") && !ui_reg_owner_open(5, "faulty"));
    CHECK(ui_reg_build(p, s, NULL) == UI_BUILD_GONE && ui_reg_build(p, s_ok, NULL) == UI_BUILD_OK);

    // a canvas's draw (a division by zero), then an activate (a wild call): the same end for their owner
    ok.build = canvas_fault_build, ok.user = &sink;
    CHECK(ui_reg_set(&ok, &why) == s_ok && ui_reg_build(p, s_ok, NULL) == UI_BUILD_OK);
    UiCanvasDraw d;
    CHECK(ui_reg_canvas(p, 0, 10, 10, 1, 0.016f, &d) == -1 && ui_reg_owner_state(6) == UI_OWNER_FAULTED && !d.n_cmd);
    CHECK(ui_reg_notice_take(&note) && has(note.detail, "canvas"));
    CHECK(ui_reg_owner_open(7, "wild"));
    UiReg home = {.owner = 7, .kind = MKW_UI_HOME_ITEM, .variant = MKW_UI_HOME_DOCK, .activate = faulting_activate,
                  .user = (void *)(uintptr_t)0x10};
    strcpy(home.id, "h"), strcpy(home.title, "H");
    uint32_t sh = ui_reg_set(&home, &why);
    CHECK(sh && ui_reg_activate(sh) == -1 && ui_reg_owner_state(7) == UI_OWNER_FAULTED && ui_reg_activate(sh) == 0);
    CHECK(ui_reg_notice_take(&note) && has(note.detail, "activate") && !crashes && !locks);
    // the guard is still good after three faults
    CHECK(ui_reg_owner_open(8, "again"));
    r.owner = 8;
    s = ui_reg_set(&r, &why);
    CHECK(s && ui_reg_build(p, s, NULL) == UI_BUILD_FAULT && ui_reg_owner_state(8) == UI_OWNER_FAULTED);
    CHECK(ui_reg_notice_take(&note) && note.owner == 8 && !ui_reg_notice_take(&note));
    ui_pass_free(p);
    return 0;
}
#endif

// ---- a mod's catalogs (mod_text.c, MkwUiApi.text / format, the builder's tr / trf, a registration's *_key)
static int put(const char *dir, const char *lang, const char *text, size_t len) {
    char path[1200];
    snprintf(path, sizeof path, "%s/i18n/%s.json", dir, lang);
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    size_t w = fwrite(text, 1, len, f);
    return fclose(f) == 0 && w == len;
}
#define PUT(dir, lang, text) put(dir, lang, text, strlen(text))

static void text_build(const MkwUiBuilder *b, void *user) {
    (void)user;
    static const char *const names[] = {"n"}, *const values[] = {"3"};
    b->section(b, b->tr(b, "title", "Fallback"));
    b->text(b, MKW_UI_TONE_NORMAL, b->trf(b, "saved", "{n} here", names, values, 1));
    b->text(b, MKW_UI_TONE_NORMAL, b->tr(b, "no.such.key", "Plain"));
    b->text(b, MKW_UI_TONE_NORMAL, b->trf(b, "no.such.key", "{n} of {m}", names, values, 1));
}

// dir: a mod's folder with an empty i18n folder in it (test_ui_registry.py makes it). Called as the game, its
// extension started.
static int test_text(const char *dir) {
    // the catalogs: English, Brazilian Portuguese over Portuguese, German with entries that break a rule, French that
    // is no object of texts, Italian over the size limit, Dutch with more entries than a catalog holds; no Japanese
    CHECK(PUT(dir, "en", "{\n  \"title\": \"Ghosts\",\n  \"saved\": \"{n} saved\",\n  \"only.en\": \"English only\",\n"
                         "  \"hello\": \"Hello, {name}! {name} has {n} of {max} {unknown} {\",\n"
                         "  \"esc\": \"A\\u00e9\\n\\\"q\\\" \\ud83d\\ude00 \\ud83d \\/\"\n}\n"));
    CHECK(PUT(dir, "pt-BR", "\xef\xbb\xbf{\"title\":\"Fantasmas\",\"saved\":\"{n} salvos\"}"));
    CHECK(PUT(dir, "pt", "{ \"title\": \"Fantasmas (PT)\", \"only.pt\": \"S\xc3\xb3 em pt\", \"saved\": \"\" }"));
    static char big[MOD_TEXT_FILE_MAX + 4096];
    int at = snprintf(big, sizeof big, "{\"title\":\"Geister\",\"bad key!\":\"x\",\"nul\":\"a\\u0000b\",\"latin1\":\"caf\xe9\",\"long\":\"");
    memset(big + at, 'x', MOD_TEXT_VALUE_MAX), at += MOD_TEXT_VALUE_MAX;   // one byte more than a text may have
    at += snprintf(big + at, sizeof big - (size_t)at, "\",\"fits\":\"");
    memset(big + at, 'y', MOD_TEXT_VALUE_MAX - 1), at += MOD_TEXT_VALUE_MAX - 1;
    at += snprintf(big + at, sizeof big - (size_t)at, "\",\"ok\":\"gut\",\"ok\":\"sehr gut\"}");
    CHECK(put(dir, "de", big, (size_t)at));
    CHECK(PUT(dir, "fr", "{\n\"title\": \"Fantomes\",\n\"count\": 5\n}"));
    memset(big, ' ', sizeof big);
    memcpy(big, "{\"title\":\"Fotos\"", 16), big[MOD_TEXT_FILE_MAX] = '}';
    CHECK(put(dir, "it", big, MOD_TEXT_FILE_MAX + 1));
    at = snprintf(big, sizeof big, "{");
    for (int i = 0; i < MOD_TEXT_KEYS + 8; i++) at += snprintf(big + at, sizeof big - (size_t)at, "%s\"k%d\":\"v%d\"", i ? "," : "", i, i);
    at += snprintf(big + at, sizeof big - (size_t)at, "}");
    CHECK(put(dir, "nl", big, (size_t)at));
    CHECK(PUT(dir, "es", "{\"title\":\"Fantasmas\"} x") && PUT(dir, "zh", "{\"title\":\"\xe5\xb9\xbd\xe7\x81\xb5\"}"));

    const MkwUiApi *ui = ui_ext_api("gamma", dir, "t.lib", "ui", 1);
    CHECK(ui && MKW_UI_HAS(ui, MkwUiApi, text) && MKW_UI_HAS(ui, MkwUiApi, format));
    MkwUiApi older = *ui;   // a runtime before the catalogs: its table ends with document_set
    older.size = offsetof(MkwUiApi, text);
    CHECK(!MKW_UI_HAS(&older, MkwUiApi, text) && MKW_UI_HAS(&older, MkwUiApi, document_set));

    // English: the text, and the fallback as it was passed for what is no key or has no text; read once, lazily
    static const char fb[] = "fallback";
    lang_now = L_EN;
    CHECK(!reads_i18n);
    const char *en_title = ui->text(ui->ctx, "title", fb);
    CHECK(!strcmp(en_title, "Ghosts") && reads_i18n == 1 && has(last_log, "i18n/en.json: 5 texts"));
    CHECK(ui->text(ui->ctx, "no.such.key", fb) == fb && ui->text(ui->ctx, "no.such.key", NULL) == NULL);
    char long_key[80];
    memset(long_key, 'k', sizeof long_key - 1), long_key[sizeof long_key - 1] = 0;
    CHECK(ui->text(ui->ctx, NULL, fb) == fb && ui->text(ui->ctx, "", fb) == fb && ui->text(ui->ctx, "bad key!", fb) == fb &&
          ui->text(ui->ctx, long_key, fb) == fb && ui->text(NULL, "title", fb) == fb && reads_i18n == 1);
    CHECK(!strcmp(ui->text(ui->ctx, "esc", fb), "A\xc3\xa9\n\"q\" \xf0\x9f\x98\x80 \xef\xbf\xbd /"));   // the escapes; half a pair: U+FFFD

    // the chain: the region's file, then the base language's, then English, then the fallback; "" is "not translated"
    lang_now = L_PT_BR;
    const char *br_title = ui->text(ui->ctx, "title", fb);
    CHECK(!strcmp(br_title, "Fantasmas") && !strcmp(ui->text(ui->ctx, "only.pt", fb), "S\xc3\xb3 em pt") &&
          !strcmp(ui->text(ui->ctx, "only.en", fb), "English only") && ui->text(ui->ctx, "no.such.key", fb) == fb && reads_i18n == 3);
    lang_now = L_PT;
    CHECK(!strcmp(ui->text(ui->ctx, "title", fb), "Fantasmas (PT)") && !strcmp(ui->text(ui->ctx, "saved", fb), "{n} saved") && reads_i18n == 3);
    lang_now = L_ZH;   // a script's code has a base too: zh-Hant reads zh.json when there is no zh-Hant.json
    CHECK(!strcmp(ui->text(ui->ctx, "title", fb), "\xe5\xb9\xbd\xe7\x81\xb5") && !strcmp(ui->text(ui->ctx, "only.en", fb), "English only"));
    lang_now = L_JA;   // no catalog at all: English
    CHECK(ui->text(ui->ctx, "title", fb) == en_title);
    // a text given before stays what it was after the language changed, and is the same one when asked for again
    CHECK(!strcmp(en_title, "Ghosts") && !strcmp(br_title, "Fantasmas"));
    lang_now = L_PT_BR;
    CHECK(ui->text(ui->ctx, "title", fb) == br_title);

    // entries that break a rule are left out, counted in one line; the rest of the file is used; a key twice: the last
    lang_now = L_DE;
    int before = logged, reads = reads_i18n;
    CHECK(!strcmp(ui->text(ui->ctx, "title", fb), "Geister") && logged == before + 1 && has(last_log, "i18n/de.json: 4 texts; 4 left out"));
    CHECK(!strcmp(ui->text(ui->ctx, "ok", fb), "sehr gut") && strlen(ui->text(ui->ctx, "fits", fb)) == MOD_TEXT_VALUE_MAX - 1 &&
          ui->text(ui->ctx, "long", fb) == fb && ui->text(ui->ctx, "nul", fb) == fb && ui->text(ui->ctx, "latin1", fb) == fb &&
          logged == before + 1 && reads_i18n == reads + 1);
    // a file that is no object of texts is ignored as a whole, said once with its line: the language shows English
    lang_now = L_FR;
    before = logged, reads = reads_i18n;
    CHECK(ui->text(ui->ctx, "title", fb) == en_title && logged == before + 1 && has(last_log, "i18n/fr.json, line 3") && has(last_log, "ignored"));
    CHECK(ui->text(ui->ctx, "title", fb) == en_title && ui->text(ui->ctx, "count", fb) == fb && logged == before + 1 && reads_i18n == reads + 1);
    lang_now = L_ES;
    before = logged;
    CHECK(ui->text(ui->ctx, "title", fb) == en_title && logged == before + 1 && has(last_log, "follows the closing }"));
    // a file over the size limit is not read at all
    lang_now = L_IT;
    before = logged, reads = reads_i18n;
    CHECK(ui->text(ui->ctx, "title", fb) == en_title && logged == before + 1 && has(last_log, "larger than") && reads_i18n == reads);
    // more entries than a catalog holds: the first 8192
    lang_now = L_NL;
    before = logged;
    CHECK(!strcmp(ui->text(ui->ctx, "k0", fb), "v0") && !strcmp(ui->text(ui->ctx, "k8191", fb), "v8191") &&
          ui->text(ui->ctx, "k8192", fb) == fb && logged == before + 2 && has(last_log, "8192 texts"));

    // format: {name} by name, as often as it stands; what names nothing stays; cut at a character; nothing to format
    static const char *const names[] = {"name", "n", "max", NULL}, *const values[] = {"Ana", "2", NULL, "x"};
    char out[128], small[10];
    lang_now = L_EN;
    CHECK(ui->format(ui->ctx, "hello", fb, names, values, 4, out, sizeof out) == strlen(out) &&
          !strcmp(out, "Hello, Ana! Ana has 2 of  {unknown} {"));
    CHECK(ui->format(ui->ctx, "hello", fb, names, values, 0, out, sizeof out) && !strcmp(out, "Hello, {name}! {name} has {n} of {max} {unknown} {"));
    CHECK(ui->format(ui->ctx, "hello", fb, NULL, NULL, 3, out, sizeof out) && has(out, "{name}"));
    CHECK(ui->format(ui->ctx, "no.such.key", "{n}/{n}", names, values, 2, out, sizeof out) == 3 && !strcmp(out, "2/2"));
    CHECK(ui->format(ui->ctx, "esc", fb, names, values, 2, small, 3) == 1 && !strcmp(small, "A"));   // not half of the e with its accent
    static const char *const one[] = {"v"}, *const wide[] = {"\xe5\xb9\xbd\xe7\x81\xb5\xe5\xb9\xbd\xe7\x81\xb5"};
    CHECK(ui->format(ui->ctx, "no.such.key", "ab{v}", one, wide, 1, small, sizeof small) == 8 && !strcmp(small, "ab\xe5\xb9\xbd\xe7\x81\xb5"));
    CHECK(ui->format(ui->ctx, "no.such.key", NULL, names, values, 2, out, sizeof out) == 0 && !out[0] &&
          ui->format(ui->ctx, "hello", fb, names, values, 2, NULL, 0) == 0 && ui->format(ui->ctx, "hello", fb, names, values, 2, out, 0) == 0);
    static const char *many_n[20], *many_v[20];
    for (int i = 0; i < 20; i++) many_n[i] = i == 15 ? "p" : i == 16 ? "q" : "zz", many_v[i] = "!";
    CHECK(ui->format(ui->ctx, "no.such.key", "{p}{q}", many_n, many_v, 20, out, sizeof out) == 4 && !strcmp(out, "!{q}"));   // 16 names

    // registrations with a key: read in the language of the moment by whoever lists them; the title set beside the
    // key shows when no catalog has it; the lists' version says the language changed
    UiReg got, out8[8];
    MkwUiPage page = {.size = sizeof page, .layout = MKW_UI_LAYOUT_SIDEBAR_CONTENT, .id = "options", .title = "Gamma", .title_key = "title"};
    MkwUiNavItem nav = {.size = sizeof nav, .page = "options", .id = "laps", .label = "Laps", .label_key = "no.such.key", .build = text_build};
    MkwUiTab tab = {.size = sizeof tab, .id = "replays", .page = "options", .title_key = "title"};   // a key alone will do
    MkwUiHomeItem home = {.size = sizeof home, .kind = MKW_UI_HOME_CARD, .id = "card", .title = "T", .subtitle = "S",
                          .title_key = "title", .subtitle_key = "only.en"};
    CHECK(ui->page(ui->ctx, &page) && ui->nav_item(ui->ctx, &nav) && ui->tab(ui->ctx, &tab) && ui->home_item(ui->ctx, &home));
    uint32_t owner = 0;
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out8, 8) == 2);   // (alpha's and this one)
    for (int i = 0; i < 2; i++)
        if (!strcmp(out8[i].title_key, "title")) owner = out8[i].owner;
    CHECK(owner && ui_reg_find(owner, MKW_UI_PAGE, "options", &got) && !strcmp(got.title, "Ghosts") && !strcmp(got.title_key, "title"));
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, owner, "options", out8, 8) == 1 && !strcmp(out8[0].title, "Laps"));
    CHECK(ui_reg_list(MKW_UI_HOME_ITEM, owner, NULL, out8, 8) == 1 && !strcmp(out8[0].title, "Ghosts") && !strcmp(out8[0].text, "English only"));
    uint32_t tab_serial = 0, version = ui_reg_version();
    CHECK(ui_reg_list(MKW_UI_TAB, owner, NULL, out8, 8) == 1 && !strcmp(out8[0].title, "Ghosts") && (tab_serial = out8[0].serial));
    CHECK(ui_reg_version() == version);
    lang_now = L_PT_BR;
    CHECK(ui_reg_version() != version && ui_reg_get(tab_serial, &got) && !strcmp(got.title, "Fantasmas"));
    CHECK(ui_reg_find(owner, MKW_UI_PAGE, "options", &got) && !strcmp(got.title, "Fantasmas"));
    CHECK(ui_reg_list(MKW_UI_HOME_ITEM, owner, NULL, out8, 8) == 1 && !strcmp(out8[0].title, "Fantasmas") && !strcmp(out8[0].text, "English only"));
    // what is no key is refused; a struct of the size before the keys is taken as it always was
    page.title_key = "bad key!", page.id = "p2";
    CHECK(!ui->page(ui->ctx, &page) && has(last_log, "a text key"));
    page.title_key = long_key;
    CHECK(!ui->page(ui->ctx, &page));
    char mem[sizeof(MkwUiHomeItem)];
    memset(mem, 0x7f, sizeof mem);   // what lies after an older plugin's struct is not read
    home.size = offsetof(MkwUiHomeItem, title_key), home.id = "old", home.title_key = home.subtitle_key = NULL;
    memcpy(mem, &home, home.size);
    CHECK(ui->home_item(ui->ctx, (const MkwUiHomeItem *)(void *)mem) && ui_reg_find(owner, MKW_UI_HOME_ITEM, "old", &got) &&
          !strcmp(got.title, "T") && !got.title_key[0] && !got.text_key[0]);
    nav.size = offsetof(MkwUiNavItem, label_key), nav.id = "old";
    tab.size = offsetof(MkwUiTab, title_key), tab.id = "old", tab.title = "Old";
    CHECK(ui->nav_item(ui->ctx, &nav) && ui->tab(ui->ctx, &tab));
    tab.title = NULL, tab.id = "old2";   // and without the field there is no key: no title
    CHECK(!ui->tab(ui->ctx, &tab));

    // a page that opens as a drawer: its icon, its subtitle (by key too) kept; a struct that ends before present is a
    // PAGE whatever lies after it; a way of presenting that is none is refused
    MkwUiPage drawer = {.size = sizeof drawer, .layout = MKW_UI_LAYOUT_CONTENT, .id = "ghosts", .title = "Ghosts", .build = text_build,
                        .present = MKW_UI_PRESENT_DRAWER, .icon = {MKW_UI_ICON_NAMED, 0, "clock"}, .subtitle = "5 of 8 saved"};
    CHECK(ui->page(ui->ctx, &drawer) && ui_reg_find(owner, MKW_UI_PAGE, "ghosts", &got) && got.present == MKW_UI_PRESENT_DRAWER &&
          got.icon_kind == MKW_UI_ICON_NAMED && !strcmp(got.icon, "clock") && !strcmp(got.text, "5 of 8 saved") && !got.text_key[0]);
    drawer.subtitle = "6 of 8 saved";   // registered again: the header's text changes
    CHECK(ui->page(ui->ctx, &drawer) && ui_reg_find(owner, MKW_UI_PAGE, "ghosts", &got) && !strcmp(got.text, "6 of 8 saved"));
    drawer.subtitle_key = "only.en";
    CHECK(ui->page(ui->ctx, &drawer) && ui_reg_find(owner, MKW_UI_PAGE, "ghosts", &got) && !strcmp(got.text_key, "only.en") &&
          !strcmp(got.text, "English only"));
    drawer.subtitle_key = "bad key!";
    CHECK(!ui->page(ui->ctx, &drawer));
    drawer.subtitle_key = NULL, drawer.present = 2;
    CHECK(!ui->page(ui->ctx, &drawer) && has(last_log, "present"));
    char pmem[sizeof(MkwUiPage)];
    memset(pmem, 0x7f, sizeof pmem);
    drawer.size = offsetof(MkwUiPage, present), drawer.id = "older";
    memcpy(pmem, &drawer, drawer.size);
    CHECK(ui->page(ui->ctx, (const MkwUiPage *)(void *)pmem) && ui_reg_find(owner, MKW_UI_PAGE, "older", &got) &&
          got.present == MKW_UI_PRESENT_PAGE && got.icon_kind == MKW_UI_ICON_NONE && !got.text[0]);
    CHECK(ui->remove(ui->ctx, MKW_UI_PAGE, "older") == 1);

    // a shortcut on the home's hint bar: its button kept; another button, or none of a title, is refused; the
    // button of any other kind of item is not kept; a struct that ends before button has none
    MkwUiHomeItem cut = {.size = sizeof cut, .kind = MKW_UI_HOME_SHORTCUT, .id = "short", .title = "Ghosts", .badge = 2,
                         .page = "ghosts", .button = MKW_UI_BUTTON_Y};
    CHECK(ui->home_item(ui->ctx, &cut) && ui_reg_find(owner, MKW_UI_HOME_ITEM, "short", &got) && got.variant == MKW_UI_HOME_SHORTCUT &&
          got.button == MKW_UI_BUTTON_Y && got.badge == 2 && !strcmp(got.page, "ghosts"));
    cut.button = MKW_UI_BUTTON_X;
    CHECK(ui->home_item(ui->ctx, &cut) && ui_reg_find(owner, MKW_UI_HOME_ITEM, "short", &got) && got.button == MKW_UI_BUTTON_X);
    cut.button = 3;
    CHECK(!ui->home_item(ui->ctx, &cut) && has(last_log, "button"));
    cut.button = MKW_UI_BUTTON_NONE, cut.title = NULL, cut.icon = (MkwUiIcon){MKW_UI_ICON_NAMED, 0, "clock"};
    CHECK(!ui->home_item(ui->ctx, &cut) && has(last_log, "title"));
    cut.title = "Dock", cut.kind = MKW_UI_HOME_DOCK, cut.button = MKW_UI_BUTTON_Y, cut.id = "dock";
    CHECK(ui->home_item(ui->ctx, &cut) && ui_reg_find(owner, MKW_UI_HOME_ITEM, "dock", &got) && got.button == 0);
    cut.kind = 5;
    CHECK(!ui->home_item(ui->ctx, &cut));
    char hmem[sizeof(MkwUiHomeItem)];
    memset(hmem, 0x7f, sizeof hmem);
    cut.kind = MKW_UI_HOME_SHORTCUT, cut.id = "older", cut.size = offsetof(MkwUiHomeItem, button);
    memcpy(hmem, &cut, cut.size);
    CHECK(ui->home_item(ui->ctx, (const MkwUiHomeItem *)(void *)hmem) && ui_reg_find(owner, MKW_UI_HOME_ITEM, "older", &got) &&
          got.button == MKW_UI_BUTTON_NONE);
    CHECK(ui->remove(ui->ctx, MKW_UI_HOME_ITEM, "older") == 1 && ui->remove(ui->ctx, MKW_UI_HOME_ITEM, "dock") == 1 &&
          ui->remove(ui->ctx, MKW_UI_HOME_ITEM, "short") == 1 && ui->remove(ui->ctx, MKW_UI_PAGE, "ghosts") == 1);

    // a build: tr and trf in the language of the build
    UiPass *p = ui_pass_new();
    UiBuildInfo info = {.host = MKW_UI_HOST_GAME, .scale = 1, .language = lang_now};
    int n = 0;
    CHECK(p && ui_reg_list(MKW_UI_NAV_ITEM, owner, "options", out8, 8) == 2);
    CHECK(ui_reg_build(p, out8[0].serial, &info) == UI_BUILD_OK && MKW_UI_HAS((const MkwUiBuilder *)p, MkwUiBuilder, trf));
    const UiItem *it = ui_pass_items(p, &n);
    CHECK(n == 4 && !strcmp(it[0].label, "Fantasmas") && !strcmp(it[1].label, "3 salvos") && !strcmp(it[2].label, "Plain") &&
          !strcmp(it[3].label, "3 of {m}") && !ui_pass_dropped(p));
    lang_now = L_JA;
    CHECK(ui_reg_build(p, out8[0].serial, &info) == UI_BUILD_OK && (it = ui_pass_items(p, &n)) && !strcmp(it[0].label, "Ghosts") &&
          !strcmp(it[1].label, "3 saved"));
    ui_pass_free(p);

    // the catalogs alone: started over, the files are read again; what a mod may keep at once is bounded
    static ModText t;
    mod_text_open(&t, "delta", dir);
    CHECK(!strcmp(mod_text_get(&t, "pt-BR", "title"), "Fantasmas") && !mod_text_get(&t, "pt-BR", "new") &&
          !strcmp(mod_text_get(&t, "../en", "title"), "Ghosts"));   // what is no language code reads as English, and names no file
    CHECK(PUT(dir, "pt-BR", "{\"title\":\"Espectros\",\"new\":\"Novo\"}"));
    CHECK(!strcmp(mod_text_get(&t, "pt-BR", "title"), "Fantasmas"));   // not while its UI is open
    mod_text_open(&t, "delta", dir);
    CHECK(!strcmp(mod_text_get(&t, "pt-BR", "title"), "Espectros") && !strcmp(mod_text_get(&t, "pt-BR", "new"), "Novo"));
    memset(big, ' ', MOD_TEXT_FILE_MAX);
    big[MOD_TEXT_FILE_MAX - 1] = '}';
    static const char *const fat[] = {"ko", "ru", "tr", "uk", "vi"};
    for (int i = 0; i < 5; i++) {
        memcpy(big, "{\"fat\":\"x\"", 10);
        CHECK(put(dir, fat[i], big, MOD_TEXT_FILE_MAX));
    }
    mod_text_open(&t, "delta", dir);   // (en.json and four files of 1 MiB do not fit 4 MiB)
    before = logged;
    CHECK(mod_text_get(&t, "ko", "fat") && mod_text_get(&t, "ru", "fat") && mod_text_get(&t, "tr", "fat") && logged == before + 4);
    CHECK(!mod_text_get(&t, "uk", "fat") && has(last_log, "4 MiB") && !strcmp(mod_text_get(&t, "uk", "title"), "Ghosts") && logged == before + 5);
    static ModText none;   // no folder: nothing is read, nothing is there
    reads = reads_i18n;
    CHECK(!mod_text_get(&none, "en", "title") && !mod_text_get(NULL, "en", "title") && reads_i18n == reads);
    mod_text_open(&t, "delta", NULL);
    CHECK(!mod_text_get(&t, "en", "title"));
    lang_now = L_EN;
    CHECK(!locks);
    return 0;
}

// ---- the extension, in the game
static void *old_table_called;
static const void *never_extension(const char *name, uint32_t version) {
    (void)version;
    old_table_called = (void *)name;
    return NULL;
}
static const void *game_extension(const char *name, uint32_t version) {
    return ui_ext_api("alpha", "game/mods/alpha", "a.lib", name, version);
}
static void closed_cb(void *user) { *(int *)user += 1; }

static int test_game(const char *text_dir) {
    UiReg out[8];
    // a table of a runtime before the extension: it ends where `extension` would be, and what follows is not read
    struct { MkwPluginApi api; } old = {0};
    old.api.size = offsetof(MkwPluginApi, extension);
    old.api.version = MKW_PLUGIN_API_VERSION;
    old.api.extension = never_extension;
    CHECK(!mkw_ui_get(&old.api) && !old_table_called && !mkw_ui_get(NULL));
    old.api.size = sizeof old.api, old.api.extension = NULL;   // a runtime that has the field and no extension
    CHECK(!mkw_ui_get(&old.api));

    MkwPluginApi api = {.size = sizeof api, .version = MKW_PLUGIN_API_VERSION, .extension = game_extension};
    CHECK(!mkw_ui_get(&api));   // before the game's plugins start: no host
    ui_ext_game_start("players/1");
    CHECK(!api.extension("net", 1) && !api.extension("ui", 0) && !api.extension("ui", MKW_UI_VERSION + 1) &&
          !api.extension(NULL, 1));
    const MkwUiApi *ui = mkw_ui_get(&api);
    CHECK(ui && ui == mkw_ui_get(&api) && ui->size == sizeof *ui && ui->version == MKW_UI_VERSION &&
          ui->host == MKW_UI_HOST_GAME && !strcmp(ui->mod_name, "alpha") && !strcmp(ui->language, "en") &&
          !strcmp(ui->profile_name, "Tester") && !strcmp(ui->port_version, "0.0.0-test"));
    CHECK(ui_ext_api("beta", "game/mods/beta", "b.lib", "ui", 1) != ui);   // one table per plugin

    // registrations through the table; a struct smaller than the call needs, a long id and a wrong ctx are refused
    MkwUiPage page = {.size = sizeof page, .layout = MKW_UI_LAYOUT_SIDEBAR_CONTENT, .id = "options", .title = "Photo Mode"};
    CHECK(ui->page(ui->ctx, &page) == 1 && ui->page(NULL, &page) == 0 && ui->page((char *)ui->ctx + 1, &page) == 0);
    MkwUiPage shorter = page;
    shorter.size = 8, shorter.id = "short";
    int before = logged;
    CHECK(ui->page(ui->ctx, &shorter) == 0 && logged == before + 1 && ui->page(ui->ctx, NULL) == 0);
    char long_id[80];
    memset(long_id, 'a', sizeof long_id - 1), long_id[sizeof long_id - 1] = 0;
    page.id = long_id;
    CHECK(ui->page(ui->ctx, &page) == 0);
    MkwUiNavItem nav = {.size = sizeof nav, .page = "options", .id = "hud", .label = "HUD", .build = noop_build,
                        .icon = {MKW_UI_ICON_NAMED, 0, "camera"}, .badge = MKW_UI_BADGE_DOT};
    MkwUiTab tab = {.size = sizeof tab, .id = "replays", .title = "Replays", .page = "options"};
    MkwUiHomeItem home = {.size = sizeof home, .kind = MKW_UI_HOME_DOCK, .id = "ghosts", .title = "Ghosts", .badge = 2,
                          .icon = {MKW_UI_ICON_TEXTURE, 77, NULL}, .page = "options"};
    MkwUiToast toast = {.size = sizeof toast, .tone = MKW_UI_TONE_OK, .title = "Ghost saved"};
    home.icon.texture = ui->texture_create(ui->ctx, 7, 7, NULL, 28, 0);   // its own: 7007 from the stub
    CHECK(home.icon.texture == 7007 && ui->nav_item(ui->ctx, &nav) && ui->tab(ui->ctx, &tab) && ui->home_item(ui->ctx, &home));
    CHECK(ui->toast(ui->ctx, &toast) && ui->toast(ui->ctx, &toast));   // without an id: two toasts
    CHECK(ui_reg_list(MKW_UI_TOAST, UI_OWNER_ANY, NULL, out, 8) == 2 && strcmp(out[0].id, out[1].id));
    CHECK(ui_reg_list(MKW_UI_TAB, UI_OWNER_ANY, NULL, out, 8) == 1 && out[0].variant == MKW_UI_TAB_OVERLAY && !strcmp(out[0].page, "options"));
    CHECK(ui_reg_list(MKW_UI_NAV_ITEM, UI_OWNER_ANY, "options", out, 8) == 1 && !strcmp(out[0].icon, "camera") && out[0].badge == -1);
    CHECK(ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 1 && out[0].icon_texture == 7007 && out[0].badge == 2);
    home.badge = 5;   // set again: updated in place
    CHECK(ui->home_item(ui->ctx, &home) && ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 1 && out[0].badge == 5 && out[0].rev == 2);
    home.kind = 9, home.id = "bad";
    CHECK(!ui->home_item(ui->ctx, &home));

    // what was added within version 1: there by the table's size
    CHECK(MKW_UI_HAS(ui, MkwUiApi, document_set) && MKW_UI_HAS(ui, MkwUiApi, data_dir));
    MkwUiApi first = *ui;   // the first runtime's table ended with on_close
    first.size = offsetof(MkwUiApi, on_close) + sizeof ui->on_close;
    CHECK(!MKW_UI_HAS(&first, MkwUiApi, data_dir));
    char dir[256], tiny[8];
    CHECK(ui->data_dir(ui->ctx, dir, sizeof dir) && !strcmp(dir, "players/1/mod-data/alpha") && !strcmp(made_dir, dir));
    CHECK(!ui->data_dir(ui->ctx, tiny, sizeof tiny) && !tiny[0] && !ui->data_dir(ui->ctx, NULL, 0) && !ui->data_dir(NULL, dir, sizeof dir));
    CHECK(ui->open_url(ui->ctx, "https://example.org/a?b=1&c=%20") == 1 && !strcmp(opened_url, "https://example.org/a?b=1&c=%20"));
    opened_url[0] = 0;
    CHECK(!ui->open_url(ui->ctx, "file:///etc/passwd") && !ui->open_url(ui->ctx, "https://a b") && !ui->open_url(ui->ctx, "https://a\"b") &&
          !ui->open_url(ui->ctx, "steam://run/1") && !ui->open_url(ui->ctx, NULL) && !opened_url[0]);
    steam_console = 1;   // from Big Picture: through Steam's own browser
    CHECK(ui->open_url(ui->ctx, "http://example.org") == 1 && !strcmp(opened_url, "steam://openurl/http://example.org"));
    steam_console = 0, url_opens = 0;   // the system has no handler: the address is the player's to read
    UiAsk shown;
    CHECK(!ui_reg_ask_peek(&shown) && ui->open_url(ui->ctx, "https://example.org/x") == 0);
    CHECK(ui_reg_ask_peek(&shown) && shown.kind == UI_ASK_URL && !strcmp(shown.text, "https://example.org/x") && !shown.answer);
    CHECK(ui_reg_ask_answer(shown.token, 0) == 0 && !ui_reg_ask_peek(&shown));
    url_opens = 1;
    CHECK(ui->clipboard_set(ui->ctx, "SW-1234") == 1 && !strcmp(clip, "SW-1234") && !ui->clipboard_set(ui->ctx, NULL));
    static char long_text[5000];
    memset(long_text, 'x', sizeof long_text - 1);
    CHECK(!ui->clipboard_set(ui->ctx, long_text) && !strcmp(clip, "SW-1234"));
    static const char *const ask_answers[] = {"Watch", "Later"};
    int asked_n = 0;
    MkwUiAsk ask = {.size = sizeof ask, .style = MKW_UI_BUTTON_PRIMARY, .id = "replay", .title = "Ana's replay is ready",
                    .text = "Watch it now?", .answers = ask_answers, .n_answers = 2, .answer = on_answer, .user = &asked_n};
    CHECK(ui->ask(ui->ctx, &ask) == 1 && ui_reg_ask_peek(&shown) && !strcmp(shown.id, "replay") && shown.n_answers == 2 &&
          !strcmp(shown.answers[0], "Watch") && shown.style == MKW_UI_BUTTON_PRIMARY);
    CHECK(ui_reg_ask_answer(shown.token, 0) == 1 && asked_n == 1 && answered == 0 && !strcmp(answered_id, "replay"));
    ask.n_answers = 0;
    CHECK(!ui->ask(ui->ctx, &ask));
    ask.n_answers = 2, ask.size = 16;
    CHECK(!ui->ask(ui->ctx, &ask));
    ask.size = sizeof ask;
    CHECK(ui->ask(ui->ctx, &ask) && ui->remove(ui->ctx, MKW_UI_ASK, "replay") == 1 && !ui_reg_ask_peek(&shown));
    MkwUiWelcome wel = {.size = sizeof wel, .flags = MKW_UI_WELCOME_REQUIRED, .id = "consent", .page = "options", .order = 2};
    CHECK(ui->welcome(ui->ctx, &wel) && ui_reg_list(MKW_UI_WELCOME, UI_OWNER_ANY, NULL, out, 8) == 1 &&
          out[0].variant == MKW_UI_WELCOME_REQUIRED && !strcmp(out[0].page, "options") && out[0].order == 2);
    wel.flags |= MKW_UI_WELCOME_DONE;
    CHECK(ui->welcome(ui->ctx, &wel) && ui_reg_list(MKW_UI_WELCOME, UI_OWNER_ANY, NULL, out, 8) == 1 && out[0].variant == 3);
    wel.page = NULL;
    CHECK(!ui->welcome(ui->ctx, &wel));
    // "shown once" of a step that is not required: the player's, in the mod's settings under the runtime's own key
    CHECK(!ui_ext_welcome_seen(out[0].owner, "hello:1/x", 0) && ui_ext_welcome_seen(out[0].owner, "hello:1/x", 1) &&
          !strcmp(set_key, "mkw.welcome.hello_1_x") && !strcmp(set_dir, "players/1") && ui_ext_welcome_seen(out[0].owner, "hello:1/x", 0));
    CHECK(!ui_ext_welcome_seen(0, "x", 0) && !ui_ext_welcome_seen(99, "x", 0));
    CHECK(ui->remove(ui->ctx, MKW_UI_WELCOME, "consent") == 1);
    CHECK(ui->document_set(ui->ctx, "guide", "# Policy", 8) && ui_reg_doc_rev(out[0].owner, "guide") &&
          !ui->document_set(ui->ctx, "bad id", "x", 1) && ui->document_set(ui->ctx, "guide", NULL, 0) &&
          !ui_reg_doc_rev(out[0].owner, "guide"));

    // the rest of the table
    uint32_t owner = 0;
    char id[UI_ID_MAX], v[16];
    CHECK(ui->open(ui->ctx, "options") && !ui->open(ui->ctx, "nopage") && ui->open(ui->ctx, NULL));
    CHECK(ui_reg_nav_take(&owner, id) && !strcmp(id, "options") && ui_reg_nav_take(&owner, id) && !id[0] && !ui_reg_nav_take(&owner, id));
    CHECK(ui->setting_set(ui->ctx, "camera", "behind") && !strcmp(set_dir, "players/1") &&
          ui->setting_get(ui->ctx, "camera", v, sizeof v) && !strcmp(v, "behind"));
    CHECK(ui->texture_create(ui->ctx, 2, 3, NULL, 8, 0) == 2003 && ui->i18n(ui->ctx, "back") == NULL);
    uint32_t ver = ui_reg_version();
    ui->invalidate(ui->ctx);
    CHECK(ui_reg_version() != ver);
    ui->log(ui->ctx, "hello %d", 7);
    CHECK(has(last_log, "alpha") && has(last_log, "hello 7"));
    CHECK(ui->remove(ui->ctx, MKW_UI_NAV_ITEM, "options/hud") == 1 && ui->remove(ui->ctx, MKW_UI_ANY, "replays") == 1 &&
          ui->remove(ui->ctx, MKW_UI_ANY, NULL) == 0);

    // a plugin that declines after registering: everything goes and its table is dead
    const MkwUiApi *beta = ui_ext_api("beta", "game/mods/beta", "b.lib", "ui", 1);
    page.id = "options";
    CHECK(beta && beta->page(beta->ctx, &page) && ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, 8) == 2);
    ui_ext_drop("beta", "b.lib");
    CHECK(ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, 8) == 1 && !beta->page(beta->ctx, &page) &&
          !ui_ext_api("beta", "game/mods/beta", "b.lib", "ui", 1));
    // mkw_ui_init in the game: the export of a library that has one; a decline leaves the UI out
    ui_ext_game_init("game/mods/no/plugin/n.lib", "no", "game/mods/no", "n.lib");
    UiNotice note;
    CHECK(ui_reg_notice_take(&note) && note.kind == UI_NOTICE_DECLINED && has(note.detail, "not this build") && !strcmp(note.mod, "no"));
    ui_ext_game_init("game/mods/beta/plugin/b.lib", "beta", "game/mods/beta", "b.lib");   // no export: nothing happens
    CHECK(!ui_reg_notice_take(&note));

    if (text_dir && test_text(text_dir)) return 1;

    // the game ends: on_close, then nothing is left and nothing more is taken
    int closed = 0;
    ui->on_close(ui->ctx, closed_cb, &closed);
    ui_ext_host_end();
    ui_ext_host_end();
    page.id = "late";
    CHECK(closed == 1 && ui_reg_list(MKW_UI_PAGE, UI_OWNER_ANY, NULL, out, 8) == 0 && !ui->page(ui->ctx, &page) && !mkw_ui_get(&api));
    CHECK(!locks);
    return 0;
}

// ---- the start screen's load point
static int test_launcher(void) {
    UiReg out[8];
    UiNotice note;
    mods_list = "alpha, beta ,liar,../evil";
    ui_ext_launcher_start("profile");
    CHECK(opened_a == 1 && inits_a == 1 && opened_liar == 1);   // loaded: their files name the export
    CHECK(opened_b == 0 && opened_g == 0);                      // not loaded: no UI in the file; not enabled
    CHECK(ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 1 && !strcmp(out[0].id, "ghosts") && out[0].badge == 3);
    CHECK(api_a && !strcmp(api_a->mod_dir, "game/mods/alpha") && !strcmp(api_a->profile_name, "Tester"));
    char v[8];
    CHECK(api_a->setting_set(api_a->ctx, "k", "v") && !strcmp(set_dir, "profile/players/2") &&   // the next start's player
          api_a->setting_get(api_a->ctx, "k", v, sizeof v));
    CHECK(api_a->texture_create(api_a->ctx, 2, 2, NULL, 8, 0) == 0);   // no texture service set by the host yet
    CHECK(ui_ext_api("alpha", "game/mods/alpha", "a.lib", "ui", 1) == NULL);   // the game's entry, not this process's

    ui_ext_launcher_sync();   // nothing changed: nothing loads or starts twice
    CHECK(opened_a == 1 && inits_a == 1 && opened_liar == 1 && opened_b == 0);

    mods_list = "beta";       // the player turns alpha off on the Mods page
    ui_ext_launcher_sync();
    MkwUiHomeItem h = {.size = sizeof h, .kind = MKW_UI_HOME_CARD, .id = "late", .title = "Late"};
    CHECK(closes_a == 1 && ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 0 && !api_a->home_item(api_a->ctx, &h));
    mods_list = "beta,alpha,gamma";   // and on again, with gamma: started again, the library not loaded twice
    ui_ext_launcher_sync();
    CHECK(inits_a == 2 && opened_a == 1 && opened_g == 1 && ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 1);

    mods_list = "beta,alpha,no";      // an init that declines: said once, not asked again
    ui_ext_launcher_sync();
    CHECK(ui_reg_notice_take(&note) && note.kind == UI_NOTICE_DECLINED && !ui_reg_notice_take(&note));
    ui_ext_launcher_sync();
    CHECK(!ui_reg_notice_take(&note));
#ifdef T_REAL_GUARD
    mods_list = "beta,alpha,crash";   // an init that faults: this process goes on, alpha's item stays
    ui_ext_launcher_sync();
    CHECK(opened_crash == 1 && ui_reg_notice_take(&note) && note.kind == UI_NOTICE_DECLINED && has(note.detail, "mkw_ui_init") &&
          !strcmp(note.mod, "crash"));
    ui_ext_launcher_sync();
    CHECK(opened_crash == 1 && !ui_reg_notice_take(&note));
    CHECK(ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 1);
#endif
    ui_ext_host_end();   // Play or Quit
    CHECK(closes_a == 2 && ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, NULL, out, 8) == 0 && !api_a->home_item(api_a->ctx, &h));
    ui_ext_launcher_sync();
    CHECK(inits_a == 2 && !locks);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) return 2;
#ifdef T_REAL_GUARD
    // As the start screen's process: the crash handler installed (main.c run_launcher), mem_init never called.
    plat_crash_hook(crash_report);
#endif
    if (test_registrations() || test_build() || test_textures() || test_extras() || test_canvas()) return 1;
#ifdef T_REAL_GUARD
    if (test_faults()) return 1;
#endif
    if (!strcmp(argv[1], "game") ? test_game(argc == 3 ? argv[2] : NULL) : !strcmp(argv[1], "launcher") ? test_launcher() : 2) return 1;
    puts("ok");
    return 0;
}
