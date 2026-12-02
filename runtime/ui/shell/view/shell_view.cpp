// The native start screen between the kit's BeginFrame and EndFrame (shell_view.h).
// The chrome follows MKWMP's launcher (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/MainWindow.xaml,
// Controls/PageHost.cs and ViewModels/ShellViewModel.cs, commit 77bbef6), released under MIT in this repo by its
// author.
#include "shell_view.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "shell.h"
#include "shell_feed.h"
#include "ui/launcher/launcher_players.h"
#include "ui/launcher/launcher_setup.h"

extern "C" {
#include "gamelib.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

bool settings_modal(void); // ui/menu/settings_tabs.h (which brings Vulkan's headers along): a capture or question is up

namespace shell {

namespace {

View *g_active;

const char *PageIcon(Route::Kind kind) {
    switch (kind) {
    case Route::Settings: return "settings";
    case Route::Mods:
    case Route::GetMods: return "package";
    case Route::Setup: return "folder";
    case Route::Update: return "download";
    case Route::Profiles: return "user";
    case Route::WhatsNew: return "star"; // as MKWMP's What's New page; the home's dock rings the bell
    case Route::About: return "info";
    case Route::Tools: return "program";
    default: return "package";
    }
}

const size_t kCore = sizeof UI_CORE_PREFIX - 1;

// The welcome steps that are not done and can be shown (their page is registered), in their order.
std::vector<UiReg> WelcomeSteps() {
    UiReg all[UI_OWNERS * UI_OWNER_WELCOMES];
    const int n = ui_reg_list(MKW_UI_WELCOME, UI_OWNER_ANY, nullptr, all, static_cast<int>(sizeof all / sizeof *all));
    std::vector<UiReg> out;
    for (int i = 0; i < n; ++i) {
        UiReg page;
        if ((all[i].variant & MKW_UI_WELCOME_DONE) || !ui_reg_find(all[i].owner, MKW_UI_PAGE, all[i].page, &page) || (page.flags & MKW_UI_HIDDEN)) continue;
        out.push_back(all[i]);
    }
    return out;
}

void CtxOpen(void *self, const char *page_id) {
    if (self && page_id) static_cast<View *>(self)->Open(page_id);
}
void CtxBack(void *self) {
    if (self) static_cast<View *>(self)->Back();
}
void CtxPlay(void *self) {
    if (self) static_cast<View *>(self)->Play();
}
void CtxQuit(void *self) {
    if (self) static_cast<View *>(self)->Quit();
}

} // namespace

View::View(const Services &services) : services_(services) {
    stack_.Reset("home", 0);
    g_active = this;
}

View::~View() {
    if (g_active == this) g_active = nullptr;
}

View *View::Active() { return g_active; }

bool RequiredWelcome(UiReg *out) {
    for (const UiReg &w : WelcomeSteps())
        if (w.variant & MKW_UI_WELCOME_REQUIRED) {
            if (out) *out = w;
            return true;
        }
    return false;
}

void View::Start(const char *first_page, uint64_t now_ms) {
    stack_.Reset("home", now_ms);
    asks_.clear();
    mod_pages_.clear();
    CloseDrawer();
    end_ = End::None;
    welcomed_.clear();
    welcome_looked_ = false;
    // straight onto the stack: the first frame shows it, with no transition from a home nobody saw (a drawer: over the
    // home)
    const Route route = first_page && *first_page ? ParseRoute(first_page) : Route();
    UiReg reg;
    if (route.kind == Route::Mod && FindModPage(route.mod, route.arg, &reg) && reg.present == MKW_UI_PRESENT_DRAWER) OpenDrawer(route.id);
    else if (route.kind != Route::None && route.kind != Route::Home && stack_.Push(first_page, now_ms)) stack_.Settle();
}

void View::Open(const std::string &page_id) { asks_.push_back({Ask::OpenPage, page_id}); }
void View::Back() { asks_.push_back({Ask::GoBack, ""}); }
void View::Play() { asks_.push_back({Ask::StartPlay, ""}); }
void View::Quit() { end_ = End::Quit; }

void View::Strings(kit::Ui &ui) {
    const char *lang = menu_lang();
    if (lang == strings_lang_) return;
    strings_lang_ = lang;
    ui.strings.ok = menu_text(UI_KEYPAD_OK);
    ui.strings.back = menu_text(UI_LAUNCH_BACK);
    ui.strings.cancel = menu_text(UI_LAUNCH_CANCEL);
}

// What the registry holds for the shell: pages the mods asked to show, toasts, and the notice of a mod that
// faulted (its registrations are gone already).
void View::FromRegistry(kit::Ui &ui) {
    uint32_t owner = 0;
    char id[UI_ID_MAX];
    while (ui_reg_nav_take(&owner, id)) {
        if (!id[0]) Back();
        else OpenOf(owner, id);
    }
    // shell_feed.h: the in-game overlay shows them the same way
    ui.toast_image = services_.texture;
    toasts_.Feed(ui, "launcher");
    UiReg pressed;
    if (toasts_.TakePress(ui, &pressed)) { // as a home item: its page, then its callback
        if (pressed.page[0]) OpenOf(pressed.owner, pressed.page);
        if (pressed.activate) ui_reg_activate(pressed.serial);
        toasts_.Done(pressed);
    }
    questions_.Frame(ui, services_.copy);
    Welcome();
}

void View::OpenOf(uint32_t owner, const char *page) {
    if (!strncmp(page, UI_CORE_PREFIX, kCore)) {
        Open(page + kCore);
        return;
    }
    const std::string mod = OwnerName(owner);
    if (!mod.empty()) Open("mod:" + mod + "/" + page);
}

// The mods' welcome steps (mkw_ui.h MkwUiWelcome), after the start screen's own: with the home on top and the game
// files set up, the first step that is not done opens over the home by itself, a required one once per run (Play
// brings it back), another once per player (the host remembers it). Looked at again only when the registry or the
// player changed, so a step the player left is not opened in their face again.
void View::Welcome() {
    if (stack_.Depth() != 1 || !drawer_.empty() || !asks_.empty() || end_ != End::None || !rt_game_present() || setup_state().running) return;
    const uint32_t version = ui_reg_version();
    const char *name = launcher_player_name();
    const std::string player = name ? name : "";
    if (welcome_looked_ && version == welcome_version_ && player == welcome_player_) return;
    welcome_looked_ = true, welcome_version_ = version, welcome_player_ = player;
    for (const UiReg &w : WelcomeSteps()) {
        const std::string key = std::to_string(w.owner) + ":" + w.id + "|" + player;
        const bool required = (w.variant & MKW_UI_WELCOME_REQUIRED) != 0;
        if (welcomed_.count(key)) {
            if (required) return; // left open by the player: the steps after it wait for it
            continue;
        }
        if (!required && services_.welcome_seen && services_.welcome_seen(w.owner, w.id, 0)) continue;
        welcomed_.insert(key);
        if (!required && services_.welcome_seen) services_.welcome_seen(w.owner, w.id, 1);
        OpenOf(w.owner, w.page);
        return;
    }
}

void View::LeaveTop() {
    const auto it = mod_pages_.find(stack_.Top().route.id);
    if (it != mod_pages_.end()) it->second->Leave();
}

void View::OpenNow(kit::Ui &ui, const std::string &id) {
    const Route route = ParseRoute(id);
    if (route.kind == Route::None) {
        rt_log("launcher: no page \"%.100s\": not opened", id.c_str());
        return;
    }
    UiReg reg;
    if (route.kind == Route::Mod && !FindModPage(route.mod, route.arg, &reg)) {
        rt_log("launcher: mod %s has no page \"%s\" (the mod is off, or registered none): not opened", route.mod.c_str(), route.arg.c_str());
        return;
    }
    if (route.kind == Route::Mod && reg.present == MKW_UI_PRESENT_DRAWER) { // over whatever is on top, not on the stack
        OpenDrawer(route.id);
        return;
    }
    CloseDrawer(); // a page opened from a drawer: the drawer goes first
    if (route.kind == Route::Home) { // back to the bottom, whatever is open
        while (stack_.Depth() > 1) BackNow(ui);
        return;
    }
    const kit::FocusMemo memo = ui.Remember();
    if (!stack_.Push(id, ui.Now())) return;
    Entry &under = stack_.At(stack_.Depth() - 2);
    under.memo = memo;
    const auto it = mod_pages_.find(under.route.id);
    if (it != mod_pages_.end()) it->second->Leave();
    ui.Restore(kit::FocusMemo()); // the new page starts on its default stop
}

void View::OpenDrawer(const std::string &id) {
    if (drawer_ == id) return;
    CloseDrawer(); // one at a time: the new one takes its place
    drawer_ = id;
    drawer_page_.reset(new ModPage());
    drawer_entered_ = true; // (its layer is new: the kit starts its focus on its first stop, and keeps the page's under it)
}

void View::CloseDrawer() {
    if (drawer_page_) drawer_page_->Leave();
    drawer_page_.reset();
    drawer_.clear();
}

// The drawer over the page on top, the whole stage high. False: its page is gone, faulted or has nothing to show.
bool View::DrawDrawer(kit::Ui &ui) {
    const Route route = ParseRoute(drawer_);
    UiReg reg;
    if (!drawer_page_ || !FindModPage(route.mod, route.arg, &reg) || (reg.flags & MKW_UI_HIDDEN)) return false;
    const bool entered = drawer_entered_;
    drawer_entered_ = false;
    return DrawModDrawer(ui, *drawer_page_, reg, DrawerLayer(), route.mod, entered, services_.texture);
}

void View::BackNow(kit::Ui &ui) {
    if (!drawer_.empty()) { // the drawer goes; the page under it has its focus still
        CloseDrawer();
        return;
    }
    if (stack_.Depth() <= 1) return;
    LeaveTop();
    mod_pages_.erase(stack_.Top().route.id);
    if (stack_.Pop(ui.Now())) ui.Restore(stack_.Top().memo);
}

void View::Navigate(kit::Ui &ui) {
    std::vector<Ask> asks;
    asks.swap(asks_);
    for (const Ask &a : asks) {
        if (a.type == Ask::OpenPage) {
            OpenNow(ui, a.id);
        } else if (a.type == Ask::GoBack) {
            BackNow(ui);
        } else if (end_ == End::None) {
            UiReg step;
            if (RequiredWelcome(&step)) { // a mod's step Play waits for (a consent): its page instead of the game
                const std::string mod = OwnerName(step.owner);
                if (!mod.empty()) OpenNow(ui, "mod:" + mod + "/" + step.page);
                continue;
            }
            switch (services_.play ? services_.play() : shell::Play::NotReady) {
            case shell::Play::Start: end_ = End::Play; break;
            // the setup page shows the build of the game code Play waits for, or what is missing
            default: OpenNow(ui, "setup"); break;
            }
        }
    }
}

bool View::DrawMod(kit::Ui &ui, const Entry &top, PageRect r) {
    UiReg reg;
    if (!FindModPage(top.route.mod, top.route.arg, &reg) || (reg.flags & MKW_UI_HIDDEN)) return false; // turned off, faulted, removed
    ui.PageHeader(PageIcon(Route::Mod), reg.title[0] ? reg.title : top.route.mod.c_str());
    std::unique_ptr<ModPage> &page = mod_pages_[top.route.id];
    if (!page) page.reset(new ModPage());
    return page->Draw(ui, reg, r, top.entered, services_.texture);
}

void View::Frame(kit::Ui &ui) {
    Strings(ui);
    FromRegistry(ui);
    Navigate(ui);
    const kit::Metrics &m = ui.theme.m;
    ui.RectFill(0, 0, ui.W(), ui.H(), ui.theme.pal.background);
    hints_.clear();
    back_used_ = false;

    Entry &top = stack_.Top();
    ShellCtx ctx;
    ctx.open = CtxOpen, ctx.back = CtxBack, ctx.play = CtxPlay, ctx.quit = CtxQuit;
    ctx.self = this;
    ctx.arg = top.route.arg.empty() || top.route.kind == Route::Mod ? nullptr : top.route.arg.c_str();
    ctx.entered = top.entered ? 1 : 0;
    const bool home = top.route.kind == Route::Home;
    const float head = home ? 0 : m.header;
    const PageRect r{0, head, ui.W(), ui.H() - m.hint_bar - head};
    const int mark = ui.Mark();
    bool keep = true;
    // a drawer over the page has every button: the page is drawn under it without them (its stops and hints are on a
    // layer that is not on top, so the pointer does not reach them either)
    const bool drawer = !drawer_.empty();
    const uint32_t buttons = drawer ? ui.TakeUnhandled() : 0;
    if (home) {
        pages::home(ui, ctx, r);
    } else if (top.route.kind == Route::Mod) {
        keep = DrawMod(ui, top, r);
    } else {
        ui.PageHeader(PageIcon(top.route.kind), pages::title(top.route.id.c_str()));
        switch (top.route.kind) {
        case Route::Settings: pages::settings(ui, ctx, r); break;
        case Route::Mods: pages::mods(ui, ctx, r); break;
        case Route::GetMods: pages::get_mods(ui, ctx, r); break;
        case Route::Setup: pages::setup(ui, ctx, r); break;
        case Route::Update: pages::update(ui, ctx, r); break;
        case Route::Profiles: pages::profiles(ui, ctx, r); break;
        case Route::WhatsNew: pages::whats_new(ui, ctx, r); break;
        case Route::About: pages::about(ui, ctx, r); break;
        case Route::Tools: pages::tools(ui, ctx, r); break;
        default: break;
        }
    }
    top.entered = false;
    // the page that just came on top slides to its place and fades in; the hint bar stays where it is
    const Slide slide = stack_.SlideAt(ui.Now(), ui.theme.motion);
    if (slide.running) ui.Shift(mark, slide.dx, 0, slide.alpha);

    // while a setup runs its page stays: the player cancels it there, and does not lose sight of it by a stray B
    // nor does Back leave the settings while they capture a key or ask a question of their own (settings_modal)
    const bool held = (top.route.kind == Route::Setup && setup_state().running) || (top.route.kind == Route::Settings && settings_modal());
    std::vector<kit::Hint> hints = hints_;
    if (stack_.Depth() > 1 && !held) hints.push_back({kit::Pad::Back, ui.strings.back});
    hints.push_back({kit::Pad::Accept, ui.strings.ok});
    ui.HintBar(hints);

    if (drawer) {
        ui.PutUnhandled(buttons);
        if (!keep) CloseDrawer(); // the page under it went: the Back below takes it away, the drawer with it
        else if (!DrawDrawer(ui)) CloseDrawer(); // its page went (turned off, faulted, removed)
        else if (ui.Pressed(kit::Pad::Back) || ui.LayerDismissed(DrawerLayer())) Back();
    }
    if (!keep) {
        Back(); // a mod's page that is gone: the page under it
    } else if (drawer) {
    } else if (ui.Pressed(kit::Pad::Back) && !back_used_ && !held) {
        const auto it = top.route.kind == Route::Mod ? mod_pages_.find(top.route.id) : mod_pages_.end();
        if (it == mod_pages_.end() || !it->second->Back(ui)) Back();
    }
    if (mods_changed_) {
        mods_changed_ = false;
        if (services_.mods_sync) services_.mods_sync();
    }
}

} // namespace shell

// ---- shell.h, for the pages: the start screen's view while there is one, else whoever else draws them
static ShellPageSink g_sink;

void shell_page_sink(const ShellPageSink *sink) { g_sink = sink ? *sink : ShellPageSink(); }
void shell_mods_changed(void) {
    if (shell::View *v = shell::View::Active()) v->ModsChanged();
    else if (g_sink.mods_changed) g_sink.mods_changed(g_sink.self);
}
void shell_back_used(void) {
    if (shell::View *v = shell::View::Active()) v->BackUsed();
    else if (g_sink.back_used) g_sink.back_used(g_sink.self);
}
void shell_hints(const std::vector<kit::Hint> &hints) {
    if (shell::View *v = shell::View::Active()) v->Hints(hints);
    else if (g_sink.hints) g_sink.hints(g_sink.self, hints);
}
