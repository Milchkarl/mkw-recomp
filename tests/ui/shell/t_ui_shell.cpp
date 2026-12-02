// Test of the native start screen's shell (runtime/ui/shell) and its home (runtime/ui/pages/home/home.cpp) with no window,
// GPU, SDL or runtime: shell_stack.cpp, shell_view.cpp, shell_modpage.cpp, home.cpp and the real UI registry
// (registry.c) are built with the kit, and the rest of the runtime is the stubs below (the other core pages, the
// state the home reads, the platform's lock and guard).
//   1. the page ids' routes and the stack: push, back, replace, the depth limit, the transition's slide and fade;
//   2. the view on a headless context: pages opened and left with their argument and "entered", the focus given
//      back, Back taken by a page, Play (start, or the setup first) and Quit, and a fake mod in the registry: its
//      home items activated, its [sidebar | content] page built, a toggle's event answered by the next build, Back
//      from the content to the sidebar, its pages closed under the player, its toast and its fault notice; a home
//      shortcut (Y) opening a page that is a drawer, over the home and over a core page, and closed;
//   3. golden pictures at 960 x 540: the home with the mod's items (light and dark), the mod's page, a core page, the
//      home with a shortcut and the drawer over it (light and dark).
// Usage: t_ui_shell GOLDEN_DIR OUT_DIR     (UPDATE_GOLDEN=1 rewrites the goldens)
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "golden.h"
#include "raster.h"

#include "kit.h"
#include "pages.h"
#include "registry.h"
#include "shell.h"
#include "shell_stack.h"
#include "shell_view.h"
#include "ui/launcher/launcher_lastrun.h"
#include "ui/launcher/launcher_players.h"
#include "ui/launcher/launcher_setup.h"
#include "ui/launcher/launcher_update.h"

extern "C" {
#include "mod_text.h"
#include "platform/platform.h"
}

using namespace kit;
using namespace shell;

static int g_fails = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            g_fails++;                                                       \
        }                                                                    \
    } while (0)

// ---------------------------------------------------------------- the runtime around the shell
static struct World {
    int game_present = 1;
    const char *gone = nullptr;
    int gpu_bad = 0, fullscreen = 0;
    SetupState setup = {};
    UpdateState update = {};
    LastRun last = {};
    shell::Play play_answer = shell::Play::Start;
    int plays = 0, syncs = 0;
    // what the stub pages saw
    std::string page, arg;
    int entered = 0, frames = 0;
    bool take_back = false, ask_back = false;
    std::string ask_open;
    const char *lang = "en"; // the menu language
} W;
static const char kPtBr[] = "pt-BR";

