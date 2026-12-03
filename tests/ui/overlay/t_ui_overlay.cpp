// Test of the native in-game overlay's view (runtime/ui/overlay) with no window, GPU, SDL or runtime:
// overlay_view.cpp and overlay_anim.h are built with the start screen's renderer of a mod's descriptors
// (shell_modpage.cpp), its routes (shell_stack.cpp), the real UI registry (registry.c) and the kit; the Settings page
// and the rest of the runtime are the stubs below.
//   1. the picture's way into the tile and back, and the parts' opacity (overlay_anim.h);
//   2. the view on a headless context: opening (with the picture and without), the focus on the way back, LB / RB and
//      the focus along the tab bar, Continue, Back and Quit game with its question, the Settings page's ShellCtx and
//      Back taken by it, the Mods tab and a mod's Options page over it, and a fake mod in the registry: its tab coming
//      and going while the overlay is open, its build answered as in the start screen but for the game's host, a page
//      it asks to open, a tab that names a page;
//   3. the game's own text entry (overlay_entry.h): a request for a number answered on the kit's number pad with the
//      controller and the keys, one cancelled, one withdrawn, and a request for text on the kit's keyboard;
//   4. golden pictures at 960 x 540: the Game tab (light and dark), the mod's tab, the Mods tab, the picture half
//      way into its tile, and the text entry's number pad and keyboard over the game.
// Usage: t_ui_overlay GOLDEN_DIR OUT_DIR     (UPDATE_GOLDEN=1 rewrites the goldens)
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "golden.h"
#include "raster.h"

#include "kit.h"
#include "overlay_anim.h"
#include "overlay_entry.h"
#include "overlay_view.h"
#include "pages.h"
#include "registry.h"
#include "shell.h"

extern "C" {
#include "platform/platform.h"
}

using namespace kit;
using overlay::View;

static int g_fails = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            g_fails++;                                                       \
        }                                                                    \
    } while (0)

static bool Near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }
static bool Near(const Rect &a, const Rect &b, float eps = 0.01f) { return Near(a.x0, b.x0, eps) && Near(a.y0, b.y0, eps) && Near(a.x1, b.x1, eps) && Near(a.y1, b.y1, eps); }

// ---------------------------------------------------------------- the runtime around the view
static struct World {
    int closes = 0, quits = 0, to_starts = 0, restarts = 0, mods_asked = 0;
    bool settings_held = false; // settings_modal()
    std::string status;
    // what the stub Settings page saw
    std::string arg;
    int entered = 0, frames = 0;
    bool take_back = false;
    std::string ask_open;
} W;
static ShellPageSink g_sink;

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
void rt_log(const char *fmt, ...) { (void)fmt; }
const char *menu_lang(void) { return "en"; }
}
const char *launcher_player_name(void) { return "Start-screen player"; } // (not asked: the overlay names the game's)
bool settings_modal(void) { return W.settings_held; }
void shell_page_sink(const ShellPageSink *sink) { g_sink = sink ? *sink : ShellPageSink(); }

namespace pages {
// The Settings page: a line saying what the overlay told it, a stop, and what the test asks of it.
void settings(Ui &ui, const ShellCtx &ctx, PageRect r) {
    W.arg = ctx.arg ? ctx.arg : "";
    W.entered += ctx.entered;
    W.frames++;
    ui.Text(Weight::Regular, 30, r.x + 160, r.y + 40, ui.theme.pal.text, std::string("The settings page") + (ctx.arg ? std::string(": ") + ctx.arg : ""));
    RowSpec row;
    row.id = "settings.row";
    row.label = "A row of the page";
    row.kind = RowKind::Chevron;
    ui.Row(row, r.x + 160, r.y + 120, r.x + r.w - 160);
    if (W.take_back && ui.Pressed(Pad::Back) && g_sink.back_used) g_sink.back_used(g_sink.self);
    if (!W.ask_open.empty()) {
        const std::string id = W.ask_open;
        W.ask_open.clear();
        ctx.open(ctx.self, id.c_str());
    }
    if (g_sink.hints) g_sink.hints(g_sink.self, {{Pad::X, "Hint"}});
}
} // namespace pages

static void CloseStub() { W.closes++; }
static void QuitStub() { W.quits++; }
static void ToStartStub() { W.to_starts++; }
static void RestartStub() { W.restarts++; }
static bool g_from_start = false; // the next view's game was started by a start screen (Services.to_start)
static std::vector<overlay::ModLine> ModsStub() {
    W.mods_asked++;
    return {{"fake", "Fake Mod", true}, {"quiet", "A Mod Without Options", true}, {"asleep", "", false}};
}
static std::string StatusStub() { return W.status; }
static std::string ProfileStub() { return "Tester"; }
static ImTextureID TextureStub(uint32_t handle) {
    (void)handle;
    return 0;
}
static overlay::Services Stubs() {
    overlay::Services s;
    s.close = CloseStub, s.quit = QuitStub, s.mods = ModsStub, s.status = StatusStub, s.profile = ProfileStub, s.texture = TextureStub;
    s.restart = RestartStub;
    if (g_from_start) s.to_start = ToStartStub;
    return s;
}

// ---------------------------------------------------------------- a mod in the registry
enum { kMod = 3 };
static struct Mod {
    int hud = 0, builds = 0, opened = 0, toggled = 0, watched = 0, list_builds = 0, options_builds = 0;
    int confirm = 0, asked = 0;
    uint32_t host = 0;
    std::string profile;
} M;

