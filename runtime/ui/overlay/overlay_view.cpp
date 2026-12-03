// The in-game overlay between the kit's BeginFrame and EndFrame (overlay_view.h).
// The chrome follows MKWMP's launcher over a running game (github.com/anarqz/mkwmp,
// launcher/src/Mkwmp.App/MainWindow.Overlay.cs and Views/HomePage.xaml's "Back to the Game" tile, commit 77bbef6),
// released under MIT in this repo by its author. New here: the tab bar (the launcher has its home and dock instead).
#include "overlay_view.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "overlay_anim.h"
#include "pages_layout.h"
#include "shell.h"
#include "shell_stack.h"

extern "C" {
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

bool settings_modal(void); // ui/menu/settings_tabs.h (which brings Vulkan's headers along): a capture or question is up

namespace overlay {

namespace {

using kit::Pad;

const char *const kTabs = "ov.tabs";      // the tab bar's group; a tab's stop is "ov.tabs:<key>"
const char *const kTile = "ov.game.back"; // the picture's tile
const char *const kQuit = "ov.quit";      // the question before Quit game
const char *const kRestart = "ov.restart"; // the question before Restart game
constexpr float kTabTop = 24, kTabH = 76, kTabPad = 26, kTabIcon = 34, kTabEm = 30, kOverHead = 84;
constexpr size_t kMaxOver = 8;            // pages one over another on a tab
constexpr int kMaxTabs = 64;              // of the mods, shown

void SinkBack(void *self) { static_cast<View *>(self)->BackUsed(); }
void SinkHints(void *self, const std::vector<kit::Hint> &hints) { static_cast<View *>(self)->Hints(hints); }
void CtxOpen(void *self, const char *page_id) {
    if (self && page_id) static_cast<View *>(self)->Open(page_id);
}
void CtxBack(void *self) {
    if (self) static_cast<View *>(self)->Back();
}
void CtxPlay(void *) {} // the game is running
void CtxQuit(void *self) {
    if (self) static_cast<View *>(self)->AskQuit();
}

std::string TabStop(const std::string &key) { return std::string(kTabs) + ":" + key; }

} // namespace

View::View(const Services &services) : services_(services) {
    ShellPageSink sink;
    sink.back_used = SinkBack, sink.hints = SinkHints, sink.self = this;
    shell_page_sink(&sink);
}

View::~View() {
    shell_page_sink(nullptr);
    for (auto &p : pages_) p.second->Leave();
}

void View::Select(const std::string &key) {
    if (key == selected_) return;
    Leave(selected_);
    selected_ = key;
    entered_ = true;
    moved_ = true;
    tab_at_ = 0;
    over_.clear();
}

void View::Open(const std::string &page_id) { asks_.push_back(page_id); }
void View::Back() { ++ask_back_; }
void View::AskQuit() { ask_quit_ = true; }
void View::AskRestart() { ask_restart_ = true; }

shell::ModPage *View::PageFor(const std::string &key) {
    std::unique_ptr<shell::ModPage> &page = pages_[key];
    if (!page) {
        page.reset(new shell::ModPage());
        page->Host(MKW_UI_HOST_GAME, services_.profile ? services_.profile() : std::string());
    }
    page->Asking(open_); // on the way back nothing is asked
    return page.get();
}

void View::Leave(const std::string &key) {
    const auto it = pages_.find(key);
    if (it != pages_.end()) it->second->Leave();
}

// The tab `key` comes on screen, from the side it is on of the one shown.
void View::Show(kit::Ui &ui, const std::string &key, int from, int to) {
    Leave(selected_);
    selected_ = key;
    entered_ = true;
    moved_ = true;
    settings_arg_.clear();
    tab_at_ = ui.Now() ? ui.Now() : 1;
    tab_dir_ = to >= from ? 1 : -1;
}

std::vector<View::Tab> View::Tabs() {
    std::vector<Tab> out;
    Tab game;
    game.kind = Tab::Game, game.key = "game", game.title = text.game, game.icon = "play";
    out.push_back(std::move(game));
    // the mods' own, in the registry's order (their `order`, then the owner, then the age)
    const uint32_t version = ui_reg_version();
    if (version != regs_version_ || regs_.empty()) {
        regs_.resize(kMaxTabs);
        const int n = ui_reg_list(MKW_UI_TAB, UI_OWNER_ANY, nullptr, regs_.data(), kMaxTabs);
        regs_.resize(static_cast<size_t>(std::max(0, n)) + 1); // (never empty: the list was taken at this version)
        regs_.back() = UiReg{};
        regs_version_ = version;
        mods_stale_ = true;
    }
    for (size_t i = 0; i + 1 < regs_.size(); ++i) {
        const UiReg &r = regs_[i];
        if ((r.flags & MKW_UI_HIDDEN) || r.variant != MKW_UI_TAB_OVERLAY) continue; // (the registry knows no other place)
        Tab t;
        t.kind = Tab::Mod;
        t.key = "tab:" + std::to_string(r.owner) + ":" + r.id;
        t.title = r.title[0] ? r.title : r.id;
        t.icon = shell::NamedIcon(r.icon_kind, r.icon);
        t.art = shell::IconArt(r.icon_kind, r.icon, r.icon_texture, services_.texture);
        if (t.icon.empty()) t.icon = "package";
        t.off = (r.flags & MKW_UI_DISABLED) != 0, t.busy = (r.flags & MKW_UI_BUSY) != 0;
        t.reg = r;
        out.push_back(std::move(t));
    }
    Tab settings;
    settings.kind = Tab::Settings, settings.key = "settings", settings.title = text.settings, settings.icon = "settings";
    out.push_back(std::move(settings));
    Tab mods;
    mods.kind = Tab::Mods, mods.key = "mods", mods.title = text.mods, mods.icon = "package";
    out.push_back(std::move(mods));
    return out;
}

// What the pages, the tabs and the mods asked since the last frame.
void View::CloseDrawer() {
    if (drawer_page_) drawer_page_->Leave();
    drawer_page_.reset();
    drawer_.clear();
}

void View::Asks(kit::Ui &ui) {
    const auto push = [&](const std::string &id, const std::string &mod, const std::string &page) {
        UiReg reg;
        if (!shell::FindModPage(mod, page, &reg)) {
            rt_log("overlay: mod %s has no page \"%s\" (the mod is off, or registered none): not opened", mod.c_str(), page.c_str());
            return;
        }
        if (reg.present == MKW_UI_PRESENT_DRAWER) { // over what is shown, not over the tab: one at a time
            if (drawer_ == id) return;
            CloseDrawer();
            drawer_ = id;
            drawer_page_.reset(new shell::ModPage());
            drawer_page_->Host(MKW_UI_HOST_GAME, services_.profile ? services_.profile() : std::string());
            drawer_entered_ = true;
            return;
        }
        CloseDrawer(); // a page opened from a drawer: the drawer goes first
        if (over_.size() >= kMaxOver) return;
        for (const Over &o : over_)
            if (o.id == id) return; // open already
        Leave(over_.empty() ? selected_ : over_.back().id);
        Over o;
        o.id = id, o.mod = mod, o.page = page;
        o.under = ui.Remember();
        over_.push_back(std::move(o));
        ui.Restore(kit::FocusMemo()); // the page starts on its own first stop
    };
    const auto pop = [&] {
        if (!drawer_.empty()) { // the drawer goes; what is under it has its focus still
            CloseDrawer();
            return;
        }
        if (over_.empty()) return;
        Leave(over_.back().id);
        pages_.erase(over_.back().id);
        const kit::FocusMemo memo = over_.back().under;
        over_.pop_back();
        ui.Restore(memo);
        entered_ = over_.empty(); // the tab under it is on screen again
        if (!over_.empty()) over_.back().entered = true;
    };
    std::vector<std::string> asks;
    asks.swap(asks_);
    for (const std::string &id : asks) {
        const shell::Route route = shell::ParseRoute(id);
        if (route.kind == shell::Route::Mod) {
            push(id, route.mod, route.arg);
        } else if (route.kind == shell::Route::Settings || route.kind == shell::Route::Mods) {
            CloseDrawer();
            while (!over_.empty()) pop();
            const std::string key = route.kind == shell::Route::Settings ? "settings" : "mods";
            if (key != selected_) Show(ui, key, 0, 1);
            if (route.kind == shell::Route::Settings) settings_arg_ = route.arg, entered_ = true;
        } else {
            rt_log("overlay: page \"%.100s\" is not one of the game's: not opened", id.c_str());
        }
    }
    for (; ask_back_ > 0; --ask_back_) pop();
    uint32_t owner = 0;
    char id[UI_ID_MAX];
    while (ui_reg_nav_take(&owner, id)) { // MkwUiApi.open of a mod
        const std::string mod = shell::OwnerName(owner);
        if (!id[0]) pop();
        else if (!strncmp(id, UI_CORE_PREFIX, sizeof UI_CORE_PREFIX - 1)) asks_.push_back(id + sizeof UI_CORE_PREFIX - 1); // a page of the runtime's: next frame
        else if (!mod.empty()) push("mod:" + mod + "/" + id, mod, id);
    }
    if (ask_quit_ && !ui.ModalOpen(kQuit)) {
        kit::ModalSpec m;
        m.id = kQuit;
        m.title = text.quit;
        m.body = text.quit_body;
        // from the start screen: back to it (the game alone ends), or everything ends; else only the latter
        if (services_.to_start) m.actions.push_back({text.close_game, kit::ButtonKind::Primary, true, ""});
        m.actions.push_back({services_.to_start ? text.quit_app : text.quit, kit::ButtonKind::Danger, true, ""});
        m.bottom = ui.strings.cancel;
        ui.OpenModal(m);
    }
    ask_quit_ = false;
    if (ask_restart_ && services_.restart && !ui.ModalOpen(kRestart)) {
        kit::ModalSpec m;
        m.id = kRestart;
        m.title = text.restart;
        m.body = text.restart_body;
        m.actions.push_back({text.restart, kit::ButtonKind::Primary, true, ""});
        m.bottom = ui.strings.cancel;
        ui.OpenModal(m);
    }
    ask_restart_ = false;
}

// The tabs across the header: the one shown in the accent on its soft pill with the bar on the rule; the focus on a
// tab shows it, as the sidebars do. LB and RB at its ends say what else switches them. inert: drawn only (a page is
// over the tab, or the overlay is going).
int View::TabBar(kit::Ui &ui, const std::vector<Tab> &tabs, int at, bool inert) {
    const kit::Palette &p = ui.theme.pal;
    const kit::Metrics &m = ui.theme.m;
    const float y0 = kTabTop, y1 = kTabTop + kTabH, cy = (y0 + y1) / 2;
    const kit::PadFamily family = ui.GlyphFamily();
    const bool bumpers = ui.hands() != kit::Hands::Touch && tabs.size() > 1;
    const auto key_of = [&](Pad b) { return family == kit::PadFamily::Keyboard ? ui.strings.key_names[static_cast<int>(b)].c_str() : nullptr; };
    const kit::Glyph lb = kit::GlyphFor(Pad::LB, ui.Layout()), rb = kit::GlyphFor(Pad::RB, ui.Layout());
    const float lb_w = bumpers ? ui.ButtonGlyphWidth(family, lb, 38, key_of(Pad::LB)) + 22 : 0;
    const float rb_w = bumpers ? ui.ButtonGlyphWidth(family, rb, 38, key_of(Pad::RB)) + 22 : 0;
    float x = m.margin + 28;
    const float room = ui.W() - m.margin - 28 - x - lb_w - rb_w - 10 * static_cast<float>(tabs.size());
    // each title as wide as it is, or all of them cut alike when the mods' tabs do not fit
    std::vector<float> titles;
    float fixed = 0, text_w = 0;
    for (const Tab &t : tabs) {
        titles.push_back(ui.TextWidth(kit::Weight::SemiBold, kTabEm, t.title));
        text_w += titles.back();
        fixed += 2 * kTabPad + kTabIcon + 12 + (t.kind == Tab::Mod && t.reg.badge > 0 ? 54.0f : 0.0f);
    }
    const float cut = text_w > 0 && fixed + text_w > room ? std::max(0.2f, (room - fixed) / text_w) : 1.0f;

    const float ghost = inert ? 0.45f : 1.0f;
    if (bumpers) ui.ButtonGlyph(family, lb, x, cy, 38, 0.75f * ghost, key_of(Pad::LB));
    x += lb_w;
    int picked = -1;
    ui.BeginGroup(kTabs);
    for (size_t i = 0; i < tabs.size(); ++i) {
        const Tab &t = tabs[i];
        const bool selected = static_cast<int>(i) == at;
        const std::string id = TabStop(t.key);
        const float tw = titles[i] * cut, badge = t.kind == Tab::Mod && t.reg.badge > 0 ? 54.0f : 0.0f;
        const float x0 = x, x1 = x + 2 * kTabPad + kTabIcon + 12 + tw + badge;
        const bool usable = !inert && !t.off;
        const float keep = ui.SetAlpha(ui.Alpha() * (t.off ? 0.4f : selected ? 1.0f : ghost));
        if (usable && ui.Focused(id)) ui.FocusRing(x0, y0, x1, y1, m.radius_control, p.focus_fill, m.ring);
        else if (selected) ui.RectFill(x0, y0, x1, y1, p.accent_soft, m.radius_control);
        const uint32_t fg = selected ? p.accent : p.text;
        if (t.busy) ui.Spinner(x0 + kTabPad + kTabIcon / 2, cy, kTabIcon);
        else if (t.art.Set()) ui.DrawArt(t.art, x0 + kTabPad, cy - kTabIcon / 2, kTabIcon);
        else ui.Icon(t.icon, x0 + kTabPad, cy - kTabIcon / 2, kTabIcon, fg, 1.9f);
        ui.TextFit(kit::Weight::SemiBold, kTabEm, x0 + kTabPad + kTabIcon + 12, cy - kTabEm * kit::kLine / 2, fg, t.title, tw + 1);
        if (badge > 0) { // a count, in the accent
            const std::string count = t.reg.badge > 99 ? "99+" : std::to_string(t.reg.badge);
            const float bw = std::max(36.0f, ui.TextWidth(kit::Weight::Bold, 21, count) + 20), bx = x1 - kTabPad - bw + 8;
            ui.RectFill(bx, cy - 18, bx + bw, cy + 18, p.accent, 18);
            ui.Text(kit::Weight::Bold, 21, bx + (bw - ui.TextWidth(kit::Weight::Bold, 21, count)) / 2, cy - 21 * kit::kLine / 2, p.on_accent, count);
        } else if (t.kind == Tab::Mod && t.reg.badge == MKW_UI_BADGE_DOT) {
            ui.Disc(x1 - 16, y0 + 16, 8, p.accent);
        }
        if (selected) ui.RectFill(x0 + 22, m.header - 5, x1 - 22, m.header - 1, p.accent, 2);
        ui.SetAlpha(keep);
        if (usable) {
            const kit::Reply reply = ui.Stop(id, kit::Rect{x0, y0, x1, y1}, selected ? kit::kStopDefault : 0u);
            if ((reply.focused || reply.activated) && !selected) picked = static_cast<int>(i);
        }
        x = x1 + 10;
    }
    ui.EndGroup();
    if (bumpers) ui.ButtonGlyph(family, rb, x + 12, cy, 38, 0.75f * ghost, key_of(Pad::RB));
    ui.RectFill(m.margin, m.header - m.rule, ui.W() - m.margin, m.header, p.rule);
    return picked;
}

// The Game tab: the game's picture, live, in the tile that goes back to it; Continue, Restart game (when the host
// can) and Quit game beside it.
kit::Rect View::GameTab(kit::Ui &ui, PageRect r, const Picture &pic) {
    const kit::Palette &p = ui.theme.pal;
    const kit::Metrics &m = ui.theme.m;
    const float x = m.margin + 48, y = r.y + 56;
    const float w = std::clamp(ui.W() * 0.5f, 700.0f, 960.0f), h = w * 9 / 16;
    kit::TileSpec t;
    t.id = kTile;
    t.title = text.back_to_game;
    t.badge = text.in_game;
    t.icon = "play", t.seed = "#2"; // without a picture: the generated art
    t.width = w, t.height = h;
    if (pic.tex && pic.w > 0 && pic.h > 0) t.image = pic.tex, t.image_w = pic.w, t.image_h = pic.h;
    if (ui.Tile(t, x, y).activated && services_.close) services_.close();
    if (!text.version.empty()) ui.TextFit(kit::Weight::Regular, ui.theme.type.caption, x + 8, y + h + 26, p.text_muted, text.version, w - 16);

    const float x0 = x + w + 56, x1 = ui.W() - m.margin - 48;
    float cy = y - 10;
    const std::string status = services_.status ? services_.status() : std::string();
    if (!status.empty()) cy += ui.Note(status, x0, cy, x1, p.warn) + 16;
    kit::RowSpec resume;
    resume.id = "ov.game.resume", resume.icon = "play", resume.label = text.resume;
    const kit::Reply a = ui.ActionRow(resume, x0, cy, x1);
    if (a.activated && services_.close) services_.close();
    cy += a.h;
    if (services_.restart) {
        kit::RowSpec restart;
        restart.id = "ov.game.restart", restart.icon = "refresh", restart.label = text.restart;
        const kit::Reply r = ui.ActionRow(restart, x0, cy, x1);
        if (r.activated) AskRestart();
        cy += r.h;
    }
    kit::RowSpec quit;
    quit.id = "ov.game.quit", quit.icon = "power", quit.label = text.quit, quit.destructive = true;
    if (ui.ActionRow(quit, x0, cy, x1).activated) AskQuit();
    return kit::Rect{x, y, x + w, y + h};
}

// The Mods tab: what is installed, read only (the game read its mods when it started); a mod with an Options page
// (mkw_ui.h, the page "options") opens it over the list.
void View::ModsTab(kit::Ui &ui, PageRect r, bool entered) {
    if (entered) mods_ = services_.mods ? services_.mods() : std::vector<ModLine>(), mods_stale_ = true;
    if (mods_stale_) { // which of them has a page now: asked when the list or the registry changed
        mods_stale_ = false;
        mods_options_.assign(mods_.size(), false);
        for (size_t i = 0; i < mods_.size(); ++i) {
            UiReg reg;
            mods_options_[i] = mods_[i].on && shell::FindModPage(mods_[i].folder, "options", &reg) && !(reg.flags & MKW_UI_HIDDEN);
        }
    }
    const pages::lay::Column c = pages::lay::column(ui, r);
    const float off = pages::lay::begin_scroll(ui, "ov.mods", r);
    float y = r.y + 14 - off;
    y += 16 + ui.Note(text.mods_note, c.x0, y + 16, c.x1) + 8;
    if (mods_.empty()) y += 16 + ui.Note(text.mods_none, c.x0, y + 16, c.x1);
    for (size_t i = 0; i < mods_.size(); ++i) {
        const ModLine &mod = mods_[i];
        const bool options = i < mods_options_.size() && mods_options_[i];
        kit::RowSpec row;
        row.id = "ov.mod:" + mod.folder;
        row.icon = "package";
        row.label = mod.title.empty() ? mod.folder : mod.title;
        row.value = mod.on ? text.on : text.off;
        row.kind = options ? kit::RowKind::Chevron : kit::RowKind::Value;
        row.alpha = mod.on ? 1.0f : 0.55f;
        const kit::Reply reply = ui.Row(row, c.x0, y, c.x1);
        if (reply.activated && options) Open("mod:" + mod.folder + "/options");
        y += reply.h;
    }
    pages::lay::end_scroll(ui, y, off, r);
}

// A mod's tab: the page it names, or its own build in one column. False: its build faulted or it has nothing to
// show any more.
bool View::ModTab(kit::Ui &ui, const Tab &tab, PageRect r, bool entered) {
    UiReg reg = tab.reg;
    if (tab.reg.page[0]) {
        // the page may come after the tab (two calls of the mod's): nothing to draw until it is there
        if (!ui_reg_find(tab.reg.owner, MKW_UI_PAGE, tab.reg.page, &reg) || (reg.flags & MKW_UI_HIDDEN)) return true;
    } else {
        if (!reg.build) return true;
        reg.variant = MKW_UI_LAYOUT_CONTENT; // (a tab's variant is where it shows, not a layout)
    }
    return PageFor(tab.key)->Draw(ui, reg, r, entered, services_.texture);
}

// The page over the tab: its title where the tab's content starts, the page under it.
bool View::OverPage(kit::Ui &ui, PageRect r) {
    const kit::Palette &p = ui.theme.pal;
    Over &o = over_.back();
    UiReg reg;
    if (!shell::FindModPage(o.mod, o.page, &reg) || (reg.flags & MKW_UI_HIDDEN)) return false; // turned off, faulted, removed
    const float x = ui.theme.m.margin + 48, em = ui.theme.type.heading;
    ui.Icon("chevronLeft", x, r.y + (kOverHead - 40) / 2, 40, p.text_muted, 2.0f);
    ui.TextFit(kit::Weight::SemiBold, em, x + 54, r.y + (kOverHead - em * kit::kLine) / 2, p.text, reg.title[0] ? reg.title : o.mod.c_str(), ui.W() - 2 * x - 54);
    const bool entered = o.entered;
    o.entered = false;
    return PageFor(o.id)->Draw(ui, reg, PageRect{r.x, r.y + kOverHead, r.w, r.h - kOverHead}, entered, services_.texture);
}

bool View::Frame(kit::Ui &ui, const Picture &pic, bool open) {
    const uint64_t now = ui.Now();
    const kit::Palette &p = ui.theme.pal;
    const kit::Metrics &m = ui.theme.m;
    if (open != open_) {
        open_ = open;
        pending_ = true, waited_ = false;
        for (auto &page : pages_) page.second->Leave();
        if (drawer_page_) drawer_page_->Leave();
        if (!open) { // nothing asks the player anything any more (a list of choices of the kit's own stays until the way back is over)
            ui.CloseKeyboard();
            for (const char *modal : {kQuit, kRestart, "settings.reset", "mp.actions", "mp.ask", "reg.ask"}) ui.CloseModal(modal);
        }
        if (open) { // every opening starts on the Game tab, the focus on the way back
            pages_.clear();
            over_.clear();
            CloseDrawer();
            asks_.clear();
            ask_back_ = 0, ask_quit_ = false;
            selected_ = "game", entered_ = true, focus_tile_ = true, tab_at_ = 0;
            uint32_t owner = 0;
            char id[UI_ID_MAX];
            while (ui_reg_nav_take(&owner, id)) {} // what a mod asked to open while the game had the screen: not now
        }
    }
    // The way in or back starts with the frame that has the picture; without one by the next frame, it only fades.
    if (pending_ && (pic.tex || waited_)) {
        pending_ = false;
        with_picture_ = pic.tex != 0;
        moved_at_ = now;
    } else if (pending_) {
        waited_ = true;
    }
    const float duration = with_picture_ ? (open_ ? kOpenMs : kReturnMs) : (open_ ? kFadeInMs : kFadeOutMs);
    const float at = pending_ ? 0.0f : kit::Progress(now, moved_at_, duration);
    tile_h_ = 0;
    if (!open_ && at >= 1) {
        showing_ = moving_ = false;
        return false;
    }
    showing_ = true;
    moving_ = pending_ || at < 1;
    if (open_ && pending_) return true; // the game alone for one more frame
    const Parts parts = open_ ? OpenParts(at, with_picture_) : ReturnParts(at, with_picture_);

    ui.RectFill(0, 0, ui.W(), ui.H(), p.background, 0, parts.ground);
    if (open_) Asks(ui);
    const std::vector<Tab> tabs = Tabs();
    const int n = static_cast<int>(tabs.size());
    int shown = -1;
    for (int i = 0; i < n; ++i)
        if (tabs[static_cast<size_t>(i)].key == selected_) shown = i;
    if (shown < 0) { // its mod went (turned its tab off, faulted): the Game tab
        while (!over_.empty()) Leave(over_.back().id), pages_.erase(over_.back().id), over_.pop_back();
        CloseDrawer();
        pages_.erase(selected_);
        Show(ui, "game", 1, 0);
        shown = 0;
        ui.SetFocus(TabStop("game"));
    }
    hints_.clear();
    back_used_ = false;
    const bool layered = ui.AnyModal() || ui.KeyboardOpen();
    // a drawer over the tab has every button: what is under it is drawn without them (and the pointer does not reach
    // its layer)
    const bool drawer = !drawer_.empty();
    const uint32_t buttons = drawer ? ui.TakeUnhandled() : 0;
    // while the settings capture a key or ask a question of their own (settings_modal) every press is theirs
    const bool held = over_.empty() && tabs[static_cast<size_t>(shown)].kind == Tab::Settings && settings_modal();
    if (open_ && !layered && !held && over_.empty()) { // LB / RB: the tab before, the tab after, around the ends
        const int step = (ui.Pressed(Pad::RB) ? 1 : 0) - (ui.Pressed(Pad::LB) ? 1 : 0);
        int to = shown;
        for (int k = 0; step && k < n; ++k) {
            to = (to + step + n) % n;
            if (!tabs[static_cast<size_t>(to)].off) break;
        }
        if (to != shown && !tabs[static_cast<size_t>(to)].off) {
            Show(ui, tabs[static_cast<size_t>(to)].key, shown, to);
            ui.SetFocus(TabStop(selected_)); // before the bar is drawn: the focus shows a tab there
            shown = to;
        }
    }

    // another tab was shown without the bar (a page asked, its mod went): a focus left on the bar goes with it, or it
    // would show its own tab again
    if (moved_ && ui.Focus().compare(0, TabStop("").size(), TabStop("")) == 0) ui.SetFocus(TabStop(selected_));
    moved_ = false;
    const int mark_tabs = ui.Mark();
    const int picked = TabBar(ui, tabs, shown, !open_ || !over_.empty());
    if (parts.tabs < 1) ui.Shift(mark_tabs, 0, -18 * (1 - parts.tabs), parts.tabs);
    if (picked >= 0 && picked != shown) Show(ui, tabs[static_cast<size_t>(picked)].key, shown, picked), shown = picked;

    const Tab &tab = tabs[static_cast<size_t>(shown)];
    const PageRect r{0, m.header, ui.W(), ui.H() - m.hint_bar - m.header};
    const int mark = ui.Mark();
    const bool entered = entered_;
    entered_ = false;
    tile_shown_ = false;
    bool keep = true;
    if (!over_.empty()) {
        keep = OverPage(ui, r);
    } else if (tab.kind == Tab::Game) {
        tile_ = GameTab(ui, r, pic);
        tile_shown_ = true;
    } else if (tab.kind == Tab::Settings) {
        ShellCtx ctx;
        ctx.open = CtxOpen, ctx.back = CtxBack, ctx.play = CtxPlay, ctx.quit = CtxQuit;
        ctx.self = this;
        ctx.arg = entered && !settings_arg_.empty() ? settings_arg_.c_str() : nullptr;
        ctx.entered = entered ? 1 : 0;
        pages::settings(ui, ctx, r);
        if (entered) settings_arg_.clear();
    } else if (tab.kind == Tab::Mods) {
        ModsTab(ui, r, entered);
    } else {
        keep = ModTab(ui, tab, r, entered);
    }
    if (tab_at_) { // the tab that just came slides to its place and fades in, as a page of the start screen does
        const float t = kit::Progress(now, tab_at_, ui.theme.motion.page_slide);
        if (t < 1) {
            const float fade = std::max(1.0f, ui.theme.motion.page_fade);
            ui.Shift(mark, static_cast<float>(tab_dir_) * 56 * (1 - kit::EaseOutCubic(t)), 0, std::min(1.0f, static_cast<float>(now - tab_at_) / fade));
        } else {
            tab_at_ = 0;
        }
    }
    if (parts.content < 1) ui.Shift(mark, 0, 24 * (1 - parts.content), parts.content);

    const int mark_hints = ui.Mark();
    std::vector<kit::Hint> hints = hints_;
    if (!held) hints.push_back({Pad::Back, over_.empty() ? text.resume : ui.strings.back});
    hints.push_back({Pad::Accept, ui.strings.ok});
    ui.HintBar(hints);
    if (parts.hints < 1) ui.Shift(mark_hints, 0, 18 * (1 - parts.hints), parts.hints);

    bool drawer_back = false;
    if (drawer) {
        ui.PutUnhandled(buttons);
        const shell::Route route = shell::ParseRoute(drawer_);
        UiReg reg;
        const bool entered_drawer = drawer_entered_;
        drawer_entered_ = false;
        drawer_page_->Asking(open_);
        const int mark_drawer = ui.Mark();
        if (!shell::FindModPage(route.mod, route.arg, &reg) || (reg.flags & MKW_UI_HIDDEN) ||
            !shell::DrawModDrawer(ui, *drawer_page_, reg, "ov.drawer:" + drawer_, route.mod, entered_drawer, services_.texture))
            CloseDrawer(); // its page went (turned off, faulted, removed)
        else drawer_back = open_ && (ui.Pressed(Pad::Back) || ui.LayerDismissed("ov.drawer:" + drawer_));
        if (parts.content < 1) ui.Shift(mark_drawer, 0, 0, parts.content);
    }

    // the picture on its way, over everything: into the tile, or back to where the game shows it
    if (with_picture_ && pic.tex && !pending_ && at < 1) {
        const kit::Rect target = tile_shown_ ? tile_ : CardRect(ui.W(), ui.H(), pic.on_stage);
        const PictureAt pa = open_ ? OpenPicture(at, pic.on_stage, target, m.radius_tile) : ReturnPicture(at, pic.on_stage, target, m.radius_tile);
        ImVec2 uv0, uv1;
        CropToFill(pic.w, pic.h, pa.r, &uv0, &uv1);
        if (pa.alpha > 0)
            ui.DrawList()->AddImageRounded(pic.tex, ui.P(pa.r.x0, pa.r.y0), ui.P(pa.r.x1, pa.r.y1), uv0, uv1, ui.C(0xFFFFFFFF, pa.alpha), pa.radius * ui.Scale());
    }
    if (open_ && tile_shown_ && pic.tex) tile_h_ = tile_.H() * 1.05f; // (the tile pops 4.5 % under the focus)

    const kit::ModalResult asked = ui.PollModal(kQuit);
    if (asked.state == kit::ModalResult::Action) { // its buttons: [Close game,] Quit game / Quit application
        const int quit_at = services_.to_start ? 1 : 0;
        if (asked.index < quit_at) services_.to_start();
        else if (asked.index == quit_at && services_.quit) services_.quit();
    }
    if (ui.PollModal(kRestart).state == kit::ModalResult::Action && services_.restart) services_.restart();
    if (!keep) {
        CloseDrawer(); // (what it was over goes)
        if (!over_.empty()) Back(); // a mod's page that is gone: what is under it
        else pages_.erase(tab.key), Show(ui, "game", 1, 0), ui.SetFocus(TabStop("game"));
    } else if (drawer) {
        if (drawer_back) Back(); // the drawer goes
    } else if (open_ && ui.Pressed(Pad::Back) && !back_used_ && !held) {
        const auto it = pages_.find(!over_.empty() ? over_.back().id : tab.key);
        const bool mods_page = !over_.empty() || tab.kind == Tab::Mod;
        if (mods_page && it != pages_.end() && it->second->Back(ui)) {
        } else if (!over_.empty()) {
            Back();
        } else if (services_.close) {
            services_.close(); // as B and Esc close the classic menu
        }
    }
    if (focus_tile_ && tile_shown_) ui.SetFocus(kTile), focus_tile_ = false;
    return true;
}

} // namespace overlay
