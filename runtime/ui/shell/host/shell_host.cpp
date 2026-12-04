// The native start screen's window (shell.h): an SDL3 window with SDL's renderer and Dear ImGui as the drawing layer
// only (its SDL_Renderer back end; no ImGui window, widget or input), driving the kit (ui/kit) and the view
// (shell_view.h) every frame. The window's set-up, its size, the Steam and Wayland cases and the GPU check are
// the classic start screen's (ui/launcher/launcher.cpp open_window, steam_keyboard, list_gpus at 0.1.20), the start's decisions and
// Play are shell_launch.cpp's.
//
// Test hook: MKW_LAUNCHER_SHOT=<frame>[:<page id>] saves that frame as MKW_LAUNCHER_SHOT_OUT (default launcher.png)
// and quits, the page opened over the home ("settings/graphics", "mod:<folder>/options"...); the player's input is
// ignored while it runs. MKW_BACKGROUND_WINDOW=1 as in the classic one.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#include <string>
#include <vector>

#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"
#include "imgui.h"
#include "kit.h"
#include "registry.h"
#include "shell.h"
#include "shell_input.h"
#include "shell_launch.h"
#include "shell_look.h"
#include "shell_textures.h"
#include "shell_view.h"
#include "ui/launcher/launcher.h"
#include "ui/launcher/launcher_browse.h"
#include "ui/launcher/launcher_look.h"
#include "ui/launcher/launcher_update.h"
#include "ui/menu/option_rows.h"
#include "ui/menu/settings_tabs.h"
#include "ui/menu/ui_bidi.h"
#include "update_hooks.h"

extern "C" {
#include "cfg.h"
#include "gamelib.h"
#include "input.h"
#include "input_sdl.h"
#include "platform/platform.h"
#include "ui_ext.h"
#include "ui_text.h"
#include "vk_gpu_check.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void app_icon_set(SDL_Window *w); // build/obj/rt/app_icon.c, drawn by tools/build/icon.py
#ifdef _WIN32
__declspec(dllimport) int __stdcall AllowSetForegroundWindow(unsigned long process_id); // user32
#endif
}