static void BuildReplays(const MkwUiBuilder *b, void *user) {
    (void)user;
    M.builds++;
    M.opened += b->opened;
    M.host = b->host;
    M.profile = b->profile_name ? b->profile_name : "";
    b->section(b, "Photo mode");
    if (b->row_toggle(b, "hud", "Hide the HUD", "Pictures and replays show only the race.", &M.hud)) M.toggled++;
    const MkwUiIcon icon = {MKW_UI_ICON_NAMED, 0, "user"};
    b->list_begin(b, "replays", "No replays yet");
    b->list_item(b, "ana", "Ana", "Best lap 1:02.3", &icon, 0, nullptr, 0);
    b->list_item(b, "ben", "Ben", "Best lap 1:04.8", &icon, 0, nullptr, 0);
    b->list_end(b);
    if (b->button(b, "watch", "Watch a replay", MKW_UI_BUTTON_PRIMARY)) M.watched++;
}
static void BuildGhostList(const MkwUiBuilder *b, void *user) {
    (void)user;
    M.list_builds++;
    b->section(b, "Ghost list");
    b->text(b, MKW_UI_TONE_NORMAL, "Four ghosts are saved.");
}
static void BuildGeneral(const MkwUiBuilder *b, void *user) {
    (void)user;
    M.options_builds++;
    b->section(b, "General");
    b->row_toggle(b, "hud", "Hide the HUD", nullptr, &M.hud);
    b->row_action(b, "folder", "Save folder", "Pictures", nullptr);
}

// A tab whose content asks before it acts (MkwUiBuilder.ask).
static void BuildReplay(const MkwUiBuilder *b, void *user) {
    (void)user;
    b->section(b, "Replay");
    if (b->button(b, "delete", "Delete this replay", MKW_UI_BUTTON_DANGER)) M.confirm = 1;
    if (M.confirm) {
        static const char *const kYes[] = {"Delete"};
        const int r = b->ask(b, "delete.ask", "Delete this replay?", "It cannot be undone.", kYes, 1, MKW_UI_BUTTON_DANGER);
        if (r) M.confirm = 0, M.asked = r;
    }
}
// A tab of laps by people: avatars, a time and a second line each, and a bar.
static void BuildLaps(const MkwUiBuilder *b, void *user) {
    (void)user;
    b->section(b, "Ghosts on this track");
    b->list_begin(b, "laps", "No laps here");
    MkwUiListItem li = {};
    li.size = sizeof li;
    li.id = "ana", li.title = "Ana", li.detail = "1:02.3", li.subtitle = "Lap 2 of 3";
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Ana";
    li.tone = MKW_UI_TONE_OK;
    b->list_item2(b, &li);
    li.id = "ben", li.title = "Ben", li.detail = "1:04.8", li.subtitle = nullptr;
    li.icon.name = "Ben", li.tone = MKW_UI_TONE_WARN;
    b->list_item2(b, &li);
    b->list_end(b);
    b->progress(b, "Saving the replay", 0.35f, nullptr, MKW_UI_TONE_OK);
}

static uint32_t Reg(uint32_t kind, uint32_t variant, const char *id, const char *title, const char *icon = "", const char *page = "", int32_t badge = 0,
                    MkwUiBuildFn build = nullptr, const char *parent = "", int32_t order = 0, uint32_t flags = 0) {
    UiReg r = {};
    r.owner = kMod, r.kind = kind, r.variant = variant, r.badge = badge, r.order = order, r.flags = flags;
    snprintf(r.id, sizeof r.id, "%s", id);
    snprintf(r.title, sizeof r.title, "%s", title);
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
    CHECK(ui_reg_owner_open(kMod, "fake"));
    Reg(MKW_UI_TAB, MKW_UI_TAB_OVERLAY, "replays", "Replays", "camera", "", 2, BuildReplays);
    Reg(MKW_UI_PAGE, MKW_UI_LAYOUT_SIDEBAR_CONTENT, "options", "Fake Mod");
    Reg(MKW_UI_NAV_ITEM, 0, "general", "General", "settings", "", 0, BuildGeneral, "options", 0);
    Reg(MKW_UI_PAGE, MKW_UI_LAYOUT_CONTENT, "list", "Ghost list", "", "", 0, BuildGhostList);
}
static void ModOff() { ui_reg_owner_close(kMod); }

