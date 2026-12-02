// The plugins' "ui" extension (ui_ext.h, mkw_ui.h): one MkwUiApi per plugin library, whose ctx is its record here,
// and the two load points. What a plugin passes is checked and copied here, before the registry's lock is taken
// (ui/shell/registry/registry.c says why): a struct by its size field, an id by its length, every string cut by the registry.
//
// The start screen: until now a mod's library was loaded there only when the player pressed Options on the Mods page
// (ui/launcher/mod_page.cpp). Home items need it at start, so ui_ext_launcher_start loads, for the mods the player
// has enabled, the libraries whose file holds the export's name: a mod without a UI of this kind is not loaded
// earlier than before, and a disabled one never.
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "mkw_ui.h"
#include "mod_settings.h"
#include "mod_text.h"
#include "players.h"
#include "plugin.h"
#include "registry.h"
#include "registry_tex.h"
#include "ui_ext.h"
#include "platform/platform.h"

// Declared here and not through host.h and ui_text.h: this file and the registry build alone for their test
// (tests/runtime/test_ui_registry.py), without the guest CPU's headers.
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern const char rt_port_version[];
const char *menu_lang(void);

#ifdef _WIN32
#define PLUGIN_EXT ".dll"
#else
#define PLUGIN_EXT ".so"
#endif
#define UI_INIT_EXPORT "mkw_ui_init"

enum { MAX_OWNERS = UI_OWNERS - 1, MAX_REFUSALS_LOGGED = 8, MAX_SKIPPED = 64 };

typedef struct Owner {
    MkwUiApi api;        // what the plugin holds; api.ctx is this record
    uint32_t id;         // the registry's owner: the record's place + 1
    int used;
    int live;            // its UI is open: the table was handed out or mkw_ui_init went well, and nothing closed it
    int off;             // no UI for the rest of this process: its mkw_ui_init or its plugin declined, or it faulted
    MkwUiInit init;      // the library's export; NULL: none, or it must not be called again (it faulted)
    void (*close)(void *user);
    void *close_user;
    uint32_t toasts, refusals;
    char mod[64], file[256], mod_dir[PLAT_PATH_MAX * 2];
    char language[32], profile_name[PLAYER_NAME_BYTES];
    ModText text;        // its catalogs (mod_dir/i18n), started over at each opening of its UI
} Owner;

static struct {
    PlatMutex lock;      // the records' allocation and their close callbacks; never held while a plugin's code runs
    Owner owners[MAX_OWNERS];
    uint32_t host;
    int unguarded, ended;
    char players[PLAT_PATH_MAX * 2];   // game: the player's folder; start screen: the profile folder (players.h)
    uint64_t skipped[MAX_SKIPPED];     // start screen: libraries looked at that have no UI (a hash of the path)
    int nskipped;
} X;

static void reg_log(const char *text) { rt_log("%s", text); }

static int guarded(void (*fn)(void *), void *arg, PlatCrash *why) {
    if (!X.unguarded) return plat_guard_run(fn, arg, why);
    fn(arg);
    return 1;
}

// The registry's way to a mod's catalogs, for the titles registered with a key and the builder's tr: owner's text
// for key in the menu language, NULL when it has none.
static const char *owner_text(uint32_t owner, const char *key) {
    if (!owner || owner > MAX_OWNERS) return NULL;
    Owner *o = &X.owners[owner - 1];
    return o->used && o->live ? mod_text_get(&o->text, menu_lang(), key) : NULL;
}

static void host_start(uint32_t host, const char *players) {
    X.host = host;
    snprintf(X.players, sizeof X.players, "%s", players ? players : "");
    const char *g = cfg_get("MKW_OVERLAY_GUARD");   // 0: a plugin's fault is the process's, to see it where it happens
    X.unguarded = g && !strcmp(g, "0");
    ui_reg_set_guard(!X.unguarded);
    ui_reg_set_log(reg_log);
    ui_reg_set_mod_text(owner_text, menu_lang);
}

// The folder of the player whose settings a plugin reads and writes now.
static void player_dir_now(char *out, size_t cap) {
    if (X.host == MKW_UI_HOST_LAUNCHER && X.players[0]) player_active_dir(X.players, out, cap);
    else snprintf(out, cap, "%s", X.players);
}

