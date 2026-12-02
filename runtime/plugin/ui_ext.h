// The plugins' "ui" extension (ui_ext.c; the ABI: mkw_ui.h): each plugin's MkwUiApi, whose calls land in the UI
// registry (ui/shell/registry/registry.h), and the two places a plugin's UI starts: the game (plugin.c) and the start screen
// (core/boot/main.c), which is its own process.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- the game's process (plugin.c)
// Before the plugins load: the folder of the player playing (the mods' settings are theirs).
void ui_ext_game_start(const char *player_dir);
// MkwPluginApi.extension of the plugin file of mod: its table for name at version, NULL when there is none.
const void *ui_ext_api(const char *mod, const char *mod_dir, const char *file, const char *name, uint32_t version);
// After its mkw_plugin_init returned 0: its mkw_ui_init, when lib exports one.
void ui_ext_game_init(void *lib, const char *mod, const char *mod_dir, const char *file);
// Its mkw_plugin_init declined: what it registered meanwhile goes.
void ui_ext_drop(const char *mod, const char *file);

// ---- the start screen's process (main.c)
// Before the window: for every mod the player has enabled (mkw.ini's MODS), the plugin libraries whose file exports
// mkw_ui_init are loaded and that export is called; no other library is loaded. profile_base: the profile folder the
// players live in (core/base/players.h). Needs plat_crash_hook installed (the guard's fault handler on Windows).
void ui_ext_launcher_start(const char *profile_base);
// The Mods page changed what is enabled: a mod turned off gets its on_close and loses its registrations (its library
// stays loaded: its threads may run), one turned on is started as above. For the start screen's UI thread.
void ui_ext_launcher_sync(void);

// ---- both: the name of the player a build is for now (the one playing; in the start screen, the next start's) into
// out, "" when no player folder is known. For the renderer of a mod's page in the game (MkwUiBuilder.profile_name).
void ui_ext_profile_name(char *out, size_t cap);

// ---- the start screen: whether the welcome step id of the plugin that is owner (the registry's) was opened once for
// the player of the next start (mkw_ui.h MkwUiWelcome: a step that is not required shows once per player profile).
// set != 0 records it. Kept in the mod's settings file under "mkw.welcome.<id>". 1 shown before (or recorded now).
int ui_ext_welcome_seen(uint32_t owner, const char *id, int set);

// ---- both: the host ends (the start screen at Play or Quit, the game at its normal end). Every plugin's on_close,
// guarded; registrations go. Once.
void ui_ext_host_end(void);

#ifdef __cplusplus
}
#endif
