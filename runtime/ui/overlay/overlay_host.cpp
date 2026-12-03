// The native in-game overlay's host (overlay.h): what the menu's frame (ui/menu/menu.cpp) calls where it would lay
// out the classic menu. It owns nothing of the frame: the Dear ImGui context, its Vulkan back end, the HDR composition
// and the open state with the game's idle pad are the menu's. Here: the kit's fonts in the menu's atlas, the theme
// from the settings, the input as one kit::Input a frame (the keyboard, the mouse and a finger from the window's
// events through the start screen's InputMap; the controller from the game's own input, by its layout), the view
// (overlay_view.h) drawn on the context's background list, under the performance overlay and the notices, the mods'
// toasts drawn whether the overlay is open or not, and the game's own text entry (overlay_entry.h): when the game asks
// for text (nn::swkbd, waiting in ui/menu/text_entry.h) the kit's number pad or keyboard goes up over everything
// here, the overlay open or not, with all of the input, and its answer wakes the game's thread.
//
// Threads: everything on the present thread under the present lock, but overlay_sdl_event (the window thread), which
// only hands the event to the InputMap under a lock of its own.
#include <SDL3/SDL.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "imgui.h"
#include "kit.h"
#include "overlay.h"
#include "overlay_entry.h"
#include "overlay_view.h"
#include "pages_env.h"
#include "pages_layout.h"
#include "registry.h"
#include "shell.h"
#include "shell_feed.h"
#include "shell_input.h"
#include "shell_look.h"
#include "shell_modpage.h"
#include "ui/launcher/mods.h"
#include "ui/menu/menu_look.h"
#include "ui/menu/text_entry.h"

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
#include "input.h"
#include "input_map.h"
#include "ui_ext.h"
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern const char rt_port_version[];
int rt_game_version(void);
int rt_from_start_screen(void); // core/boot/main.c: a start screen started this game (Close game goes back to it)
}