extern "C" {
void plat_mutex_lock(PlatMutex *m) { (void)m; }
void plat_mutex_unlock(PlatMutex *m) { (void)m; }
uint64_t plat_now_ns(void) {
    static uint64_t t;
    return t += 1000;
}
int plat_guard_run(void (*fn)(void *arg), void *arg, PlatCrash *why) {
    (void)why;
    fn(arg);
    return 1;
}
// Only a mod's catalogs are files here (LangOn writes them under OUT_DIR).
int64_t plat_file_size(const char *path) {
    FILE *f = std::strstr(path, "/i18n/") ? std::fopen(path, "rb") : nullptr;
    if (!f) return -1;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fclose(f);
    return n;
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    const int64_t n = plat_file_size(path);
    FILE *f = n > 0 ? std::fopen(path, "rb") : nullptr;
    uint8_t *b = f ? static_cast<uint8_t *>(std::malloc(static_cast<size_t>(n) + 1)) : nullptr;
    if (b && std::fread(b, 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) std::free(b), b = nullptr;
    if (f) std::fclose(f);
    if (b) b[n] = 0, *size = static_cast<uint64_t>(n);
    return b;
}
void rt_log(const char *fmt, ...) { (void)fmt; }
extern const char rt_port_version[];
const char rt_port_version[] = "0.0.0-test";
const char *menu_lang(void) { return W.lang; }
const char *cfg_game_dir(void) { return "game"; }
int rt_game_present(void) { return W.game_present; }
const char *shell_files_gone(void) { return W.gone; }
int shell_gpu_bad(void) { return W.gpu_bad; }
int shell_fullscreen(int set) {
    if (set >= 0) W.fullscreen = set;
    return W.fullscreen;
}
}
SetupState setup_state(void) { return W.setup; }
UpdateState update_state(void) { return W.update; }
LastRun lastrun_state(void) { return W.last; }
const char *launcher_player_name(void) { return "Tester"; }
bool settings_modal(void) { return false; }

// The other core pages: a line saying which, and what the shell told them.
static void StubPage(const char *name, Ui &ui, const ShellCtx &ctx, PageRect r) {
    W.page = name;
    W.arg = ctx.arg ? ctx.arg : "";
    W.entered += ctx.entered;
    W.frames++;
    ui.Text(Weight::Regular, 30, r.x + 160, r.y + 40, ui.theme.pal.text, std::string("The ") + name + " page" + (ctx.arg ? std::string(": ") + ctx.arg : ""));
    RowSpec row;
    row.id = std::string(name) + ".row";
    row.label = "A row of the page";
    row.kind = RowKind::Chevron;
    ui.Row(row, r.x + 160, r.y + 120, r.x + r.w - 160);
    if (W.take_back && ui.Pressed(Pad::Back)) shell_back_used();
    if (W.ask_back) W.ask_back = false, ctx.back(ctx.self);
    if (!W.ask_open.empty()) {
        const std::string id = W.ask_open;
        W.ask_open.clear();
        ctx.open(ctx.self, id.c_str());
    }
    shell_hints({{Pad::X, "Hint"}});
}
namespace pages {
void settings(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("settings", ui, ctx, r); }
void mods(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("mods", ui, ctx, r); }
void get_mods(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("get_mods", ui, ctx, r); }
void setup(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("setup", ui, ctx, r); }
void update(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("update", ui, ctx, r); }
void profiles(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("profiles", ui, ctx, r); }
void whats_new(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("whats_new", ui, ctx, r); }
void about(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("about", ui, ctx, r); }
void tools(Ui &ui, const ShellCtx &ctx, PageRect r) { StubPage("tools", ui, ctx, r); }
} // namespace pages

static shell::Play PlayStub() {
    W.plays++;
    return W.play_answer;
}
static void SyncStub() { W.syncs++; }
static ImTextureID g_white_tex;
static ImVec2 g_white_uv;
// 7: the texture the fake mod's canvas samples; 8: a picture of its own (the rasteriser samples the font atlas
// whatever the id, so a picture is the atlas)
static ImTextureID TextureStub(uint32_t handle) { return handle == 7 ? g_white_tex : handle == 8 ? static_cast<ImTextureID>(1) : 0; }
static std::set<std::string> g_seen; // the welcome steps "shown once", as the host keeps them per player
static int SeenStub(uint32_t owner, const char *id, int set) {
    const std::string key = std::to_string(owner) + ":" + id;
    if (set) g_seen.insert(key);
    return g_seen.count(key) ? 1 : 0;
}
static std::string g_copied;
static int CopyStub(const char *utf8) {
    g_copied = utf8;
    return 1;
}
static Services Stubs() {
    Services services;
    services.play = PlayStub, services.mods_sync = SyncStub, services.texture = TextureStub;
    services.welcome_seen = SeenStub, services.copy = CopyStub;
    return services;
}

// ---------------------------------------------------------------- a mod in the registry
enum { kMod = 3 };
static struct Mod {
    int sound = 1, quality = 1, builds = 0, opened = 0, ghosts_opened = 0, toggled = 0, pressed = 0, card = 0, list_action = -1;
    double volume = 40;
    char name[32] = "Tester";
} M;

static void ModCanvas(const MkwUiCanvas *c, void *user) {
    (void)user;
    // two triangles: a bar across the box, in the mod's own colour, sampling a white texel of "its" texture
    const MkwDrawVert v[4] = {{0, 0, g_white_uv.x, g_white_uv.y, 0xFF3A8A2F}, {c->width, 0, g_white_uv.x, g_white_uv.y, 0xFF3A8A2F},
                              {c->width, c->height, g_white_uv.x, g_white_uv.y, 0xFFB86A1E}, {0, c->height, g_white_uv.x, g_white_uv.y, 0xFFB86A1E}};
    const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    MkwDrawCmd cmd = {};
    cmd.clip[0] = -50, cmd.clip[1] = -50, cmd.clip[2] = c->width * 0.75f, cmd.clip[3] = c->height + 50; // the registry cuts it to the box
    cmd.texture = 7;
    cmd.idx_count = 6;
    MkwDrawList list = {};
    list.vtx = v, list.idx = idx, list.cmd = &cmd;
    list.n_vtx = 4, list.n_idx = 6, list.n_cmd = 1;
    c->triangles(c, &list, 1);
}

static void BuildGeneral(const MkwUiBuilder *b, void *user) {
    (void)user;
    M.builds++;
    M.opened += b->opened;
    b->section(b, "General");
    if (b->row_toggle(b, "sound", "Sound in menus", "Plays a sound when the focus moves.", &M.sound)) M.toggled++;
    static const char *const kQuality[] = {"Low", "Normal", "High"};
    b->row_choice(b, "quality", "Quality", nullptr, kQuality, 3, &M.quality);
    b->row_range(b, "volume", "Volume", nullptr, 0, 100, 5, "%.0f %%", &M.volume);
    b->row_text(b, "name", "Name", "Type a name", M.name, sizeof M.name, 0);
    if (b->row_action(b, "folder", "Save folder", "Pictures", nullptr)) M.pressed++;
    b->text(b, MKW_UI_TONE_WARN, "A paragraph in the warning tone, wrapped to the pane.");
    const MkwUiIcon icon = {MKW_UI_ICON_NAMED, 0, "camera"};
    if (b->card(b, "card", "A card", "With a line of text under its title.", &icon, MKW_UI_TONE_INFO)) M.card++;
    b->canvas(b, "cam", 0, 60, ModCanvas, nullptr);
    if (b->button(b, "apply", "Apply", MKW_UI_BUTTON_PRIMARY)) M.pressed++;
}

static void BuildGhosts(const MkwUiBuilder *b, void *user) {
    (void)user;
    M.ghosts_opened += b->opened;
    b->section(b, "Ghosts");
    b->list_begin(b, "ghosts", "No ghosts yet");
    static const char *const kActions[] = {"Watch", "Delete"};
    const MkwUiIcon icon = {MKW_UI_ICON_NAMED, 0, "user"};
    const int a = b->list_item(b, "ana", "Ana", "Best lap 1:02.3", &icon, 2, kActions, 2);
    if (a >= 2) M.list_action = a - 2;
    b->list_item(b, "ben", "Ben", "Best lap 1:04.8", &icon, 0, nullptr, 0);
    b->list_end(b);
    b->busy(b, "Reading the replays folder");
}

static int g_card_pressed;
static void CardPressed(void *user) {
    (void)user;
    g_card_pressed++;
}

static uint32_t Reg(uint32_t kind, uint32_t variant, const char *id, const char *title, const char *text = "", const char *icon = "",
                    const char *page = "", int32_t badge = 0, MkwUiBuildFn build = nullptr, const char *parent = "", int32_t order = 0) {
    UiReg r = {};
    r.owner = kMod, r.kind = kind, r.variant = variant, r.badge = badge, r.order = order;
    snprintf(r.id, sizeof r.id, "%s", id);
    snprintf(r.title, sizeof r.title, "%s", title);
    snprintf(r.text, sizeof r.text, "%s", text);
    snprintf(r.page, sizeof r.page, "%s", page);
    snprintf(r.parent, sizeof r.parent, "%s", parent);
    if (*icon) r.icon_kind = MKW_UI_ICON_NAMED, snprintf(r.icon, sizeof r.icon, "%s", icon);
    r.build = build;
    const char *why = nullptr;
    const uint32_t serial = ui_reg_set(&r, &why);
    if (!serial) std::printf("FAIL registering %s: %s\n", id, why ? why : "?"), g_fails++;
    return serial;
}

static void ModOn() {
    M = Mod();
    g_card_pressed = 0;
    CHECK(ui_reg_owner_open(kMod, "fake"));
    Reg(MKW_UI_PAGE, MKW_UI_LAYOUT_SIDEBAR_CONTENT, "options", "Fake Mod");
    Reg(MKW_UI_NAV_ITEM, 0, "general", "General", "", "settings", "", 0, BuildGeneral, "options", 0);
    Reg(MKW_UI_NAV_ITEM, 0, "ghosts", "Ghosts", "", "clock", "", 0, BuildGhosts, "options", 1);
    Reg(MKW_UI_HOME_ITEM, MKW_UI_HOME_DOCK, "dock", "Fake Replays", "", "camera", "options", MKW_UI_BADGE_DOT);
    Reg(MKW_UI_HOME_ITEM, MKW_UI_HOME_SIDEBAR, "side", "Replays", "", "flag", "options", 3);
    UiReg card = {};
    card.owner = kMod, card.kind = MKW_UI_HOME_ITEM, card.variant = MKW_UI_HOME_CARD, card.badge = 2;
    snprintf(card.id, sizeof card.id, "card");
    snprintf(card.title, sizeof card.title, "Time Trials");
    snprintf(card.text, sizeof card.text, "2 new ghosts");
    card.icon_kind = MKW_UI_ICON_NAMED, snprintf(card.icon, sizeof card.icon, "trophy");
    card.activate = CardPressed;
    CHECK(ui_reg_set(&card, nullptr) != 0);
}
static void ModOff() { ui_reg_owner_close(kMod); }

// ---------------------------------------------------------------- logic, no drawing
static void test_routes() {
    Route r = ParseRoute("home");
    CHECK(r.kind == Route::Home && r.base == "home" && r.arg.empty());
    r = ParseRoute("settings/graphics");
    CHECK(r.kind == Route::Settings && r.base == "settings" && r.arg == "graphics" && r.id == "settings/graphics");
    CHECK(ParseRoute("mods/photo-mode").kind == Route::Mods && ParseRoute("mods/photo-mode").arg == "photo-mode");
    CHECK(ParseRoute("setup").kind == Route::Setup && ParseRoute("update").kind == Route::Update);
    CHECK(ParseRoute("profiles").kind == Route::Profiles && ParseRoute("whats_new").kind == Route::WhatsNew);
    CHECK(ParseRoute("about").kind == Route::About && ParseRoute("tools").kind == Route::Tools);
    r = ParseRoute("mod:photo-mode/options");
    CHECK(r.kind == Route::Mod && r.mod == "photo-mode" && r.arg == "options" && r.base == "mod:photo-mode");
    CHECK(ParseRoute("mod:photo-mode/ghosts/list").arg == "ghosts/list"); // a page id may hold a '/'
    // what names no page
    for (const char *bad : {"", "nope", "settings/", "home/x", "tools/x", "mod:", "mod:photo-mode", "mod:/options", "mod:photo-mode/", "Settings"})
        CHECK(ParseRoute(bad).kind == Route::None);
    CHECK(ParseRoute(std::string(200, 'a')).kind == Route::None);
}

static void test_stack() {
    const kit::Motion motion;
    Stack s;
    CHECK(s.Reset("home", 1000) && s.Depth() == 1 && s.Top().route.kind == Route::Home && s.Top().entered);
    CHECK(!s.SlideAt(1000, motion).running); // the first page is just there
    CHECK(!s.Pop(1000));                     // nothing under the root
    CHECK(!s.Push("nope", 1000) && s.Depth() == 1);
    s.Top().entered = false;

    CHECK(s.Push("settings", 2000) && s.Depth() == 2 && s.Last() == Nav::Forward && s.Top().entered);
    CHECK(!s.Push("settings", 2000) && s.Depth() == 2); // the page on top already
    Slide a = s.SlideAt(2000, motion);
    CHECK(a.running && a.dx == 56 && a.alpha == 0); // from 56 units to the right, transparent
    a = s.SlideAt(2090, motion);
    CHECK(a.running && a.dx > 0 && a.dx < 28 && std::fabs(a.alpha - 0.5f) < 0.01f); // cubic out: past half way; the fade is linear
    a = s.SlideAt(2200, motion);
    CHECK(a.running && a.alpha == 1 && a.dx > 0); // opaque at 180 ms, still arriving
    a = s.SlideAt(2220, motion);
    CHECK(!a.running && a.dx == 0 && a.alpha == 1);

    CHECK(s.Push("settings/graphics", 3000) && s.Depth() == 3 && s.Top().route.arg == "graphics");
    s.Top().entered = false;
    s.At(1).entered = false;
    CHECK(s.Pop(4000) && s.Depth() == 2 && s.Last() == Nav::Back);
    CHECK(s.Top().route.id == "settings" && s.Top().entered); // on top again: "entered" once more
    a = s.SlideAt(4000, motion);
    CHECK(a.running && a.dx == -56); // back: from the left
    CHECK(s.Replace("mods", 5000) && s.Depth() == 2 && s.Top().route.kind == Route::Mods && s.Last() == Nav::Forward);
    CHECK(!s.Replace("nope", 5000) && s.Top().route.kind == Route::Mods);

    // the depth has a limit
    CHECK(s.Reset("home", 0));
    int pushed = 0;
    for (int i = 0; i < 40; ++i) pushed += s.Push(i % 2 ? "settings" : "mods", 0) ? 1 : 0;
    CHECK(pushed == Stack::kMaxDepth - 1 && s.Depth() == Stack::kMaxDepth);
    CHECK(!s.Reset("nope", 0) && s.Depth() == 1 && s.Top().route.kind == Route::Home); // an unknown root: the home
    s.Push("settings", 100);
    s.Settle();
    CHECK(!s.SlideAt(100, motion).running);
}

// ---------------------------------------------------------------- the view, on a headless context
struct Bench {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    View *view = nullptr;
    uint64_t now = 1000;

    Bench() {
        FontSpec spec;
        spec.scale = 0.5f; // small bakes: the checks do not look at pixels
        fonts = BuildFonts(spec);
        ctx = ImGui::CreateContext(fonts ? fonts->atlas : nullptr);
        ImGui::SetCurrentContext(ctx); // CreateContext keeps another current context current
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(1920, 1080);
        io.DeltaTime = 1.0f / 60.0f;
        if (fonts) {
            unsigned char *px = nullptr;
            int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        g_white_tex = io.Fonts->TexID ? io.Fonts->TexID : static_cast<ImTextureID>(1);
        g_white_uv = io.Fonts->TexUvWhitePixel;
        ui.SetFonts(fonts);
        view = new View(Stubs());
        view->Start(nullptr, now);
        W = World();
    }
    ~Bench() {
        delete view;
        ImGui::DestroyContext(ctx);
        FreeFonts(fonts);
    }
    // One frame, `ms` after the last.
    void Frame(Input in = Input(), uint64_t ms = 100) {
        ImGui::SetCurrentContext(ctx);
        now += ms;
        in.now_ms = now;
        in.pad_present = true;
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        view->Frame(ui);
        ui.EndFrame();
        ImGui::Render();
    }
    void Frames(int n) {
        for (int i = 0; i < n; ++i) Frame();
    }
    void Press(Pad b) {
        Input in;
        in.pressed = Bit(b);
        Frame(in);
        Frames(2); // what the press asked is done at the next frame's start and drawn
    }
    const Route &Top() const { return view->Pages().Top().route; }
};

static void test_view() {
    Bench b;
    b.Frames(2);
    CHECK(b.Top().kind == Route::Home && b.view->Pages().Depth() == 1);
    CHECK(b.ui.Focus() == "home.play"); // the Play tile has the focus

    // a page opened with its argument; "entered" once
    b.ui.SetFocus("home.dock.settings");
    b.Frame();
    b.view->Open("settings/graphics");
    b.Frames(3);
    CHECK(b.Top().kind == Route::Settings && b.view->Pages().Depth() == 2);
    CHECK(W.page == "settings" && W.arg == "graphics" && W.entered == 1 && W.frames == 3);
    CHECK(b.ui.Focus() == "settings.row"); // the new page's own stop, not the home's
    CHECK(View::Active() == b.view);

    // an id that names no page changes nothing; neither does the page on top again
    b.view->Open("nope");
    b.view->Open("settings/graphics");
    b.Frames(2);
    CHECK(b.view->Pages().Depth() == 2);

    // a page over a page, asked by the page itself; then Back through its ShellCtx
    W.ask_open = "about";
    b.Frames(3);
    CHECK(b.Top().kind == Route::About && b.view->Pages().Depth() == 3 && W.page == "about" && W.arg.empty());
    W.ask_back = true;
    b.Frames(3);
    CHECK(b.Top().kind == Route::Settings && W.entered == 3); // settings, about, settings again

    // Back taken by the page (shell.h shell_back_used): the stack stays
    W.take_back = true;
    b.Press(Pad::Back);
    CHECK(b.view->Pages().Depth() == 2);
    W.take_back = false;
    // Back: the home again, its focus where it was
    b.Press(Pad::Back);
    CHECK(b.Top().kind == Route::Home && b.view->Pages().Depth() == 1);
    CHECK(b.ui.Focus() == "home.dock.settings");
    b.Press(Pad::Back); // on the root: nothing
    CHECK(b.view->Pages().Depth() == 1 && b.view->Ended() == End::None);

    // the dock's own buttons open their pages
    b.Press(Pad::Accept);
    CHECK(b.Top().kind == Route::Settings && W.arg.empty());
    b.view->Open("home"); // "home" from anywhere: back to the bottom
    b.Frames(2);
    CHECK(b.view->Pages().Depth() == 1);

    // Play: not ready (or a code mod to build) shows the setup; ready starts the game
    b.ui.SetFocus("home.play");
    b.Frame();
    W.play_answer = shell::Play::Setup;
    b.Press(Pad::Accept);
    CHECK(W.plays == 1 && b.Top().kind == Route::Setup && b.view->Ended() == End::None);
    b.Press(Pad::Back);
    W.play_answer = shell::Play::NotReady;
    b.view->Play();
    b.Frames(2);
    CHECK(W.plays == 2 && b.Top().kind == Route::Setup);
    b.Press(Pad::Back);
    W.play_answer = shell::Play::Start;
    b.Press(Pad::Accept);
    CHECK(W.plays == 3 && b.view->Ended() == End::Play);

    // Quit from the dock; the fullscreen button asks the host
    Bench q;
    q.Frames(2);
    q.ui.SetFocus("home.dock.fullscreen");
    q.Frame();
    q.Press(Pad::Accept);
    CHECK(W.fullscreen == 1 && q.view->Ended() == End::None);
    q.ui.SetFocus("home.dock.quit");
    q.Frame();
    q.Press(Pad::Accept);
    CHECK(q.view->Ended() == End::Quit);

    // a start on another page: over the home, at once
    Bench s;
    s.view->Start("setup", s.now);
    s.Frame();
    CHECK(s.Top().kind == Route::Setup && s.view->Pages().Depth() == 2 && !s.view->Pages().SlideAt(s.now, s.ui.theme.motion).running);
    s.Press(Pad::Back);
    CHECK(s.Top().kind == Route::Home);

    // the Mods page said the enabled mods changed: the host is told once, at the frame's end
    shell_mods_changed();
    CHECK(W.syncs == 0);
    s.Frame();
    s.Frame();
    CHECK(W.syncs == 1);
}

static void test_mod() {
    Bench b;
    b.Frames(2);
    // without the mod: none of its pages opens, the home has none of its items
    b.view->Open("mod:fake/options");
    b.Frames(2);
    CHECK(b.view->Pages().Depth() == 1);
    b.ui.SetFocus("home.dock:3:dock");
    b.Frames(2);
    CHECK(b.ui.Focus() != "home.dock:3:dock"); // no such stop: the focus went to a real one

    ModOn();
    b.Frames(2);
    // its card on the home runs its callback (it names no page)
    b.ui.SetFocus("home.card:3:card");
    b.Frame();
    CHECK(b.ui.Focus() == "home.card:3:card");
    b.Press(Pad::Accept);
    CHECK(g_card_pressed == 1 && b.view->Pages().Depth() == 1);
    // its side entry and its dock icon open its page
    b.ui.SetFocus("home.side:3:side");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.Top().kind == Route::Mod && b.Top().mod == "fake" && b.Top().arg == "options");
    b.Press(Pad::Back);
    b.Press(Pad::Back); // from the content to the sidebar first, then the page goes
    CHECK(b.Top().kind == Route::Home);
    b.ui.SetFocus("home.dock:3:dock");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.Top().kind == Route::Mod && b.view->Pages().Depth() == 2);

    // the page: the first sidebar entry is shown and built every frame, "opened" once
    CHECK(M.builds >= 2 && M.opened == 2); // opened twice by now: from the side entry, from the dock
    // a toggle: the press is an event, the next build answers it and holds the new value
    b.ui.SetFocus("mp:sound");
    b.Frame();
    CHECK(b.ui.Focus() == "mp:sound");
    b.Press(Pad::Accept);
    CHECK(M.sound == 0 && M.toggled == 1);
    // a range steps on the mod's own grid
    b.ui.SetFocus("mp:volume");
    b.Frame();
    b.Press(Pad::Right);
    CHECK(M.volume == 45);
    // an action row, a card and a button answer was_activated
    b.ui.SetFocus("mp:folder");
    b.Frame();
    b.Press(Pad::Accept);
    b.ui.SetFocus("mp:apply");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(M.pressed == 2);
    b.ui.SetFocus("mp:card");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(M.card == 1);

    // Back from the content: to the sidebar, the page stays; moving down the sidebar shows the other entry
    b.Press(Pad::Back);
    CHECK(b.view->Pages().Depth() == 2 && b.ui.Focus() == "mp.side:general");
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "mp.side:ghosts");
    b.Frames(2);
    // the entry the player moved to is told it opened, in its first build (and once)
    CHECK(M.ghosts_opened == 1);
    // a list item's actions are asked in a modal: the second one
    b.ui.SetFocus("mp:ana");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("mp.actions"));
    b.Press(Pad::Up); // the focus starts on Cancel, under the list
    b.Press(Pad::Accept);
    b.Frames(2);
    CHECK(M.list_action == 1 && !b.ui.AnyModal());

    // the mod asks for a page itself (MkwUiApi.open), and for the page before
    b.Press(Pad::Back);
    b.Press(Pad::Back);
    CHECK(b.Top().kind == Route::Home);
    CHECK(ui_reg_nav_request(kMod, "options"));
    b.Frames(3);
    CHECK(b.Top().kind == Route::Mod);
    CHECK(ui_reg_nav_request(kMod, ""));
    b.Frames(3);
    CHECK(b.Top().kind == Route::Home);

    // a toast of the mod's becomes a card of the kit's and leaves the registry
    b.ui.toasts.Clear();
    Reg(MKW_UI_TOAST, 0, "hello", "Ghost saved", "Press to watch it");
    b.Frames(2);
    CHECK(b.ui.toasts.Cards().size() == 1 && b.ui.toasts.Cards()[0].toast.title == "Ghost saved");
    UiReg left[4];
    CHECK(ui_reg_list(MKW_UI_TOAST, UI_OWNER_ANY, nullptr, left, 4) == 0);

    // the mod goes while its page is on top (turned off on the Mods page, or a fault): the page under it is back
    b.view->Open("mod:fake/options");
    b.Frames(3);
    CHECK(b.Top().kind == Route::Mod);
    ui_reg_notice(kMod, UI_NOTICE_FAULT, "its build faulted");
    ModOff();
    b.Frames(4);
    CHECK(b.Top().kind == Route::Home && b.view->Pages().Depth() == 1);
    bool told = false;
    for (const ToastCard &c : b.ui.toasts.Cards()) told = told || (c.toast.kind == ToastKind::Error && c.toast.title == "fake");
    CHECK(told); // the fault's notice, once, under the mod's name
    b.ui.SetFocus("home.card:3:card");
    b.Frames(2);
    CHECK(b.ui.Focus() != "home.card:3:card"); // its home items went with it
}

