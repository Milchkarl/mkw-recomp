// Test of the native UI's file explorer (runtime/ui/pages/explorer/explorer.cpp) with no window, GPU, runtime or disk:
//   1. the path rules (parent, join, name, under, the natural order, sizes);
//   2. the explorer over a fake disk, driven through kit::Input: where it opens, A into a folder, B back the way the
//      player came and then out, a file picked, X for the open folder, Y for every file, LB / RB, Start for the
//      system's file manager, a folder gone, the browse mode's floor;
//   3. the explorer rasterised on the CPU (tests/ui/harness) at 960 x 540 against golden PNGs: a file to pick (light),
//      a folder to pick (dark), and a mod's files (browse).
// Usage: t_pages_explorer GOLDEN_DIR OUT_DIR [--full]   (UPDATE_GOLDEN=1 rewrites the goldens; --full also writes each
//        picture at 1920 x 1080 to OUT_DIR as <name>.full.png, to look at, never compared)
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "golden.h"
#include "raster.h"

#include "explorer.h"
#include "kit.h"

using namespace kit;
using namespace pages;

static int g_fails = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            g_fails++;                                                       \
        }                                                                    \
    } while (0)

#define CHECK_FOCUS(bench, id)                                                                                  \
    do {                                                                                                        \
        if ((bench).ui.Focus() != (id)) {                                                                       \
            std::printf("FAIL %s:%d: the focus is on \"%s\"\n", __FILE__, __LINE__, (bench).ui.Focus().c_str()); \
            g_fails++;                                                                                          \
        }                                                                                                       \
    } while (0)

// ---------------------------------------------------------------- 1. the path rules
static void test_paths() {
    CHECK(PathParent("/home/deck/Downloads") == "/home/deck");
    CHECK(PathParent("/home") == "/" && PathParent("/") == "");
    CHECK(PathParent("C:\\Users\\me") == "C:\\Users" && PathParent("C:\\Users") == "C:\\" && PathParent("C:\\") == "");
    CHECK(PathParent("D:") == "");
    CHECK(PathJoin("/home/deck", "a b") == "/home/deck/a b" && PathJoin("/", "run") == "/run");
    CHECK(PathJoin("C:\\", "Games") == "C:\\Games" && PathJoin("C:\\Games\\", "MKW") == "C:\\Games\\MKW");
    CHECK(PathName("/home/deck/") == "deck" && PathName("C:\\") == "C:" && PathName("/") == "/");
    CHECK(PathUnder("/home/deck/x", "/home/deck") && PathUnder("/home/deck", "/home/deck/") && !PathUnder("/home/deckard", "/home/deck"));
    CHECK(PathUnder("c:\\users\\Me", "C:\\Users") && !PathUnder("/Home/deck", "/home"));
    CHECK(PathIsRoot("/") && PathIsRoot("C:\\") && PathIsRoot("D:") && !PathIsRoot("/home"));
    CHECK(NaturalLess("track2", "track10") && NaturalLess("Alpha", "beta") && !NaturalLess("beta", "Alpha") && NaturalLess("a", "a1"));
    CHECK(NaturalLess("Track", "track") != NaturalLess("track", "Track")); // a stable order
    CHECK(FsSizeText(512) == "512 B" && FsSizeText(1500) == "2 KB" && FsSizeText(8000000) == "8.0 MB" && FsSizeText(-1).empty());
    CHECK(FsDateText(0).empty() && FsDateText(1795262400).size() == 10);
}

// ---------------------------------------------------------------- the fake disk
static const long long kDay = 1795262400; // 21/11/2026, noon UTC

struct FakeDisk final : FileSource {
    std::map<std::string, std::vector<FsEntry>> folders;
    std::map<std::string, FsListing::Problem> problems;
    std::vector<FsPlace> places;
    std::vector<std::string> opened_outside;
    bool can_open = true;

