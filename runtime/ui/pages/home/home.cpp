// The native start screen's home ("home"): the player, the update on offer and the mods' cards and side entries at
// the top, the three tiles (Play, Get Mods, Game files) with the focused one's title above them, the state line under them, the dock (Play, the mods' icons, Mods, Settings, What's new, Tools,
// Fullscreen, Quit) and the mods' shortcuts in the hint bar (a mod's Y or X). Everything a mod shows here comes from the UI registry (plugin/mkw_ui.h home items): nothing
// about any mod or any online service is written in this file.
// The layout follows MKWMP's launcher (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/Views/HomePage.xaml and
// ViewModels/HomeViewModel.cs, commit 77bbef6), released under MIT in this repo by its author.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "kit.h"
#include "pages.h"
#include "registry.h"
#include "shell.h"
#include "shell_modpage.h"
#include "shell_view.h"
#include "ui/launcher/launcher_lastrun.h"
#include "ui/launcher/launcher_players.h"
#include "ui/launcher/launcher_setup.h"
#include "ui/launcher/launcher_update.h"

extern "C" {
#include "cfg.h"
#include "gamelib.h"
#include "platform/platform.h"
#include "ui_text.h"
extern const char rt_port_version[];
}

namespace {

using kit::Weight;

std::string Fmt(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
std::string Fmt(const char *fmt, ...) {
    char out[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out, sizeof out, fmt, ap);
    va_end(ap);
    return out;
}

// The game version the last setup installed ("" unknown): the record's compile key is "<build id> <version> ...".
// Read when the home comes on top, not every frame.
std::string SetupGameVersion() {
    char path[PLAT_PATH_MAX * 3];
    snprintf(path, sizeof path, "%s/setup-state.json", cfg_game_dir());
    uint64_t size = 0;
    uint8_t *data = plat_file_read(path, &size);
    if (!data) return "";
    const std::string text(reinterpret_cast<const char *>(data), static_cast<size_t>(std::min<uint64_t>(size, 16383)));
    free(data);
    const size_t at = text.find("\"compile\": \"");
    char version[32] = "";
    if (at != std::string::npos) sscanf(text.c_str() + at + 12, "%*s %31[0-9.]", version);
    return version;
}

struct State {
    std::string game_version;
} g;

// A home item of a mod was pressed: its page opens, then its callback runs (mkw_ui.h MkwUiHomeItem).
void Activate(const UiReg &item, const ShellCtx &ctx) {
    if (item.flags & MKW_UI_DISABLED) return;
    const std::string mod = shell::OwnerName(item.owner);
    const size_t core = sizeof UI_CORE_PREFIX - 1;
    if (!strncmp(item.page, UI_CORE_PREFIX, core)) ctx.open(ctx.self, item.page + core); // a page of the runtime's own
    else if (item.page[0] && !mod.empty()) ctx.open(ctx.self, ("mod:" + mod + "/" + item.page).c_str());
    if (item.activate) ui_reg_activate(item.serial);
}

std::string ItemId(const char *prefix, const UiReg &item) { return std::string(prefix) + std::to_string(item.owner) + ":" + item.id; }

// An item's icon as a picture, when it is one (a texture of the mod's, a person's avatar).
kit::Art ItemArt(const UiReg &item) {
    const shell::View *view = shell::View::Active();
    return shell::IconArt(item.icon_kind, item.icon, item.icon_texture, view ? view->Textures() : nullptr);
}

std::string BadgeText(int32_t badge) { return badge > 0 ? (badge > 99 ? std::string("99+") : std::to_string(badge)) : std::string(); }

// The mods' home items of one kind, shown ones only, in the registry's order.
std::vector<UiReg> HomeItems(uint32_t kind) {
    UiReg all[64];
    const int n = ui_reg_list(MKW_UI_HOME_ITEM, UI_OWNER_ANY, nullptr, all, 64);
    std::vector<UiReg> out;
    for (int i = 0; i < n; ++i)
        if (all[i].variant == kind && !(all[i].flags & MKW_UI_HIDDEN)) out.push_back(all[i]);
    return out;
}

// The top bar: the player (to Profiles), the update on offer (to its page), then the mods' cards and side entries as
// chips, the version at the right.
void TopBar(kit::Ui &ui, const ShellCtx &ctx, const char *update_tag) {
    const kit::Palette &p = ui.theme.pal;
    const float cy = ui.theme.m.top_bar / 2, h = 88;
    float x = ui.theme.m.margin;
    ui.BeginGroup("home.top");
    const auto chip = [&](const std::string &id, const std::string &icon, bool solid, uint32_t disc, const std::string &text, const std::string &badge,
                          bool dot, bool enabled, const kit::Art &art) -> bool {
        const float em = ui.theme.type.body, tw = std::min(420.0f, ui.TextWidth(Weight::SemiBold, em, text));
        const float bw = badge.empty() ? (dot ? 30.0f : 0.0f) : ui.TextWidth(Weight::Bold, 22, badge) + 28 + 14;
        const float w = 12 + 64 + 18 + tw + bw + 28;
        const float keep = ui.SetAlpha(ui.Alpha() * (enabled ? 1.0f : 0.45f));
        if (enabled && ui.Focused(id)) ui.FocusRing(x, cy - h / 2, x + w, cy + h / 2, h / 2, p.focus_fill, ui.theme.m.ring);
        else ui.RectFill(x, cy - h / 2, x + w, cy + h / 2, p.surface_alt, h / 2);
        if (art.Set()) ui.DrawArt(art, x + 12, cy - 32, 64);
        else ui.Disc(x + 12 + 32, cy, 32, disc);
        if (art.Set()) {
        } else if (solid) ui.IconFill(icon, x + 12 + 12, cy - 20, 40, 0xFFFFFFFF, disc);
        else if (!icon.empty()) ui.Icon(icon, x + 12 + 12, cy - 20, 40, 0xFFFFFFFF, 2.0f);
        ui.TextFit(Weight::SemiBold, em, x + 12 + 64 + 18, cy - em * kit::kLine / 2, p.text, text, tw);
        float bx = x + 12 + 64 + 18 + tw + 14;
        if (!badge.empty()) {
            ui.RectFill(bx, cy - 18, bx + bw - 14, cy + 18, p.accent, 18);
            ui.Text(Weight::Bold, 22, bx + 14, cy - 22 * kit::kLine / 2, p.on_accent, badge);
        } else if (dot) {
            ui.Disc(bx + 8, cy, 8, p.accent);
        }
        ui.SetAlpha(keep);
        const kit::Reply reply = ui.Stop(id, kit::Rect{x, cy - h / 2, x + w, cy + h / 2}, enabled ? 0u : kit::kStopInert);
        x += w + 18;
        return reply.activated && enabled;
    };
    const char *name = launcher_player_name();
    const std::string player = name && *name ? name : menu_text(UI_LAUNCH_PLAYERS);
    if (chip("home.profile", "fill.user", true, kit::DiscColour(player.c_str()), player, "", false, true, kit::Art())) ctx.open(ctx.self, "profiles");
    if (update_tag && *update_tag) {
        const std::string text = Fmt(menu_text(UI_LAUNCH_UPDATE_TITLE), update_tag);
        const float em = ui.theme.type.body, tw = std::min(520.0f, ui.TextWidth(Weight::SemiBold, em, text));
        const float w = 24 + 40 + 14 + tw + 28;
        const kit::Gradient g = kit::TileGradient("#6");
        ui.RectGradient(x, cy - h / 2, x + w, cy + h / 2, g.from, g.to, h / 2);
        if (ui.Focused("home.update_badge")) ui.FocusRing(x, cy - h / 2, x + w, cy + h / 2, h / 2, 0, ui.theme.m.ring);
        ui.Icon("download", x + 24, cy - 20, 40, 0xFFFFFFFF, 2.4f);
        ui.TextFit(Weight::SemiBold, em, x + 24 + 40 + 14, cy - em * kit::kLine / 2, 0xFFFFFFFF, text, tw);
        if (ui.Stop("home.update_badge", kit::Rect{x, cy - h / 2, x + w, cy + h / 2}).activated) ctx.open(ctx.self, "update");
        x += w + 18;
    }
    std::vector<UiReg> chips = HomeItems(MKW_UI_HOME_CARD); // a card is a chip too: the home's tiles are the runtime's three
    for (const UiReg &item : HomeItems(MKW_UI_HOME_SIDEBAR)) chips.push_back(item);
    for (const UiReg &item : chips) {
        const std::string icon = shell::NamedIcon(item.icon_kind, item.icon);
        const bool on = !(item.flags & MKW_UI_DISABLED);
        if (x > ui.W() - 760) break; // the room left of the version: the entries past it are in the mod's own page
        if (chip(ItemId(item.variant == MKW_UI_HOME_CARD ? "home.card:" : "home.side:", item), icon.empty() ? "star" : icon, false, kit::kTintOrange, item.title, BadgeText(item.badge),
                 item.badge == MKW_UI_BADGE_DOT, on, ItemArt(item)))
            Activate(item, ctx);
    }
    ui.EndGroup();
    const std::string version = Fmt("MKW Recomp %s", rt_port_version);
    const float em = ui.theme.type.caption, vw = ui.TextWidth(Weight::Regular, em, version);
    ui.Text(Weight::Regular, em, ui.W() - ui.theme.m.margin - vw, cy - em * kit::kLine / 2, p.text_muted, version);
}

// The mods' shortcuts: hints of the hint bar, left of the runtime's own, each with its button's glyph (the first of
// two with the same button has it; the other, and one with none, is a hint for the pointer only), its title and its
// badge. The button, a click or a tap on the hint activates it. Y and X are the mods' here: the home has no use of
// its own for them. While anything is over the home (a modal, the keyboard, a drawer) the kit or the view keeps the
// buttons from it, and its hints are on a layer the pointer does not reach.
void Shortcuts(kit::Ui &ui, const ShellCtx &ctx) {
    const std::vector<UiReg> items = HomeItems(MKW_UI_HOME_SHORTCUT);
    std::vector<kit::Hint> hints;
    std::vector<kit::Pad> bound;
    for (const UiReg &item : items) {
        kit::Pad pad = item.button == MKW_UI_BUTTON_Y ? kit::Pad::Y : item.button == MKW_UI_BUTTON_X ? kit::Pad::X : kit::Pad::Count;
        if (std::find(bound.begin(), bound.end(), pad) != bound.end()) pad = kit::Pad::Count; // its button is taken
        if (pad != kit::Pad::Count) bound.push_back(pad);
        kit::Hint h{pad, item.title};
        h.badge = BadgeText(item.badge), h.dot = item.badge == MKW_UI_BADGE_DOT;
        h.id = ItemId("home.shortcut:", item);
        hints.push_back(h);
    }
    if (hints.empty()) return;
    shell_hints(hints);
    for (size_t i = 0; i < items.size(); ++i) {
        const kit::Hint &h = hints[i];
        if ((h.button != kit::Pad::Count && ui.Pressed(h.button)) || ui.HintPressed(h.id)) Activate(items[i], ctx);
    }
}

struct HomeTile {
    kit::TileSpec spec;
    const char *page = nullptr; // a core page to open
    bool play = false;
};

} // namespace

void pages::home(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    const kit::Palette &p = ui.theme.pal;
    const kit::Metrics &m = ui.theme.m;
    if (ctx.entered) g.game_version = SetupGameVersion();

    const bool present = rt_game_present() != 0;
    const char *gone = shell_files_gone();
    const bool ready = present && !gone;
    const SetupState setup = setup_state();
    const UpdateState update = update_state();
    const LastRun last = lastrun_state();
    const bool update_offered = update.phase == UPDATE_OFFER || update.phase == UPDATE_FETCHING || update.phase == UPDATE_READY ||
                                update.phase == UPDATE_PREPARING || update.phase == UPDATE_PREPARED;

    TopBar(ui, ctx, update_offered ? update.tag : nullptr);
    Shortcuts(ui, ctx);

    // ---- the tiles: always the same three (the update on offer is the top bar's, What's new the dock's)
    std::vector<HomeTile> tiles;
    {
        HomeTile t;
        t.spec.id = "home.play", t.spec.title = menu_text(UI_LAUNCH_PLAY), t.spec.icon = "play", t.spec.seed = "#0";
        const char *name = launcher_player_name();
        t.spec.subtitle = name ? name : "";
        if (ready) t.spec.badge = menu_text(UI_HOME_READY);
        t.spec.is_default = true;
        t.play = true;
        tiles.push_back(t);
    }
    {
        HomeTile t;
        t.spec.id = "home.getmods", t.spec.title = menu_text(UI_HOME_GET_MODS), t.spec.subtitle = "GameBanana";
        t.spec.icon = "package", t.spec.seed = "#1";
        t.page = "get_mods";
        tiles.push_back(t);
    }
    {
        HomeTile t;
        t.spec.id = "home.files", t.spec.title = menu_text(UI_LAUNCH_FILES), t.spec.icon = ready ? "check" : "folder", t.spec.seed = "#3";
        t.spec.footer = menu_text(ready ? UI_HOME_READY : present ? UI_HOME_ATTENTION : UI_LAUNCH_SETUP);
        if (setup.running && setup.total > 0) t.spec.progress = static_cast<float>(setup.progress) / static_cast<float>(setup.total);
        t.page = "setup";
        tiles.push_back(t);
    }
    // the row fits the stage: the tiles narrow (to 300), then the last ones go
    const float room = ui.W() - 2 * 110, gap = m.tile_gap;
    const auto fits = [&](float w) { return static_cast<float>(tiles.size()) * (w + gap) <= room; };
    float tile_w = m.tile;
    if (!fits(tile_w)) tile_w = std::max(300.0f, room / static_cast<float>(tiles.size()) - gap);
    while (tiles.size() > 1 && !fits(tile_w)) tiles.pop_back();

    const float pitch = tile_w + gap, tiles_y = m.top_bar + 76 + 26;
    const float tiles_x = (ui.W() - static_cast<float>(tiles.size()) * pitch) / 2 + gap / 2;
    ui.BeginGroup("home.tiles");
    for (size_t i = 0; i < tiles.size(); ++i) {
        HomeTile &t = tiles[i];
        t.spec.width = tile_w;
        const float x = tiles_x + static_cast<float>(i) * pitch;
        // the focused tile's title above it, in the accent
        if (t.spec.enabled && ui.Focused(t.spec.id)) {
            float tx = x + 4;
            const float ty = tiles_y - 26 - 54;
            if (!t.spec.icon.empty()) {
                ui.Icon(t.spec.icon, tx, ty + 6, 36, p.accent, 2.2f);
                tx += 36 + 12;
            }
            ui.TextFit(Weight::Regular, 36, tx, ty, p.accent, t.spec.title, ui.W() - tx - m.margin);
        }
        if (!ui.Tile(t.spec, x, tiles_y).activated) continue;
        if (t.play) ctx.play(ctx.self);
        else if (t.page) ctx.open(ctx.self, t.page);
    }
    ui.EndGroup();

    // ---- the state line: what stands between the player and the game, or that nothing does
    std::string status;
    uint32_t tone = p.good, text_colour = p.good;
    const char *status_page = "setup";
    bool problem = true;
    if (setup.running) {
        status = menu_text(UI_LAUNCH_SETUP);
        tone = 0, text_colour = p.text_muted;
    } else if (gone) {
        status = menu_text(UI_LAUNCH_FILES_GONE);
        tone = text_colour = p.bad;
    } else if (!present) {
        status = menu_text(UI_LAUNCH_FILES_MISSING);
        tone = p.warn, text_colour = p.text;
    } else if (shell_gpu_bad()) {
        status = menu_text(UI_LAUNCH_GPU_NONE);
        tone = p.warn, text_colour = p.text;
    } else if (last.kind != LASTRUN_NONE) {
        status = last.kind == LASTRUN_KNOWN   ? Fmt(menu_text(UI_LAUNCH_LASTRUN_KNOWN), last.issue)
                 : last.kind == LASTRUN_FIXED ? Fmt(menu_text(UI_LAUNCH_LASTRUN_FIXED), last.tag)
                                              : std::string(menu_text(UI_LAUNCH_LASTRUN_CRASH));
        tone = p.warn, text_colour = p.text;
        status_page = "tools";
    } else {
        status = g.game_version.empty() ? std::string(menu_text(UI_LAUNCH_FILES_READY)) : Fmt(menu_text(UI_LAUNCH_FILES_READY_AS), g.game_version.c_str());
        problem = false;
    }
    const float tiles_bottom = tiles_y + m.tile + 26, dock_h = m.dock_button + 2 * m.dock_pad_y;
    const float bottom = r.y + r.h, spare = std::max(0.0f, bottom - tiles_bottom - 50 - dock_h);
    const float status_cy = tiles_bottom + spare * 0.5f / 3.3f + 25, dock_y = status_cy + 25 + spare * 0.65f / 3.3f;
    {
        const float em = 27, max_text = std::min(1400.0f, ui.W() - 2 * m.margin - 120);
        const float tw = std::min(max_text, ui.TextWidth(Weight::SemiBold, em, status));
        const float w = 18 + 30 + 14 + tw + (problem ? 8 + 26 : 0) + 18, x0 = (ui.W() - w) / 2, h = 62;
        if (ui.Focused("home.status")) ui.FocusRing(x0, status_cy - h / 2, x0 + w, status_cy + h / 2, m.radius_control, p.focus_fill, m.ring);
        if (tone) ui.Disc(x0 + 18 + 15, status_cy + 1, 8, tone);
        else ui.Spinner(x0 + 18 + 15, status_cy, 30);
        ui.TextFit(Weight::SemiBold, em, x0 + 18 + 30 + 14, status_cy - em * kit::kLine / 2, text_colour, status, tw);
        if (problem) ui.Icon("chevronRight", x0 + w - 18 - 26, status_cy - 12, 26, p.text_muted, 2.4f);
        if (ui.Stop("home.status", kit::Rect{x0, status_cy - h / 2, x0 + w, status_cy + h / 2}).activated) ctx.open(ctx.self, status_page);
    }

    // ---- the dock
    const std::vector<UiReg> icons = HomeItems(MKW_UI_HOME_DOCK);
    const bool full = shell_fullscreen(-1) != 0;
    std::vector<kit::DockSpec> dock;
    std::vector<const char *> dock_page; // a core page, "" for an action of its own
    const auto add = [&](const char *id, const char *icon, const std::string &label, uint32_t tint, const char *page) -> kit::DockSpec & {
        kit::DockSpec d;
        d.id = id, d.icon = icon, d.label = label, d.tint = tint;
        dock.push_back(d);
        dock_page.push_back(page);
        return dock.back();
    };
    {
        kit::DockSpec &d = add("home.dock.play", "fill.play", menu_text(UI_LAUNCH_PLAY), p.on_accent, "");
        d.solid = true, d.fill = p.accent;
    }
    const size_t first_icon = dock.size();
    for (const UiReg &item : icons) {
        if (dock.size() >= 12) break;
        const std::string icon = shell::NamedIcon(item.icon_kind, item.icon);
        kit::DockSpec d;
        d.id = ItemId("home.dock:", item), d.icon = icon.empty() ? "star" : icon, d.label = item.title, d.tint = kit::kTintOrange;
        d.art = ItemArt(item);
        d.dot = item.badge == MKW_UI_BADGE_DOT; // a count shows as the count
        d.badge = BadgeText(item.badge);
        d.badge_colour = item.tone == MKW_UI_TONE_WARN ? p.warn : item.tone == MKW_UI_TONE_ERROR ? p.bad : item.tone == MKW_UI_TONE_OK ? p.good : 0;
        d.enabled = !(item.flags & MKW_UI_DISABLED);
        dock.push_back(d);
        dock_page.push_back("");
    }
    const size_t after_icons = dock.size();
    add("home.dock.mods", "package", menu_text(UI_LAUNCH_MODS), kit::kTintMods, "mods");
    add("home.dock.settings", "settings", menu_text(UI_LAUNCH_SETTINGS), 0, "settings");
    add("home.dock.news", "bell", menu_text(UI_LAUNCH_WHATS_NEW), 0, "whats_new").dot = update_offered;
    add("home.dock.tools", "program", menu_text(UI_LAUNCH_TOOLS), 0, "tools");
    const size_t fullscreen_at = dock.size();
    add("home.dock.fullscreen", full ? "window" : "fullscreen", menu_text(full ? UI_HOME_WINDOW : UI_MENU_FULLSCREEN), kit::kTintFullscreen, "");
    const size_t quit_at = dock.size();
    add("home.dock.quit", "power", menu_text(UI_LAUNCH_QUIT), 0, "");
    const int pressed = ui.Dock("home.dock", dock, ui.W() / 2, dock_y);
    if (pressed >= 0) {
        const size_t at = static_cast<size_t>(pressed);
        if (at == 0) ctx.play(ctx.self);
        else if (at >= first_icon && at < after_icons) Activate(icons[at - first_icon], ctx);
        else if (at == fullscreen_at) shell_fullscreen(full ? 0 : 1);
        else if (at == quit_at) ctx.quit(ctx.self);
        else ctx.open(ctx.self, dock_page[at]);
    }
}