// ---------------------------------------------------------------- what came into version 1 after its first pages
static struct Extra {
    int confirm = 0, asked = 0, deleted = 0, toast_pressed = 0, nick_changed = 0, accepted = 0, answer = 99;
    char nick[17] = "";
} X;

static void BuildExtras(const MkwUiBuilder *b, void *user) {
    (void)user;
    b->section(b, "Ghosts");
    b->list_begin(b, "ghosts", "No ghosts yet");
    static const char *const kActions[] = {"Watch"};
    MkwUiListItem li = {};
    li.size = sizeof li;
    li.id = "ana", li.title = "Ana", li.detail = "1:02.3", li.subtitle = "Best lap, lap 2";
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Ana";
    li.tone = MKW_UI_TONE_OK, li.badge = 2;
    li.actions = kActions, li.n_actions = 1;
    b->list_item2(b, &li);
    li = MkwUiListItem();
    li.size = sizeof li;
    li.id = "ben", li.title = "Ben", li.detail = "1:04.8";
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Ben", li.icon.texture = 8; // his picture, round
    li.tone = MKW_UI_TONE_DIM;
    b->list_item2(b, &li);
    li.id = "cy", li.title = "Cy", li.detail = "Saving", li.flags = MKW_UI_BUSY, li.tone = MKW_UI_TONE_WARN;
    b->list_item2(b, &li);
    li.id = "dee", li.title = "Dee", li.detail = "", li.flags = MKW_UI_DISABLED, li.tone = MKW_UI_TONE_NORMAL;
    li.icon.kind = MKW_UI_ICON_TEXTURE; // a picture that is not a person: square
    b->list_item2(b, &li);
    b->list_end(b);
    MkwUiTextRule rule = {};
    rule.size = sizeof rule, rule.flags = MKW_INPUT_NAME, rule.min_chars = 3, rule.max_chars = 16;
    rule.rule = "3 to 16 letters, digits, _ and -";
    if (b->row_text2(b, "nick", "Name", "Pick a name", X.nick, sizeof X.nick, &rule)) X.nick_changed++;
    b->progress(b, "Replay", 0.6f, "60 %", MKW_UI_TONE_OK);
    b->progress(b, "Thumbnails", -1, "Waiting", MKW_UI_TONE_NORMAL);
    if (b->button(b, "del", "Delete profile", MKW_UI_BUTTON_DANGER)) X.confirm = 1;
    if (X.confirm) {
        static const char *const kYes[] = {"Delete"};
        const int r = b->ask(b, "del.ask", "Delete this profile?", "It cannot be undone.", kYes, 1, MKW_UI_BUTTON_DANGER);
        if (r) X.confirm = 0, X.asked = r, X.deleted += r == 1;
    }
    b->document(b, "guide");
}