// ---------------------------------------------------------------- the picture's way
static void test_anim() {
    using namespace overlay;
    const Rect full{0, 0, 1920, 1080}, tile{120, 182, 1080, 722};
    PictureAt p = OpenPicture(0, full, tile, 20);
    CHECK(Near(p.r, full) && Near(p.radius, 0) && Near(p.alpha, 1)); // it starts as the game shows it
    p = OpenPicture(kTravel, full, tile, 20);
    CHECK(Near(p.r, ScaleRect(tile, 0.98f), 0.05f) && Near(p.radius, 20) && Near(p.alpha, 1)); // at the tile, 2 % small
    p = OpenPicture(0.4f, full, tile, 20);
    CHECK(p.r.x0 > full.x0 && p.r.x0 < tile.x0 && p.r.W() < full.W() && p.r.W() > tile.W()); // on its way
    p = OpenPicture(1, full, tile, 20);
    CHECK(Near(p.r, tile, 0.05f) && Near(p.alpha, 0)); // settled, and gone over the tile that shows the same picture
    p = ReturnPicture(0, full, tile, 20);
    CHECK(Near(p.r, tile) && Near(p.radius, 20) && Near(p.alpha, 0));
    p = ReturnPicture(0.12f, full, tile, 20);
    CHECK(Near(p.alpha, 1));
    p = ReturnPicture(1, full, tile, 20);
    CHECK(Near(p.r, full) && Near(p.radius, 0) && Near(p.alpha, 1)); // the game's own picture is under it, the same

    Parts a = OpenParts(0, true);
    CHECK(Near(a.ground, 0) && Near(a.tabs, 0) && Near(a.content, 0) && Near(a.hints, 0));
    a = OpenParts(0.3f, true);
    CHECK(Near(a.ground, 1) && a.tabs > a.content && a.content > a.hints && Near(a.hints, 0)); // one after another
    a = OpenParts(1, true);
    CHECK(Near(a.ground, 1) && Near(a.tabs, 1) && Near(a.content, 1) && Near(a.hints, 1));
    a = OpenParts(1, false);
    CHECK(Near(a.ground, kDim) && Near(a.content, 1)); // without a picture the game stays dimly behind
    a = ReturnParts(0, true);
    CHECK(Near(a.ground, 1) && Near(a.content, 1));
    a = ReturnParts(0.6f, true);
    CHECK(Near(a.content, 0) && Near(a.ground, 1)); // the page is gone before the ground lets the game through
    a = ReturnParts(1, true);
    CHECK(Near(a.ground, 0));
    a = ReturnParts(1, false);
    CHECK(Near(a.ground, 0) && Near(a.tabs, 0));

    ImVec2 uv0, uv1;
    CropToFill(1920, 1080, Rect{0, 0, 960, 540}, &uv0, &uv1);
    CHECK(Near(uv0.x, 0) && Near(uv0.y, 0) && Near(uv1.x, 1) && Near(uv1.y, 1)); // the same shape: all of it
    CropToFill(2560, 1080, Rect{0, 0, 960, 540}, &uv0, &uv1);
    CHECK(Near(uv0.x, 0.125f) && Near(uv1.x, 0.875f) && Near(uv0.y, 0) && Near(uv1.y, 1)); // an ultrawide picture: its middle
    CropToFill(1280, 960, Rect{0, 0, 960, 540}, &uv0, &uv1);
    CHECK(Near(uv0.y, 0.125f) && Near(uv1.y, 0.875f) && Near(uv0.x, 0));
    const Rect card = CardRect(1920, 1080, full);
    CHECK(Near(card.W(), 1920 * kCard) && Near((card.x0 + card.x1) / 2, 960) && Near((card.y0 + card.y1) / 2, 540) && Near(card.W() / card.H(), 16.0f / 9, 0.01f));
}

// ---------------------------------------------------------------- the view, on a headless context
struct Bench {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    View *view = nullptr;
    uint64_t now = 1000;
    bool picture = true, open = false, shown = false;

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
        ui.SetFonts(fonts);
        view = new View(Stubs());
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
        overlay::Picture pic;
        if (picture) pic.tex = static_cast<ImTextureID>(7), pic.w = 1920, pic.h = 1080;
        pic.on_stage = Rect{0, 0, 1920, 1080};
        shown = view->Frame(ui, pic, open);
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
    void Open() {
        open = true;
        Frames(8); // past the picture's 480 ms
    }
    int Vertices() const { return ImGui::GetDrawData() ? ImGui::GetDrawData()->TotalVtxCount : 0; }
};

static void test_open_close() {
    Bench b;
    b.Frames(2);
    CHECK(!b.shown && !b.view->Showing() && b.Vertices() == 0); // closed: nothing of it is drawn

    // it opens with the picture: on its way for 480 ms, then the Game tab with the focus on the way back
    b.open = true;
    b.Frame();
    CHECK(b.shown && b.view->Showing() && b.view->Moving() && b.view->Shown() == "game");
    b.Frame(Input(), 300);
    CHECK(b.view->Moving());
    b.Frame(Input(), 300);
    CHECK(!b.view->Moving() && b.view->Tile() > 500); // settled: only the tile's worth of the picture is asked for
    b.Frame();
    CHECK(b.ui.Focus() == "ov.game.back");
    CHECK(b.Vertices() > 0);

    // the tile, Continue and Back all close it (the host's menu does; the view is told by `open`)
    b.Press(Pad::Accept);
    CHECK(W.closes == 1);
    b.ui.SetFocus("ov.game.resume");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(W.closes == 2);
    b.Press(Pad::Back);
    CHECK(W.closes == 3 && W.quits == 0);

    // Quit game asks first
    b.ui.SetFocus("ov.game.quit");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("ov.quit") && W.quits == 0);
    b.Press(Pad::Back); // no
    CHECK(!b.ui.AnyModal() && W.quits == 0 && W.closes == 3); // the Back that answered the question closed nothing else
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("ov.quit"));
    b.Press(Pad::Up); // the focus starts on Cancel, under the button
    b.Press(Pad::Accept);
    CHECK(W.quits == 1);

    // it closes: the way back for 350 ms with nothing pressed, then nothing; a question left open goes with it
    b.ui.SetFocus("ov.game.quit");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("ov.quit"));
    b.open = false;
    b.Frame();
    CHECK(b.shown && b.view->Moving() && !b.ui.AnyModal());
    Input in;
    in.pressed = Bit(Pad::Accept) | Bit(Pad::Back);
    b.Frame(in, 200);
    CHECK(b.shown && W.closes == 3 && W.quits == 1); // a press on the way back does nothing
    b.Frame(Input(), 200);
    CHECK(!b.shown && !b.view->Showing() && !b.view->Moving() && b.view->Tile() == 0);
    b.Frame();
    CHECK(b.Vertices() == 0);

    // without a picture (an HDR10 swapchain): one frame of waiting for one, then a fade of 200 ms, and no tile's worth
    Bench d;
    d.picture = false;
    d.open = true;
    d.Frame();
    CHECK(d.shown && d.view->Moving() && d.Vertices() == 0); // the game alone for one more frame
    d.Frame();
    CHECK(d.view->Moving());
    d.Frame(Input(), 250);
    CHECK(!d.view->Moving() && d.view->Tile() == 0 && d.Vertices() > 0);
    d.Frame();
    CHECK(d.ui.Focus() == "ov.game.back");
    d.open = false;
    d.Frame();
    d.Frame();
    d.Frame(Input(), 200);
    CHECK(!d.shown);

    // every opening starts on the Game tab again
    Bench r;
    r.Open();
    r.Press(Pad::RB);
    CHECK(r.view->Shown() == "settings");
    r.open = false;
    r.Frames(8);
    CHECK(!r.shown);
    r.Open();
    CHECK(r.view->Shown() == "game" && r.ui.Focus() == "ov.game.back");
}