namespace {

using kit::Bit;
using kit::Pad;

// The kit's bakes are made at 1080 lines at most: a larger picture draws them scaled up. Every bake is in the menu's
// atlas, a texture of the game's GPU for as long as the game runs; at 1.5 it would be four times the memory.
constexpr float kMaxBake = 1.0f;
constexpr int kMaxAtlas = 4096; // with a system font merged in: past this, without it

struct Host {
    std::atomic<int> native{-1};          // shell_native(), asked once (the window thread reads it)
    bool warm = false;                    // the frame that makes the fonts at the start has been asked for
    kit::FontSet *fonts = nullptr;
    shell::MenuFonts keep;
    std::unique_ptr<kit::Ui> ui, toasts;  // the overlay's own, and the toasts' (it outlives every opening)
    std::unique_ptr<kit::Ui> entry_ui;    // the game's text entry's: only the kit's keyboard is drawn with it
    overlay::Entry entry;
    bool entry_up = false;                // a request of the game was waiting at the last frame
    unsigned entry_serial = 0;            // ... this one
    bool entry_showing = false;           // its sheet was on screen then (it slides away after the answer)
    std::unique_ptr<overlay::View> view;
    std::mutex input_lock;
    std::unique_ptr<shell::InputMap> input; // under input_lock
    uint32_t pad_held = 0;                // the controller's buttons at the last frame
    bool open_seen = false;               // the menu's state at the last frame
    bool showing = false;                 // the view drew something then
    size_t cards = 0;                     // toasts on screen then
    shell::ToastFeed feed;                // the registry's toasts as the toasts' cards
    shell::AskFeed questions;             // the registry's questions as the overlay's modal
    bool toast_grab = false;              // the pointer went down on a toast's card: its press is the toasts'
    unsigned theme_seen = ~0u, toast_theme_seen = ~0u, entry_theme_seen = ~0u;
    const char *text_lang = nullptr;      // the menu language the words were taken in
    float scale = 1;                      // pixels per stage unit at the last frame
} H;

bool Native() {
    int n = H.native.load(std::memory_order_relaxed);
    if (n < 0) H.native.store(n = shell_native() ? 1 : 0);
    return n == 1;
}

// ---- what the view asks
void Close() {
    if (menu_is_open()) menu_toggle(); // the menu's own close: the game's pad stays idle until every button is up
}
void Quit() { gfx_window_request_close(); } // as the classic "Quit game"
void ToStart() { gfx_window_request_to_start(); } // Close game: the same end, then the start screen again
void Restart() { gfx_window_request_restart(); } // Restart game: the same end, then the game again

std::vector<overlay::ModLine> Mods() {
    std::vector<overlay::ModLine> out;
    mods_refresh(pages::env::exe_dir().c_str());
    for (int pass = 0; pass < 2; ++pass) // the ones that are on first
        for (int i = 0; i < mods_count(); ++i) {
            const Mod *m = mods_at(i);
            if (!m || (m->enabled != 0) != (pass == 0)) continue;
            overlay::ModLine line;
            line.folder = m->name, line.title = m->title, line.on = m->enabled != 0;
            out.push_back(std::move(line));
        }
    return out;
}

std::string Status() { return cfg_last_save_ok() ? std::string() : std::string(menu_text(UI_MENU_SAVE_FAILED)); }

std::string Profile() {
    char name[128];
    ui_ext_profile_name(name, sizeof name);
    return name;
}

ImTextureID Texture(uint32_t handle) { return static_cast<ImTextureID>(plugins_overlay_texture_id(handle)); }

// ---- the look
void Words() {
    const char *lang = menu_lang();
    if (lang == H.text_lang) return;
    H.text_lang = lang;
    kit::Strings &s = H.ui->strings;
    s.ok = menu_text(UI_KEYPAD_OK);
    s.back = menu_text(UI_LAUNCH_BACK);
    s.cancel = menu_text(UI_LAUNCH_CANCEL);
    overlay::Text &t = H.view->text;
    t.game = menu_text(UI_OVERLAY_GAME);
    t.settings = menu_text(UI_LAUNCH_SETTINGS);
    t.mods = menu_text(UI_LAUNCH_MODS);
    t.back_to_game = menu_text(UI_OVERLAY_BACK_TO_GAME);
    t.in_game = menu_text(UI_OVERLAY_IN_GAME);
    t.resume = menu_text(UI_MENU_CONTINUE);
    t.quit = menu_text(UI_MENU_QUIT);
    t.quit_body = menu_text(UI_OVERLAY_QUIT_BODY);
    t.close_game = menu_text(UI_OVERLAY_CLOSE_GAME);
    t.quit_app = menu_text(UI_OVERLAY_QUIT_APP);
    t.restart = menu_text(UI_MENU_RESTART);
    t.restart_body = menu_text(UI_OVERLAY_RESTART_BODY);
    t.mods_note = menu_text(UI_OVERLAY_MODS_NOTE);
    t.mods_none = menu_text(UI_MODS_FILTER_NONE);
    t.on = menu_text(UI_MENU_ON);
    t.off = menu_text(UI_MENU_OFF);
    const int gv = rt_game_version();
    t.version = pages::lay::fmt(menu_text(UI_MENU_VERSION), rt_port_version, pages::lay::fmt("%d.%d.%d", gv / 100, gv / 10 % 10, gv % 10).c_str());
}

// A new kit::Ui for the overlay: nothing of the last opening (a list of choices left open, the scroll, the focus).
void FreshUi() {
    H.ui.reset(new kit::Ui);
    H.ui->SetFonts(H.fonts);
    H.theme_seen = ~0u;
    H.text_lang = nullptr;
}

// The controller the glyphs are drawn for: the game's own (input.c), by what its face buttons say and the layout in
// effect (MKW_PAD_LAYOUT: with "nintendo" the east button is A and accepts).
void Glyphs(kit::Ui &ui) {
    const int layout = input_pad_layout();
    kit::PadFamily family = kit::PadFamily::Generic;
    switch (input_pad_label(PAD_EAST)) {
    case PAD_LABEL_A: family = kit::PadFamily::SwitchPro; break;
    case PAD_LABEL_CIRCLE: family = kit::PadFamily::PS5; break;
    case PAD_LABEL_B: family = kit::PadFamily::Xbox; break;
    default: break;
    }
    ui.SetPadFamily(family, layout == PAD_LAYOUT_NINTENDO ? kit::FaceLayout::EastAccepts : kit::FaceLayout::SouthAccepts);
}

// A mod's tab of the classic menu (MkwPluginApi.settings_tab, drawn with Dear ImGui's own widgets inside the Settings
// page: pages/settings.cpp Embedded) in the theme's colours instead of the menu's dark ones, which do not read on a
// light page. Returns how many colours to pop.
int PushWidgetColours(const kit::Palette &p) {
    const struct {
        ImGuiCol slot;
        uint32_t colour;
    } colours[] = {
        {ImGuiCol_Text, p.text},           {ImGuiCol_TextDisabled, p.text_muted},  {ImGuiCol_FrameBg, p.surface},
        {ImGuiCol_FrameBgHovered, p.surface_alt}, {ImGuiCol_FrameBgActive, p.surface_alt}, {ImGuiCol_Button, p.surface},
        {ImGuiCol_ButtonHovered, p.accent_soft},  {ImGuiCol_ButtonActive, p.accent_soft},  {ImGuiCol_Header, p.accent_soft},
        {ImGuiCol_HeaderHovered, p.accent_soft},  {ImGuiCol_HeaderActive, p.accent_soft},  {ImGuiCol_CheckMark, p.accent},
        {ImGuiCol_SliderGrab, p.accent},   {ImGuiCol_SliderGrabActive, p.accent},  {ImGuiCol_Separator, p.rule},
        {ImGuiCol_Border, p.outline},      {ImGuiCol_NavCursor, p.accent},         {ImGuiCol_PopupBg, p.modal},
        {ImGuiCol_ScrollbarGrab, p.track}, {ImGuiCol_ScrollbarGrabHovered, p.outline}, {ImGuiCol_ScrollbarGrabActive, p.outline},
    };
    for (const auto &c : colours) ImGui::PushStyleColor(c.slot, kit::Col(c.colour));
    return static_cast<int>(sizeof colours / sizeof *colours);
}

// ---- the input
// active: the overlay is open or the game's text entry is up (else nothing is pressed: the way back and the toasts);
// opened: it became so with this frame; typing: a keyboard of the kit is up, so keys are typed and are not buttons.
kit::Input TakeInput(bool active, bool opened, bool typing) {
    kit::Input in;
    in.now_ms = SDL_GetTicks();
    if (!active) return in;
    {
        std::lock_guard<std::mutex> lock(H.input_lock);
        if (opened || !H.input) H.input.reset(new shell::InputMap(false)); // nothing of before the opening
        in = H.input->Take(typing);
    }
    uint64_t b = 0;
    int32_t sticks[4] = {0, 0, 0, 0};
    int guide = 0;
    in.pad_present = input_pad_state(&b, sticks, &guide) != 0;
    static const struct {
        int bit;
        Pad role;
    } kButtons[] = {{B_A, Pad::Accept}, {B_B, Pad::Back}, {B_X, Pad::X},         {B_Y, Pad::Y},         {B_L, Pad::LB},      {B_R, Pad::RB},
                    {B_PLUS, Pad::Start}, {B_MINUS, Pad::Select}, {B_UP, Pad::Up}, {B_DOWN, Pad::Down}, {B_LEFT, Pad::Left}, {B_RIGHT, Pad::Right}};
    uint32_t held = 0;
    for (const auto &k : kButtons)
        if (b & (1ull << k.bit)) held |= Bit(k.role);
    // a button held when it opened (the shortcut's own) counts once it was let go and pressed again
    const uint32_t pressed = opened ? 0 : held & ~H.pad_held;
    H.pad_held = held;
    in.pressed |= pressed;
    in.held |= held;
    if (pressed) in.from_keyboard = false;
    const auto axis = [](int32_t v) { return std::fmax(-1.0f, std::fmin(1.0f, static_cast<float>(v) / 32767.0f)); };
    in.stick_x = axis(sticks[0]), in.stick_y = axis(sticks[1]);
    const float scroll = axis(sticks[3]);
    in.scroll_y = scroll * scroll > 0.04f ? scroll : 0; // a stick at rest is not at 0
    return in;
}

} // namespace