    void Folder(const std::string &path) {
        folders[path];
        const std::string parent = PathParent(path);
        if (parent.empty()) return;
        if (!folders.count(parent)) Folder(parent);
        for (const FsEntry &e : folders[parent])
            if (e.path == path) return;
        FsEntry e;
        e.name = PathName(path), e.path = path, e.folder = true, e.mtime = kDay;
        e.hidden = e.name[0] == '.';
        folders[parent].push_back(e);
    }
    void File(const std::string &path, long long size, long long mtime = kDay) {
        Folder(PathParent(path));
        FsEntry e;
        e.name = PathName(path), e.path = path, e.size = size, e.mtime = mtime;
        e.hidden = e.name[0] == '.';
        folders[PathParent(path)].push_back(e);
    }

    FakeDisk() {
        File("/home/deck/Downloads/Mario Kart World 1.8.0.nup", 8000000, kDay - 12 * 86400);
        File("/home/deck/Downloads/notes.txt", 1200);
        File("/home/deck/Downloads/.directory", 90);
        Folder("/home/deck/Downloads/replays");
        Folder("/home/deck/Downloads/Screenshots 2026");
        File("/home/deck/Downloads/replays/readme.md", 3000);
        Folder("/home/deck/Desktop");
        Folder("/home/deck/Documents");
        Folder("/home/deck/.local/share/Steam/steamapps/common/Mario Kart World");
        Folder("/run/media/deck/SD512/steamapps/common");
        Folder("/home/deck/mkw/mods/Rainbow Road/romfs/Course");
        File("/home/deck/mkw/mods/Rainbow Road/romfs/Course/rainbow.szs", 2400000);
        File("/home/deck/mkw/mods/Rainbow Road/romfs/manifest.tsv", 400);
        File("/home/deck/mkw/mods/Rainbow Road/mod.json", 310);
        File("/home/deck/mkw/mods/Rainbow Road/.gamebanana/info.json", 900);
        File("/home/deck/mkw/mods/Rainbow Road/readme.txt", 1800);
        auto place = [&](PlaceKind k, const std::string &path, const std::string &name = "", long long free = -1) {
            FsPlace p;
            p.kind = k, p.path = path, p.name = name, p.free = free;
            places.push_back(p);
        };
        place(PlaceKind::Home, "/home/deck");
        place(PlaceKind::Downloads, "/home/deck/Downloads");
        place(PlaceKind::Desktop, "/home/deck/Desktop");
        place(PlaceKind::Documents, "/home/deck/Documents");
        place(PlaceKind::Removable, "/run/media/deck/SD512", "SD512", 187400000000LL);
        place(PlaceKind::Steam, "/home/deck/.local/share/Steam/steamapps/common");
        place(PlaceKind::Steam, "/run/media/deck/SD512/steamapps/common");
        place(PlaceKind::Root, "/", "", 41200000000LL);
    }

    std::vector<FsPlace> Places() override { return places; }
    FsListing List(const std::string &folder) override {
        FsListing l;
        l.path = folder;
        const auto p = problems.find(folder);
        if (p != problems.end()) {
            l.problem = p->second;
            return l;
        }
        const auto it = folders.find(folder);
        if (it == folders.end()) l.problem = FsListing::Missing;
        else l.entries = it->second;
        return l;
    }
    int Kind(const std::string &path) override {
        if (folders.count(path)) return 1;
        for (const auto &f : folders)
            for (const FsEntry &e : f.second)
                if (e.path == path) return e.folder ? 1 : 0;
        return -1;
    }
    bool CanOpenExternally() override { return can_open; }
    void OpenExternally(const std::string &folder) override { opened_outside.push_back(folder); }
};

// ---------------------------------------------------------------- the explorer on a headless context
struct Bench {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    uint64_t now = 1000;
    FakeDisk disk;
    ExplorerState st;
    ExplorerText text;
    ExplorerOut out;
    int closes = 0, backs = 0;
    std::string picked;