// A game the start screen started: the question before Quit game has two answers, Close game (back to the start
// screen) over Quit application (everything ends), and Cancel under them.
static void test_close_game() {
    g_from_start = true;
    Bench b;
    g_from_start = false;
    b.Open();
    const auto ask = [&] {
        b.ui.SetFocus("ov.game.quit");
        b.Frame();
        b.Press(Pad::Accept);
        CHECK(b.ui.ModalOpen("ov.quit"));
    };
    ask();
    b.Press(Pad::Back); // Cancel: neither
    CHECK(!b.ui.AnyModal() && W.quits == 0 && W.to_starts == 0);
    ask();
    b.Press(Pad::Up); // from Cancel: Quit application, the lower of the two
    b.Press(Pad::Accept);
    CHECK(W.quits == 1 && W.to_starts == 0 && !b.ui.AnyModal());
    ask();
    b.Press(Pad::Up);
    b.Press(Pad::Up); // Close game, over it
    b.Press(Pad::Accept);
    CHECK(W.quits == 1 && W.to_starts == 1 && !b.ui.AnyModal());
    CHECK(W.closes == 0); // neither answer is the menu's own close
}

// Restart game (discussion #1020) asks first: Cancel does nothing, Restart game asks the host once; neither is the
// menu's own close or Quit game.
static void test_restart_game() {
    Bench b;
    b.Open();
    const int quits = W.quits, closes = W.closes, restarts = W.restarts;
    const auto ask = [&] {
        b.ui.SetFocus("ov.game.restart");
        b.Frame();
        b.Press(Pad::Accept);
        CHECK(b.ui.ModalOpen("ov.restart") && W.restarts == restarts);
    };
    ask();
    b.Press(Pad::Back); // Cancel
    CHECK(!b.ui.AnyModal() && W.restarts == restarts);
    ask();
    b.Press(Pad::Up); // from Cancel: Restart game
    b.Press(Pad::Accept);
    CHECK(W.restarts == restarts + 1 && !b.ui.AnyModal());
    CHECK(W.quits == quits && W.closes == closes);
}

static void test_tabs() {
    Bench b;
    b.Open();
    // RB: Game, Settings, Mods and around; the focus goes to the tab, whose content is under it
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "settings" && b.ui.Focus() == "ov.tabs:settings");
    CHECK(W.entered == 1 && W.frames >= 2 && W.arg.empty());
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "mods" && W.mods_asked == 1);
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "game");
    b.Press(Pad::LB);
    CHECK(b.view->Shown() == "mods" && W.mods_asked == 2); // asked again each time it comes on screen
    // along the bar the focus shows a tab, as a sidebar does
    b.Press(Pad::Left);
    CHECK(b.view->Shown() == "settings" && b.ui.Focus() == "ov.tabs:settings" && W.entered == 2);
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "settings.row" && b.view->Shown() == "settings");
    b.Press(Pad::Up);
    CHECK(b.ui.Focus() == "ov.tabs:settings");

    // the Settings page: Back it takes for itself closes nothing; a capture of its own holds Back, LB and RB
    b.Press(Pad::Down);
    W.take_back = true;
    b.Press(Pad::Back);
    CHECK(W.closes == 0);
    W.take_back = false;
    W.settings_held = true;
    b.Press(Pad::Back);
    b.Press(Pad::RB);
    CHECK(W.closes == 0 && b.view->Shown() == "settings");
    W.settings_held = false;
    b.Press(Pad::Back);
    CHECK(W.closes == 1);

    // a page asks for another through its ShellCtx: Settings on a tab of its own; what is not the game's is ignored
    b.Press(Pad::LB);
    CHECK(b.view->Shown() == "game");
    b.view->Open("settings/graphics");
    b.Frames(3);
    CHECK(b.view->Shown() == "settings" && W.arg.empty() && W.entered == 3); // (the argument is given with "entered" only)
    b.view->Open("setup");
    b.view->Open("nope");
    b.view->Open("mod:fake/options"); // no such mod
    b.Frames(3);
    CHECK(b.view->Shown() == "settings" && b.view->Depth() == 0);
    b.view->Open("mods");
    b.Frames(2);
    CHECK(b.view->Shown() == "mods");

    // the save's failure shows on the Game tab
    W.status = "The settings could not be saved";
    b.view->Select("game");
    b.Frames(2);
    CHECK(b.view->Shown() == "game");
}