int overlay_wanted(void) {
    if (!Native()) return 0;
    if (!H.warm) return H.warm = true, 1; // once: the context, the back end and the fonts before a race needs them
    if (!H.fonts) return 0;
    return H.open_seen || H.showing || H.entry_showing || H.cards || H.feed.Showing() || ui_reg_version() != H.feed.Seen();
}

int overlay_switch(void) {
    if (text_entry_up() || H.entry_showing) return 0; // its keyboard is the native one's or the classic keypad
    const int running = Native() ? 1 : 0;
    if (!shell_switch_wanted(running)) return 0;
    H.native.store(!running);
    if (running) { // to the classic menu: the kit's fonts leave the atlas when the fonts are made again
        if (H.ui) H.ui->SetFonts(nullptr);
        if (H.toasts) H.toasts->SetFonts(nullptr);
        if (H.entry_ui) H.entry_ui->SetFonts(nullptr);
        kit::FreeFonts(H.fonts);
        H.fonts = nullptr;
        text_entry_native(0);
    }
    H.open_seen = H.showing = false; // the native one, when it comes, opens on its first page
    rt_log("overlay: the %s menu from now on", running ? "classic" : "native");
    return 1;
}

void overlay_fonts(float scale) {
    if (!Native()) return;
    ImFontAtlas *atlas = ImGui::GetIO().Fonts; // menu_look_fonts just cleared it and added the menu's font
    kit::FreeFonts(H.fonts);
    H.fonts = shell::AddMenuFonts(atlas, scale, true, &H.keep, kMaxBake);
    // built here, to know its size (the back end takes the pixels of an atlas that is built as they are)
    bool built = H.fonts && atlas->Build();
    if (built && H.keep.merged && (atlas->TexWidth > kMaxAtlas || atlas->TexHeight > kMaxAtlas)) {
        rt_log("overlay: the font atlas with the system's font is %d x %d: without it", atlas->TexWidth, atlas->TexHeight);
        kit::FreeFonts(H.fonts);
        menu_look_fonts(scale); // the atlas again, as the menu left it
        H.fonts = shell::AddMenuFonts(atlas, scale, false, &H.keep, kMaxBake);
        built = H.fonts && atlas->Build();
    }
    if (!built) { // (not seen: the menu's own font builds alone) the atlas as the menu left it, and the classic menu
        kit::FreeFonts(H.fonts);
        H.fonts = nullptr;
        menu_look_fonts(scale);
    }
    if (H.ui) H.ui->SetFonts(H.fonts);
    if (H.toasts) H.toasts->SetFonts(H.fonts);
    if (H.entry_ui) H.entry_ui->SetFonts(H.fonts);
    text_entry_native(H.fonts != nullptr); // with them the game's request for text has a keyboard (sdk/swkbd/swkbd_sdl.c)
    if (H.fonts) rt_log("overlay: fonts at %.2f for menu language %s, the menu's atlas is %d x %d", H.fonts->bake_scale, H.keep.lang, atlas->TexWidth, atlas->TexHeight);
    else rt_log("overlay: its fonts could not be made: the classic menu instead");
}