static void BuildWelcome(const MkwUiBuilder *b, void *user) {
    (void)user;
    b->section(b, "Before you start");
    b->text(b, MKW_UI_TONE_NORMAL, "Photo mode keeps its ghosts and pictures in a folder on this device. How it works:");
    b->document(b, "guide");
    if (b->button(b, "accept", "Got it, start", MKW_UI_BUTTON_PRIMARY)) X.accepted++;
    b->button(b, "later", "Not now", MKW_UI_BUTTON_NORMAL);
}

static void ToastPressed(void *user) {
    (void)user;
    X.toast_pressed++;
}
static void Answered(void *user, const char *id, int32_t answer) {
    (void)user, (void)id;
    X.answer = answer;
}

static const char kGuide[] =
    "# How photo mode works\n"
    "\n"
    "Photo mode keeps your **ghosts** and the\npictures you take. Nothing else is written.\n"
    "\n"
    "## What stays here\n"
    "- Your last five replays, for 48 hours\n"
    "- The pictures you marked\n"
    "\n"
    "Questions: see [the project page](https://example.org/photo-mode).\n";

static uint32_t ToastReg(const char *page, bool avatar) {
    UiReg t = {};
    t.owner = kMod, t.kind = MKW_UI_TOAST, t.seconds = 20;
    snprintf(t.id, sizeof t.id, "ghost");
    snprintf(t.title, sizeof t.title, "Ghost saved");
    snprintf(t.text, sizeof t.text, "Press to watch Ana's lap");
    snprintf(t.page, sizeof t.page, "%s", page);
    if (avatar) t.icon_kind = MKW_UI_ICON_AVATAR, snprintf(t.icon, sizeof t.icon, "Ana");
    t.activate = ToastPressed;
    return ui_reg_set(&t, nullptr);
}