static void test_mod() {
    Bench b;
    b.Open();
    b.ui.SetFocus("ov.tabs:tab:3:replays");
    b.Frames(2);
    CHECK(b.ui.Focus() != "ov.tabs:tab:3:replays"); // no such tab without the mod

    // the mod comes while the overlay is open: its tab is there, after Game
    ModOn();
    b.Frames(2);
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "tab:3:replays" && b.ui.Focus() == "ov.tabs:tab:3:replays");
    CHECK(M.builds >= 2 && M.opened == 1);
    CHECK(M.host == MKW_UI_HOST_GAME && M.profile == "Tester"); // built for the game, for the player playing
    // a toggle: the press is an event, the next build answers it
    b.ui.SetFocus("mp:hud");
    b.Frame();
    CHECK(b.ui.Focus() == "mp:hud");
    b.Press(Pad::Accept);
    CHECK(M.hud == 1 && M.toggled == 1);
    b.ui.SetFocus("mp:watch");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(M.watched == 1);
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "settings");
    b.Press(Pad::LB);
    CHECK(b.view->Shown() == "tab:3:replays" && M.opened == 2);

    // the mod asks for a page of its own (MkwUiApi.open): over the tab, Back from it to the tab
    CHECK(ui_reg_nav_request(kMod, "list"));
    b.Frames(3);
    CHECK(b.view->Depth() == 1 && M.list_builds >= 1 && b.view->Shown() == "tab:3:replays");
    const int builds = M.builds;
    b.Frames(2);
    CHECK(M.builds == builds); // the tab under the page is not built meanwhile
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "tab:3:replays" && b.view->Depth() == 1); // the tabs wait under a page
    b.Press(Pad::Back);
    CHECK(b.view->Depth() == 0 && W.closes == 0 && M.opened == 3);
    CHECK(ui_reg_nav_request(kMod, "list"));
    b.Frames(3);
    CHECK(b.view->Depth() == 1);
    CHECK(ui_reg_nav_request(kMod, "")); // and for the one before
    b.Frames(3);
    CHECK(b.view->Depth() == 0);

    // the Mods tab: the mods that are on first; one with an Options page opens it over the list
    b.view->Select("mods");
    b.Frames(2);
    b.ui.SetFocus("ov.mod:quiet");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.view->Depth() == 0); // it has none
    b.ui.SetFocus("ov.mod:fake");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(b.view->Depth() == 1 && M.options_builds >= 1 && b.view->Shown() == "mods");
    b.ui.SetFocus("mp:folder");
    b.Frame();
    CHECK(b.ui.Focus() == "mp:folder");
    b.Press(Pad::Back); // from the content to the page's sidebar first
    CHECK(b.view->Depth() == 1 && b.ui.Focus() == "mp.side:general");
    b.Press(Pad::Back);
    CHECK(b.view->Depth() == 0 && W.closes == 0);
    b.Frame();
    CHECK(b.ui.Focus() == "ov.mod:fake"); // the focus where it was in the list

    // a tab that names a page, set while the overlay is open; a hidden one is not shown, a disabled one not reached
    Reg(MKW_UI_TAB, MKW_UI_TAB_OVERLAY, "list", "List", "", "list", 0, nullptr, "", 1);
    Reg(MKW_UI_TAB, MKW_UI_TAB_OVERLAY, "secret", "Secret", "", "list", 0, nullptr, "", 2, MKW_UI_HIDDEN);
    Reg(MKW_UI_TAB, MKW_UI_TAB_OVERLAY, "later", "Later", "", "list", 0, nullptr, "", 3, MKW_UI_DISABLED);
    b.view->Select("game");
    b.Frames(2);
    b.Press(Pad::RB);
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "tab:3:list");
    const int list = M.list_builds;
    b.Frames(2);
    CHECK(M.list_builds > list);
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "settings"); // past the disabled one; the hidden one is not there at all

    // the mod goes while its tab is shown (turned off by itself, or a fault): the Game tab, and no tab of its is left
    b.view->Select("tab:3:replays");
    b.Frames(2);
    CHECK(b.view->Shown() == "tab:3:replays");
    ModOff();
    b.Frames(3);
    CHECK(b.view->Shown() == "game");
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "settings");

    // what a mod asked to open while the game had the screen is not opened by the next opening
    ModOn();
    b.open = false;
    b.Frames(8);
    CHECK(ui_reg_nav_request(kMod, "list"));
    b.Open();
    CHECK(b.view->Depth() == 0 && b.view->Shown() == "game");
    ModOff();
}

static void test_extras() {
    Bench b;
    ModOn();
    Reg(MKW_UI_TAB, MKW_UI_TAB_OVERLAY, "replay", "Replay", "", "", 0, BuildReplay, "", 1);
    b.Open();
    // a page of the runtime's own asked by the mod: the game has Settings and Mods as tabs, and nothing else
    CHECK(ui_reg_nav_request(kMod, "core:settings/hacks"));
    b.Frames(3);
    CHECK(b.view->Shown() == "settings" && b.view->Depth() == 0);
    CHECK(ui_reg_nav_request(kMod, "core:setup"));
    b.Frames(3);
    CHECK(b.view->Shown() == "settings");

    // a question of a build: over the tab; it goes with the overlay and is asked again at the next opening, since
    // the build still asks
    b.view->Select("tab:3:replay");
    b.Frames(2);
    b.ui.SetFocus("mp:delete");
    b.Frame();
    b.Press(Pad::Accept);
    CHECK(M.confirm == 1 && b.ui.ModalOpen("mp.ask"));
    b.open = false;
    b.Frame();
    CHECK(!b.ui.AnyModal());
    b.Frames(8);
    CHECK(!b.shown && M.confirm == 1 && M.asked == 0);
    b.Open();
    b.view->Select("tab:3:replay");
    b.Frames(3);
    CHECK(b.ui.ModalOpen("mp.ask"));
    b.Press(Pad::Up); // the focus starts on Cancel
    b.Press(Pad::Accept);
    CHECK(M.asked == 1 && !M.confirm && !b.ui.AnyModal() && W.closes == 0);
    b.Frames(2);
    CHECK(!b.ui.AnyModal());
    ModOff();
}