void ui_ext_profile_name(char *out, size_t cap) {
    char dir[PLAT_PATH_MAX * 2], name[PLAYER_NAME_BYTES] = "";
    player_dir_now(dir, sizeof dir);
    if (dir[0]) player_name(dir, name);
    snprintf(out, cap, "%s", name);
}

// ---- the table's entries
static Owner *owner_of(void *ctx) {
    uintptr_t at = (uintptr_t)ctx, base = (uintptr_t)X.owners;
    if (at < base || at >= base + sizeof X.owners || (at - base) % sizeof(Owner)) return NULL;
    Owner *o = (Owner *)ctx;
    return o->used ? o : NULL;
}

static int refused(Owner *o, const char *what, const char *id, const char *why) {
    if (o && o->refusals++ < MAX_REFUSALS_LOGGED)
        rt_log("mod %s: ui: %s \"%s\" refused: %s%s", o->mod, what, id, why,
               o->refusals == MAX_REFUSALS_LOGGED ? " (no more of these are logged)" : "");
    return 0;
}

// A struct of the plugin's by its size field: what it does not reach reads as zero. 0 when it ends before need.
static int take(void *dst, size_t cap, const void *src, size_t need) {
    uint32_t size;
    if (!src) return 0;
    memcpy(&size, src, sizeof size);
    if (size < need) return 0;
    memset(dst, 0, cap);
    memcpy(dst, src, size < cap ? size : cap);
    return 1;
}

// An id as it is or not at all (a cut id would be another registration's); NULL: "". 0 when too long.
static int id_copy(char dst[UI_ID_MAX], const char *src) {
    size_t n = 0;
    dst[0] = 0;
    if (!src) return 1;
    while (n < UI_ID_MAX && src[n]) n++;
    if (n == UI_ID_MAX) return 0;
    memcpy(dst, src, n + 1);
    return 1;
}

static void icon_copy(UiReg *r, const MkwUiIcon *ic) {
    r->icon_kind = ic->kind;
    r->icon_texture = ic->kind == MKW_UI_ICON_TEXTURE || ic->kind == MKW_UI_ICON_AVATAR ? ic->texture : 0;
    if (ic->kind == MKW_UI_ICON_NAMED || ic->kind == MKW_UI_ICON_AVATAR) ui_str_copy(r->icon, sizeof r->icon, ic->name);
}

static int reg(Owner *o, const UiReg *r, const char *what) {
    const char *why = NULL;
    return ui_reg_set(r, &why) ? 1 : refused(o, what, r->id, why ? why : "?");
}

#define TOO_LONG "an id or a text key is longer than 63 bytes"
#define TOO_OLD "its struct's size ends before the fields this call needs"

static int api_page(void *ctx, const MkwUiPage *src) {
    Owner *o = owner_of(ctx);
    MkwUiPage p;
    if (!o) return 0;
    if (!take(&p, sizeof p, src, offsetof(MkwUiPage, user) + sizeof p.user)) return refused(o, "page", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_PAGE, .variant = p.layout, .flags = p.flags, .build = p.build, .user = p.user,
               .present = p.present};   // (0, a PAGE, from a struct that ends before it: take zeroes the rest)
    if (!id_copy(r.id, p.id) || !id_copy(r.title_key, p.title_key) || !id_copy(r.text_key, p.subtitle_key))
        return refused(o, "page", "", TOO_LONG);
    ui_str_copy(r.title, sizeof r.title, p.title);
    ui_str_copy(r.text, sizeof r.text, p.subtitle);
    icon_copy(&r, &p.icon);
    return reg(o, &r, "page");
}

static int api_nav_item(void *ctx, const MkwUiNavItem *src) {
    Owner *o = owner_of(ctx);
    MkwUiNavItem n;
    if (!o) return 0;
    if (!take(&n, sizeof n, src, offsetof(MkwUiNavItem, label_key))) return refused(o, "sidebar entry", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_NAV_ITEM, .flags = n.flags, .order = n.order, .badge = n.badge,
               .build = n.build, .user = n.user};
    if (!id_copy(r.id, n.id) || !id_copy(r.parent, n.page) || !id_copy(r.title_key, n.label_key))
        return refused(o, "sidebar entry", "", TOO_LONG);
    ui_str_copy(r.title, sizeof r.title, n.label);
    icon_copy(&r, &n.icon);
    return reg(o, &r, "sidebar entry");
}