static uint32_t WelcomeReg(const char *id, uint32_t flags) {
    UiReg w = {};
    w.owner = kMod, w.kind = MKW_UI_WELCOME, w.variant = flags;
    snprintf(w.id, sizeof w.id, "%s", id);
    snprintf(w.page, sizeof w.page, "welcome");
    return ui_reg_set(&w, nullptr);
}

static void ExtrasOn() {
    X = Extra();
    Reg(MKW_UI_PAGE, MKW_UI_LAYOUT_CONTENT, "extras", "More of the Fake Mod", "", "", "", 0, BuildExtras);
    Reg(MKW_UI_PAGE, MKW_UI_LAYOUT_CONTENT, "welcome", "Welcome", "", "", "", 0, BuildWelcome);
    CHECK(ui_reg_doc_set(kMod, "guide", kGuide, sizeof kGuide - 1, nullptr));
}

static size_t Toasts() {
    UiReg left[8];
    return static_cast<size_t>(ui_reg_list(MKW_UI_TOAST, UI_OWNER_ANY, nullptr, left, 8));
}

static void test_extras() {
    ModOn();
    ExtrasOn();
    Bench b;
    b.Frames(2);

    // a page of the runtime's own, asked by the mod (MkwUiApi.open "core:settings/hacks")
    CHECK(ui_reg_nav_request(kMod, "core:settings/hacks"));
    b.Frames(3);
    CHECK(b.Top().kind == Route::Settings && W.arg == "hacks");
    b.Press(Pad::Back);
    CHECK(b.Top().kind == Route::Home);

    // a toast that can be pressed stays registered while its card shows; the card's button opens its page and runs
    // its callback, and it is gone
    b.ui.toasts.Clear();
    CHECK(ToastReg("extras", false));
    b.Frames(2);
    CHECK(b.ui.toasts.Cards().size() == 1 && b.ui.toasts.Cards()[0].toast.pressable && Toasts() == 1 && b.ui.PressableToast());
    b.Press(Pad::Select);
    CHECK(b.Top().kind == Route::Mod && b.Top().arg == "extras" && X.toast_pressed == 1 && Toasts() == 0);
    b.Press(Pad::Back);
    b.Frames(3);
    CHECK(b.Top().kind == Route::Home && b.ui.toasts.Cards().empty());
    // a click on the card does the same; what is under the card gets nothing of it
    CHECK(ToastReg("", false));
    b.Frames(2);
    Input down;
    down.pointer_valid = true, down.pointer_x = 1500, down.pointer_y = 90, down.pointer_pressed = down.pointer_down = true;
    b.Frame(down);
    Input up;
    up.pointer_valid = true, up.pointer_x = 1500, up.pointer_y = 90, up.pointer_released = true;
    b.Frame(up);
    b.Frames(2);
    CHECK(X.toast_pressed == 2 && Toasts() == 0 && b.Top().kind == Route::Home);
    // taken away by the mod while it shows: the card goes, and nothing is pressed any more
    b.Frames(4);
    CHECK(ToastReg("extras", false));
    b.Frames(2);
    CHECK(b.ui.toasts.Cards().size() == 1);
    CHECK(ui_reg_remove(kMod, MKW_UI_TOAST, "ghost") == 1);
    b.Frames(5);
    CHECK(b.ui.toasts.Cards().empty() && !b.ui.PressableToast());
    b.Press(Pad::Select);
    CHECK(X.toast_pressed == 2 && b.Top().kind == Route::Home);
    // one that timed out leaves the registry by itself
    CHECK(ToastReg("extras", false));
    b.Frames(2);
    b.Frame(Input(), 25000);
    b.Frames(5);
    CHECK(Toasts() == 0 && b.ui.toasts.Cards().empty());

    // a question of a build: a modal, the focus on Cancel; its answer comes back in one build and the question is gone
    b.view->Open("mod:fake/extras");
    b.Frames(3);
    b.ui.SetFocus("mp:del");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(X.confirm == 1 && b.ui.ModalOpen("mp.ask"));
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(X.deleted == 1 && X.asked == 1 && !X.confirm && !b.ui.AnyModal());
    b.Frames(2);
    CHECK(!b.ui.AnyModal()); // not asked again
    b.Press(Pad::Accept); // the button again: asked again, and Back says no
    CHECK(b.ui.ModalOpen("mp.ask"));
    b.Press(Pad::Back);
    CHECK(X.asked == -1 && X.deleted == 1 && !b.ui.AnyModal() && b.Top().kind == Route::Mod);

    // a name: the keyboard takes only its characters, and OK waits for the three its rule asks
    b.ui.SetFocus("mp:nick");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.ui.KeyboardOpen());
    Input keys;
    keys.keys = {{4, false}, {44, false}, {5, false}, {40, false}}; // a, a space, b, Enter
    b.Frame(keys);
    b.Frames(2);
    CHECK(b.ui.KeyboardOpen() && !X.nick_changed);
    keys.keys = {{6, true}, {40, false}}; // C, Enter
    b.Frame(keys);
    b.Frames(3);
    CHECK(!b.ui.KeyboardOpen() && X.nick_changed == 1 && !strcmp(X.nick, "abC"));

    // a question asked from outside a page (MkwUiApi.ask), and the address that could not be opened
    UiAsk ask = {};
    ask.owner = kMod, ask.n_answers = 1, ask.answer = Answered;
    snprintf(ask.id, sizeof ask.id, "watch");
    snprintf(ask.title, sizeof ask.title, "Watch Ana's ghost?");
    snprintf(ask.answers[0], sizeof ask.answers[0], "Watch");
    CHECK(ui_reg_ask(&ask, nullptr));
    b.Frames(2);
    CHECK(b.ui.ModalOpen("reg.ask"));
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(X.answer == 0 && !b.ui.AnyModal());
    CHECK(ui_reg_ask(&ask, nullptr));
    b.Frames(2);
    b.Press(Pad::Back);
    CHECK(X.answer == -1 && !b.ui.AnyModal() && b.Top().kind == Route::Mod); // the Back that answered left no page
    UiAsk url = {};
    url.owner = kMod, url.kind = UI_ASK_URL;
    snprintf(url.id, sizeof url.id, "mkw.url");
    snprintf(url.text, sizeof url.text, "https://example.org/photo-mode");
    CHECK(ui_reg_ask(&url, nullptr));
    b.Frames(2);
    CHECK(b.ui.ModalOpen("reg.ask"));
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(g_copied == "https://example.org/photo-mode" && !b.ui.AnyModal());

    // a welcome step Play waits for: opened over the home at the start, not again once the player left it, by Play
    // instead of the game, and no more once the mod says it is done
    CHECK(WelcomeReg("consent", MKW_UI_WELCOME_REQUIRED));
    CHECK(RequiredWelcome(nullptr));
    {
        Bench w;
        w.Frames(3);
        CHECK(w.Top().kind == Route::Mod && w.Top().arg == "welcome" && w.view->Pages().Depth() == 2);
        w.Press(Pad::Back);
        w.Frames(3);
        CHECK(w.Top().kind == Route::Home);
        w.ui.SetFocus("home.play");
        w.Frame();
        w.Press(Pad::Accept);
        CHECK(W.plays == 0 && w.Top().kind == Route::Mod && w.view->Ended() == End::None);
        CHECK(WelcomeReg("consent", MKW_UI_WELCOME_REQUIRED | MKW_UI_WELCOME_DONE) && !RequiredWelcome(nullptr));
        w.Press(Pad::Back);
        w.ui.SetFocus("home.play");
        w.Frame();
        w.Press(Pad::Accept);
        CHECK(W.plays == 1 && w.view->Ended() == End::Play);
    }
    // one that is not required: once per player, whatever the run; Play never waits for it
    g_seen.clear();
    CHECK(WelcomeReg("tips", 0) && !RequiredWelcome(nullptr));
    {
        Bench n;
        n.Frames(3);
        CHECK(n.Top().kind == Route::Mod && g_seen.size() == 1);
        n.Press(Pad::Back);
        n.ui.SetFocus("home.play");
        n.Frame();
        n.Press(Pad::Accept);
        CHECK(W.plays == 1 && n.view->Ended() == End::Play);
        Bench again;
        again.Frames(3);
        CHECK(again.Top().kind == Route::Home);
    }
    // without the game files the start screen's own setup comes first
    g_seen.clear();
    {
        Bench s;
        W.game_present = 0;
        s.Frames(3);
        CHECK(s.Top().kind == Route::Home && g_seen.empty());
        W.game_present = 1;
        s.Frames(3);
        CHECK(s.Top().kind == Route::Mod);
    }
    ModOff();
    UiAsk none;
    CHECK(!ui_reg_ask_peek(&none) && !ui_reg_doc_rev(kMod, "guide"));
}