// ---------------------------------------------------------------- a page that opens as a drawer (MKW_UI_PRESENT_DRAWER)
static int g_ghosts_builds, g_ghosts_opened;
static void BuildGhosts(const MkwUiBuilder *b, void *user) {
    (void)user;
    g_ghosts_builds++;
    g_ghosts_opened += b->opened;
    b->section(b, "New");
    b->list_begin(b, "new", "No new ghosts");
    MkwUiListItem li = {};
    li.size = sizeof li;
    static const char *const kAnswers[] = {"Keep", "Delete"};
    li.id = "nico", li.title = "Nico", li.subtitle = "a new best lap, 1:01.9";
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Nico";
    li.actions = kAnswers, li.n_actions = 2;
    b->list_item2(b, &li);
    b->list_end(b);
    b->section(b, "Saved");
    b->list_begin(b, "saved", "No ghosts yet");
    li = MkwUiListItem();
    li.size = sizeof li;
    li.id = "kai", li.title = "Kai", li.detail = "1:02.3", li.tone = MKW_UI_TONE_INFO;
    li.icon.kind = MKW_UI_ICON_AVATAR, li.icon.name = "Kai";
    b->list_item2(b, &li);
    li.id = "luna", li.title = "Luna", li.detail = "1:02.9", li.tone = MKW_UI_TONE_OK, li.icon.name = "Luna";
    b->list_item2(b, &li);
    b->list_end(b);
}
static void DrawerOn() {
    g_ghosts_builds = g_ghosts_opened = 0;
    UiReg page = {};
    page.owner = kMod, page.kind = MKW_UI_PAGE, page.variant = MKW_UI_LAYOUT_CONTENT, page.present = MKW_UI_PRESENT_DRAWER;
    page.icon_kind = MKW_UI_ICON_NAMED, snprintf(page.icon, sizeof page.icon, "clock");
    snprintf(page.id, sizeof page.id, "ghosts");
    snprintf(page.title, sizeof page.title, "Ghosts");
    snprintf(page.text, sizeof page.text, "5 of 8 saved");
    page.build = BuildGhosts;
    CHECK(ui_reg_set(&page, nullptr) != 0);
}

static void test_drawer() {
    Bench b;
    ModOn();
    DrawerOn();
    b.Open();
    b.view->Select("tab:3:replays");
    b.Frames(2);
    // MkwUiApi.open of a DRAWER page: over the tab, which stays shown and built, not a page over it
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && b.view->Depth() == 0 && b.view->Shown() == "tab:3:replays");
    CHECK(g_ghosts_builds > 0 && g_ghosts_opened == 1 && b.ui.Focus() == "mp:nico"); // the drawer has the focus, on its first stop
    const int builds = M.builds;
    b.Frames(2);
    CHECK(M.builds > builds);
    // every button is the drawer's: the tabs do not move, Back closes the drawer and not the overlay
    b.Press(Pad::RB);
    CHECK(b.view->Shown() == "tab:3:replays" && b.view->Drawer() == "mod:fake/ghosts");
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "mp:kai");
    b.Press(Pad::Back);
    CHECK(b.view->Drawer().empty() && W.closes == 0 && b.view->Shown() == "tab:3:replays");
    // MkwUiApi.open(NULL) closes it too; a page opened from it closes it first
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(ui_reg_nav_request(kMod, ""));
    b.Frames(3);
    CHECK(b.view->Drawer().empty() && b.view->Depth() == 0);
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(ui_reg_nav_request(kMod, "list"));
    b.Frames(3);
    CHECK(b.view->Drawer().empty() && b.view->Depth() == 1);
    // over a page over the tab: Back closes the drawer, then the page
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(b.view->Drawer() == "mod:fake/ghosts" && b.view->Depth() == 1);
    b.Press(Pad::Back);
    CHECK(b.view->Drawer().empty() && b.view->Depth() == 1);
    b.Press(Pad::Back);
    CHECK(b.view->Depth() == 0 && W.closes == 0);
    // a click beside the drawer closes it, and nothing under it is pressed
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    Input down;
    down.pointer_valid = true, down.pointer_x = 300, down.pointer_y = 500, down.pointer_pressed = down.pointer_down = true;
    b.Frame(down);
    Input up;
    up.pointer_valid = true, up.pointer_x = 300, up.pointer_y = 500, up.pointer_released = true;
    b.Frame(up);
    b.Frames(2);
    CHECK(b.view->Drawer().empty() && M.watched == 0 && M.toggled == 0);
    // the overlay's next opening starts without it
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(!b.view->Drawer().empty());
    b.open = false;
    b.Frames(8);
    b.Open();
    CHECK(b.view->Drawer().empty());
    // its page goes while it is open: it closes
    b.view->Select("tab:3:replays");
    b.Frames(2);
    CHECK(ui_reg_nav_request(kMod, "ghosts"));
    b.Frames(3);
    CHECK(ui_reg_remove(kMod, MKW_UI_PAGE, "ghosts") == 1);
    b.Frames(2);
    CHECK(b.view->Drawer().empty() && b.view->Shown() == "tab:3:replays");
    ModOff();
}

