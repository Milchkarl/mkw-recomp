// The Get Mods page's network side (get_mods_gb.h). The job runner follows the classic Get Mods tab
// (ui/launcher/mods_browse.cpp: one gamebanana.py child process at a time, a thread reads its stdout lines, a second
// process fetches the preview pictures), made a queue so that a card pressed while a list loads is not lost, and with
// its results kept apart from any drawing.
#include "get_mods_gb.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

#include "launcher_proc.h"
#include "launcher_setup.h"
#include "registry.h"
#include "shell_textures.h"

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "../../third_party/stb/stb_image.h" // the implementation is ui/launcher/mods_browse.cpp's

extern "C" {
#include "cfg.h"
#include "platform/platform.h"
}

namespace pages {
namespace gb {
namespace {

enum Kind { kList, kInfo, kDownload };
enum { kDetailCache = 24, kTextureCap = 32, kDecodePerFrame = 3, kBatch = 24 };

struct Job {
    Kind kind = kList;
    std::vector<std::string> args; // after --cache DIR
    int id = 0;                    // an info's mod
    int seq = 0;                   // a list's ask
};

struct State {
    SDL_Mutex *lock = nullptr;
    SDL_Process *proc = nullptr;
    bool running = false;
    Job cur;
    bool cancelled = false;
    std::deque<Job> queue;
    std::string exe_dir;
    int list_seq = 0;
    GbListing listing;
    std::map<int, GbDetail> details;
    std::vector<int> detail_order;
    Download dl;
};
State G;

SDL_Mutex *Lock() {
    if (!G.lock) G.lock = SDL_CreateMutex();
    return G.lock;
}

struct Guard {
    Guard() { SDL_LockMutex(Lock()); }
    ~Guard() { SDL_UnlockMutex(G.lock); }
};

std::string CacheDir() { return std::string(cfg_game_dir()) + "/mods/.gamebanana"; }

// The script's command line after its own arguments, or false without the setup's tools.
bool Command(const char *exe_dir, const std::vector<std::string> &rest, std::vector<std::string> *argv) {
    char python[1200], script[1200];
    if (!setup_tool(exe_dir, "mod/gamebanana.py", python, script, sizeof python)) return false;
    argv->assign({python, "-I", script, "--cache", CacheDir()});
    argv->insert(argv->end(), rest.begin(), rest.end());
    return true;
}

SDL_Process *Spawn(const std::vector<std::string> &argv) {
    std::vector<const char *> args;
    for (const std::string &a : argv) args.push_back(a.c_str());
    args.push_back(nullptr);
    return proc_spawn(args.data(), true);
}

// stdout of a child process, line by line (the pipe does not block: no data yet is not the end), then its exit code.
// The caller destroys the process.
template <class Fn>
int ReadLines(SDL_Process *proc, Fn on_line) {
    SDL_IOStream *out = SDL_GetProcessOutput(proc);
    std::string line;
    char c;
    for (;;) {
        if (SDL_ReadIO(out, &c, 1) != 1) {
            if (SDL_GetIOStatus(out) != SDL_IO_STATUS_NOT_READY) break;
            SDL_Delay(20);
            continue;
        }
        if (c == '\r') continue;
        if (c != '\n') {
            if (line.size() < 8192) line += c;
            continue;
        }
        on_line(line);
        line.clear();
    }
    int code = -1;
    proc_wait(proc, true, &code);
    return code;
}

struct Running {
    SDL_Process *proc;
    Job job;
};

void KeepDetail(int id) {
    G.detail_order.erase(std::remove(G.detail_order.begin(), G.detail_order.end(), id), G.detail_order.end());
    G.detail_order.push_back(id);
    while (G.detail_order.size() > kDetailCache) {
        G.details.erase(G.detail_order.front());
        G.detail_order.erase(G.detail_order.begin());
    }
}

int SDLCALL JobReader(void *arg) {
    Running *run = static_cast<Running *>(arg);
    GbResult res;
    const Job job = run->job;
    const int code = ReadLines(run->proc, [&](const std::string &line) {
        GbApplyLine(res, line);
        if (job.kind == kDownload) {
            Guard g;
            G.dl.done = res.dl_done, G.dl.size = res.dl_size;
        }
    });
    SDL_Process *proc = run->proc;
    delete run;
    Guard g;
    SDL_DestroyProcess(proc); // under the lock: a cancel does not meet a process that is gone
    const bool ok = code == 0;
    std::string error = res.error.empty() && !ok ? "exit " + std::to_string(code) : res.error;
    if (job.kind == kList) {
        if (job.seq == G.list_seq) { // an older ask's answer is not the page shown
            G.listing = res.listing;
            G.listing.state = ok ? GbListing::Ready : GbListing::Failed;
            G.listing.error = error;
        }
    } else if (job.kind == kInfo) {
        GbDetail d = res.detail;
        d.id = job.id;
        d.state = ok && res.detail.id == job.id ? GbDetail::Ready : GbDetail::Failed;
        d.error = error.empty() ? "no answer" : error;
        G.details[job.id] = d;
        KeepDetail(job.id);
    } else if (G.cancelled) {
        G.dl = Download();
    } else if (ok && !res.dl_path.empty()) {
        G.dl.state = Download::Finished, G.dl.path = res.dl_path;
    } else {
        G.dl.state = Download::Failed, G.dl.error = error;
    }
    G.cancelled = false;
    G.running = false;
    G.proc = nullptr;
    return 0;
}

// The next queued job, when none runs (the UI thread).
void Pump() {
    Job job;
    {
        Guard g;
        if (G.running || G.queue.empty()) return;
        job = G.queue.front();
        G.queue.pop_front();
    }
    std::vector<std::string> argv;
    bool ok = Command(G.exe_dir.c_str(), job.args, &argv);
    SDL_Process *proc = ok ? Spawn(argv) : nullptr;
    Guard g;
    if (!proc) {
        const std::string why = ok ? SDL_GetError() : "no setup tools";
        if (job.kind == kList && job.seq == G.list_seq) G.listing.state = GbListing::Failed, G.listing.error = why;
        else if (job.kind == kInfo) G.details[job.id].state = GbDetail::Failed, G.details[job.id].error = why;
        else if (job.kind == kDownload) G.dl.state = Download::Failed, G.dl.error = why;
        return;
    }
    G.running = true, G.cur = job, G.proc = proc, G.cancelled = false;
    Running *run = new Running{proc, job};
    SDL_DetachThread(SDL_CreateThread(JobReader, "get-mods-gamebanana", run));
}

void Enqueue(const char *exe_dir, Job job) {
    {
        Guard g;
        G.exe_dir = exe_dir;
        if (job.kind != kDownload) {
            for (auto it = G.queue.begin(); it != G.queue.end();) {
                if (it->kind == job.kind && (job.kind == kList || it->id == job.id)) it = G.queue.erase(it);
                else ++it;
            }
        }
        G.queue.push_back(std::move(job));
    }
    Pump();
}

// ---- the preview pictures
struct Pic {
    std::string url, path;
    int state = 0; // wanted (0), asked for (1), on disk (2), shown (3), failed (4)
    int w = 0, h = 0;
    bool blur = false;
    uint32_t handle = 0;
    uint64_t used = 0;
};
struct Pictures {
    std::vector<Pic> pics;
    SDL_Process *proc = nullptr;
    bool running = false;
    uint64_t frame = 0;
};
Pictures P;

int SDLCALL PicReader(void *arg) {
    SDL_Process *proc = static_cast<SDL_Process *>(arg);
    ReadLines(proc, [&](const std::string &line) {
        const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (line.compare(0, 6, "image\t") || b == std::string::npos) return;
        const std::string url = line.substr(a + 1, b - a - 1), path = line.substr(b + 1);
        Guard g;
        for (Pic &p : P.pics)
            if (p.state == 1 && p.url == url) p.path = path, p.state = 2;
    });
    SDL_DestroyProcess(proc);
    Guard g;
    P.proc = nullptr, P.running = false;
    for (Pic &p : P.pics)
        if (p.state == 1) p.state = 4; // asked for and not come: not shown, not asked again
    return 0;
}

void Free(Pic &p) {
    if (p.handle) {
        const UiTextures *t = ui_reg_textures();
        if (t->destroy) t->destroy(p.handle);
    }
    p.handle = 0, p.w = p.h = 0;
}

int Live() {
    int n = 0;
    for (const Pic &p : P.pics) n += p.handle ? 1 : 0;
    return n;
}

// A picture of the file at p.path, as RGBA8; blurred it is a dozen pixels (a thumbnail of the thumbnail, drawn large).
bool Decode(Pic &p) {
    uint64_t n = 0;
    uint8_t *data = static_cast<uint8_t *>(plat_file_read(p.path.c_str(), &n));
    int w = 0, h = 0, comp = 0;
    unsigned char *px = data ? stbi_load_from_memory(data, static_cast<int>(n), &w, &h, &comp, 4) : nullptr;
    free(data);
    if (!px) return false;
    std::vector<unsigned char> small;
    if (p.blur && (w > 16 || h > 16)) {
        int sw = w >= h ? 16 : (w * 16 + h - 1) / h, sh = h > w ? 16 : (h * 16 + w - 1) / w;
        sw = std::max(sw, 1), sh = std::max(sh, 1);
        small.assign(static_cast<size_t>(sw) * static_cast<size_t>(sh) * 4, 0);
        for (int y = 0; y < sh; y++)
            for (int x = 0; x < sw; x++) {
                const int x0 = x * w / sw, x1 = std::max((x + 1) * w / sw, x0 + 1), y0 = y * h / sh, y1 = std::max((y + 1) * h / sh, y0 + 1);
                unsigned sum[4] = {};
                for (int sy = y0; sy < y1; sy++)
                    for (int sx = x0; sx < x1; sx++)
                        for (int c = 0; c < 4; c++) sum[c] += px[(sy * w + sx) * 4 + c];
                const unsigned count = static_cast<unsigned>((x1 - x0) * (y1 - y0));
                for (int c = 0; c < 4; c++) small[(static_cast<size_t>(y) * static_cast<size_t>(sw) + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] = static_cast<unsigned char>(sum[c] / count);
            }
        stbi_image_free(px);
        const UiTextures *t = ui_reg_textures();
        p.handle = t->create ? t->create(sw, sh, small.data(), sw * 4, 0) : 0;
        p.w = sw, p.h = sh;
    } else {
        const UiTextures *t = ui_reg_textures();
        p.handle = t->create ? t->create(w, h, px, w * 4, 0) : 0;
        p.w = w, p.h = h;
        stbi_image_free(px);
    }
    return p.handle != 0;
}

} // namespace

bool Available(const char *exe_dir) {
    char python[1200], script[1200];
    return setup_tool(exe_dir, "mod/gamebanana.py", python, script, sizeof python) != 0;
}

void Browse(const char *exe_dir, const std::string &query, GbSort sort, int page) {
    static const char *const kSort[] = {"downloads", "new", "likes"};
    Job job;
    job.kind = kList;
    const std::string p = std::to_string(page);
    if (!query.empty()) job.args = {"search", query, "--page", p};
    else job.args = {"browse", "--page", p, "--sort", kSort[static_cast<int>(sort)]};
    {
        Guard g;
        job.seq = ++G.list_seq;
        G.listing = GbListing();
        G.listing.state = GbListing::Loading, G.listing.page = page;
    }
    Enqueue(exe_dir, job);
}

GbListing Listing() {
    Guard g;
    return G.listing;
}

void Open(const char *exe_dir, int mod) {
    {
        Guard g;
        const auto it = G.details.find(mod);
        if (it != G.details.end() && it->second.state == GbDetail::Ready) return; // seen before: at once
        GbDetail d;
        d.id = mod, d.state = GbDetail::Loading;
        G.details[mod] = d;
        KeepDetail(mod);
    }
    Job job;
    job.kind = kInfo, job.id = mod, job.args = {"info", std::to_string(mod)};
    Enqueue(exe_dir, job);
}

GbDetail Detail(int mod) {
    Guard g;
    const auto it = G.details.find(mod);
    return it == G.details.end() ? GbDetail() : it->second;
}

void StartDownload(const char *exe_dir, int mod, int file, const std::string &file_name) {
    {
        Guard g;
        if (G.dl.state != Download::Idle) return;
        G.dl = Download();
        G.dl.state = Download::Running, G.dl.file = file_name;
    }
    Job job;
    job.kind = kDownload;
    job.args = {"download", std::to_string(mod), std::to_string(file), std::string(cfg_game_dir()) + "/mods/.downloads"};
    Enqueue(exe_dir, job);
}

Download CurrentDownload() {
    Guard g;
    return G.dl;
}

void CancelDownload() {
    Guard g;
    for (auto it = G.queue.begin(); it != G.queue.end(); ++it)
        if (it->kind == kDownload) {
            G.queue.erase(it);
            G.dl = Download();
            return;
        }
    if (G.running && G.cur.kind == kDownload && G.proc) {
        G.cancelled = true;
        SDL_KillProcess(G.proc, true);
    }
}

void ClearDownload() {
    Guard g;
    if (G.dl.state == Download::Finished || G.dl.state == Download::Failed) G.dl = Download();
}

ImTextureID Picture(const std::string &url, bool blur, float *w, float *h) {
    if (url.empty()) return 0;
    Guard g;
    Pic *p = nullptr;
    for (Pic &q : P.pics)
        if (q.url == url) p = &q;
    if (!p) {
        if (P.pics.size() >= 400) return 0;
        P.pics.emplace_back();
        p = &P.pics.back();
        p->url = url, p->blur = blur;
    }
    p->used = P.frame;
    if (p->handle && p->blur != blur) { // decoded the other way: never shown, decoded again
        Free(*p);
        p->state = p->path.empty() ? 0 : 2;
    }
    if (!p->handle && p->state != 1) p->blur = blur;
    if (!p->handle) return 0;
    const ImTextureID tex = shell::TextureOf(p->handle);
    if (tex) *w = static_cast<float>(p->w), *h = static_cast<float>(p->h);
    return tex;
}

ImTextureID LocalPicture(const std::string &path, float *w, float *h) {
    if (path.empty()) return 0;
    const std::string key = "file:" + path; // never a URL: never fetched, only decoded
    {
        Guard g;
        bool known = false;
        for (Pic &q : P.pics) known = known || q.url == key;
        if (!known) {
            if (P.pics.size() >= 400) return 0;
            Pic p;
            p.url = key, p.path = path, p.state = 2;
            P.pics.push_back(std::move(p));
        }
    }
    return Picture(key, false, w, h);
}

void PicturesTick(const char *exe_dir) {
    Pump();
    P.frame++;
    int decoded = 0;
    std::vector<std::string> wanted;
    {
        Guard g;
        // what is not shown any more gives its texture back (the pool is shared with the mods' own images)
        while (Live() > kTextureCap) {
            Pic *oldest = nullptr;
            for (Pic &p : P.pics)
                if (p.handle && p.used + 2 < P.frame && (!oldest || p.used < oldest->used)) oldest = &p;
            if (!oldest) break;
            Free(*oldest);
            oldest->state = 2;
        }
        for (Pic &p : P.pics) {
            if (p.state == 2 && !p.handle && p.used + 1 >= P.frame && decoded < kDecodePerFrame) {
                decoded++;
                p.state = Decode(p) ? 3 : 4;
            } else if (p.state == 0 && !P.running && wanted.size() < kBatch) {
                wanted.push_back(p.url);
                p.state = 1;
            }
        }
        if (wanted.empty() || P.running) return;
    }
    std::vector<std::string> argv;
    if (!Command(exe_dir, {}, &argv)) {
        Guard g;
        for (Pic &p : P.pics)
            if (p.state == 1) p.state = 4;
        return;
    }
    argv.push_back("images");
    argv.insert(argv.end(), wanted.begin(), wanted.end());
    SDL_Process *proc = Spawn(argv);
    Guard g;
    if (!proc) {
        for (Pic &p : P.pics)
            if (p.state == 1) p.state = 4;
        return;
    }
    P.running = true, P.proc = proc;
    SDL_DetachThread(SDL_CreateThread(PicReader, "get-mods-pictures", proc));
}

void PicturesDrop() {
    Guard g;
    for (Pic &p : P.pics) {
        Free(p);
        if (p.state == 3) p.state = 2;
    }
}

} // namespace gb
} // namespace pages