namespace {

using namespace shell;

struct {
    SDL_Window *win = nullptr;
    SDL_Renderer *ren = nullptr;
    kit::Ui *ui = nullptr;
    View *view = nullptr;
    kit::FontSet *fonts = nullptr;
    float font_scale = 0;             // what the fonts were baked for; 0 none yet
    float want_scale = 0;             // the window's scale, and since when it has been that
    uint64_t want_since = 0;
    const char *font_lang = nullptr;  // the menu language the atlas was built for
    MenuFonts menu_fonts;             // what the bakes need alive with the atlas (shell_look.h)
    unsigned theme_seen = ~0u;        // cfg_version when the theme was read
    unsigned save_seen = 0;           // ... and when a save was last asked
    char no_window[512];              // why the window could not open, for the player
    std::string start_page;           // shell_start_page
    long shot_at = 0;                 // MKW_LAUNCHER_SHOT
    std::string shot_page;
    bool restart = false, relaunch = false;
    bool from_game = false;           // shell_from_game
    VkGpuReport gpu;
    char gpu_key[96] = "\x01";        // the GPU settings the report was made with ("\x01": not made yet)
} H;

// ---- the window (the classic open_window)
void SteamKeyboard() {
    const char *deck = getenv("SteamDeck"), *gamepad_ui = getenv("SteamGamepadUI"), *gs = getenv("GAMESCOPE_WAYLAND_DISPLAY");
    const char *why = deck && !strcmp(deck, "1") ? "SteamDeck=1" : gamepad_ui && !strcmp(gamepad_ui, "1") ? "SteamGamepadUI=1" : gs && *gs ? "a gamescope session" : nullptr;
    if (!why) return;
    const char *own = getenv(SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD);
    if (own && *own) return;
    SDL_SetHint(SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD, "1");
    rt_log("launcher: Steam's on-screen keyboard for text fields (%s)", why);
}

bool OpenWindow() {
    const char *bg = getenv("MKW_BACKGROUND_WINDOW");
    const bool background = bg && *bg && strcmp(bg, "0");
    SDL_SetHint(SDL_HINT_APP_ID, background ? "mkw-recomp-run" : "mkw-recomp");
    if (background) SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
    const char *drv = cfg_steam_video_driver(); // as the game's window (cfg.h)
    if (drv) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, drv);
    input_wheel_hint();
    SteamKeyboard();
    bool video = SDL_Init(SDL_INIT_VIDEO);
    if (!video && drv) { // the driver asked for Steam's sake: without it
        rt_log("launcher: SDL's %s driver does not start (%s): SDL's own choice", drv, SDL_GetError());
        SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        video = SDL_Init(SDL_INIT_VIDEO);
    }
    if (!video) {
        cfg_video_failed(SDL_GetError(), H.no_window, sizeof H.no_window);
        rt_log("launcher: SDL video init failed: %s", SDL_GetError());
        return false;
    }
    // the haptic subsystem first, or SDL never lists a DirectInput wheel's force feedback in this process (input.c);
    // without controllers the start screen still opens, for the mouse and the keyboard
    if (cfg_bool("MKW_WHEEL") && cfg_bool("MKW_WHEEL_FFB_ON")) SDL_InitSubSystem(SDL_INIT_HAPTIC);
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) rt_log("launcher: SDL gamepad init failed: %s", SDL_GetError());
    float ds = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (!(ds > 0)) ds = 1;
    // hidden until its first frame is drawn; fullscreen from Steam's Big Picture or Gaming Mode, as Big Picture is
    const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN | (background ? SDL_WINDOW_NOT_FOCUSABLE : 0) |
                                  (cfg_steam_console() && !H.shot_at ? SDL_WINDOW_FULLSCREEN : 0);
    // 1280 x 720 at the display's scale, at most 90 % of its usable area (#633), still 16:9
    int w = static_cast<int>(1280 * ds), h = static_cast<int>(720 * ds);
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable) && usable.w > 0 && usable.h > 0) {
        const float fit = SDL_min(0.9f * static_cast<float>(usable.w) / static_cast<float>(w), 0.9f * static_cast<float>(usable.h) / static_cast<float>(h));
        if (fit < 1) w = static_cast<int>(static_cast<float>(w) * fit), h = static_cast<int>(static_cast<float>(h) * fit);
    }
    H.win = SDL_CreateWindow("Mario Kart World", w, h, flags);
    if (H.win) app_icon_set(H.win);
    settings_hdr_window(H.win); // the Screen tab's HDR rows ask this window's display
    H.ren = H.win ? SDL_CreateRenderer(H.win, nullptr) : nullptr;
    if (!H.ren) {
        snprintf(H.no_window, sizeof H.no_window, "The start screen's window cannot open (%.200s), and the game files are "
                 "not set up or not where the setup left them", SDL_GetError());
        rt_log("launcher: no window: %s", SDL_GetError());
        return false;
    }
    SDL_SetRenderVSync(H.ren, 1);
    // under 960 x 540 the tiles and the dock no longer fit (never above the size it opened with)
    SDL_SetWindowMinimumSize(H.win, SDL_min(static_cast<int>(960 * ds), w), SDL_min(static_cast<int>(540 * ds), h));
    return true;
}

// ---- the GPU check (the classic list_gpus and gpu_bad)
void GpuKey(char *out, size_t cap) {
    const char *i = cfg_get("MKW_GPU_INDEX"), *n = cfg_get("MKW_GPU_NAME");
    snprintf(out, cap, "%s|%s", i ? i : "", n ? n : "");
}