static int api_tab(void *ctx, const MkwUiTab *src) {
    Owner *o = owner_of(ctx);
    MkwUiTab t;
    if (!o) return 0;
    if (!take(&t, sizeof t, src, offsetof(MkwUiTab, title_key))) return refused(o, "tab", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_TAB, .variant = t.where ? t.where : MKW_UI_TAB_OVERLAY, .flags = t.flags,
               .order = t.order, .badge = t.badge, .build = t.build, .user = t.user};
    if (!id_copy(r.id, t.id) || !id_copy(r.page, t.page) || !id_copy(r.title_key, t.title_key))
        return refused(o, "tab", "", TOO_LONG);
    ui_str_copy(r.title, sizeof r.title, t.title);
    icon_copy(&r, &t.icon);
    return reg(o, &r, "tab");
}

static int api_home_item(void *ctx, const MkwUiHomeItem *src) {
    Owner *o = owner_of(ctx);
    MkwUiHomeItem h;
    if (!o) return 0;
    if (!take(&h, sizeof h, src, offsetof(MkwUiHomeItem, title_key))) return refused(o, "home item", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_HOME_ITEM, .variant = h.kind, .flags = h.flags, .tone = h.tone,
               .order = h.order, .badge = h.badge, .activate = h.activate, .user = h.user, .button = h.button};
    if (!id_copy(r.id, h.id) || !id_copy(r.page, h.page) || !id_copy(r.title_key, h.title_key) ||
        !id_copy(r.text_key, h.subtitle_key))
        return refused(o, "home item", "", TOO_LONG);
    ui_str_copy(r.title, sizeof r.title, h.title);
    ui_str_copy(r.text, sizeof r.text, h.subtitle);
    icon_copy(&r, &h.icon);
    return reg(o, &r, "home item");
}

static int api_toast(void *ctx, const MkwUiToast *src) {
    Owner *o = owner_of(ctx);
    MkwUiToast t;
    if (!o) return 0;
    if (!take(&t, sizeof t, src, sizeof t)) return refused(o, "toast", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_TOAST, .tone = t.tone, .seconds = t.seconds, .activate = t.activate,
               .user = t.user};
    if (!id_copy(r.id, t.id) || !id_copy(r.page, t.page)) return refused(o, "toast", "", TOO_LONG);
    if (!r.id[0])   // each call its own toast
        snprintf(r.id, sizeof r.id, "toast:%u", __atomic_add_fetch(&o->toasts, 1, __ATOMIC_RELAXED));
    ui_str_copy(r.title, sizeof r.title, t.title);
    ui_str_copy(r.text, sizeof r.text, t.text);
    icon_copy(&r, &t.icon);
    return reg(o, &r, "toast");
}

static int api_remove(void *ctx, uint32_t kind, const char *id) {
    Owner *o = owner_of(ctx);
    char copy[UI_ID_MAX * 2];   // "page/entry"
    size_t n = 0;
    if (!o || !id) return 0;
    while (n < sizeof copy && id[n]) n++;
    if (n == sizeof copy) return 0;
    memcpy(copy, id, n), copy[n] = 0;
    return ui_reg_remove(o->id, kind, copy);
}

static void api_invalidate(void *ctx) {
    if (owner_of(ctx)) ui_reg_invalidate();
}

static int api_open(void *ctx, const char *page_id) {
    Owner *o = owner_of(ctx);
    char id[UI_ID_MAX];
    if (!o || !id_copy(id, page_id)) return 0;   // (a page of the runtime's own is "core:<page>": the registry's rule)
    return ui_reg_nav_request(o->id, id);
}

static void api_log(void *ctx, const char *fmt, ...) {
    Owner *o = owner_of(ctx);
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt ? fmt : "", ap);
    va_end(ap);
    rt_log("mod %s: %s", o ? o->mod : "?", line);
}