// ---------------------------------------------------------------- the game's text entry
static void test_entry() {
    Bench b; // its context and fonts; the entry has a kit::Ui of its own, as in the host
    Ui ui;
    ui.SetFonts(b.fonts);
    overlay::Entry entry;
    uint64_t now = 5000;
    const auto frame = [&](const overlay::EntryAsk *ask, Input in = Input()) {
        ImGui::SetCurrentContext(b.ctx);
        now += 100;
        in.now_ms = now;
        in.pad_present = true;
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        const overlay::EntryAnswer a = entry.Frame(ui, ask);
        ui.EndFrame();
        ImGui::Render();
        return a;
    };
    const auto press = [&](const overlay::EntryAsk *ask, Pad button) {
        Input in;
        in.pressed = Bit(button);
        return frame(ask, in);
    };
    const auto key = [&](const overlay::EntryAsk *ask, uint32_t hid) {
        Input in;
        in.keys.push_back({hid, false});
        return frame(ask, in);
    };

    // a number, six digits and no fewer: the number pad, the focus on 1
    overlay::EntryAsk code;
    code.serial = 1, code.digits = true, code.min_length = code.max_length = 6;
    code.title = "Enter a number";
    CHECK(!frame(nullptr).done && !ui.KeyboardShown()); // nothing asked: nothing drawn
    CHECK(!frame(&code).done && entry.Up() && ui.KeyboardOpen());
    frame(&code);
    CHECK(ui.Focus() == "kb:0:0");
    for (int i = 0; i < 3; ++i) CHECK(!press(&code, Pad::Accept).done); // 1 1 1
    CHECK(!press(&code, Pad::Start).done && ui.KeyboardOpen());         // three of six: OK waits
    CHECK(!key(&code, 4).done);                                         // a letter: not typed
    for (uint32_t hid : {33u, 34u, 35u}) CHECK(!key(&code, hid).done);  // 4 5 6 on a physical keyboard
    CHECK(!key(&code, 36).done);                                        // a seventh: not typed
    overlay::EntryAnswer a = press(&code, Pad::Start);
    CHECK(a.done && a.confirmed && a.serial == 1 && a.text == "111456");
    CHECK(!entry.Up() && !ui.KeyboardOpen() && ui.KeyboardShown()); // answered: the sheet slides away
    for (int i = 0; i < 4; ++i) CHECK(!frame(nullptr).done);
    CHECK(!ui.KeyboardShown());

    // cancelled with B, and with Esc
    code.serial = 2;
    frame(&code);
    frame(&code);
    press(&code, Pad::Accept);
    a = press(&code, Pad::Back);
    CHECK(a.done && !a.confirmed && a.serial == 2 && a.text.empty() && !ui.KeyboardOpen());
    code.serial = 3;
    frame(&code);
    a = key(&code, 41);
    CHECK(a.done && !a.confirmed && a.serial == 3);

    // the request is withdrawn (the game's thread gave up): the pad goes, nothing is answered
    code.serial = 4;
    frame(&code);
    CHECK(ui.KeyboardOpen());
    a = frame(nullptr);
    CHECK(!a.done && !ui.KeyboardOpen() && !entry.Up());

    // any other text: the keyboard, from the starting text; a new request takes the place of one still up
    code.serial = 5;
    frame(&code);
    overlay::EntryAsk name;
    name.serial = 6, name.digits = false, name.max_length = 10;
    name.title = "Name", name.text = "Mario";
    CHECK(!frame(&name).done && ui.KeyboardOpen());
    frame(&name);
    CHECK(ui.Focus() == "kb:1:0"); // q
    CHECK(!press(&name, Pad::Accept).done);
    a = key(&name, 40); // Enter
    CHECK(a.done && a.confirmed && a.serial == 6 && a.text == "Marioq");
}

// ---------------------------------------------------------------- the pictures
// The text entry over the game: its sheet has arrived by the frame that is rasterised.
struct EntryShot {
    Ui ui;
    overlay::Entry entry;
    overlay::EntryAsk ask;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 1000;
    bool started = false;
};