void ListGpus() {
    GpuKey(H.gpu_key, sizeof H.gpu_key);
    VkApplicationInfo ai = {};
    ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    ai.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci = {};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &ai;
    VkInstance inst;
    memset(&H.gpu, 0, sizeof H.gpu);
    H.gpu.best = -1;
    if (vkCreateInstance(&ci, nullptr, &inst) == VK_SUCCESS) {
        settings_list_gpus(inst); // the Screen tab's GPU row
        vk_gpu_report(inst, &H.gpu);
        vkDestroyInstance(inst, nullptr);
    }
    if (H.gpu.best >= 0 && H.gpu.gpu[H.gpu.best].type != VK_PHYSICAL_DEVICE_TYPE_CPU) rt_log("launcher: the game would run on %s", H.gpu.gpu[H.gpu.best].name);
    else if (H.gpu.best >= 0) rt_log("launcher: only a software renderer can run the game: %s", H.gpu.gpu[H.gpu.best].name);
    else rt_log("launcher: no GPU here can run the game (%d listed)", H.gpu.n);
}

// ---- the look
// The fonts at this scale for the menu language (shell_look.h AddMenuFonts) in the window's atlas. cjk false: without
// the system font.
bool BuildFonts(float scale, bool cjk) {
    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->Clear();
    kit::FreeFonts(H.fonts);
    H.fonts = AddMenuFonts(io.Fonts, scale, cjk, &H.menu_fonts);
    H.font_lang = H.menu_fonts.lang;
    const bool merged = H.menu_fonts.merged;
    if (!H.fonts || !io.Fonts->Build()) return false;
    const Sint64 limit = SDL_GetNumberProperty(SDL_GetRendererProperties(H.ren), SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 8192);
    if (io.Fonts->TexWidth > limit || io.Fonts->TexHeight > limit) return false;
    ImGui_ImplSDLRenderer3_DestroyFontsTexture();
    ImGui_ImplSDLRenderer3_CreateFontsTexture();
    ui_bidi_install(); // Arabic lines in visual order
    H.ui->SetFonts(H.fonts);
    H.font_scale = scale;
    // the classic file browser (launcher_browse.h) is ImGui's own widgets: the start screen's classic look, at this size
    // from a fresh style each time: ScaleAllSizes truncates every size, so scaling the last bake's style again shrank
    // the sizes launcher_look_style leaves alone at each resize, until WindowBorderHoverPadding reached 0 and ImGui's
    // NewFrame aborted (#1099: 4 -> 2 -> 1 -> 0 at 0.67, 0.58, 0.66; exit code 3 on Windows)
    ImGuiStyle style;
    launcher_look_style(style);
    style.ScaleAllSizes(scale);
    ImGui::GetStyle() = style;
    rt_log("launcher: fonts at %.2f for menu language %s, atlas %d x %d%s", scale, H.font_lang, io.Fonts->TexWidth, io.Fonts->TexHeight,
           merged ? ", with the system's font for its script" : "");
    return true;
}

// The fonts follow the window's height and the menu language. A window being dragged to a new size keeps the bakes
// it has (the kit draws them scaled) until the size has held for a moment: a bake of every size takes a while.
void Fonts(float scale, uint64_t now) {
    if (scale != H.want_scale) H.want_scale = scale, H.want_since = now;
    const bool first = H.font_scale <= 0, stale = H.font_lang != menu_lang();
    const bool resized = SDL_fabsf(scale - H.font_scale) > 0.005f * H.font_scale && now - H.want_since >= 200;
    if (!first && !stale && !resized) return;
    if (BuildFonts(scale, true)) return;
    rt_log("launcher: the font atlas with the system's font does not fit a texture: without it");
    if (!BuildFonts(scale, false)) rt_log("launcher: the font atlas could not be built");
}

void SaveShot() {
    SDL_Surface *s = SDL_RenderReadPixels(H.ren, nullptr);
    const char *out = getenv("MKW_LAUNCHER_SHOT_OUT");
    if (!out || !*out) out = "launcher.png";
    const bool ok = s && SDL_SavePNG(s, out);
    rt_log("launcher: shot %s %s", out, ok ? "saved" : SDL_GetError());
    SDL_DestroySurface(s);
}