static int api_setting_get(void *ctx, const char *key, char *out, size_t cap) {
    Owner *o = owner_of(ctx);
    char dir[PLAT_PATH_MAX * 2];
    if (!o) return 0;
    player_dir_now(dir, sizeof dir);
    return dir[0] ? mod_settings_get(dir, o->mod, key, out, cap) : 0;
}

static int api_setting_set(void *ctx, const char *key, const char *value) {
    Owner *o = owner_of(ctx);
    char dir[PLAT_PATH_MAX * 2];
    if (!o) return 0;
    player_dir_now(dir, sizeof dir);
    return dir[0] ? mod_settings_set(dir, o->mod, key, value) : 0;
}

static const char *api_i18n(void *ctx, const char *key) { return owner_of(ctx) ? ui_reg_i18n(key) : NULL; }

// The textures are the owner's alone (ui/shell/registry/registry_tex.h): another mod's handle is refused, and they go with its UI.
static uint32_t api_texture_create(void *ctx, int w, int h, const uint8_t *rgba, int row_bytes, int flags) {
    Owner *o = owner_of(ctx);
    return o && o->live ? ui_tex_create(o->id, w, h, rgba, row_bytes, flags) : 0;
}

static int api_texture_update(void *ctx, uint32_t texture, const uint8_t *rgba, int row_bytes) {
    Owner *o = owner_of(ctx);
    return o ? ui_tex_update(o->id, texture, rgba, row_bytes) : 0;
}

static void api_texture_destroy(void *ctx, uint32_t texture) {
    Owner *o = owner_of(ctx);
    if (o) ui_tex_destroy(o->id, texture);
}

static void api_on_fault(void *ctx, void (*cb)(void *user), void *user) {
    Owner *o = owner_of(ctx);
    if (o) ui_reg_owner_on_fault(o->id, cb, user);
}

static void api_on_close(void *ctx, void (*cb)(void *user), void *user) {
    Owner *o = owner_of(ctx);
    if (!o) return;
    plat_mutex_lock(&X.lock);
    o->close = cb, o->close_user = user;
    plat_mutex_unlock(&X.lock);
}

// ---- added within version 1
// The mod's folder name as a part of a path: mod_settings.c's rule.
static int mod_name_ok(const char *mod) { return *mod && !strchr(mod, '/') && !strchr(mod, '\\') && !strstr(mod, ".."); }

static int api_data_dir(void *ctx, char *out, size_t cap) {
    Owner *o = owner_of(ctx);
    char dir[PLAT_PATH_MAX * 2], path[PLAT_PATH_MAX * 2 + 96];
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!o || !mod_name_ok(o->mod)) return 0;
    player_dir_now(dir, sizeof dir);
    if (!dir[0]) return 0;
    int n = snprintf(path, sizeof path, "%s/mod-data/%s", dir, o->mod);
    if (n < 0 || (size_t)n >= sizeof path || (size_t)n >= cap) return 0;
    for (char *c = path; *c; c++)
        if (*c == '\\') *c = '/';
    plat_file_mkdir_p(path);
    if (!plat_dir_exists(path)) return 0;
    memcpy(out, path, (size_t)n + 1);
    return 1;
}

// An address a browser may be given: http or https, printable ASCII without what a shell or a URL parser reads as
// more than an address. n: its length.
static int url_ok(const char *url, size_t n) {
    if (n < 8 || n > 2000 || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c >= 0x7f || strchr("\"'<>\\^`{|}", c)) return 0;
    }
    return 1;
}

static int api_open_url(void *ctx, const char *url) {
    Owner *o = owner_of(ctx);
    char copy[2048], steam[2048 + 32];
    size_t n = 0;
    if (!o || !url) return 0;
    while (n < sizeof copy - 1 && url[n]) n++;
    memcpy(copy, url, n), copy[n] = 0;
    if (url[n] || !url_ok(copy, n)) return refused(o, "address", "", "not an http or https address a browser can be given");
    // from Big Picture or Gaming Mode the desktop's browser would open behind Steam, or nowhere: Steam's own
    const char *given = copy;
    if (cfg_steam_console()) snprintf(steam, sizeof steam, "steam://openurl/%s", copy), given = steam;
    if (plat_open_url(given)) return 1;
    rt_log("mod %s: ui: the address could not be opened in a browser: shown to the player", o->mod);
    UiAsk a = {.owner = o->id, .kind = UI_ASK_URL};
    snprintf(a.id, sizeof a.id, "mkw.url");
    ui_str_copy(a.text, sizeof a.text, copy);
    ui_reg_ask(&a, NULL);
    return 0;
}

