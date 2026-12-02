// The native Settings page (pages.h pages::settings): settings_view.cpp's frame over the runtime's own settings.
//
// The tabs and their rows are what ui/menu/settings_tabs.cpp replays into its recorder (settings_tab_record: labels in
// the menu language, lists built from the machine, rows greyed by its rules, in its order), and a change is injected
// into the same replay, so it does what the menu's row does (cfg_set, the Quality cascade, a library's download, a
// binding's capture) and reaches mkw.ini through the menu's own delayed save (opt_save_tick). Nothing here names a
// setting: a row added to the menu shows up with no change. The mods' tabs of the in-game menu (MkwPluginApi.settings_tab,
// drawn through MkwPage with Dear ImGui; they exist in the game's process only) come after General, as in the menu.
//
// What the host has to do around the page, as the old start screen did (ui/launcher/launcher.cpp): settings_hdr_window
// with its window and settings_list_gpus once (the Screen tab's HDR rows and graphics cards), input_hotplug on a
// controller's arrival, opt_save_tick(1) when it ends, and leave Back, LB and RB alone while settings_modal() says a
// binding is being captured.
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"

#include "binds_page.h"
#include "launcher_look.h"
#include "option_rows.h"
#include "pages.h"
#include "plugin.h"
#include "settings_tabs.h"
#include "settings_view.h"
#include "shell.h"

extern "C" {
#include "cfg.h"
#include "ui_text.h"
}

namespace {

using namespace pages;

bool g_in_game; // pages::settings_in_game

void OnRow(const MkwSettingRow *row, void *user) {
    auto *rows = static_cast<std::vector<SetRow> *>(user);
    if (rows->size() >= kMaxSetRows) return;
    SetRow x;
    if (CopySetRow(row, x)) rows->push_back(std::move(x));
}

class RuntimeSettings final : public SettingsSource {
  public:
    std::vector<SettingsTab> Tabs() override {
        std::vector<SettingsTab> out;
        const int n = settings_tab_count();
        bool mods_in = false;
        auto mods = [&] { // the mods' tabs: after the players' own, before the testing ones
            for (int i = 0; !mods_in && i < plugins_tab_count(); ++i) {
                SettingsTab t;
                t.key = "mod" + std::to_string(i);
                const char *title = plugins_tab_title(i);
                t.title = title ? title : "";
                t.icon = "package";
                t.kind = SettingsTab::Embedded;
                t.index = i;
                out.push_back(std::move(t));
            }
            mods_in = true;
        };
        for (int i = 0; i < n; ++i) {
            const char *name = settings_tab_name(i);
            if (!name) continue;
            SettingsTab t;
            t.key = SetTabKey(i);
            t.title = name;
            t.icon = SetTabIcon(i);
            t.index = i;
            t.quiet = i >= TAB_ADVANCED;
            if (t.quiet) mods();
            out.push_back(std::move(t));
        }
        mods();
        return out;
    }

    std::vector<SetRow> Rows(const SettingsTab &tab) override {
        std::vector<SetRow> rows;
        OptSink sink = {};
        sink.cb = OnRow;
        sink.user = &rows;
        settings_tab_record(tab.index, &sink);
        return rows;
    }

    bool Set(const SettingsTab &tab, const std::string &id, const std::string &value) override {
        if (tab.kind != SettingsTab::Rows || id.empty()) return false;
        OptSink sink = {};
        sink.inject_id = id.c_str();
        sink.inject_value = value.c_str();
        return settings_tab_record(tab.index, &sink) == 0 && sink.result > 0;
    }

    void ResetAll() override { settings_confirm_reset(); }

    std::string Status() override { return cfg_last_save_ok() ? std::string() : std::string(menu_text(UI_MENU_SAVE_FAILED)); }

    // The in-game overlay draws this page too (ui/overlay): a setting read at start says so, the start screen's note
    // goes, and LB / RB are the overlay's own tabs.
    bool InGame() override { return g_in_game; }
    bool TabKeys() override { return !g_in_game; }

    bool Capturing() override { return binds_modal(); }
    void BackUsed() override { shell_back_used(); }

    // A mod's tab draws with Dear ImGui's own widgets (plugin/mod_page_ui.cpp): a window of the host's context over the
    // pane. It takes the pointer and the keys the host hands to Dear ImGui, not the kit's focus.
    void Embedded(const SettingsTab &tab, kit::Ui &ui, const kit::Rect &area, bool entered) override {
        if (!ImGui::GetCurrentContext()) return;
        if (entered) plugins_tab_shown(tab.index);
        const float s = ui.Scale();
        ImGui::SetNextWindowPos(ImVec2(area.x0 * s, area.y0 * s));
        ImGui::SetNextWindowSize(ImVec2(area.W() * s, area.H() * s));
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoBackground;
        if (ImGui::Begin("##settings_mod_tab", nullptr, flags)) plugins_tab_draw(tab.index, s);
        ImGui::End();
    }
};

} // namespace

void pages::settings_in_game(bool on) { g_in_game = on; }

void pages::settings(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    static RuntimeSettings source;
    static SettingsState state;
    static SettingsText text;
    static std::string text_lang = "?";
    // the recorder's start-screen rules (opt_start_screen); in the game the menu's own stay
    if (ctx.entered && !g_in_game) opt_look(&launcher_look_rows);
    if (text_lang != menu_lang()) { // the menu language is one of these settings: it follows a change at once
        text_lang = menu_lang();
        text.after_restart = menu_text(UI_MENU_AFTER_RESTART);
        text.start_note = menu_text(UI_LAUNCH_SETTINGS_NOTE);
        text.reset = menu_text(UI_MENU_RESET_YES);
        text.cancel = menu_text(UI_MENU_RESET_NO);
        text.reset_ask = menu_text(UI_MENU_RESET_CONFIRM);
        text.none.clear();
    }
    binds_capture_tick(); // a binding's capture polls the devices itself
    settings_view(ui, ctx, r, source, text, state);
    opt_save_tick(0); // mkw.ini a moment after the last change
}