    Bench() {
        FontSpec spec;
        spec.scale = 0.5f;
        fonts = BuildFonts(spec);
        ctx = ImGui::CreateContext(fonts ? fonts->atlas : nullptr);
        ImGui::SetCurrentContext(ctx);
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(1920, 1080);
        io.DeltaTime = 1.0f / 60.0f;
        if (fonts) {
            unsigned char *px = nullptr;
            int w = 0, h = 0;
            io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        }
        ui.SetFonts(fonts);
    }
    ~Bench() {
        ImGui::DestroyContext(ctx);
        FreeFonts(fonts);
    }
    void Frame(Input in = Input()) {
        ImGui::SetCurrentContext(ctx);
        now += 100;
        in.now_ms = now;
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        if (st.open) {
            out = explorer_view(ui, st, disk, text, ui.H() - ui.theme.m.hint_bar);
            if (out.closed) closes++;
            if (out.back_used) backs++;
            if (out.picked) picked = out.path;
        }
        ui.EndFrame();
        ImGui::Render();
    }
    void Press(Pad b) {
        Input in;
        in.pressed = Bit(b);
        in.pad_present = true;
        Frame(in);
        Frame();
    }
    void Focus(const std::string &id) {
        ImGui::SetCurrentContext(ctx);
        ui.SetFocus(id);
        Frame();
    }
    void Settle() {
        Frame();
        Frame();
    }
    // The line showing path, or -1.
    int Line(const std::string &path) const {
        for (size_t i = 0; i < st.lines.size(); ++i)
            if (st.lines[i].path == path) return static_cast<int>(i);
        return -1;
    }
    std::string LineId(const std::string &path) const { return "ex.e:" + std::to_string(Line(path)); }
};

static ExplorerRequest Request(ExplorerMode mode) {
    ExplorerRequest q;
    q.mode = mode;
    q.purpose = "game_copy";
    q.title = mode == ExplorerMode::Browse ? "Rainbow Road" : "Your game copy (.nup or .nx)";
    q.icon = "package";
    q.caption = "A .nup or .nx file, or the folder that holds exefs and romfs. It is read where it is and sent nowhere.";
    if (mode == ExplorerMode::PickFile) q.exts = {"nup", "nx"};
    if (mode == ExplorerMode::Browse) q.root = "/home/deck/mkw/mods/Rainbow Road", q.caption = "This mod's files, as they are on your disk.";
    return q;
}