static int api_clipboard_set(void *ctx, const char *utf8) {
    char copy[4096];
    if (!owner_of(ctx) || !utf8) return 0;
    size_t n = 0;
    while (n < sizeof copy && utf8[n]) n++;
    if (n == sizeof copy) return 0;
    memcpy(copy, utf8, n + 1);
    return plat_clipboard_set(copy) != 0;
}

static int api_ask(void *ctx, const MkwUiAsk *src) {
    Owner *o = owner_of(ctx);
    MkwUiAsk q;
    if (!o) return 0;
    if (!take(&q, sizeof q, src, sizeof q)) return refused(o, "question", "", TOO_OLD);
    UiAsk a = {.owner = o->id, .kind = UI_ASK_QUESTION, .style = q.style, .answer = q.answer, .user = q.user};
    if (!id_copy(a.id, q.id)) return refused(o, "question", "", TOO_LONG);
    if (!q.answers || q.n_answers < 1 || q.n_answers > UI_ANSWERS) return refused(o, "question", a.id, "a question has 1 to 4 answers");
    a.n_answers = (int32_t)q.n_answers;
    ui_str_copy(a.title, sizeof a.title, q.title);
    ui_str_copy(a.text, sizeof a.text, q.text);
    for (int i = 0; i < a.n_answers; i++) ui_str_copy(a.answers[i], sizeof a.answers[i], q.answers[i]);
    const char *why = NULL;
    return ui_reg_ask(&a, &why) ? 1 : refused(o, "question", a.id, why ? why : "?");
}

static int api_welcome(void *ctx, const MkwUiWelcome *src) {
    Owner *o = owner_of(ctx);
    MkwUiWelcome w;
    if (!o) return 0;
    if (!take(&w, sizeof w, src, offsetof(MkwUiWelcome, page) + sizeof w.page)) return refused(o, "welcome step", "", TOO_OLD);
    UiReg r = {.owner = o->id, .kind = MKW_UI_WELCOME, .variant = w.flags, .order = w.order};
    if (!id_copy(r.id, w.id) || !id_copy(r.page, w.page)) return refused(o, "welcome step", "", TOO_LONG);
    return reg(o, &r, "welcome step");
}

static int api_document_set(void *ctx, const char *id, const char *utf8, size_t len) {
    Owner *o = owner_of(ctx);
    char copy[UI_ID_MAX];
    const char *why = NULL;
    if (!o) return 0;
    if (!id_copy(copy, id)) return refused(o, "document", "", TOO_LONG);
    return ui_reg_doc_set(o->id, copy, utf8, len, &why) ? 1 : refused(o, "document", copy, why ? why : "?");
}

// The mod's catalogs (mod_text.h). The key is the plugin's memory: mod_text_get reads no further than a key goes.
static const char *api_text(void *ctx, const char *key, const char *fallback) {
    Owner *o = owner_of(ctx);
    const char *t = o && o->live ? mod_text_get(&o->text, menu_lang(), key) : NULL;
    return t ? t : fallback;
}

static size_t api_format(void *ctx, const char *key, const char *fallback, const char *const *names,
                         const char *const *values, int n, char *out, size_t cap) {
    if (!out || !cap) return 0;
    return ui_str_format(out, cap, api_text(ctx, key, fallback), names, values, n);
}

// The key of a welcome step's "shown once" in the mod's settings: "mkw.welcome.<id>", the id's ':' and '/' as '_'.
static void welcome_key(const char *id, char key[MOD_SETTING_KEY_MAX + 1]) {
    int n = snprintf(key, MOD_SETTING_KEY_MAX + 1, "mkw.welcome.%s", id);
    if (n > MOD_SETTING_KEY_MAX) n = MOD_SETTING_KEY_MAX;
    for (int i = 0; i < n; i++)
        if (key[i] == ':' || key[i] == '/') key[i] = '_';
}

