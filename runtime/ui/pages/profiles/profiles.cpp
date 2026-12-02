// pages::profiles: the start screen's players, as launcher_players.cpp's page runs them: players_list, player_create,
// player_rename and player_remove (core/base/players.h) in the profile folder, and mkw.ini's MKW_PLAYER for the one the
// next start plays. This file gathers the list profiles_view.cpp draws and makes the changes it answers with.
#include <stdio.h>
#include <string.h>

#include <string>

#include "profiles_view.h"
#include "ui/launcher/launcher_players.h"

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
#include "players.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace pages {

namespace {

ProfilesView g_view;
std::string g_base;   // the profile folder; "" when none is known (a run with no profile)
Player g_list[PLAYERS_MAX];
int g_n;

const char *active_id() {
    const char *id = cfg_get("MKW_PLAYER");
    return id ? id : "";
}

void pick(const char *id) {
    cfg_set("MKW_PLAYER", id);
    cfg_save();
    rt_log("players: the next start plays player '%s'", id);
}

// The profile folder main.c gave launcher_set_profile is held by launcher_players.cpp; its player folder is that folder
// itself (the first player) or <base>/players/<id> (players.c player_dir): the base is that path less the tail.
void find_base() {
    char dir[PLAT_PATH_MAX * 2];
    launcher_player_dir(dir, sizeof dir);
    g_base = dir;
    const std::string id = active_id();
    const std::string tail = "/players/" + id;
    if (!id.empty() && g_base.size() > tail.size() && g_base.compare(g_base.size() - tail.size(), tail.size(), tail) == 0)
        g_base.resize(g_base.size() - tail.size());
}

// The list, and which one plays: MKW_PLAYER with no folder means the first one (players.h player_active_dir).
void refresh() {
    if (g_base.empty()) find_base();
    g_view.list.clear();
    if (g_base.empty()) return;
    g_n = players_list(g_base.c_str(), g_list, PLAYERS_MAX);
    const std::string id = active_id();
    bool any = false;
    for (int i = 0; i < g_n; i++) {
        ProfileItem it;
        it.id = g_list[i].id;
        it.name = g_list[i].name;
        it.active = it.id == id;
        any |= it.active;
        g_view.list.push_back(it);
    }
    if (!any && !g_view.list.empty()) g_view.list[0].active = true;
}

}  // namespace

void profiles(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    if (ctx.entered) g_base.clear();
    if (ctx.entered || g_view.list.empty()) refresh();
    g_view.max = PLAYERS_MAX;

    const ProfilesOut out = profiles_view(ui, g_view, r);

    bool changed = false;
    if (out.pick >= 0 && out.pick < g_n) pick(g_list[out.pick].id), changed = true;
    if (out.rename >= 0 && out.rename < g_n) {   // written when the keyboard is accepted: one file write per edit
        g_view.failed = !player_rename(g_base.c_str(), g_list[out.rename].id, out.rename_to.c_str());
        changed = true;
    }
    if (out.create) {
        char clean[PLAYER_NAME_BYTES], id[sizeof(Player::id)];
        player_name_clean(out.create_name.c_str(), clean);
        if (clean[0]) {
            g_view.failed = !player_create(g_base.c_str(), clean, id, sizeof id);
            if (!g_view.failed) pick(id);   // a new player is made to play
            changed = true;
        }
    }
    if (out.remove >= 0 && out.remove < g_n) {
        const std::string gone = g_list[out.remove].id;
        g_view.failed = !player_remove(g_base.c_str(), gone.c_str());
        if (!g_view.failed && gone == active_id()) pick("");
        changed = true;
    }
    if (changed) refresh();
}

}  // namespace pages