int overlay_frame(const MenuTarget *t, int open_now) {
    if (!Native() || !H.fonts) return 0;
    const bool open = open_now != 0;
    if (!H.view) {
        overlay::Services services;
        services.close = Close, services.quit = Quit, services.mods = Mods, services.status = Status, services.profile = Profile;
        services.texture = Texture;
        services.restart = Restart;
        if (rt_from_start_screen()) services.to_start = ToStart; // else there is no start screen to go back to
        H.view.reset(new overlay::View(services));
        pages::settings_in_game(true);
        FreshUi();
        H.toasts.reset(new kit::Ui);
        H.toasts->SetFonts(H.fonts);
        H.entry_ui.reset(new kit::Ui);
        H.entry_ui->SetFonts(H.fonts);
    }
    // The game asks for text (ui/menu/text_entry.h; its thread waits there): the entry is modal, as the console's
    // keyboard applet, so it gets all of this frame's input and the overlay under it and the toasts none.
    static TextEntryAsk asked; // (the present thread's alone; too large for a frame of its stack to be worth it)
    const bool entry = text_entry_pending(&asked) != 0;
    const bool entry_new = entry && (!H.entry_up || asked.serial != H.entry_serial);
    const bool opened = open && !H.open_seen;
    const float w = static_cast<float>(t->width), h = static_cast<float>(t->height);
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    kit::Input in = TakeInput(open || entry, opened || entry_new, entry || H.ui->KeyboardOpen());
    const uint64_t now = in.now_ms;
    kit::Input entry_in;
    entry_in.now_ms = now;
    if (entry) {
        entry_in = in;
        in = kit::Input();
        in.now_ms = now, in.pad_present = entry_in.pad_present;
    }
    // The toasts are a kit::Ui of their own, over the overlay: while it is open a press on a card that can be pressed
    // (mkw_ui.h MkwUiToast) and the button the card names are the toasts', not the page's under them. Closed, the
    // input is the game's and a toast is only shown.
    kit::Input toast_in;
    toast_in.now_ms = now;
    if (open && !entry) {
        toast_in.pad_present = in.pad_present, toast_in.from_keyboard = in.from_keyboard;
        toast_in.pointer_valid = in.pointer_valid, toast_in.pointer_x = in.pointer_x, toast_in.pointer_y = in.pointer_y;
        toast_in.pointer_touch = in.pointer_touch;
        if (in.pointer_pressed) H.toast_grab = H.toasts->OverToast(in.pointer_x, in.pointer_y);
        if (H.toast_grab) {
            toast_in.pointer_down = in.pointer_down, toast_in.pointer_pressed = in.pointer_pressed, toast_in.pointer_released = in.pointer_released;
            if (in.pointer_released || !in.pointer_down) H.toast_grab = in.pointer_pressed && !in.pointer_released;
            in.pointer_down = in.pointer_pressed = in.pointer_released = false;
        }
        if (H.toasts->PressableToast() && !H.ui->KeyboardOpen()) {
            toast_in.pressed = in.pressed & Bit(Pad::Select);
            in.pressed &= ~Bit(Pad::Select);
        }
    } else {
        H.toast_grab = false;
    }

    bool showing = false;
    if (open || H.showing) {
        shell::ReadTheme(*H.ui, &H.theme_seen);
        Words();
        Glyphs(*H.ui);
        H.scale = kit::FitStage(w, h, H.ui->theme.m).scale;
        overlay::Picture pic;
        uint32_t pw = 0, ph = 0;
        pic.tex = static_cast<ImTextureID>(plugins_overlay_picture_id(&pw, &ph));
        pic.w = static_cast<float>(pw), pic.h = static_cast<float>(ph);
        const float s = H.scale > 0 ? H.scale : 1;
        if (t->picture[2] > 0 && t->picture[3] > 0)
            pic.on_stage = kit::Rect{static_cast<float>(t->picture[0]) / s, static_cast<float>(t->picture[1]) / s, static_cast<float>(t->picture[0] + t->picture[2]) / s,
                                     static_cast<float>(t->picture[1] + t->picture[3]) / s};
        else pic.on_stage = kit::Rect{0, 0, w / s, h / s};
        H.ui->BeginFrame(dl, w, h, in);
        const int colours = PushWidgetColours(H.ui->theme.pal);
        showing = H.view->Frame(*H.ui, pic, open);
        if (open) H.questions.Frame(*H.ui, plat_clipboard_set); // a mod's question (MkwUiApi.ask), over the page
        ImGui::PopStyleColor(colours);
        H.ui->EndFrame();
        if (!open) H.questions.Reset(); // (the view closed its card: asked again at the next opening)
        if (!showing) FreshUi(); // the way back is over: the next opening starts clean
    }

    // the game's text entry: the kit's number pad or keyboard on a kit::Ui of its own, over the game or the overlay,
    // and for the 180 ms its sheet takes to slide away after the answer
    if (entry || H.entry_showing) {
        kit::Ui &ui = *H.entry_ui;
        shell::ReadTheme(ui, &H.entry_theme_seen);
        ui.strings.ok = menu_text(UI_KEYPAD_OK);
        ui.strings.cancel = menu_text(UI_LAUNCH_CANCEL);
        ui.strings.back = menu_text(UI_LAUNCH_BACK);
        ui.strings.backspace = menu_text(UI_KEYPAD_DELETE);
        Glyphs(ui);
        ui.BeginFrame(dl, w, h, entry_in);
        overlay::EntryAsk ask;
        if (entry) {
            ask.serial = asked.serial;
            ask.digits = asked.kind == TEXT_ENTRY_DIGITS;
            ask.password = asked.password != 0;
            ask.min_length = asked.min_len, ask.max_length = asked.max_len;
            ask.title = asked.prompt, ask.text = asked.text;
        }
        const overlay::EntryAnswer answer = H.entry.Frame(ui, entry ? &ask : nullptr);
        ui.EndFrame();
        if (answer.done) text_entry_answer(answer.serial, answer.confirmed, answer.text.c_str());
    }
    H.entry_showing = H.entry_ui->KeyboardShown();
    H.entry_up = entry, H.entry_serial = asked.serial;

    // the mods' toasts, at the top right over the game or over the overlay
    shell::ReadTheme(*H.toasts, &H.toast_theme_seen);
    H.toasts->toast_hints = open;
    H.toasts->toast_image = Texture;
    if (open) H.toasts->SetPadFamily(H.ui->Family(), H.ui->Layout());
    H.toasts->BeginFrame(dl, w, h, toast_in);
    H.feed.Feed(*H.toasts, "overlay");
    UiReg pressed;
    if (H.feed.TakePress(*H.toasts, &pressed)) { // as in the start screen: its page over the tab shown, then its callback
        if (open && pressed.page[0]) {
            const std::string mod = shell::OwnerName(pressed.owner);
            const size_t core = sizeof UI_CORE_PREFIX - 1;
            if (!strncmp(pressed.page, UI_CORE_PREFIX, core)) H.view->Open(pressed.page + core);
            else if (!mod.empty()) H.view->Open("mod:" + mod + "/" + pressed.page);
        }
        if (pressed.activate) ui_reg_activate(pressed.serial);
        H.feed.Done(pressed);
    }
    H.toasts->EndFrame();
    H.cards = H.toasts->toasts.Cards().size();

    H.open_seen = open;
    H.showing = showing;
    return 1;
}

