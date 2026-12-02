// pages::update: the start screen's update, as launcher.cpp's update card and Tools page run it. This file gathers the
// snapshot update_view.cpp draws and carries out what the player asked for with the same calls: update_check_start,
// update_fetch_start, update_apply, update_previous, update_revert (launcher_update.h). The program is started again
// by the shell (update_hooks.h) once its window is gone.
#include <stdio.h>
#include <string.h>

#include <string>

#include "pages_env.h"
#include "update_hooks.h"
#include "update_view.h"
#include "ui/launcher/launcher_setup.h"

extern "C" {
extern const char rt_port_version[];
}

namespace pages {

namespace {

UpdateView g_view;
bool g_relaunch;
uint64_t g_previous_at;

void refresh_previous(kit::Ui &ui, bool force) {
    if (!force && g_previous_at && ui.Now() - g_previous_at < 2000) return;
    g_previous_at = ui.Now() ? ui.Now() : 1;
    char tag[96] = "";
    g_view.previous = update_previous(env::exe_dir().c_str(), tag, sizeof tag) ? tag : "";
}

}  // namespace

bool update_relaunch_requested() { return g_relaunch; }

void update_set_installed(const char *tag) { g_view.just_updated = tag ? tag : ""; }

void update(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    UpdateView &v = g_view;
    const std::string &exe = env::exe_dir();
    v.u = update_state();
    v.version = rt_port_version;
    v.managed = updates_managed_externally();
    v.setup_running = setup_state().running != 0;
    refresh_previous(ui, ctx.entered != 0);

    const UpdateOut out = update_view(ui, v, r);

    if (out.fetch) update_fetch_start(exe.c_str());
    if (out.check) update_check_start(exe.c_str(), true);
    if (out.notes) env::open_url("https://github.com/" + env::repo() + "/releases/tag/" + v.u.tag);
    if (out.whats_new) ctx.open(ctx.self, "whats_new");
    if (out.restart && update_apply(exe.c_str())) {
        g_relaunch = true;
        ctx.quit(ctx.self);
    }
    if (out.undo) {
        char why[400] = "";
        if (update_revert(exe.c_str(), why, sizeof why)) {
            v.undo_error.clear();
            g_relaunch = true;
            ctx.quit(ctx.self);
        } else {
            v.undo_error = why;
        }
    }
}

}  // namespace pages