void ParseShot() {
    const char *e = getenv("MKW_LAUNCHER_SHOT");
    if (!e || !*e) return;
    H.shot_at = atol(e);
    if (H.shot_at < 1) H.shot_at = 0;
    const char *p = strchr(e, ':');
    if (p && H.shot_at) H.shot_page = p + 1;
}

// The runtime's own words a mod may ask for by key (mkw_ui.h MkwUiApi.i18n).
const char *RegistryText(const char *key) {
    static const struct {
        const char *key;
        UiTextId id;
    } kTexts[] = {{"ok", UI_KEYPAD_OK},           {"back", UI_LAUNCH_BACK},     {"cancel", UI_LAUNCH_CANCEL}, {"play", UI_LAUNCH_PLAY},
                  {"settings", UI_LAUNCH_SETTINGS}, {"mods", UI_LAUNCH_MODS},     {"quit", UI_LAUNCH_QUIT},     {"on", UI_MENU_ON},
                  {"off", UI_MENU_OFF},           {"profiles", UI_LAUNCH_PLAYERS}};
    for (const auto &t : kTexts)
        if (!strcmp(key, t.key)) return menu_text(t.id);
    return nullptr;
}

ImTextureID Texture(uint32_t handle) { return TextureOf(handle); }
shell::Play PlayNow() { return LaunchPlay(); }
void ModsSync() { ui_ext_launcher_sync(); }

int FullscreenNow() { return H.win && (SDL_GetWindowFlags(H.win) & SDL_WINDOW_FULLSCREEN) ? 1 : 0; }

} // namespace

// ---- shell.h
int shell_native(void) {
    const char *env = getenv("MKW_UI");
    if (env && *env) {
        if (!strcmp(env, "native")) return 1;
        if (!strcmp(env, "classic")) return 0;
        fprintf(stderr, "mkw-recomp: MKW_UI=%s is neither native nor classic: mkw.ini's [ui] shell decides\n", env);
    }
    const char *shell = cfg_value("MKW_SHELL");
    if (!strcmp(shell, "native")) return 1;
    if (strcmp(shell, "classic")) fprintf(stderr, "mkw-recomp: shell = %s in mkw.ini is neither native nor classic: classic\n", shell);
    return 0;
}

int shell_switch_wanted(int running) {
    static std::string seen; // MKW_SHELL at the last call (cfg_value: its default while unset)
    static bool noted = false;
    const char *now = cfg_value("MKW_SHELL");
    if (noted && seen == now) return 0;
    const bool first = !noted;
    noted = true, seen = now;
    if (first) return 0;
    plat_setenv("MKW_UI", nullptr);
    const int wanted = !strcmp(now, "native") ? 1 : 0;
    if (wanted == (running != 0)) return 0;
    rt_log("ui: the %s interface chosen in Settings", wanted ? "new" : "classic");
    return 1;
}

void shell_hooks(void) {
    TexturesInstall();
    ui_reg_set_i18n(RegistryText);
}

void shell_set_romfs(const char *romfs) { LaunchSetRomfs(romfs); }
void shell_set_exefs(const char *exefs) { LaunchSetExefs(exefs); }
void shell_start_page(const char *page_id) { H.start_page = page_id ? page_id : ""; }
void shell_from_game(void) { H.from_game = true; }
const char *shell_exe_dir(void) { return LaunchExeDir(); }
int shell_has_tools(void) { return LaunchTools() ? 1 : 0; }
void *shell_window(void) { return H.win; }
const char *shell_files_gone(void) { return LaunchFilesGone(); }

void shell_restart(void) {
    H.restart = true;
    if (H.view) H.view->EndWith(End::Quit);
}

void shell_relaunch_update(void) {
    H.relaunch = true;
    if (H.view) H.view->EndWith(End::Quit);
}

int shell_fullscreen(int set) {
    if (H.win && set >= 0 && (set != 0) != (FullscreenNow() != 0)) SDL_SetWindowFullscreen(H.win, set != 0);
    return set >= 0 && H.win ? (set != 0) : FullscreenNow();
}

