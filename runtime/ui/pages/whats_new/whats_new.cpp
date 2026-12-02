// pages::whats_new: the releases' notes. They come from the releases of env::repo() on GitHub, asked by the update's own
// tool (tools/prepare/update.py releases, in the package's Python: the runtime has no HTTP) in a child process a thread
// of ours waits for, as launcher_lastrun.cpp runs lastrun.py; it writes them into <game>/release-notes.txt, which the
// page reads at once the next time, offline too. They are asked again the first time the page opens in a run, and when
// an update is offered that the file does not have yet. Before the first answer the page shows the CHANGELOG.md built
// into the program (whats_new_changelog.cpp), and from it the notes of a build that is no release. The update's button
// is the update page's: Update starts the download as there (update_fetch_start) and shows that page.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include <string>

#include "pages_env.h"
#include "whats_new_view.h"
#include "ui/launcher/launcher_proc.h"
#include "ui/launcher/launcher_setup.h"

extern "C" {
#include "cfg.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
extern const char rt_port_version[];
}

namespace pages {

namespace {

WhatsNewView g_view;

// the asking, shared with its thread
SDL_Mutex *g_lock;
SDL_Process *g_proc;
bool g_running;   // update.py releases runs
bool g_fresh;     // it wrote the file: read it again

// the page's, on the UI thread
bool g_loaded;                 // the file and the changelog were read
bool g_asked;                  // asked once this run
std::string g_asked_for;       // the offered release the last ask was for
std::vector<ReleaseNote> g_changelog, g_releases;
bool g_known;                  // the file was there: the releases are known
std::string g_hl_tag;          // the release the highlights are of

std::string cache_path() {
    const char *game = cfg_game_dir();
    return std::string(game && *game ? game : env::exe_dir().c_str()) + "/release-notes.txt";
}

int SDLCALL reader(void *) {
    size_t n = 0;
    int code = -1;
    char *out = static_cast<char *>(proc_read(g_proc, &n, &code));   // one short line: waits for the script to end
    if (out) {
        char *nl = strpbrk(out, "\r\n");
        if (nl) *nl = 0;
        rt_log("whats_new: %s", *out ? out : "(no answer)");
        SDL_free(out);
    }
    SDL_DestroyProcess(g_proc);
    SDL_LockMutex(g_lock);
    g_proc = nullptr;
    g_running = false;
    g_fresh = code == 0;
    SDL_UnlockMutex(g_lock);
    return 0;
}

void ask(const std::string &offered) {
    if (!g_lock) g_lock = SDL_CreateMutex();
    SDL_LockMutex(g_lock);
    const bool busy = g_running;
    SDL_UnlockMutex(g_lock);
    if (busy) return;
    g_asked = true, g_asked_for = offered;
    char python[1200], script[1200];
    if (!setup_tool(env::exe_dir().c_str(), "prepare/update.py", python, script, sizeof python)) return;   // a source checkout
    const std::string out = cache_path();
    const char *args[] = {python, "-I", script, "releases", "--out", out.c_str(), nullptr};
    SDL_LockMutex(g_lock);
    g_proc = proc_spawn(args, true);
    g_running = g_proc != nullptr;
    SDL_UnlockMutex(g_lock);
    if (!g_proc) {
        rt_log("whats_new: cannot ask for the releases: %s", SDL_GetError());
        return;
    }
    SDL_DetachThread(SDL_CreateThread(reader, "whats-new", nullptr));
}

// The file (when it is there) and the changelog into the page's list.
void load() {
    if (!g_loaded) g_changelog = ParseChangelog(BuiltInChangelog());
    g_loaded = true;
    size_t n = 0;
    char *data = static_cast<char *>(SDL_LoadFile(cache_path().c_str(), &n));   // UTF-8 paths, as launcher_update.cpp
    g_known = data != nullptr;
    g_releases = data ? ParseReleaseCache(std::string(data, n)) : std::vector<ReleaseNote>();
    SDL_free(data);
    g_view.releases = MergeReleases(g_releases, g_known, g_changelog, rt_port_version);
    g_view.running = RunningRelease(g_view.releases, rt_port_version);
    g_hl_tag = "\x01";   // the highlights again
}

bool has_release(const char *tag) {
    const std::string v = tag[0] == 'v' ? tag + 1 : tag;
    for (const ReleaseNote &r : g_releases)
        if (r.version == v) return true;
    return false;
}

}  // namespace

void whats_new(kit::Ui &ui, const ShellCtx &ctx, PageRect r) {
    WhatsNewView &v = g_view;
    v.version = rt_port_version;
    v.u = update_state();
    v.setup_running = setup_state().running != 0;

    bool running = false, fresh = false;
    if (g_lock) {
        SDL_LockMutex(g_lock);
        running = g_running, fresh = g_fresh;
        g_fresh = false;
        SDL_UnlockMutex(g_lock);
    }
    if (!g_loaded || fresh) load();
    const bool offered = v.u.tag[0] && v.u.phase != UPDATE_IDLE && v.u.phase != UPDATE_CHECKING && v.u.phase != UPDATE_CURRENT;
    if (ctx.entered && !running && (!g_asked || (offered && !has_release(v.u.tag) && g_asked_for != v.u.tag))) ask(offered ? v.u.tag : "");
    v.loading = running && !g_known;

    if (g_hl_tag != v.u.tag) {   // the offered release's highlights, from its notes once they are known
        g_hl_tag = v.u.tag;
        v.highlights.clear();
        const std::string tag = v.u.tag[0] == 'v' ? v.u.tag + 1 : v.u.tag;
        for (const ReleaseNote &rel : v.releases)
            if (!tag.empty() && rel.version == tag) v.highlights = ReleaseHighlights(rel.notes);
    }

    const WhatsNewOut out = whats_new_view(ui, v, r);

    if (out.update_now) update_fetch_start(env::exe_dir().c_str());
    if (out.update_now || out.update) ctx.open(ctx.self, "update");
    if (out.all) env::open_url("https://github.com/" + env::repo() + "/releases");
}

}  // namespace pages