int ui_ext_welcome_seen(uint32_t owner, const char *id, int set) {
    char dir[PLAT_PATH_MAX * 2], key[MOD_SETTING_KEY_MAX + 1], v[8];
    if (!owner || owner > MAX_OWNERS || !X.owners[owner - 1].used || !id) return 0;
    Owner *o = &X.owners[owner - 1];
    player_dir_now(dir, sizeof dir);
    if (!dir[0]) return 0;
    welcome_key(id, key);
    if (set) return mod_settings_set(dir, o->mod, key, "1");
    return mod_settings_get(dir, o->mod, key, v, sizeof v) && v[0] == '1';
}

// ---- the plugins' records
static Owner *owner_get(const char *mod, const char *mod_dir, const char *file, int make) {
    Owner *o = NULL;
    plat_mutex_lock(&X.lock);
    for (int i = 0; i < MAX_OWNERS && !o; i++)
        if (X.owners[i].used && !strcmp(X.owners[i].mod, mod) && !strcmp(X.owners[i].file, file)) o = &X.owners[i];
    for (int i = 0; make && i < MAX_OWNERS && !o; i++) {
        if (X.owners[i].used) continue;
        o = &X.owners[i];
        memset(o, 0, sizeof *o);
        o->id = (uint32_t)i + 1;
        snprintf(o->mod, sizeof o->mod, "%s", mod);
        snprintf(o->file, sizeof o->file, "%s", file);
        snprintf(o->mod_dir, sizeof o->mod_dir, "%s", mod_dir);
        o->api = (MkwUiApi){
            .size = sizeof(MkwUiApi), .version = MKW_UI_VERSION, .host = X.host, .ctx = o,
            .port_version = rt_port_version, .mod_dir = o->mod_dir, .mod_name = o->mod, .language = o->language,
            .profile_name = o->profile_name, .log = api_log, .setting_get = api_setting_get,
            .setting_set = api_setting_set, .i18n = api_i18n, .page = api_page, .nav_item = api_nav_item,
            .tab = api_tab, .home_item = api_home_item, .toast = api_toast, .remove = api_remove,
            .invalidate = api_invalidate, .open = api_open, .texture_create = api_texture_create,
            .texture_update = api_texture_update, .texture_destroy = api_texture_destroy, .on_fault = api_on_fault,
            .on_close = api_on_close, .data_dir = api_data_dir, .open_url = api_open_url,
            .clipboard_set = api_clipboard_set, .ask = api_ask, .welcome = api_welcome,
            .document_set = api_document_set, .text = api_text, .format = api_format};
        o->used = 1;
    }
    plat_mutex_unlock(&X.lock);
    return o;
}

// The language and the player as they are now, for the table's two fields.
static void owner_refresh(Owner *o) {
    char dir[PLAT_PATH_MAX * 2];
    snprintf(o->language, sizeof o->language, "%s", menu_lang());
    player_dir_now(dir, sizeof dir);
    if (dir[0]) player_name(dir, o->profile_name);
}

static int owner_open(Owner *o) {
    if (o->live) return 1;
    if (X.ended || o->off || !ui_reg_owner_open(o->id, o->mod)) return 0;   // (a fault closed it until the next start)
    // Its catalogs start over here and not when its UI closed: a text it was given stays readable for a thread of its
    // own that on_close did not stop in time, until the mod is turned on again.
    mod_text_open(&o->text, o->mod, o->mod_dir);
    owner_refresh(o);
    o->live = 1;
    return 1;
}

struct CloseCall { void (*cb)(void *user); void *user; };
static void call_close(void *arg) {
    struct CloseCall *c = arg;
    c->cb(c->user);
}

// The host is done with o's UI: its on_close, then everything it registered goes.
static void owner_close(Owner *o, const char *why) {
    plat_mutex_lock(&X.lock);
    struct CloseCall c = {o->close, o->close_user};
    o->close = NULL;
    int was = o->live;
    o->live = 0;
    plat_mutex_unlock(&X.lock);
    PlatCrash crash = {0};
    if (was && c.cb && !guarded(call_close, &c, &crash))
        rt_log("mod %s: ui: its on_close callback faulted (%s+%#llx)", o->mod, crash.module ? crash.module : "?",
               (unsigned long long)crash.offset);
    ui_reg_owner_close(o->id);
    if (was) rt_log("mod %s: ui: closed (%s)", o->mod, why);
}