// ---------------------------------------------------------------- a shortcut and a page that opens as a drawer
static struct Ghosts {
    int builds = 0, opened = 0, activated = 0, other = 0, added = 0;
} F;

static void BuildGhostDrawer(const MkwUiBuilder *b, void *user) {
    (void)user;
    F.builds++;
    F.opened += b->opened;
    b->text(b, MKW_UI_TONE_DIM, "Ghosts are kept in the mod's folder, one file per lap.");
    if (b->button(b, "add", "Save a ghost", MKW_UI_BUTTON_PRIMARY)) F.added++;
    b->section(b, "New \xC2\xB7 2");
    b->list_begin(b, "new", "No new ghosts");
    static const char *const kAnswers[] = {"Keep", "Delete"};
    MkwUiListItem li = {};
    li.size = sizeof li;
    li.id = "nico", li.title = "Nico", li.subtitle = "a new best lap, 1:01.9";
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Nico";
    li.actions = kAnswers, li.n_actions = 2;
    b->list_item2(b, &li);
    li.id = "yuki", li.title = "Yuki", li.icon.name = "Yuki";
    b->list_item2(b, &li);
    b->list_end(b);
    b->section(b, "Saved \xC2\xB7 5 tracks");
    b->list_begin(b, "saved", "No ghosts yet");
    li = MkwUiListItem();
    li.size = sizeof li;
    li.icon.kind = MKW_UI_ICON_AVATAR;
    const struct {
        const char *id, *name, *time;
        uint32_t tone;
    } laps[] = {{"kai", "Kai", "1:02.3", MKW_UI_TONE_INFO}, {"luna", "Luna", "1:02.9", MKW_UI_TONE_INFO}, {"mateus", "Mateus", "1:03.4", MKW_UI_TONE_OK},
                  {"sol", "Sol", "1:05.0", MKW_UI_TONE_DIM}};
    for (const auto &p : laps) {
        li.id = p.id, li.title = p.name, li.detail = p.time, li.tone = p.tone, li.icon.name = p.name;
        b->list_item2(b, &li);
    }
    b->list_end(b);
}

static void ShortcutPressed(void *user) {
    (void)user;
    F.activated++;
}
static void OtherPressed(void *user) {
    (void)user;
    F.other++;
}

// The page "ghosts" (a DRAWER, its icon and a subtitle) and the home's shortcut Y to it, with a count.
static void GhostsPage(const char *subtitle) {
    UiReg page = {};
    page.owner = kMod, page.kind = MKW_UI_PAGE, page.variant = MKW_UI_LAYOUT_CONTENT, page.present = MKW_UI_PRESENT_DRAWER;
    page.icon_kind = MKW_UI_ICON_NAMED, snprintf(page.icon, sizeof page.icon, "clock");
    snprintf(page.id, sizeof page.id, "ghosts");
    snprintf(page.title, sizeof page.title, "Ghosts");
    snprintf(page.text, sizeof page.text, "%s", subtitle);
    page.build = BuildGhostDrawer;
    CHECK(ui_reg_set(&page, nullptr) != 0);
}
static void GhostsOn() {
    F = Ghosts();
    GhostsPage("5 of 8 saved");
    UiReg cut = {};
    cut.owner = kMod, cut.kind = MKW_UI_HOME_ITEM, cut.variant = MKW_UI_HOME_SHORTCUT, cut.button = MKW_UI_BUTTON_Y, cut.badge = 2;
    snprintf(cut.id, sizeof cut.id, "short");
    snprintf(cut.title, sizeof cut.title, "Ghosts");
    snprintf(cut.page, sizeof cut.page, "ghosts");
    cut.activate = ShortcutPressed;
    CHECK(ui_reg_set(&cut, nullptr) != 0);
}