// ---------------------------------------------------------------- 2. the explorer
static void test_explorer() {
    Bench b;
    ExplorerOpen(b.st, Request(ExplorerMode::PickFile));
    b.Settle();
    // Downloads (no start, nothing remembered), folders first, the .nup, not the text file nor the hidden one
    CHECK(b.st.path == "/home/deck/Downloads");
    CHECK(b.st.lines.size() == 3 && b.st.lines[0].name == "replays" && b.st.lines[1].name == "Screenshots 2026");
    CHECK(b.st.lines[2].match && !b.st.lines[2].dimmed && b.st.hidden == 2);
    CHECK_FOCUS(b, "ex.e:0");
    CHECK(b.out.hints.size() == 4 && b.out.hints[0].button == Pad::LB && b.out.hints[3].button == Pad::Start);

    // A into a folder, B back to where it came from with the focus on that folder, B again out
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck/Downloads/replays" && b.st.back.size() == 1);
    CHECK(b.st.lines.empty() && b.st.hidden == 1); // readme.md is not a .nup
    b.Press(Pad::Back);
    CHECK(b.st.path == "/home/deck/Downloads" && b.st.back.empty() && b.backs == 1);
    CHECK_FOCUS(b, "ex.e:0");
    // Y: every file, those that cannot be picked dimmed; again: only what can be
    b.Press(Pad::Y);
    CHECK(b.st.show_all && b.st.lines.size() == 5 && b.st.hidden == 0);
    CHECK(b.st.lines[b.Line("/home/deck/Downloads/notes.txt")].dimmed);
    b.Focus(b.LineId("/home/deck/Downloads/notes.txt"));
    b.Press(Pad::Accept);
    CHECK(b.st.open && b.picked.empty()); // not a .nup: nothing happens
    b.Press(Pad::Y);
    CHECK(!b.st.show_all && b.st.lines.size() == 3);

    // Start: the open folder in the system's file manager
    b.Press(Pad::Start);
    CHECK(b.disk.opened_outside.size() == 1 && b.disk.opened_outside[0] == "/home/deck/Downloads");
    // LB: the places, on the one the folder is in; a place opens; RB: back to the list
    b.Press(Pad::LB);
    CHECK_FOCUS(b, "ex.place:1");
    b.Press(Pad::Down);
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck/Desktop");
    b.Press(Pad::RB);
    CHECK(b.ui.Focus().rfind("ex.e:", 0) == 0 || b.st.lines.empty());
    // the Up button: the folder above, the focus on the one left
    b.Focus("ex.up");
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck");
    CHECK_FOCUS(b, b.LineId("/home/deck/Desktop"));
    b.Focus("ex.up");
    b.Press(Pad::Accept);
    b.Focus("ex.up");
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/");
    b.Focus("ex.up");
    b.Press(Pad::Accept);
    CHECK(b.st.path.empty() && b.st.lines.size() == 2); // "This computer": the card and the root
    // a crumb goes back up the path
    b.Focus("ex.place:1");
    b.Press(Pad::Accept);
    b.Focus(b.LineId("/home/deck/Downloads/replays"));
    b.Press(Pad::Accept);
    b.Focus("ex.crumb:1"); // Home > Downloads > replays
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck/Downloads");
    CHECK_FOCUS(b, b.LineId("/home/deck/Downloads/replays"));

    // the .nup: picked, and the explorer goes; the folder is remembered for the purpose
    b.Focus(b.LineId("/home/deck/Downloads/Mario Kart World 1.8.0.nup"));
    b.Press(Pad::Accept);
    CHECK(!b.st.open && b.picked == "/home/deck/Downloads/Mario Kart World 1.8.0.nup");
    CHECK(b.st.last.size() == 1 && b.st.last[0].second == "/home/deck/Downloads");

    // a folder to pick: X takes the open one, a file says why it cannot be taken
    b.picked.clear();
    ExplorerRequest folder = Request(ExplorerMode::PickFolder);
    folder.start = "/home/deck/Downloads/replays";
    ExplorerOpen(b.st, folder);
    b.Settle();
    CHECK(b.st.path == "/home/deck/Downloads/replays" && b.st.lines.empty() && b.st.last.size() == 1);
    b.Press(Pad::Y);
    b.Focus(b.LineId("/home/deck/Downloads/replays/readme.md"));
    b.Press(Pad::Accept);
    CHECK(b.st.open && b.st.note_tone == 2);
    b.Press(Pad::X);
    CHECK(!b.st.open && b.picked == "/home/deck/Downloads/replays");

    // a remembered folder that is gone: the nearest one still there
    b.disk.folders.erase("/home/deck/Downloads/replays");
    ExplorerOpen(b.st, Request(ExplorerMode::PickFolder));
    b.st.last = {{"game_copy", "/home/deck/Downloads/replays"}};
    b.Settle();
    CHECK(b.st.path == "/home/deck/Downloads");
    // a folder the system refuses: said, and the list stays empty
    b.disk.problems["/home/deck/Desktop"] = FsListing::Denied;
    b.Focus("ex.place:2");
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck/Desktop" && b.st.listing.problem == FsListing::Denied);
    b.Press(Pad::Back);
    b.Press(Pad::Back);
    CHECK(!b.st.open);

    // browse: a mod's files; no places, nothing above its folder, nothing to pick; Start still opens the folder
    b.disk.can_open = false;
    ExplorerOpen(b.st, Request(ExplorerMode::Browse));
    b.Settle();
    CHECK(b.st.path == "/home/deck/mkw/mods/Rainbow Road");
    CHECK(b.st.lines.size() == 3 && b.st.lines[0].name == "romfs" && b.st.hidden == 1); // .gamebanana hidden
    CHECK(b.out.hints.size() == 2 && b.out.hints[0].button == Pad::RB); // no places, no file manager here
    b.Press(Pad::LB);
    CHECK(b.ui.Focus().rfind("ex.place", 0) != 0);
    b.Focus("ex.up"); // not a stop at the mod's folder
    CHECK(b.ui.Focus() != "ex.up");
    b.Focus("ex.e:0");
    b.Press(Pad::Accept);
    CHECK(b.st.path == "/home/deck/mkw/mods/Rainbow Road/romfs");
    b.Focus("ex.up");
    b.Press(Pad::Accept);
    b.Focus("ex.up");
    CHECK(b.st.path == "/home/deck/mkw/mods/Rainbow Road" && b.ui.Focus() != "ex.up");
    b.Focus(b.LineId("/home/deck/mkw/mods/Rainbow Road/readme.txt"));
    b.Press(Pad::Accept);
    CHECK(b.st.open && b.picked == "/home/deck/Downloads/replays"); // a file opens nothing here
    b.Focus("ex.close");
    b.Press(Pad::Accept);
    CHECK(!b.st.open);
}