struct InitCall { MkwUiInit fn; const MkwUiApi *api; int r; const char *message; };
static void call_init(void *arg) {
    struct InitCall *c = arg;
    c->r = c->fn(c->api, MKW_UI_VERSION, &c->message);
}

// o's mkw_ui_init. A plugin that declines or faults there has no UI this run; the plugin itself goes on.
static void owner_start(Owner *o) {
    if (!o->init || !owner_open(o)) return;
    struct InitCall c = {o->init, &o->api, 0, NULL};
    PlatCrash crash = {0};
    char detail[160];
    if (!guarded(call_init, &c, &crash)) {
        o->init = NULL;   // not again in this process: what it left half done is unknown
        snprintf(detail, sizeof detail, "mkw_ui_init: %s at %s+%#llx, address %#llx", crash.what ? crash.what : "fault",
                 crash.module ? crash.module : "?", (unsigned long long)crash.offset, (unsigned long long)crash.addr);
    } else if (c.r) {
        char msg[96];
        ui_str_copy(msg, sizeof msg, c.message);
        snprintf(detail, sizeof detail, "mkw_ui_init declined (code %d)%s%s", c.r, msg[0] ? ": " : "", msg);
    } else {
        rt_log("mod %s: ui: %s started (\"ui\" %d, %s)", o->mod, o->file, MKW_UI_VERSION,
               X.host == MKW_UI_HOST_GAME ? "the game" : "the start screen");
        return;
    }
    rt_log("mod %s: ui: %s: %s; its pages, tabs and items are left out", o->mod, o->file, detail);
    ui_reg_notice(o->id, UI_NOTICE_DECLINED, detail);
    o->off = 1;
    owner_close(o, "its mkw_ui_init did not go through");
}

// ---- the game's process
void ui_ext_game_start(const char *player_dir) {
    host_start(MKW_UI_HOST_GAME, player_dir);
    // the overlay's textures (plugin_overlay.cpp): the ones a plugin's own drawings use, so a handle serves both
    ui_reg_set_textures(&(UiTextures){plugin_texture_create, plugin_texture_update, plugin_texture_destroy});
}

const void *ui_ext_api(const char *mod, const char *mod_dir, const char *file, const char *name, uint32_t version) {
    if (X.host != MKW_UI_HOST_GAME || !name || strcmp(name, MKW_UI_EXT_NAME) || !version || version > MKW_UI_VERSION)
        return NULL;
    Owner *o = owner_get(mod, mod_dir, file, 1);
    return o && owner_open(o) ? &o->api : NULL;
}

void ui_ext_game_init(void *lib, const char *mod, const char *mod_dir, const char *file) {
    MkwUiInit init = lib ? (MkwUiInit)plat_lib_sym(lib, UI_INIT_EXPORT) : NULL;
    Owner *o = init && X.host == MKW_UI_HOST_GAME ? owner_get(mod, mod_dir, file, 1) : NULL;
    if (!o) return;
    o->init = init;
    owner_start(o);
}

void ui_ext_drop(const char *mod, const char *file) {
    Owner *o = owner_get(mod, "", file, 0);
    if (!o) return;
    o->off = 1;
    owner_close(o, "its plugin declined to start");
}

// ---- the start screen's process
// name is one of mkw.ini's MODS (the Mods page's enabled list; plugin.c reads the same in the game).
static int mod_enabled(const char *name) {
    const char *list = cfg_get("MKW_MODS");
    size_t n = strlen(name);
    for (const char *s = list ? list : ""; *s;) {
        const char *end = strchr(s, ','), *next = end ? end + 1 : s + strlen(s);
        if (!end) end = next;
        while (s < end && (*s == ' ' || *s == '\t')) s++;
        while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
        if ((size_t)(end - s) == n && !memcmp(s, name, n)) return 1;
        s = next;
    }
    return 0;
}

static uint64_t path_hash(const char *s) {   // FNV-1a
    uint64_t h = 0xcbf29ce484222325ull;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 0x100000001b3ull;
    return h;
}