static void test_drawer() {
    ModOn();
    GhostsOn();
    Bench b;
    b.Frames(2);
    CHECK(b.ui.Focus() == "home.play");
    // Y on the home: the shortcut's page opens as the drawer over the home, then its callback runs
    b.Press(Pad::Y);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && b.view->Pages().Depth() == 1 && b.Top().kind == Route::Home);
    CHECK(F.activated == 1 && F.opened == 1 && F.builds >= 2);
    CHECK(b.ui.Focus() == "mp:add"); // the drawer has the focus, on its first stop
    // every button is the drawer's now: Y does not press the shortcut again, A presses the drawer's button
    b.Press(Pad::Y);
    CHECK(F.activated == 1);
    b.Press(Pad::Accept);
    CHECK(F.added == 1 && b.view->Drawer() == "mod:fake/ghosts");
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "mp:nico");
    // registered again: the header reads the new subtitle (drawn from the registry each frame)
    GhostsPage("6 of 8 saved");
    b.Frames(2);
    UiReg reg;
    CHECK(FindModPage("fake", "ghosts", &reg) && !std::strcmp(reg.text, "6 of 8 saved") && b.view->Drawer() == "mod:fake/ghosts");
    // Back closes it: the home's focus is where it was
    b.Press(Pad::Back);
    CHECK(b.view->Drawer().empty() && b.view->Pages().Depth() == 1 && b.ui.Focus() == "home.play");
    // the keyboard's key for Y is F: the same press
    Input f;
    f.pressed = Bit(Pad::Y), f.from_keyboard = true;
    b.Frame(f);
    b.Frames(2);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && F.activated == 2);
    // a click beside the drawer closes it; nothing under it is pressed
    Input down;
    down.pointer_valid = true, down.pointer_x = 300, down.pointer_y = 500, down.pointer_pressed = down.pointer_down = true;
    b.Frame(down);
    Input up;
    up.pointer_valid = true, up.pointer_x = 300, up.pointer_y = 500, up.pointer_released = true;
    b.Frame(up);
    b.Frames(2);
    CHECK(b.view->Drawer().empty() && b.view->Pages().Depth() == 1 && W.plays == 0);

    // two shortcuts on Y: the first in order has the button; the other answers only a click on its hint
    UiReg other = {};
    other.owner = kMod, other.kind = MKW_UI_HOME_ITEM, other.variant = MKW_UI_HOME_SHORTCUT, other.button = MKW_UI_BUTTON_Y, other.order = 1;
    snprintf(other.id, sizeof other.id, "other");
    snprintf(other.title, sizeof other.title, "Replays");
    other.activate = OtherPressed;
    CHECK(ui_reg_set(&other, nullptr) != 0);
    b.Frames(2);
    b.Press(Pad::Y);
    CHECK(F.activated == 3 && F.other == 0);
    b.Press(Pad::Back);
    CHECK(b.view->Drawer().empty());
    CHECK(ui_reg_remove(kMod, MKW_UI_HOME_ITEM, "other") == 1);
    // X is no one's: nothing
    b.Press(Pad::X);
    CHECK(b.view->Drawer().empty() && F.activated == 3);

    // over a page: MkwUiApi.open of a DRAWER page; Back closes the drawer, the page stays
    b.view->Open("settings");
    b.Frames(3);
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && b.Top().kind == Route::Settings && b.view->Pages().Depth() == 2);
    b.Press(Pad::Back);
    CHECK(b.view->Drawer().empty() && b.Top().kind == Route::Settings);
    // MkwUiApi.open(NULL) closes it too
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(ui_reg_nav_request(kMod, ""));
    b.Frames(3);
    CHECK(b.view->Drawer().empty() && b.Top().kind == Route::Settings);
    // a page opened from the drawer: the drawer goes first, the page goes on the stack
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(ui_reg_nav_request(kMod, "options"));
    b.Frames(3);
    CHECK(b.view->Drawer().empty() && b.Top().kind == Route::Mod && b.Top().arg == "options" && b.view->Pages().Depth() == 3);
    b.view->Open("home");
    b.Frames(3);
    // a toast that names the page: pressed, the drawer
    b.ui.toasts.Clear();
    CHECK(ToastReg("ghosts", true));
    b.Frames(2);
    b.Press(Pad::Select);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && b.view->Pages().Depth() == 1);
    // its page goes while it is open (the mod turned off, a fault): it closes
    ModOff();
    b.Frames(3);
    CHECK(b.view->Drawer().empty() && b.Top().kind == Route::Home);
}

// ---------------------------------------------------------------- a mod with catalogs (mkw_ui.h "Languages")
// The fake mod's folder is OUT_DIR/mod: i18n/en.json, pt-BR.json and pt.json, read by the runtime's own mod_text.c as
// plugin/ui_ext.c wires it. Its page takes every text by key: the title through the registration's key, the rest
// through the builder's tr and trf.
static ModText g_text;
static const char *ModTextOf(uint32_t owner, const char *key) { return owner == kMod ? mod_text_get(&g_text, menu_lang(), key) : nullptr; }

static struct Lang {
    int hud = 1, camera = 1;
} L;

static void BuildLang(const MkwUiBuilder *b, void *user) {
    (void)user;
    b->section(b, b->tr(b, "sec.replay", "Replay"));
    b->row_toggle(b, "hud", b->tr(b, "hud", "Show the HUD"), b->tr(b, "hud.desc", nullptr), &L.hud);
    const char *const cameras[] = {b->tr(b, "camera.auto", "Automatic"), b->tr(b, "camera.behind", "Behind"), b->tr(b, "camera.above", "Above")};
    b->row_choice(b, "camera", b->tr(b, "camera", "Camera"), nullptr, cameras, 3, &L.camera);
    static const char *const names[] = {"n"}, *const values[] = {"3"};
    b->row_action(b, "ghosts", b->tr(b, "ghosts", "Ghosts"), b->trf(b, "ghosts.count", "{n} saved", names, values, 1), nullptr);
    const MkwUiIcon icon = {MKW_UI_ICON_NAMED, 0, "camera"};
    b->card(b, "none", b->tr(b, "card.title", "No replay yet"), b->tr(b, "card.text", ""), &icon, MKW_UI_TONE_INFO);
    b->text(b, MKW_UI_TONE_DIM, b->tr(b, "note.base", "note.base")); // only pt.json has it: the base language
    b->text(b, MKW_UI_TONE_DIM, b->tr(b, "note.en", "note.en"));     // only en.json has it
    b->text(b, MKW_UI_TONE_DIM, b->tr(b, "note.none", "No catalog has this text: the fallback the plugin passed."));
    b->button(b, "record", b->tr(b, "record", "Record a replay"), MKW_UI_BUTTON_PRIMARY);
}

static void LangOn(const std::string &out) {
    const std::string dir = out + "/mod";
    std::error_code ec;
    std::filesystem::create_directories(dir + "/i18n", ec);
    const auto put = [&](const char *lang, const char *text) {
        FILE *f = std::fopen((dir + "/i18n/" + lang + ".json").c_str(), "wb");
        CHECK(f != nullptr);
        if (f) std::fputs(text, f), std::fclose(f);
    };
    put("en", R"J({
  "page.title": "Photo mode",
  "sec.replay": "Replay",
  "hud": "Show the HUD",
  "hud.desc": "Keep the race's HUD in the replays and pictures.",
  "camera": "Camera", "camera.auto": "Automatic", "camera.behind": "Behind", "camera.above": "Above",
  "ghosts": "Ghosts", "ghosts.count": "{n} saved",
  "card.title": "No replay yet", "card.text": "Finish a race to save its replay.",
  "note.en": "Only the English catalog has this text.",
  "record": "Record a replay"
})J");
    put("pt-BR", R"J({
  "page.title": "Modo foto",
  "sec.replay": "Replay",
  "hud": "Mostrar o HUD",
  "hud.desc": "Mant\u00e9m o HUD da corrida nos replays e nas fotos.",
  "camera": "C\u00e2mera", "camera.auto": "Automática", "camera.behind": "Atrás", "camera.above": "Do alto",
  "ghosts": "Fantasmas", "ghosts.count": "{n} salvos",
  "card.title": "Nenhum replay ainda", "card.text": "Termine uma corrida para salvar o replay.",
  "record": "Gravar um replay"
})J");
    put("pt", R"J({ "page.title": "Modo foto (pt)", "note.base": "Só o catálogo base (pt.json) tem este texto." })J");
    mod_text_open(&g_text, "fake", dir.c_str());
    ui_reg_set_mod_text(ModTextOf, menu_lang);
    L = Lang();
    UiReg page = {};
    page.owner = kMod, page.kind = MKW_UI_PAGE, page.variant = MKW_UI_LAYOUT_CONTENT, page.build = BuildLang;
    snprintf(page.id, sizeof page.id, "lang");
    snprintf(page.title, sizeof page.title, "Fallback title");
    snprintf(page.title_key, sizeof page.title_key, "page.title");
    CHECK(ui_reg_set(&page, nullptr) != 0);
}

