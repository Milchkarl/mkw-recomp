// The UI kit's gallery (kit_gallery.h): one page per family of widgets, each widget in the states worth looking at.
// After MKWMP's launcher/src/Mkwmp.App/Views/Dev/GalleryPage.xaml (github.com/anarqz/mkwmp, commit 77bbef6), released
// under MIT in this repo by its author.
#include "kit_gallery.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include "kit_icons.h"

using namespace kit;

namespace {

const char *const kPages[] = {"controls", "rows", "home", "sidebar", "modal", "choice", "keyboard", "keypad", "toasts", "icons", "pads", "glyphs"};

void Hints(Ui &ui) { ui.HintBar({{Pad::Y, "Gallery"}, {Pad::Back, ui.strings.back}, {Pad::Accept, ui.strings.ok}}); }

void Label(Ui &ui, float x, float y, const std::string &text) { ui.Text(Weight::Regular, ui.theme.type.small, x, y, ui.theme.pal.text_muted, text); }

// Buttons of every kind, the switch, the spinner, the focus ring alone, the type scale.
void PageControls(Ui &ui) {
    const Palette &p = ui.theme.pal;
    ui.PageHeader("star", "Controls");
    const float x0 = 120;
    float y = 160;
    Label(ui, x0, y, "Button kinds: outline, primary, secondary, ghost, danger; with an icon; disabled");
    y += 40;
    float x = x0;
    const struct {
        const char *id, *label;
        ButtonKind kind;
    } kinds[] = {{"b.outline", "Outline", ButtonKind::Outline}, {"b.primary", "Primary", ButtonKind::Primary}, {"b.secondary", "Secondary", ButtonKind::Secondary},
                 {"b.ghost", "Ghost", ButtonKind::Ghost}, {"b.danger", "Danger", ButtonKind::Danger}};
    for (const auto &k : kinds) {
        ButtonSpec b;
        b.id = k.id;
        b.label = k.label;
        b.kind = k.kind;
        x += ui.Button(b, x, y).w + 28;
    }
    y += 88 + 36;
    x = x0;
    ButtonSpec icon;
    icon.id = "b.icon";
    icon.icon = "download";
    icon.label = "With an icon";
    x += ui.Button(icon, x, y).w + 28;
    ButtonSpec focus;
    focus.id = "b.focus";
    focus.label = "Focused";
    focus.kind = ButtonKind::Primary;
    x += ui.Button(focus, x, y).w + 28;
    ButtonSpec off;
    off.id = "b.off";
    off.label = "Disabled";
    off.enabled = false;
    x += ui.Button(off, x, y).w + 28;
    ButtonSpec small;
    small.id = "b.small";
    small.label = "Compact";
    small.height = 62;
    small.min_width = 0;
    small.pad = 28;
    small.em = 24;
    ui.Button(small, x, y + 13);
    y += 88 + 48;

    Label(ui, x0, y, "Switch off and on, spinner, the focus ring on a card, a round one and a tile's");
    y += 56;
    ui.Switch("sw.off", x0, y + 21, false);
    ui.Switch("sw.on", x0 + 110, y + 21, true);
    ui.Spinner(x0 + 260, y + 21);
    ui.FocusRing(x0 + 340, y - 20, x0 + 640, y + 62, ui.theme.m.radius_control, p.focus_fill);
    ui.FocusRing(x0 + 700, y - 31, x0 + 804, y + 73, 60, p.focus_fill);
    ui.FocusRing(x0 + 870, y - 31, x0 + 1070, y + 73, ui.theme.m.radius_ring_tile, 0, ui.theme.m.ring_tile);
    y += 120;

    y += ui.Section("Type scale", x0, y, ui.W() - 120, 0) + 18;
    const TypeScale &t = ui.theme.type;
    ui.Text(Weight::ExtraBold, t.display, x0, y, p.text, "Display 56");
    ui.Text(Weight::SemiBold, t.title, x0 + 420, y + 12, p.text, "Title 42");
    ui.Text(Weight::SemiBold, t.heading, x0 + 700, y + 20, p.accent, "Heading 34");
    ui.Text(Weight::Regular, t.body, x0 + 960, y + 24, p.text, "Body 30");
    ui.Text(Weight::Regular, t.caption, x0 + 1160, y + 30, p.text_muted, "Caption 25");
    ui.Text(Weight::Regular, t.small, x0 + 1380, y + 34, p.text_muted, "Small 21");
    y += 100;
    ui.TextWrap(Weight::Regular, t.body, x0, y, p.text,
                "Wrapped body text keeps to its column and breaks at word ends; a line of Nunito is 1.364 em high. "
                "\xC3\x81rv\xC3\xADzt\xC5\xB1r\xC5\x91 t\xC3\xBCk\xC3\xB6rf\xC3\xBAr\xC3\xB3g\xC3\xA9p, \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82.",
                900, t.body_line);
    ui.TextFit(Weight::Regular, t.body, x0 + 980, y, p.text_muted, "A single line that is too long for its box is cut with an ellipsis", 620);
    // status colours never stand alone: an icon and a word with each
    const struct {
        const char *icon, *text;
        uint32_t colour;
    } tones[] = {{"check", "Good", p.good}, {"warning", "Warning", p.warn}, {"error", "Bad", p.bad}};
    x = x0 + 980;
    for (const auto &tone : tones) {
        ui.Icon(tone.icon, x, y + 56, 34, tone.colour, 2.4f);
        ui.Text(Weight::SemiBold, 27, x + 44, y + 56, tone.colour, tone.text);
        x += 200;
    }
    Hints(ui);
}

// Every row kind, in a scroll viewer.
void PageRows(Ui &ui, KitGallery &g) {
    const Palette &p = ui.theme.pal;
    ui.PageHeader("settings", "Rows");
    const float x0 = 160, x1 = ui.W() - 160, top = ui.theme.m.header, bottom = ui.H() - ui.theme.m.hint_bar;
    const float off = ui.BeginScroll("gallery.rows", Rect{x0 - 40, top, x1 + 40, bottom});
    float y = top - off;
    y += ui.Section("Rows", x0, y, x1, 30) + 8;
    RowSpec toggle;
    toggle.id = "r.toggle";
    toggle.label = "Toggle, on";
    toggle.captions.push_back({"A caption under the row says what off means.", 0});
    y += ui.ToggleRow(toggle, &g.toggle_on, x0, y, x1).h;
    RowSpec toggle2;
    toggle2.id = "r.toggle2";
    toggle2.label = "Toggle, off, changed from its default";
    toggle2.dot = true;
    y += ui.ToggleRow(toggle2, &g.toggle_off, x0, y, x1).h;
    RowSpec choice;
    choice.id = "r.choice";
    choice.icon = "globe";
    choice.label = "Choice";
    y += ui.ChoiceRow(choice, {"Low", "Normal", "High", "Higher"}, &g.choice, x0, y, x1).h;
    RangeSpec range;
    range.id = "r.range";
    range.label = "Range";
    range.unit = " %";
    range.step = 5;
    y += ui.RangeRow(range, &g.volume, x0, y, x1).h;
    RangeSpec fine;
    fine.id = "r.range2";
    fine.label = "Range with a small step";
    fine.min = 0.5f;
    fine.max = 3;
    fine.step = 0.1f;
    fine.unit = "x";
    y += ui.RangeRow(fine, &g.speed, x0, y, x1).h;
    TextSpec text;
    text.id = "r.text";
    text.label = "Text";
    text.placeholder = "Type a name";
    text.charset = Charset::Gamertag;
    text.max_length = 16;
    y += ui.TextRow(text, &g.name, x0, y, x1).h;
    TextSpec blank;
    blank.id = "r.text2";
    blank.label = "Text, empty";
    blank.placeholder = "Placeholder";
    y += ui.TextRow(blank, &g.empty, x0, y, x1).h;
    RowSpec value;
    value.id = "r.value";
    value.label = "Value";
    value.value = "0.1.20";
    value.kind = RowKind::Value;
    value.stop = false;
    y += ui.Row(value, x0, y, x1).h;
    RowSpec action;
    action.id = "r.action";
    action.icon = "refresh";
    action.label = "Action";
    y += ui.ActionRow(action, x0, y, x1).h;
    RowSpec danger;
    danger.id = "r.danger";
    danger.icon = "trash";
    danger.label = "Destructive action";
    danger.destructive = true;
    y += ui.ActionRow(danger, x0, y, x1).h;
    RowSpec disabled;
    disabled.id = "r.disabled";
    disabled.label = "Disabled";
    disabled.kind = RowKind::Chevron;
    disabled.value = "Locked";
    disabled.enabled = false;
    disabled.captions.push_back({"Why it cannot be changed, in the warning colour.", p.warn});
    y += ui.Row(disabled, x0, y, x1).h;
    y += ui.Section("Bindings", x0, y, x1) + 8;
    BindSpec bind;
    bind.id = "r.bind";
    bind.label = "Accelerate";
    bind.cells[0] = "W";
    bind.cells[1] = "Up";
    bind.cells[2] = "A";
    y += ui.BindRow(bind, x0, y, x1).h;
    BindSpec capture;
    capture.id = "r.bind2";
    capture.label = "Use item";
    capture.cells[0] = "Press a key";
    capture.cells[1] = "";
    capture.cells[2] = "LB";
    capture.capturing = 0;
    capture.cell_enabled[1] = false;
    y += ui.BindRow(capture, x0, y, x1).h;
    BindSpec glyphs; // a mouse button for a key, the controller's button as its family draws it
    glyphs.id = "r.bind3";
    glyphs.label = "Drift";
    glyphs.cells[0] = "Shift";
    glyphs.glyphs[1] = Glyph::MouseRight;
    glyphs.glyphs[2] = Glyph::R2;
    y += ui.BindRow(glyphs, x0, y, x1).h;
    y += 20 + ui.Note("A note: a paragraph in the caption style, wrapped to the pane.", x0, y + 20, x1);
    ui.EndScroll(y + off - top + 40);
    Hints(ui);
}

// The home: four tiles and the dock.
void PageHome(Ui &ui) {
    const Palette &p = ui.theme.pal;
    const float tile = ui.theme.m.tile, pitch = tile + ui.theme.m.tile_gap;
    const float x0 = (ui.W() - 4 * pitch) / 2 + ui.theme.m.tile_gap / 2, y = 250;
    ui.Text(Weight::Regular, 36, x0 + 4, y - 80, p.accent, "Play");
    ui.BeginGroup("gallery.tiles");
    TileSpec play;
    play.id = "t.play";
    play.title = "Play";
    play.subtitle = "Start a race";
    play.icon = "play";
    play.seed = "#0";
    play.badge = "Ready";
    play.is_default = true;
    ui.Tile(play, x0, y);
    TileSpec mods;
    mods.id = "t.mods";
    mods.title = "Get Mods";
    mods.subtitle = "Tracks, karts and more, in two lines of subtitle";
    mods.icon = "package";
    mods.seed = "#1";
    ui.Tile(mods, x0 + pitch, y);
    TileSpec check;
    check.id = "t.check";
    check.title = "Ready to Play";
    check.icon = "check";
    check.seed = "#3";
    check.footer = "3 of 4 done";
    ui.Tile(check, x0 + 2 * pitch, y);
    TileSpec update;
    update.id = "t.update";
    update.title = "Update";
    update.subtitle = "Downloading";
    update.icon = "download";
    update.seed = "#6";
    update.badge = "New";
    update.alert = true;
    update.progress = 0.62f;
    ui.Tile(update, x0 + 3 * pitch, y);
    ui.EndGroup();

    ui.Disc(x0 + 12, y + tile + 74, 9, p.good);
    ui.Text(Weight::SemiBold, 27, x0 + 34, y + tile + 74 - 27 * kLine / 2, p.text, "Everything is ready");

    std::vector<DockSpec> dock(7);
    dock[0].id = "d.play", dock[0].icon = "fill.play", dock[0].label = "Play", dock[0].solid = true, dock[0].fill = p.accent, dock[0].tint = p.on_accent;
    dock[1].id = "d.full", dock[1].icon = "fullscreen", dock[1].label = "Full Screen", dock[1].tint = kTintFullscreen;
    dock[2].id = "d.mods", dock[2].icon = "package", dock[2].label = "Mods", dock[2].tint = kTintMods, dock[2].dot = true;
    dock[3].id = "d.set", dock[3].icon = "settings", dock[3].label = "Settings";
    dock[4].id = "d.menu", dock[4].icon = "menu", dock[4].label = "Game Menu", dock[4].tint = kTintMenu, dock[4].enabled = false;
    dock[5].id = "d.quit", dock[5].icon = "exit", dock[5].label = "Quit Game", dock[5].tint = kTintQuit;
    dock[6].id = "d.power", dock[6].icon = "power", dock[6].label = "Power";
    ui.Dock("gallery.dock", dock, ui.W() / 2, 760);
    Hints(ui);
}

// A [sidebar | content] page.
void PageSidebar(Ui &ui, KitGallery &g) {
    ui.PageHeader("settings", "Settings");
    const float top = ui.theme.m.header, bottom = ui.H() - ui.theme.m.hint_bar, m = ui.theme.m.margin;
    const std::vector<SidebarItem> items = {
        {"profile", "Profile", "user", "", false, false},     {"screen", "Screen", "fullscreen", "Game Settings", false, false},
        {"graphics", "Graphics", "star", "", false, false},   {"sound", "Sound", "volume", "", false, false},
        {"controls", "Controls", "gamepad", "", false, false}, {"appearance", "Appearance", "sun", "", true, false},
        {"locked", "Locked", "shield", "", false, true},      {"about", "About", "info", "", false, false},
    };
    const int picked = ui.Sidebar("gallery.side", items, g.sidebar, Rect{m, top, m + ui.theme.m.sidebar, bottom});
    if (picked >= 0) g.sidebar = picked;
    const float x0 = m + ui.theme.m.sidebar + 1.5f + 62, x1 = ui.W() - m - 60;
    ui.BeginGroup("gallery.pane");
    float y = top;
    const int at = std::clamp(g.sidebar, 0, static_cast<int>(items.size()) - 1);
    y += ui.Section(items[static_cast<size_t>(at)].title, x0, y, x1, 30) + 8;
    RowSpec a;
    a.id = "s.toggle";
    a.label = "A setting of this page";
    y += ui.ToggleRow(a, &g.toggle_on, x0, y, x1).h;
    RowSpec b;
    b.id = "s.choice";
    b.label = "Contrast";
    y += ui.ChoiceRow(b, {"Low", "Normal", "High", "Higher"}, &g.choice, x0, y, x1).h;
    RangeSpec c;
    c.id = "s.range";
    c.label = "Volume";
    c.unit = " %";
    y += ui.RangeRow(c, &g.volume, x0, y, x1).h;
    ui.EndGroup();
    Hints(ui);
}

void Backdrop(Ui &ui, const char *title) { // something under a layer, to see the scrim over it
    ui.PageHeader("info", title);
    RowSpec r;
    r.id = "under.row";
    r.label = "A row of the page under the layer";
    r.kind = RowKind::Chevron;
    r.value = "Dimmed";
    ui.Row(r, 160, 200, ui.W() - 160);
    Hints(ui);
}

void PageIcons(Ui &ui) {
    const Palette &p = ui.theme.pal;
    ui.PageHeader("star", "Icons");
    const int columns = 10, n = IconCount();
    const float x0 = 110, pitch_x = (ui.W() - 2 * x0) / columns, pitch_y = 112;
    for (int i = 0; i < n; ++i) {
        const float x = x0 + static_cast<float>(i % columns) * pitch_x, y = 158 + static_cast<float>(i / columns) * pitch_y;
        const std::string name = IconName(i);
        if (name.rfind("fill.", 0) == 0) ui.IconFill(name, x + 8, y, 56, p.text, p.background);
        else ui.Icon(name, x + 8, y, 56, p.text, 1.8f);
        ui.TextFit(Weight::Regular, ui.theme.type.small, x, y + 62, p.text_muted, name, pitch_x - 12);
    }
    Hints(ui);
}

// Every controller's picture: the line drawing at 256, 96 and 48 units, the solid one of the hint bar with its dot;
// in the last cell the marks (player, battery, connected) and the face buttons in their usual colours.
void PagePads(Ui &ui) {
    const Palette &p = ui.theme.pal;
    ui.PageHeader("gamepad", "Controllers");
    const int columns = 6, n = static_cast<int>(PadFamily::Count);
    const float x0 = 90, pitch_x = (ui.W() - 2 * x0) / columns, pitch_y = 405, top = 136;
    for (int i = 0; i < n; ++i) {
        const PadFamily family = static_cast<PadFamily>(i);
        const float cx = x0 + (static_cast<float>(i % columns) + 0.5f) * pitch_x, y = top + static_cast<float>(i / columns) * pitch_y;
        ui.PadPicture(family, cx - 128, y, 256);
        ui.PadPicture(family, cx - 121, y + 250, 96);
        ui.PadPicture(family, cx - 9, y + 274, 48);
        PadPictureOptions solid;
        solid.solid = true;
        solid.connected = true;
        ui.PadPicture(family, cx + 55, y + 265, 66, solid);
        const std::string name = PadFamilyName(family);
        ui.Text(Weight::Regular, ui.theme.type.small, cx - ui.TextWidth(Weight::Regular, ui.theme.type.small, name) / 2, y + 356, p.text_muted, name);
    }
    // the marks
    const float cx = x0 + (static_cast<float>(n % columns) + 0.5f) * pitch_x, y = top + static_cast<float>(n / columns) * pitch_y;
    PadPictureOptions marks;
    marks.connected = true;
    marks.player = 2;
    marks.battery = 0.8f;
    ui.PadPicture(PadFamily::Xbox, cx - 132, y, 128, marks);
    marks.player = 3;
    marks.battery = 0.3f;
    marks.charging = true;
    ui.PadPicture(PadFamily::PS5, cx + 4, y, 128, marks);
    marks.player = 1;
    marks.battery = 0.1f;
    marks.charging = false;
    marks.solid = true;
    ui.PadPicture(PadFamily::SwitchPro, cx - 116, y + 132, 96, marks);
    marks.solid = false;
    marks.player = 4;
    marks.connected = false;
    marks.battery = 1;
    ui.PadPicture(PadFamily::JoyConPair, cx + 20, y + 132, 96, marks);
    const bool keep = ui.glyph_colours;
    ui.glyph_colours = true;
    float gy = y + 262;
    for (PadFamily family : {PadFamily::Xbox, PadFamily::PS5}) {
        float gx = cx - 132;
        for (Glyph g : {Glyph::South, Glyph::East, Glyph::West, Glyph::North}) gx += ui.ButtonGlyph(family, g, gx, gy, 42) + 8;
        gy += 50;
    }
    ui.glyph_colours = keep;
    Label(ui, cx - 132, y + 356, "Marks; usual colours");
    // this page's bar as a Switch controller's: its picture, and A on the right-hand button
    const PadFamily family = ui.Family();
    const FaceLayout layout = ui.Layout();
    ui.SetPadFamily(PadFamily::SwitchPro);
    Hints(ui);
    ui.SetPadFamily(family, layout);
}

// Every family's glyphs, a row each; then a hint bar as a PlayStation controller's.
void PageGlyphs(Ui &ui) {
    const Palette &p = ui.theme.pal;
    ui.PageHeader("gamepad", "Button glyphs");
    const float x0 = 88, gap = 7, pitch = 62;
    float y = 172;
    for (int i = 0; i < static_cast<int>(PadFamily::Count); ++i, y += pitch) {
        const PadFamily family = static_cast<PadFamily>(i);
        ui.Text(Weight::Regular, ui.theme.type.small, x0, y - ui.theme.type.small * kLine / 2, p.text_muted, PadFamilyName(family));
        float x = x0 + 190;
        if (family == PadFamily::Keyboard) { // the keys of the roles, by the names the host gave; the mouse; a few keys
            for (int b = 0; b < static_cast<int>(Pad::Count); ++b)
                x += ui.ButtonGlyph(family, GlyphFor(static_cast<Pad>(b), ui.Layout()), x, y, 42, 1, ui.strings.key_names[b].c_str()) + gap;
            for (Glyph g : {Glyph::MouseLeft, Glyph::MouseRight, Glyph::MouseMiddle, Glyph::Mouse}) x += ui.ButtonGlyph(family, g, x, y, 42) + gap;
            for (const char *key : {"Space", "Shift", "Tab", "W"}) x += ui.ButtonGlyph(family, Glyph::South, x, y, 42, 1, key) + gap;
            for (Glyph g : {Glyph::Up, Glyph::Down, Glyph::Left, Glyph::Right}) x += ui.ButtonGlyph(family, g, x, y, 42) + gap;
            continue;
        }
        for (int g = static_cast<int>(Glyph::South); g <= static_cast<int>(Glyph::SR); ++g) x += ui.ButtonGlyph(family, static_cast<Glyph>(g), x, y, 42) + gap;
    }
    const PadFamily family = ui.Family();
    const FaceLayout layout = ui.Layout();
    ui.SetPadFamily(PadFamily::PS5);
    ui.HintBar({{Pad::LB, "Previous"}, {Pad::RB, "Next"}, {Pad::Select, "Sort"}, {Pad::Start, "Menu"}, {Pad::Y, "Search"}, {Pad::X, "Remove"}, {Pad::Back, ui.strings.back}, {Pad::Accept, ui.strings.ok}},
               ui.H() - 2 * ui.theme.m.hint_bar - 4);
    ui.SetPadFamily(family, layout);
    Hints(ui);
}

} // namespace
int kit_gallery_pages() { return static_cast<int>(std::size(kPages)); }