// 1 when the library's file holds the export's name as a whole string: a PE export table and an ELF .dynstr both
// store it so. A library that passes without exporting it (the bytes in its data) is loaded, asked and left alone.
static int file_names_export(const char *path) {
    static const char needle[] = UI_INIT_EXPORT;   // with its NUL
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    int found = 0;
    for (uint64_t i = 0; data && !found && i + sizeof needle <= size; i++)
        found = data[i] == needle[0] && !memcmp(data + i, needle, sizeof needle);
    free(data);
    return found;
}

static int scan_lib(const char *name, void *ctx) {
    const char *mod = ctx;
    char mod_dir[sizeof X.owners[0].mod_dir], path[sizeof mod_dir + 300];
    if (strlen(name) >= sizeof X.owners[0].file) return 1;
    snprintf(mod_dir, sizeof mod_dir, "%s/mods/%s", cfg_game_dir(), mod);
    snprintf(path, sizeof path, "%s/plugin/%s", mod_dir, name);
    Owner *o = owner_get(mod, mod_dir, name, 0);
    if (o) {   // loaded before: started again when the player turned its mod back on
        if (!o->live) owner_start(o);
        return 1;
    }
    uint64_t h = path_hash(path);
    for (int i = 0; i < X.nskipped; i++)
        if (X.skipped[i] == h) return 1;
    void *lib = file_names_export(path) ? plat_lib_open(path) : NULL;
    MkwUiInit init = lib ? (MkwUiInit)plat_lib_sym(lib, UI_INIT_EXPORT) : NULL;
    if (!init) {
        if (lib) rt_log("mod %s: ui: plugin/%s names " UI_INIT_EXPORT " but does not export it: left alone", mod, name);
        if (X.nskipped < MAX_SKIPPED) X.skipped[X.nskipped++] = h;
        return 1;
    }
    o = owner_get(mod, mod_dir, name, 1);
    if (!o) {
        rt_log("mod %s: ui: more than %d plugins with a UI: plugin/%s left out", mod, MAX_OWNERS, name);
        return 0;
    }
    rt_log("mod %s: ui: plugin/%s loaded into the start screen for its " UI_INIT_EXPORT, mod, name);
    o->init = init;
    owner_start(o);
    return 1;
}

void ui_ext_launcher_sync(void) {
    if (X.host != MKW_UI_HOST_LAUNCHER || X.ended) return;
    for (int i = 0; i < MAX_OWNERS; i++)
        if (X.owners[i].used && X.owners[i].live && !mod_enabled(X.owners[i].mod))
            owner_close(&X.owners[i], "the player disabled the mod");
    const char *list = cfg_get("MKW_MODS");
    // by hand, not strtok: its state is the C library's, which a plugin's init may use too (plugin.c)
    for (const char *s = list ? list : ""; *s;) {
        const char *end = strchr(s, ','), *next = end ? end + 1 : s + strlen(s);
        if (!end) end = next;
        while (s < end && (*s == ' ' || *s == '\t')) s++;
        while (end > s && (end[-1] == ' ' || end[-1] == '\t')) end--;
        char mod[sizeof X.owners[0].mod], dir[sizeof X.owners[0].mod_dir + 16];
        size_t n = (size_t)(end - s);
        int fits = n && n < sizeof mod;
        if (fits) memcpy(mod, s, n), mod[n] = 0;
        s = next;
        if (!fits || strchr(mod, '/') || strchr(mod, '\\') || !strcmp(mod, "..")) continue;   // a folder name only
        snprintf(dir, sizeof dir, "%s/mods/%s/plugin", cfg_game_dir(), mod);
        if (plat_dir_exists(dir)) plat_file_list(dir, PLUGIN_EXT, scan_lib, mod);
    }
}

void ui_ext_launcher_start(const char *profile_base) {
    if (X.host) return;
    host_start(MKW_UI_HOST_LAUNCHER, profile_base);
    ui_ext_launcher_sync();
}

void ui_ext_host_end(void) {
    if (!X.host || X.ended) return;
    X.ended = 1;
    for (int i = 0; i < MAX_OWNERS; i++)
        if (X.owners[i].used) owner_close(&X.owners[i], "the host ends");
}