// The title a registration with a key gives in each language, and the lists' version telling of the change.
static void test_lang() {
    UiReg reg;
    W.lang = "en";
    const uint32_t version = ui_reg_version();
    CHECK(ui_reg_find(kMod, MKW_UI_PAGE, "lang", &reg) && !std::strcmp(reg.title, "Photo mode"));
    CHECK(ui_reg_version() == version);
    W.lang = kPtBr;
    CHECK(ui_reg_version() != version);
    CHECK(ui_reg_find(kMod, MKW_UI_PAGE, "lang", &reg) && !std::strcmp(reg.title, "Modo foto"));
    CHECK(!std::strcmp(ModTextOf(kMod, "note.base"), "S\xc3\xb3 o cat\xc3\xa1logo base (pt.json) tem este texto.") && !ModTextOf(kMod, "note.none"));
    W.lang = "ja"; // no catalog: English
    CHECK(ui_reg_find(kMod, MKW_UI_PAGE, "lang", &reg) && !std::strcmp(reg.title, "Photo mode"));
    W.lang = "en";
}

// ---------------------------------------------------------------- the pictures
struct Shot {
    Ui ui;
    View *view = nullptr;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 0;
    std::string page, focus;
};

static void shot_setup(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts; // the harness builds it
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

// Two frames a second apart: the page's transition has ended by the one that is rasterised.
static void shot_draw(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    g_white_tex = ImGui::GetIO().Fonts->TexID;
    g_white_uv = ImGui::GetIO().Fonts->TexUvWhitePixel;
    if (!s.now) s.view->Start(s.page.empty() ? nullptr : s.page.c_str(), 1000);
    s.now += 1000;
    Input in;
    in.now_ms = s.now;
    in.pad_present = true;
    s.ui.BeginFrame(ImGui::GetBackgroundDrawList(), static_cast<float>(s.w), static_cast<float>(s.h), in);
    s.view->Frame(s.ui);
    if (!s.focus.empty()) s.ui.SetFocus(s.focus);
    s.ui.EndFrame();
}

static uitest::Image shoot(const char *page, const char *focus, Scheme scheme) {
    Shot s;
    s.page = page, s.focus = focus;
    s.ui.theme = Theme(scheme, Contrast::Normal);
    s.view = new View(Stubs());
    uitest::Image img = uitest::render_frame(s.w, s.h, IM_COL32(0, 0, 0, 255), shot_draw, &s, shot_setup);
    delete s.view;
    FreeFonts(s.fonts);
    return img;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s GOLDEN_DIR OUT_DIR\n", argv[0]);
        return 2;
    }
    const std::string gold = argv[1], out = argv[2];

    test_routes();
    test_stack();
    test_view();
    test_mod();
    test_extras();
    test_drawer();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);

    // Text is rasterised by stb_truetype and the ring's colours go through sin and cos: a C library may round those
    // differently, so a few edge pixels may differ a little between systems (as tests/ui/kit).
    uitest::GoldenOptions opt;
    opt.tolerance = 8;
    opt.max_ratio = 0.004;
    W = World();
    W.update.phase = UPDATE_OFFER;
    snprintf(W.update.tag, sizeof W.update.tag, "v9.9.9");
    // the home as the runtime has it, no mod on: the player, the update on offer, the three tiles, the dock
    for (const auto &shot : {std::make_pair("shell_home", Scheme::Light), std::make_pair("shell_home_dark", Scheme::Dark)}) {
        const uitest::Image img = shoot("", shot.second == Scheme::Dark ? "home.dock.settings" : "", shot.second);
        if (shoot("", shot.second == Scheme::Dark ? "home.dock.settings" : "", shot.second).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", shot.first);
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, shot.first, img, opt)) g_fails++;
    }
    ModOn();
    const struct {
        const char *name, *page, *focus;
        Scheme scheme;
    } shots[] = {
        {"shell_mod_page", "mod:fake/options", "mp:sound", Scheme::Light},
        {"shell_page", "settings/graphics", "", Scheme::Light},
    };
    for (const auto &shot : shots) {
        const uitest::Image img = shoot(shot.page, shot.focus, shot.scheme);
        if (shoot(shot.page, shot.focus, shot.scheme).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", shot.name);
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, shot.name, img, opt)) g_fails++;
    }
    // what came later: a page of laps by people (avatars, a time, a second line), a name's field, bars and a document; the
    // home with a count on a dock icon, pictures as icons and a toast that can be pressed; a mod's welcome step, which
    // the start screen opens by itself
    ExtrasOn();
    const auto later = [&](const char *name, const char *page, const char *focus) {
        const uitest::Image img = shoot(page, focus, Scheme::Light);
        if (shoot(page, focus, Scheme::Light).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", name);
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, name, img, opt)) g_fails++;
    };
    later("shell_mod_extras", "mod:fake/extras", "mp:ana");
    {
        UiReg dock = {};
        dock.owner = kMod, dock.kind = MKW_UI_HOME_ITEM, dock.variant = MKW_UI_HOME_DOCK, dock.badge = 5, dock.order = 1;
        dock.icon_kind = MKW_UI_ICON_TEXTURE, dock.icon_texture = 8;
        snprintf(dock.id, sizeof dock.id, "dock2");
        snprintf(dock.title, sizeof dock.title, "Pictures");
        CHECK(ui_reg_set(&dock, nullptr) != 0);
        UiReg side = {};
        side.owner = kMod, side.kind = MKW_UI_HOME_ITEM, side.variant = MKW_UI_HOME_SIDEBAR, side.badge = MKW_UI_BADGE_DOT, side.order = 1;
        side.icon_kind = MKW_UI_ICON_AVATAR;
        snprintf(side.icon, sizeof side.icon, "Ana");
        snprintf(side.id, sizeof side.id, "side2");
        snprintf(side.title, sizeof side.title, "Ana");
        CHECK(ui_reg_set(&side, nullptr) != 0);
        CHECK(ToastReg("extras", true));
    }
    later("shell_home_badges", "", "home.dock:3:dock2");
    ui_reg_remove(kMod, MKW_UI_TOAST, "ghost");
    CHECK(WelcomeReg("consent", MKW_UI_WELCOME_REQUIRED));
    later("shell_welcome", "", "mp:accept");
    // a mod's page whose every text comes from its catalogs, in Brazilian Portuguese (the frame around it is the
    // runtime's own text, which this test has in English only)
    ui_reg_remove(kMod, MKW_UI_WELCOME, "consent");
    LangOn(out);
    test_lang();
    W.lang = kPtBr;
    later("shell_mod_lang", "mod:fake/lang", "mp:hud");
    W.lang = "en";
    ui_reg_set_mod_text(nullptr, nullptr);
    // a shortcut in the home's hint bar (Y, with a count), and its page as the drawer over the home
    ModOff();
    ModOn();
    GhostsOn();
    later("shell_home_shortcut", "", "");
    later("shell_drawer", "mod:fake/ghosts", "");
    {
        const uitest::Image img = shoot("mod:fake/ghosts", "", Scheme::Dark);
        if (!uitest::golden_check(gold, out, "shell_drawer_dark", img, opt)) g_fails++;
    }
    // the home without any mod, and with the game files missing: nothing of a mod is left on it
    ModOff();
    W.update = UpdateState();
    W.game_present = 0;
    if (!uitest::golden_check(gold, out, "shell_home_plain", shoot("", "home.files", Scheme::Light), opt)) g_fails++;
    std::printf(g_fails ? "FAILED %d\n" : "ok\n", g_fails);
    return g_fails ? 1 : 0;
}