const char *kit_gallery_page_name(int page) { return page >= 0 && page < kit_gallery_pages() ? kPages[page] : ""; }

void kit_gallery_draw(KitUi *ui_ptr, KitGallery *gallery) {
    if (!ui_ptr || !gallery || !ui_ptr->DrawList()) return;
    Ui &ui = *ui_ptr;
    KitGallery &g = *gallery;
    g.page = std::clamp(g.page, 0, kit_gallery_pages() - 1);
    const bool opening = g.opened != g.page;
    if (opening) { // what the last page left up goes
        ui.CloseModal("gallery.confirm");
        ui.CloseModal("gallery.choice");
        ui.CloseKeyboard();
        ui.toasts.Clear();
    }
    ui.RectFill(0, 0, ui.W(), ui.H(), ui.theme.pal.background);
    const std::string name = kPages[g.page];
    std::string focus;
    if (name == "controls") {
        PageControls(ui);
        focus = "b.focus";
    } else if (name == "rows") {
        PageRows(ui, g);
        focus = "r.toggle";
    } else if (name == "home") {
        PageHome(ui);
        focus = "t.play";
    } else if (name == "sidebar") {
        PageSidebar(ui, g);
        focus = "s.toggle";
    } else if (name == "icons") {
        PageIcons(ui);
    } else if (name == "pads") {
        PagePads(ui);
    } else if (name == "glyphs") {
        PageGlyphs(ui);
    } else if (name == "modal") {
        Backdrop(ui, "Modal");
        if (opening) {
            ModalSpec m;
            m.id = "gallery.confirm";
            m.title = "Quit the game?";
            m.body = "The race in progress is lost. The body of a modal wraps to its card and scrolls when it is longer than the screen allows.";
            m.paras.push_back({"A paragraph in the warning tone.", ModalPara::Warning});
            m.actions.push_back({"Quit Game", ButtonKind::Danger, true, "What the button does, under it."});
            m.actions.push_back({"Not Available", ButtonKind::Outline, false, ""});
            m.bottom = ui.strings.cancel;
            ui.OpenModal(m);
        }
    } else if (name == "choice") {
        Backdrop(ui, "Choice");
        if (opening) {
            ModalSpec m;
            m.id = "gallery.choice";
            m.title = "Contrast";
            m.body = "How far cards and lines stand from the background.";
            m.choices = {{"Low", "", false}, {"Normal", "The palette as designed.", true}, {"High", "", false}, {"Higher", "", false}};
            m.bottom = ui.strings.cancel;
            ui.OpenModal(m);
        }
    } else if (name == "keyboard") {
        Backdrop(ui, "Keyboard");
        if (opening) {
            KeyboardSpec k;
            k.owner = "gallery.keyboard";
            k.title = "Name";
            k.rule = "Letters, digits, _ and -";
            k.text = "Player";
            k.charset = Charset::Gamertag;
            k.max_length = 16;
            ui.OpenKeyboard(k);
        }
    } else if (name == "keypad") { // digits alone: the number pad
        Backdrop(ui, "Keypad");
        if (opening) {
            KeyboardSpec k;
            k.owner = "gallery.keypad";
            k.title = "Enter a number";
            k.rule = "4 to 6 digits";
            k.text = "1234";
            k.charset = Charset::Digits;
            k.max_length = 6;
            k.min_length = 4;
            ui.OpenKeyboard(k);
        }
    } else if (name == "toasts") {
        Backdrop(ui, "Toasts");
        if (opening) {
            const uint32_t stay = 600000;
            ui.Toast({"gallery.info", "Information", "A toast with a body that wraps onto a second line when it is long enough.", "", ToastKind::Info, stay});
            ui.Toast({"gallery.good", "Saved", "", "", ToastKind::Success, stay});
            ui.Toast({"gallery.warn", "Controller disconnected", "Player 2", "gamepad", ToastKind::Warning, stay});
            ui.Toast({"gallery.bad", "Could not save", "The disk is full.", "", ToastKind::Error, stay});
            ui.Toast({"gallery.update", "Update ready", "Restart to install it.", "", ToastKind::Update, stay});
        }
    }
    if (opening) {
        const std::string &want = g.focus.empty() ? focus : g.focus;
        if (!want.empty()) ui.SetFocus(want);
        g.opened = g.page;
    }
}

void kit_gallery_frame(KitUi *ui, KitGallery *gallery, ImDrawList *dl, float pixel_w, float pixel_h, const kit::Input &input) {
    if (!ui || !gallery || !dl) return;
    ui->BeginFrame(dl, pixel_w, pixel_h, input);
    kit_gallery_draw(ui, gallery);
    ui->EndFrame();
}