// ---------------------------------------------------------------- 3. the pictures
struct Shot {
    Ui ui;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 0;
    int frame = 0;
    FakeDisk disk;
    ExplorerState st;
    ExplorerText text;
    std::string focus;
    bool show_all = false;
};

static void shot_setup(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts;
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

// A page under it (the setup's header and a few lines), the explorer over it, the hint bar with its hints.
static void shot_draw(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    s.now += 1000;
    Input in;
    in.now_ms = s.now;
    in.pad_present = true;
    Ui &ui = s.ui;
    ui.BeginFrame(ImGui::GetBackgroundDrawList(), static_cast<float>(s.w), static_cast<float>(s.h), in);
    const Palette &p = ui.theme.pal;
    ui.RectFill(0, 0, ui.W(), ui.H(), p.background);
    ui.PageHeader("package", "Game files");
    ui.Text(Weight::ExtraBold, ui.theme.type.display, 120, 170, p.text, "Welcome");
    ui.Note("Choose your copy of the game to set it up.", 100, 260, 900);
    if (s.frame == 1 && s.show_all) s.st.show_all = true;
    const ExplorerOut out = explorer_view(ui, s.st, s.disk, s.text, ui.H() - ui.theme.m.hint_bar);
    if (s.frame >= 1 && !s.focus.empty()) ui.SetFocus(s.focus);
    std::vector<Hint> hints = out.hints;
    hints.push_back({Pad::Back, ui.strings.back});
    hints.push_back({Pad::Accept, ui.strings.ok});
    ui.HintBar(hints);
    ui.EndFrame();
    s.frame++;
}

static uitest::Image shoot(const std::string &what, Scheme scheme, int w, int h) {
    Shot s;
    s.w = w, s.h = h;
    s.ui.theme = Theme(scheme, Contrast::Normal);
    if (what == "file") {
        ExplorerOpen(s.st, Request(ExplorerMode::PickFile));
    } else if (what == "folder") {
        ExplorerOpen(s.st, Request(ExplorerMode::PickFolder));
        s.focus = "ex.e:0";
    } else {
        ExplorerOpen(s.st, Request(ExplorerMode::Browse));
        s.focus = "ex.e:0";
    }
    uitest::Image img = uitest::render_frame(w, h, IM_COL32(0, 0, 0, 255), shot_draw, &s, shot_setup);
    FreeFonts(s.fonts);
    return img;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s GOLDEN_DIR OUT_DIR [--full]\n", argv[0]);
        return 2;
    }
    const std::string gold = argv[1], out = argv[2];
    const bool full = argc > 3 && !strcmp(argv[3], "--full");

    test_paths();
    test_explorer();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);

    uitest::GoldenOptions opt;
    opt.tolerance = 8;
    opt.max_ratio = 0.004;
    const struct {
        const char *what;
        Scheme scheme;
        const char *name;
    } shots[] = {{"file", Scheme::Light, "pages_explorer"}, {"folder", Scheme::Dark, "pages_explorer_dark"}, {"browse", Scheme::Light, "pages_explorer_browse"}};
    for (const auto &shot : shots) {
        const uitest::Image img = shoot(shot.what, shot.scheme, 960, 540);
        if (shoot(shot.what, shot.scheme, 960, 540).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", shot.name);
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, shot.name, img, opt)) g_fails++;
        if (full) uitest::png_write(out + "/" + shot.name + ".full.png", shoot(shot.what, shot.scheme, 1920, 1080));
    }
    std::printf(g_fails ? "FAILED %d\n" : "ok\n", g_fails);
    return g_fails ? 1 : 0;
}