static void entry_setup(void *user) {
    EntryShot &s = *static_cast<EntryShot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts; // the harness builds it
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

static void entry_frame(EntryShot &s, ImDrawList *dl) {
    Input in;
    in.now_ms = s.now;
    in.pad_present = true;
    s.ui.BeginFrame(dl, static_cast<float>(s.w), static_cast<float>(s.h), in);
    s.entry.Frame(s.ui, &s.ask);
    s.ui.EndFrame();
}

static void entry_draw(void *user) {
    EntryShot &s = *static_cast<EntryShot *>(user);
    if (!s.started) {
        s.started = true;
        ImDrawList scratch(ImGui::GetDrawListSharedData());
        for (int i = 0; i < 4; ++i) {
            scratch._ResetForNewFrame();
            scratch.PushTextureID(ImGui::GetIO().Fonts->TexID);
            scratch.PushClipRectFullScreen();
            entry_frame(s, &scratch);
            s.now += 500;
        }
    }
    entry_frame(s, ImGui::GetBackgroundDrawList());
}

static uitest::Image shoot_entry(const overlay::EntryAsk &ask, Scheme scheme) {
    EntryShot s;
    s.ask = ask;
    s.ui.theme = Theme(scheme, Contrast::Normal);
    uitest::Image img = uitest::render_frame(s.w, s.h, IM_COL32(40, 70, 110, 255), entry_draw, &s, entry_setup);
    FreeFonts(s.fonts);
    return img;
}

struct Shot {
    Ui ui;
    View *view = nullptr;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 1000;
    bool started = false, picture = false;
    int before = 12;        // frames before the one that is rasterised, `step` ms apart
    uint64_t step = 100;
    std::string tab, focus;
    std::string page; // opened (View.Open) after the tab was selected
};

static void shot_setup(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts; // the harness builds it
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

static void shot_frame(Shot &s, ImDrawList *dl) {
    Input in;
    in.now_ms = s.now;
    in.pad_present = true;
    s.ui.BeginFrame(dl, static_cast<float>(s.w), static_cast<float>(s.h), in);
    overlay::Picture pic;
    if (s.picture) { // the font atlas stands in for the game's picture: the only texture the rasteriser has
        pic.tex = static_cast<ImTextureID>(1); // (whatever the id, the rasteriser samples the atlas)
        pic.w = static_cast<float>(ImGui::GetIO().Fonts->TexWidth), pic.h = pic.w * 9 / 16;
    }
    pic.on_stage = Rect{0, 0, s.ui.W(), s.ui.H()};
    s.view->Frame(s.ui, pic, true);
    if (!s.focus.empty()) s.ui.SetFocus(s.focus);
    s.ui.EndFrame();
}

// The frames before the picture's are drawn on a list of their own, which is thrown away; the harness's two frames
// are then the same moment.
static void shot_draw(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    if (!s.started) {
        s.started = true;
        ImDrawList scratch(ImGui::GetDrawListSharedData());
        for (int i = 0; i < s.before; ++i) {
            scratch._ResetForNewFrame();
            scratch.PushTextureID(ImGui::GetIO().Fonts->TexID);
            scratch.PushClipRectFullScreen();
            shot_frame(s, &scratch);
            s.now += s.step;
            if (i == 1 && !s.tab.empty()) s.view->Select(s.tab);
            if (i == 2 && !s.page.empty()) s.view->Open(s.page);
        }
    }
    shot_frame(s, ImGui::GetBackgroundDrawList());
}

static uitest::Image shoot(const char *tab, const char *focus, Scheme scheme, bool opening, const char *page = "") {
    Shot s;
    s.tab = tab, s.focus = focus, s.page = page;
    s.ui.theme = Theme(scheme, Contrast::Normal);
    if (opening) s.picture = true, s.before = 1, s.step = 240; // the picture half way into its tile
    s.view = new View(Stubs());
    // a game's frame would be under it: a grey that is neither theme's ground
    uitest::Image img = uitest::render_frame(s.w, s.h, IM_COL32(40, 70, 110, 255), shot_draw, &s, shot_setup);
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

    test_anim();
    test_open_close();
    test_close_game();
    test_restart_game();
    test_tabs();
    test_mod();
    test_extras();
    test_drawer();
    test_entry();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);

    // Text is rasterised by stb_truetype and the ring's colours go through sin and cos: a C library may round those
    // differently, so a few edge pixels may differ a little between systems (as tests/ui/kit).
    uitest::GoldenOptions opt;
    opt.tolerance = 8;
    opt.max_ratio = 0.004;
    W = World();
    // the overlay as the runtime has it, no mod on: Game, Settings and Mods
    for (const auto &shot : {std::make_pair("overlay_game", Scheme::Light), std::make_pair("overlay_game_dark", Scheme::Dark)}) {
        const char *focus = shot.second == Scheme::Dark ? "ov.game.quit" : "";
        const uitest::Image img = shoot("", focus, shot.second, false);
        if (shoot("", focus, shot.second, false).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", shot.first);
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, shot.first, img, opt)) g_fails++;
    }
    ModOn();
    const struct {
        const char *name, *tab, *focus;
        Scheme scheme;
        bool opening;
    } shots[] = {
        {"overlay_mod_tab", "tab:3:replays", "mp:hud", Scheme::Light, false},
        {"overlay_mods", "mods", "ov.mod:fake", Scheme::Light, false},
        {"overlay_opening", "", "", Scheme::Light, true},
    };
    for (const auto &shot : shots) {
        const uitest::Image img = shoot(shot.tab, shot.focus, shot.scheme, shot.opening);
        if (shoot(shot.tab, shot.focus, shot.scheme, shot.opening).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", shot.name);
            g_fails++;
        }
        // The opening shot shows the font atlas as the game's picture, scaled down into the tile: every glyph pixel the C
        // library rounds differently is spread over the picture (Linux CI: 2.7 % of the pixels, 29/11/2026). What the
        // shot checks is where the picture, the tabs and the ground are, so it allows more of its pixels to move.
        uitest::GoldenOptions shot_opt = opt;
        if (shot.opening) shot_opt.max_ratio = 0.05;
        if (!uitest::golden_check(gold, out, shot.name, img, shot_opt)) g_fails++;
    }
    { // a tab with a person as its icon, laps by people with their time, and a bar
        UiReg tab = {};
        tab.owner = kMod, tab.kind = MKW_UI_TAB, tab.variant = MKW_UI_TAB_OVERLAY, tab.order = 1;
        tab.icon_kind = MKW_UI_ICON_AVATAR;
        snprintf(tab.icon, sizeof tab.icon, "Ana");
        snprintf(tab.id, sizeof tab.id, "laps");
        snprintf(tab.title, sizeof tab.title, "Laps");
        tab.build = BuildLaps;
        CHECK(ui_reg_set(&tab, nullptr) != 0);
        const uitest::Image img = shoot("tab:3:laps", "mp:ana", Scheme::Light, false);
        if (shoot("tab:3:laps", "mp:ana", Scheme::Light, false).rgba != img.rgba) {
            std::printf("FAIL overlay_mod_people: two renders differ\n");
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, "overlay_mod_people", img, opt)) g_fails++;
    }
    { // a page that opens as a drawer (MkwUiApi.open of a DRAWER page), over the mod's tab
        DrawerOn();
        const uitest::Image img = shoot("tab:3:replays", "", Scheme::Light, false, "mod:fake/ghosts");
        if (shoot("tab:3:replays", "", Scheme::Light, false, "mod:fake/ghosts").rgba != img.rgba) {
            std::printf("FAIL overlay_drawer: two renders differ\n");
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, "overlay_drawer", img, opt)) g_fails++;
    }
    ModOff();
    { // the game asks for a number, and for a name: the kit's number pad and keyboard over the game's picture
        overlay::EntryAsk code;
        code.serial = 1, code.digits = true, code.min_length = code.max_length = 6;
        code.title = "Enter a number", code.text = "482";
        overlay::EntryAsk name;
        name.serial = 1, name.digits = false, name.max_length = 10;
        name.title = "Name", name.text = "Mario";
        const struct {
            const char *shot;
            const overlay::EntryAsk *ask;
            Scheme scheme;
        } entries[] = {{"overlay_entry_keypad", &code, Scheme::Light}, {"overlay_entry_keypad_dark", &code, Scheme::Dark}, {"overlay_entry_keyboard", &name, Scheme::Light}};
        for (const auto &e : entries) {
            const uitest::Image img = shoot_entry(*e.ask, e.scheme);
            if (shoot_entry(*e.ask, e.scheme).rgba != img.rgba) {
                std::printf("FAIL %s: two renders differ\n", e.shot);
                g_fails++;
            }
            if (!uitest::golden_check(gold, out, e.shot, img, opt)) g_fails++;
        }
    }
    std::printf(g_fails ? "FAILED %d\n" : "ok\n", g_fails);
    return g_fails ? 1 : 0;
}
