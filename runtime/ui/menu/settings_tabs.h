// The settings pages (ui/menu/settings_tabs.cpp): the tab bar and the rows of each tab, for the in-game menu and the start
// screen. ImGui's thread only.
#pragma once
#include <vulkan/vulkan.h>

// The players' tabs first; Advanced (testing and troubleshooting) and Hacks last, drawn dim.
enum { TAB_SCREEN, TAB_GRAPHICS, TAB_SOUND, TAB_CONTROLS, TAB_GENERAL, TAB_ADVANCED, TAB_HACKS, TAB_COUNT };

void settings_list_gpus(VkInstance inst);   // once: the Vulkan devices the Screen tab offers (MKW_GPU_INDEX)
void settings_select(int tab);              // that tab at the next layout
void settings_opened(void);                 // the pages were (re)opened: the first row takes the cursor
void settings_opened_menu(void);            // the in-game menu opened: no row takes the cursor, "Continue" does
// the start screen's window (an SDL_Window *): the HDR rows ask its display, the game's swapchain not existing yet
void settings_hdr_window(void *sdl_window);
bool settings_modal(void);                  // a confirmation or a key capture is open: B and Esc are its own
void settings_tabs(float scale, float bottom);   // the tab bar and the shown page; bottom: height kept below it
void settings_tabs_done(void);              // after the window's own B / Esc handling, each frame
const char *settings_present_name(const char *mode);   // the menu's name of a MKW_VK_PRESENT mode; NULL for another

// Plugin API 6 (plugin/plugin_overlay.cpp): the core tabs (TAB_SCREEN..TAB_HACKS, not the mods') replayed into a
// recorder (option_rows.h OptSink) instead of ImGui, the same code as the menu's pages. Present thread.
struct OptSink;
int settings_tab_count(void);
const char *settings_tab_name(int tab);              // localised; NULL for a bad tab
int settings_tab_record(int tab, OptSink *sink);     // 0 done, -1 a bad tab (or a pass is running)
void settings_confirm_reset(void);                   // the Advanced tab's confirmed reset of every setting