void overlay_sdl_event(const union SDL_Event *given, float density) {
    if (H.native.load(std::memory_order_relaxed) != 1 || (!menu_is_open() && !text_entry_up())) return;
    SDL_Event e = *given;
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE: break;
    // the pointer in pixels of the picture, as the stage is laid out; a finger's own events are the pointer, not
    // SDL's copies of them as a mouse
    case SDL_EVENT_MOUSE_MOTION:
        if (e.motion.which == SDL_TOUCH_MOUSEID) return;
        e.motion.x *= density, e.motion.y *= density;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.which == SDL_TOUCH_MOUSEID) return;
        e.button.x *= density, e.button.y *= density;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (e.wheel.which == SDL_TOUCH_MOUSEID) return;
        break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        int pw = 0, ph = 0; // a finger's place is a fraction of the window
        SDL_Window *win = SDL_GetWindowFromID(e.tfinger.windowID);
        if (!win || !SDL_GetWindowSizeInPixels(win, &pw, &ph)) return;
        e.tfinger.x *= static_cast<float>(pw), e.tfinger.y *= static_cast<float>(ph);
        break;
    }
    default: return;
    }
    std::lock_guard<std::mutex> lock(H.input_lock);
    if (H.input) H.input->Event(e);
}

int overlay_picture_height(int picture_h) {
    if (H.native.load(std::memory_order_relaxed) != 1 || !H.view || !H.fonts || picture_h <= 0) return 0;
    const bool open = menu_is_open() != 0;
    // it opens or closes with this frame, or the picture is between its places: all of it
    if (open != H.open_seen || H.view->Moving()) return picture_h;
    const float tile = open ? H.view->Tile() : 0;
    if (tile <= 0) return 0;
    const int want = static_cast<int>(std::ceil(tile * H.scale));
    return want < picture_h ? want : picture_h;
}