int shell_gpu_bad(void) {
    char key[sizeof H.gpu_key];
    GpuKey(key, sizeof key);
    if (strcmp(key, H.gpu_key)) ListGpus();
    return H.gpu.best < 0 || H.gpu.gpu[H.gpu.best].type == VK_PHYSICAL_DEVICE_TYPE_CPU;
}

int shell_run(void) {
    ParseShot();
    LaunchInit(H.shot_at != 0);
    // (a mod's welcome step that Play waits for, mkw_ui.h MkwUiWelcome, is a page to show too: no start is skipped)
    // (the player who closed the game to come back here gets the start screen too)
    if (LaunchConsoleStart(H.from_game || !H.start_page.empty() || RequiredWelcome(nullptr))) return LAUNCHER_PLAY;
    if (!OpenWindow()) {
        if (LaunchWithoutWindow()) return LAUNCHER_PLAY;
        // the game would close with an error about its files or the graphics card, neither the reason
        fprintf(stderr, "mkw-recomp: %s\n", H.no_window);
        SDL_Quit(); // its SIGTERM handler too: the box blocks, and a process stopped from outside must end
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "mkw-recomp", H.no_window, nullptr);
        return LAUNCHER_FAILED;
    }
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    // ImGui's own input for what is still ImGui widgets: the classic file browser, which stands in where the system's
    // dialogs cannot open (launcher_browse.h: Steam's Gaming Mode), and a mod's classic Options page; the kit takes
    // its input from SDL itself
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplSDL3_InitForSDLRenderer(H.win, H.ren);
    ImGui_ImplSDLRenderer3_Init(H.ren);
    ListGpus();
    if (LaunchUpdatedTag()[0]) pages::update_set_installed(LaunchUpdatedTag()); // the update page's "Updated to ..."

    kit::Ui ui;
    shell::InputMap input; // (input.h has an InputMap of its own)
    Services services;
    services.play = PlayNow, services.mods_sync = ModsSync, services.texture = Texture;
    services.welcome_seen = ui_ext_welcome_seen, services.copy = plat_clipboard_set;
    View view(services);
    H.ui = &ui, H.view = &view;

    // the page shown first: the classic start screen's order (the files missing or gone, a 1-Click link's page when the game is
    // there, the setup run again after an update last and above both)
    const bool resetup = LaunchStartWork();
    const char *first = LaunchFirstPage();
    if (!H.start_page.empty() && rt_game_present()) first = H.start_page.c_str();
    if (resetup) first = "setup";
    if (H.shot_at && !H.shot_page.empty()) first = H.shot_page.c_str();
    view.Start(first, SDL_GetTicks());
    H.save_seen = cfg_version();

    for (long frame = 1; view.Ended() == End::None; frame++) {
        if (LaunchTick()) view.EndWith(End::Play); // the setup Play waited for is done
        const bool browsing = browse_active() != 0; // before the page: opens the browser a failed system dialog asked for
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) view.EndWith(End::Quit);
            if (e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED) {
                input.Pads();
                input_hotplug(); // the settings' list (input.c) follows the same event, when it is running
            }
            if (e.type == SDL_EVENT_JOYSTICK_ADDED && !SDL_IsGamepad(e.jdevice.which)) input_wheel_map();
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11 && !e.key.repeat) shell_fullscreen(!FullscreenNow());
            input_sdl_menu_event(H.win, &e); // a binding's capture in Settings > Controls reads the keys (#1080)
            if (H.shot_at) continue;
            // the pointer comes in window units, the stage is laid out in pixels: on a scaled display (Wayland
            // 1.85x) it would land at 1/1.85 of its place
            SDL_ConvertEventToRenderCoordinates(H.ren, &e);
            // ImGui's own input too: a mod's classic Options page (plugin.h mod_page_draw) and the classic file
            // browser are ImGui widgets inside this frame
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (!browsing) input.Event(e);
        }
        int pw = 0, ph = 0;
        SDL_GetCurrentRenderOutputSize(H.ren, &pw, &ph);
        if (pw < 1 || ph < 1) pw = 1280, ph = 720; // minimised
        kit::Input in = input.Take(ui.KeyboardOpen());
        ui.SetPadFamily(input.Family(), input.Layout()); // the hint bar's glyphs and pictures: the controller in use
        ReadTheme(ui, &H.theme_seen);
        Fonts(kit::FitStage(static_cast<float>(pw), static_cast<float>(ph), ui.theme.m).scale, in.now_ms);
        TexturesFrame(H.ren);
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        io.DisplaySize = ImVec2(static_cast<float>(pw), static_cast<float>(ph)); // pixels: the stage follows the height
        io.DisplayFramebufferScale = ImVec2(1, 1);
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), static_cast<float>(pw), static_cast<float>(ph), in);
        if (browsing) { // in the page's place while it is up; the page under it sees no input meanwhile
            ui.RectFill(0, 0, ui.W(), ui.H(), ui.theme.pal.background);
            browse_draw(static_cast<float>(pw), static_cast<float>(ph), H.font_scale);
        } else {
            view.Frame(ui);
        }
        ui.EndFrame();
        ImGui::Render();
        // whatever a page changed in the settings is written 400 ms after the last change, as the menu's rows do
        if (cfg_version() != H.save_seen) H.save_seen = cfg_version(), opt_save_soon();
        opt_save_tick(0);
        if (shell_switch_wanted(1)) { // the classic one chosen in Settings: it starts in this one's place, at once
            if (!cfg_save()) rt_log("launcher: the classic interface was chosen but mkw.ini could not be written");
            shell_restart();
        }
        const ImU32 back = kit::Col(ui.theme.pal.background);
        SDL_SetRenderDrawColor(H.ren, static_cast<Uint8>(back >> IM_COL32_R_SHIFT), static_cast<Uint8>(back >> IM_COL32_G_SHIFT), static_cast<Uint8>(back >> IM_COL32_B_SHIFT), 255);
        SDL_RenderClear(H.ren);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), H.ren);
        if (H.shot_at && frame == H.shot_at) {
            SaveShot();
            view.EndWith(End::Quit);
        }
        // shown once its first frame is drawn, right before that frame is presented: shown at creation it is black
        // for as long as the start takes, and presenting to a window still hidden can wait on Wayland for a frame
        // callback that an unmapped surface never gets
        if (frame == 1) SDL_ShowWindow(H.win);
        SDL_RenderPresent(H.ren);
    }
    opt_save_tick(1);
    const End end = view.Ended();
#ifdef _WIN32
    // the game is the next process (plat_reexec): Windows lets a new process take the foreground only when the one
    // in front allows it. Without this the game's window opens behind the desktop or minimised once ours is gone.
    if (end == End::Play) AllowSetForegroundWindow(static_cast<unsigned long>(-1)); // ASFW_ANY
#endif
    H.ui = nullptr, H.view = nullptr;
    kit::FreeFonts(H.fonts);
    H.fonts = nullptr;
    TexturesFree();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(H.ren);
    settings_hdr_window(nullptr);
    input_sdl_menu_event(H.win, NULL); // nothing held from here reaches the game
    SDL_DestroyWindow(H.win);
    H.ren = nullptr, H.win = nullptr;
    SDL_Quit();
    if (H.restart) plat_reexec();
    // an update or an Undo is in place: asked through shell.h, or by the update page's own flag (update_hooks.h)
    const bool relaunch = end != End::Play && (H.relaunch || pages::update_relaunch_requested());
    rt_log("launcher: %s", end == End::Play ? "play" : relaunch ? "the update starts" : "quit");
    if (relaunch) update_relaunch(LaunchExeDir()); // Linux: does not come back
    return end == End::Play ? LAUNCHER_PLAY : LAUNCHER_QUIT;
}
