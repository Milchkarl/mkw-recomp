// Test of the native Settings and Mods pages (runtime/ui/pages: settings_rows.cpp, settings_view.cpp, mods_view.cpp)
// with no window, GPU, runtime or mod:
//   1. the settings rows' logic: the recorder's row copied, what a press sends (toggle, choice, slider with and
//      without an automatic value, binding), which rows show (dependents hidden, locked rows kept, headings pruned);
//   2. the Settings page over a fake recorder, driven through kit::Input: the tabs, the cascade of a switch that
//      brings its dependents, a locked row, the sliders, the reset's question, a binding's capture, Back and LB / RB;
//   3. the Mods page over a fake list of mods: the filters, the switch, X and Y, the drawer, Options (a mod's own
//      page and the older kind), Delete, the import's steps, a conflict;
//   4. both pages rasterised on the CPU (tests/ui/harness) at 960 x 540 against golden PNGs.
// Usage: t_ui_pages_settings_mods GOLDEN_DIR OUT_DIR [--full]   (UPDATE_GOLDEN=1 rewrites the goldens; --full also
//        writes each picture at 1920 x 1080 to OUT_DIR as <name>.full.png, to look at, never compared)
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "golden.h"
#include "raster.h"

#include "kit.h"
#include "mods_view.h"
#include "pages.h"
#include "settings_rows.h"
#include "settings_view.h"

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

// The focus is on `id`; says where it is when not.
#define CHECK_FOCUS(bench, id)                                                                                  \
    do {                                                                                                        \
        if ((bench).ui.Focus() != (id)) {                                                                       \
            std::printf("FAIL %s:%d: the focus is on \"%s\"\n", __FILE__, __LINE__, (bench).ui.Focus().c_str()); \
            g_fails++;                                                                                          \
        }                                                                                                       \
    } while (0)

// ---------------------------------------------------------------- rows for the checks
static SetRow Row(uint32_t kind, const char *id, const char *label, const char *value = "", uint32_t flags = 0) {
    SetRow r;
    r.kind = kind, r.id = id, r.label = label, r.value = value, r.flags = flags;
    return r;
}

static SetRow Slider(const char *id, const char *label, double num, double lo, double hi, double step, uint32_t flags = 0) {
    SetRow r = Row(MKW_SET_SLIDER, id, label, SetNumber(num, step).c_str(), flags);
    r.num = num, r.lo = lo, r.hi = hi, r.step = step;
    r.value_text = r.value;
    return r;
}

static SetRow Choice(const char *id, const char *label, std::vector<std::string> values, std::vector<std::string> names, int current, uint32_t flags = 0) {
    SetRow r = Row(MKW_SET_CHOICE, id, label, current >= 0 ? values[static_cast<size_t>(current)].c_str() : "?", flags);
    r.values = std::move(values), r.names = std::move(names), r.current = current;
    return r;
}

// ---------------------------------------------------------------- 1. logic
static void test_rows_logic() {
    // the recorder's row, as the runtime hands it
    const char *values[] = {"", "720", "1080"}, *names[] = {"Automatic", "720p", "1080p"};
    MkwSettingRow raw;
    memset(&raw, 0, sizeof raw);
    raw.size = sizeof raw;
    raw.kind = MKW_SET_CHOICE;
    raw.flags = MKW_SETF_RESTART;
    raw.capture_cell = -1;
    raw.id = "MKW_RESOLUTION";
    raw.label = "Resolution";
    raw.value = "1080";
    raw.n_choices = 3, raw.current = 2, raw.def = 7; // a default outside the list: none
    raw.choice_values = values, raw.choice_names = names;
    SetRow r;
    CHECK(CopySetRow(&raw, r));
    CHECK(r.id == "MKW_RESOLUTION" && r.names.size() == 3 && r.names[1] == "720p" && r.current == 2 && r.def == -1);
    CHECK(r.desc.empty() && r.note.empty() && r.step == 1); // NULL strings and a zero step are made safe
    CHECK(!CopySetRow(nullptr, r));
    raw.size = 4;
    CHECK(!CopySetRow(&raw, r)); // too short to be a row
    raw.size = sizeof raw;
    std::string longer(3000, 'x');
    longer += "\xC3\xA9";
    raw.label = longer.c_str();
    CHECK(CopySetRow(&raw, r) && r.label.size() == kMaxSetText);

    CHECK(SetNumber(59.6, 1) == "60" && SetNumber(0.35000001, 0.05) == "0.35" && SetNumber(-3, 1) == "-3");
    CHECK(ToggleFlip(Row(MKW_SET_TOGGLE, "A", "a", "1")) == "0" && ToggleFlip(Row(MKW_SET_TOGGLE, "A", "a", "0")) == "1");

    std::string out;
    SetRow c = Choice("C", "c", {"a", "b", "c"}, {"A", "B", "C"}, 1);
    CHECK(ChoiceStep(c, 1, out) && out == "c");
    CHECK(ChoiceStep(c, -1, out) && out == "a");
    c.current = 2;
    CHECK(!ChoiceStep(c, 1, out)); // the ends stop
    c.current = -1;
    CHECK(ChoiceStep(c, -1, out) && out == "a"); // a value that is not in the list: the first

    SetRow s = Slider("S", "s", 50, 0, 300, 10);
    CHECK(SliderStep(s, 1, false, out) && out == "60");
    CHECK(SliderStep(s, -1, true, out) && out == "40"); // 30 steps: held goes one at a time
    s = Slider("S", "s", 100, 0, 1000, 10);
    CHECK(SliderStep(s, 1, true, out) && out == "200"); // over 40 steps: ten at a time
    s.num = 1000;
    CHECK(!SliderStep(s, 1, false, out));
    s = Slider("S", "s", 0.2, 0.2, 1.5, 0.05);
    CHECK(SliderStep(s, 1, false, out) && out == "0.25" && !SliderStep(s, -1, false, out));
    CHECK(SliderAt(s, 0.61, out) && out == "0.6" && !SliderAt(s, 0.21, out));

    SetRow a = Slider("F", "f", 30, 30, 240, 1, MKW_SETF_AUTO); // a slider with an automatic value under lo
    a.auto_start = 60;
    CHECK(!SliderAuto(a));
    CHECK(SliderStep(a, -1, false, out) && out.empty()); // left from the lowest: automatic
    CHECK(SliderAt(a, 29.2, out) && out.empty());
    a.value.clear();
    a.num = 29;
    CHECK(SliderAuto(a) && !SliderStep(a, -1, false, out) && !SliderAt(a, 29, out));
    CHECK(SliderStep(a, 1, false, out) && out == "60"); // right from automatic: where automatic stands now
    CHECK(SliderAt(a, 120.4, out) && out == "120");
    CHECK(BindCapture(2) == "capture:2" && BindClear(0) == "clear:0");
    CHECK(SetTabKey(0) == "screen" && SetTabKey(6) == "hacks" && SetTabKey(9) == "tab9" && std::string(SetTabIcon(42)) == "settings");

    // what shows
    const SetRow free_row = Row(MKW_SET_TOGGLE, "A", "a", "1");
    const SetRow dependent = Row(MKW_SET_SLIDER, "B", "b", "", MKW_SETF_DISABLED);
    const SetRow env = Row(MKW_SET_TOGGLE, "C", "c", "1", MKW_SETF_DISABLED | MKW_SETF_ENV);
    const SetRow hack = Row(MKW_SET_TOGGLE, "D", "d", "0", MKW_SETF_DISABLED | MKW_SETF_DIM);
    CHECK(SetRowVisible(free_row) && !SetRowLocked(free_row));
    CHECK(!SetRowVisible(dependent) && !SetRowLocked(dependent));
    CHECK(SetRowVisible(env) && SetRowLocked(env) && SetRowVisible(hack) && SetRowLocked(hack));
    CHECK(SetRowChanged(free_row) && !SetRowChanged(Row(MKW_SET_TOGGLE, "A", "a", "1", MKW_SETF_DEFAULT)));
    CHECK(!SetRowChanged(env) && !SetRowChanged(Row(MKW_SET_BUTTON, "##x", "x")));

    std::vector<SetRow> rows = {
        Row(MKW_SET_TEXT, "", "A paragraph before any heading"), // 0
        free_row,                                                // 1
        Row(MKW_SET_GROUP, "", "Only dependents"),               // 2: nothing left under it
        dependent,                                               // 3
        Row(MKW_SET_GROUP, "", "Controllers"),                   // 4: a paragraph is something
        Row(MKW_SET_TEXT, "", "No controller is connected"),     // 5
        Row(MKW_SET_GROUP, "", "Buttons"),                       // 6
        Row(MKW_SET_INFO, kSetBindHeaderId, ""),                 // 7
        Row(MKW_SET_BIND, "BIND_A", "Accelerate"),               // 8
        Row(MKW_SET_GROUP, "", "Columns without rows"),          // 9: only the column titles
        Row(MKW_SET_INFO, kSetBindHeaderId, ""),                 // 10
    };
    CHECK((SetLayout(rows) == std::vector<int>{0, 1, 4, 5, 6, 7, 8}));
    rows[3].flags = 0; // the switch it hangs on came on: the row and its heading are back
    CHECK((SetLayout(rows) == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8}));
    CHECK(SetLayout({}).empty());

    // the Mods page's filters
    std::vector<ModItem> mods(3);
    mods[0].name = "a", mods[0].enabled = true;
    mods[1].name = "b";
    mods[2].name = "c", mods[2].enabled = true, mods[2].has_update = true;
    CHECK((ModsFiltered(mods, ModsFilter::All) == std::vector<int>{0, 1, 2}));
    CHECK((ModsFiltered(mods, ModsFilter::On) == std::vector<int>{0, 2}) && (ModsFiltered(mods, ModsFilter::Off) == std::vector<int>{1}));
    CHECK((ModsFiltered(mods, ModsFilter::Updates) == std::vector<int>{2}));
    ModsFilter f = ModsFilter::Updates;
    CHECK(ModsFilters(mods, &f).size() == 4 && f == ModsFilter::Updates);
    mods[2].has_update = false;
    CHECK(ModsFilters(mods, &f).size() == 3 && f == ModsFilter::All); // its chip went: back to All
    CHECK(ModsFilters({}, &f).empty());
}

// ---------------------------------------------------------------- the fake recorder
struct FakeSettings final : SettingsSource {
    std::map<std::string, std::string> v = {{"FULLSCREEN", "1"}, {"HDR", "0"}, {"HDR_PEAK", "400"}, {"WINDOW", "720"}, {"QUALITY", "high"},
                                            {"SCALE", "100"},    {"FPS", ""},  {"TURBO", "0"}};
    std::vector<std::string> sets; // "tab:id=value"
    int resets = 0, backs = 0, embedded = 0, embedded_entered = 0;
    bool in_game = false, capturing = false, mod_tab = true;
    int capture_cell = -1;
    std::string status;

    std::vector<SettingsTab> Tabs() override {
        std::vector<SettingsTab> t;
        auto add = [&](int index, const char *title, bool quiet) {
            SettingsTab x;
            x.key = SetTabKey(index), x.title = title, x.icon = SetTabIcon(index), x.index = index, x.quiet = quiet;
            t.push_back(x);
        };
        add(0, "Screen", false);
        add(1, "Graphics", false);
        add(3, "Controls", false);
        if (mod_tab) {
            SettingsTab x;
            x.key = "mod0", x.title = "A Mod", x.icon = "package", x.kind = SettingsTab::Embedded;
            t.push_back(x);
        }
        add(5, "Advanced", true);
        return t;
    }

    std::vector<SetRow> Rows(const SettingsTab &tab) override {
        std::vector<SetRow> r;
        const bool hdr = v["HDR"] == "1";
        switch (tab.index) {
        case 0: {
            r.push_back(Row(MKW_SET_GROUP, "", "Display"));
            SetRow full = Row(MKW_SET_TOGGLE, "FULLSCREEN", "Full screen", v["FULLSCREEN"].c_str(), v["FULLSCREEN"] == "1" ? MKW_SETF_DEFAULT : 0);
            full.desc = "Fills the whole screen.";
            r.push_back(full);
            r.push_back(Choice("WINDOW", "Window size", {"720", "1080", "1440"}, {"1280 x 720", "1920 x 1080", "2560 x 1440"},
                               v["WINDOW"] == "720" ? 0 : v["WINDOW"] == "1080" ? 1 : 2, v["WINDOW"] == "720" ? MKW_SETF_DEFAULT : 0));
            r.push_back(Row(MKW_SET_TOGGLE, "HDR", "HDR", v["HDR"].c_str(), MKW_SETF_RESTART | (hdr ? 0 : MKW_SETF_DEFAULT)));
            SetRow peak = Slider("HDR_PEAK", "Peak brightness", atof(v["HDR_PEAK"].c_str()), 100, 2000, 50, MKW_SETF_DEFAULT | (hdr ? 0 : MKW_SETF_DISABLED));
            if (!hdr) peak.note = "Needs HDR";
            r.push_back(peak);
            r.push_back(Row(MKW_SET_GROUP, "", "HDR extras"));
            r.push_back(Row(MKW_SET_TOGGLE, "HDR_UI", "Brighter menus", "0", MKW_SETF_DEFAULT | (hdr ? 0 : MKW_SETF_DISABLED)));
            break;
        }
        case 1: {
            SetRow q = Choice("QUALITY", "Quality", {"low", "high", "custom"}, {"Performance", "Quality", "Custom"}, v["QUALITY"] == "low" ? 0 : v["QUALITY"] == "high" ? 1 : 2);
            q.desc = "A preset for the four rows under it.";
            r.push_back(q);
            SetRow scale = Slider("SCALE", "Resolution scale", atof(v["SCALE"].c_str()), 50, 200, 5, MKW_SETF_INDENT | MKW_SETF_DEFAULT);
            scale.value_text = v["SCALE"] + " %";
            r.push_back(scale);
            const bool automatic = v["FPS"].empty();
            SetRow fps = Slider("FPS", "Frame rate limit", automatic ? 29 : atof(v["FPS"].c_str()), 30, 240, 1, MKW_SETF_AUTO | (automatic ? MKW_SETF_DEFAULT : 0));
            fps.auto_start = 60;
            fps.value = v["FPS"];
            fps.value_text = automatic ? "Automatic" : v["FPS"];
            r.push_back(fps);
            SetRow vsync = Row(MKW_SET_TOGGLE, "VSYNC", "VSync", "1", MKW_SETF_DISABLED | MKW_SETF_ENV | MKW_SETF_DEFAULT);
            vsync.note = "Set by the environment: MKW_VSYNC";
            r.push_back(vsync);
            r.push_back(Row(MKW_SET_GROUP, "", "This computer"));
            SetRow gpu = Row(MKW_SET_INFO, "##gpu", "Graphics card");
            gpu.value_text = "Radeon RX 7800 XT";
            r.push_back(gpu);
            SetRow best = Row(MKW_SET_BUTTON, "##autoset", "Best settings for this computer");
            best.desc = "Measures the graphics card and sets the rows above.";
            r.push_back(best);
            r.push_back(Row(MKW_SET_TEXT, "", "A paragraph of the tab, wrapped to the pane like the launcher's notes."));
            break;
        }
        case 3: {
            r.push_back(Row(MKW_SET_GROUP, "", "Buttons"));
            SetRow head = Row(MKW_SET_INFO, kSetBindHeaderId, "");
            head.cells[0] = "Key 1", head.cells[1] = "Key 2", head.cells[2] = "Controller";
            r.push_back(head);
            SetRow a = Row(MKW_SET_BIND, "BIND_A", "Accelerate");
            a.cells[0] = "W", a.cells[2] = "A";
            a.cell_enabled[0] = a.cell_enabled[1] = a.cell_enabled[2] = true;
            if (capturing) a.flags |= MKW_SETF_CAPTURE, a.capture_cell = capture_cell;
            r.push_back(a);
            SetRow b = Row(MKW_SET_BIND, "BIND_STICK", "Steer");
            b.cells[0] = "A", b.cells[1] = "D", b.cells[2] = "Left stick";
            b.cell_enabled[0] = b.cell_enabled[1] = true; // the stick stays the stick
            r.push_back(b);
            r.push_back(Row(MKW_SET_BUTTON, "##binds_reset", "Reset the buttons"));
            break;
        }
        case 5: {
            r.push_back(Row(MKW_SET_TEXT, "", "For testing: these can break the game.", "", MKW_SETF_WARNING | MKW_SETF_DIM));
            SetRow turbo = Row(MKW_SET_TOGGLE, "TURBO", "Turbo", v["TURBO"].c_str(), MKW_SETF_DISABLED | MKW_SETF_DIM | MKW_SETF_DEFAULT);
            turbo.note = "A mod keeps this off";
            r.push_back(turbo);
            SetRow reset = Row(MKW_SET_BUTTON, kSetResetId, "Reset all settings to defaults", "", MKW_SETF_DIM);
            reset.desc = "Every setting goes back to its default.";
            r.push_back(reset);
            break;
        }
        default: break;
        }
        return r;
    }

    bool Set(const SettingsTab &tab, const std::string &id, const std::string &value) override {
        sets.push_back(tab.key + ":" + id + "=" + value);
        if (v.count(id)) v[id] = value;
        return true;
    }
    void ResetAll() override { resets++; }
    std::string Status() override { return status; }
    bool InGame() override { return in_game; }
    bool Capturing() override { return capturing; }
    void Embedded(const SettingsTab &, Ui &, const Rect &, bool entered) override { embedded++, embedded_entered += entered ? 1 : 0; }
    void BackUsed() override { backs++; }
};

// ---------------------------------------------------------------- the fake disk the Mods page's explorer shows
struct FakeFiles final : FileSource {
    std::vector<FsPlace> Places() override {
        FsPlace d;
        d.kind = PlaceKind::Downloads, d.path = "/home/deck/Downloads";
        return {d};
    }
    FsListing List(const std::string &folder) override {
        FsListing l;
        l.path = folder;
        auto add = [&](const char *name, bool dir) {
            FsEntry e;
            e.name = name, e.path = folder + "/" + name, e.folder = dir, e.size = dir ? -1 : 2048, e.mtime = 1795262400;
            l.entries.push_back(e);
        };
        if (folder == "/home/deck/Downloads") add("a-mod.zip", false), add("photo.png", false);
        else if (folder == "/game/mods/photo-mode") add("plugin", true), add("romfs", true), add("mod.json", false);
        else if (folder != "/home/deck" && folder != "/home" && folder != "/") l.problem = FsListing::Missing;
        return l;
    }
    int Kind(const std::string &path) override { return path.find('.') != std::string::npos ? 0 : 1; }
};

// ---------------------------------------------------------------- the fake mods
struct FakeMods final : ModsSource {
    std::vector<ModItem> mods;
    std::vector<std::string> calls; // "toggle a 1", "remove a", "pick zip" ...
    ModsImport imp;
    std::vector<ModsConflict> conflicts;
    std::vector<Hint> hints;
    bool merging = false;
    int backs = 0, enters = 0, legacy = 0, legacy_opened = 0;

    FakeMods() {
        ModItem a;
        a.name = "better-tracks", a.title = "Better Tracks", a.detail = "128 game files", a.enabled = true, a.has_update = true;
        a.folder = "/game/mods/better-tracks", a.files = 131;
        // installed from GameBanana: what it said of the mod
        ModMetaParse("{\"source\": \"gamebanana\", \"id\": 600123, \"name\": \"Better Tracks Remix\", \"author\": \"mkfan\", "
                     "\"version\": \"1.2\", \"category\": \"Tracks\", \"license\": \"CC BY 4.0\", \"url\": \"https://gamebanana.com/mods/600123\", "
                     "\"text\": \"Every cup's tracks with brighter skies and new shortcuts.\\nWhat it changes:\\n\\u2022 Rainbow Road at night, "
                     "with the old lights back on the rails\\n\\u2022 Shorter cuts on two desert tracks\\nTell me what you think!\", "
                     "\"file_name\": \"BetterTracks_v1.2.zip\", \"file_size\": 12300000, \"likes\": 128, \"downloads\": 3400, "
                     "\"views\": 9100, \"installed\": 1795262400, \"thumb\": \"thumb.png\"}",
                     &a.gb);
        ModItem b;
        b.name = "photo-mode", b.title = "Photo Mode", b.detail = "3 game files  -  code: 2 switches", b.enabled = true, b.code = true;
        b.options_page = "mod:photo-mode/options";
        b.folder = "/game/mods/photo-mode", b.files = 6;
        b.warnings.push_back("Native plugin: runs its own program on your computer alongside the game. Enable it only if you trust where it comes from");
        ModItem c;
        c.name = "old-plugin", c.title = "An Older Plugin", c.detail = "code", c.code = true, c.legacy_options = true;
        ModItem d;
        d.name = "music-pack", d.title = "Music Pack With A Long Name That Does Not Fit Beside Everything Else On Its Line", d.detail = "1 game file";
        mods = {a, b, c, d};
    }
    ModItem *At(const std::string &name) {
        for (ModItem &m : mods)
            if (m.name == name) return &m;
        return nullptr;
    }
    void Enter() override { enters++; }
    std::vector<ModItem> Mods() override { return mods; }
    void Toggle(const std::string &name, bool on) override {
        calls.push_back("toggle " + name + (on ? " 1" : " 0"));
        if (ModItem *m = At(name)) m->enabled = on;
    }
    void Remove(const std::string &name) override {
        calls.push_back("remove " + name);
        for (size_t i = 0; i < mods.size(); ++i)
            if (mods[i].name == name) {
                mods.erase(mods.begin() + static_cast<long>(i));
                break;
            }
    }
    void Update(const std::string &name) override { calls.push_back("update " + name); }
    ModsImport Import() override { return imp; }
    void Pick(bool zip) override { calls.push_back(zip ? "pick zip" : "pick folder"); }
    FakeFiles disk;
    bool explorer = true; // the page has a file explorer (false: the system's dialog through Pick)
    FileSource *Files() override { return explorer ? &disk : nullptr; }
    void Picked(const std::string &path, bool zip) override { calls.push_back(std::string(zip ? "picked zip " : "picked folder ") + path); }
    void OpenUrl(const std::string &url) override { calls.push_back("url " + url); }
    void SetImportName(const std::string &name) override { calls.push_back("name " + name); }
    void AckRisk() override {
        calls.push_back("ack");
        imp.risk_acked = true;
    }
    void StartImport() override { calls.push_back("import"); }
    void ImportVariant(const std::string &v) override { calls.push_back("variant " + v); }
    void CancelImport() override { calls.push_back("cancel"); }
    void ClearImport() override {
        calls.push_back("clear");
        imp = ModsImport();
    }
    bool Merging() override { return merging; }
    std::vector<ModsConflict> Conflicts() override { return conflicts; }
    void SetWinner(const ModsConflict &c, int choice) override {
        calls.push_back("winner " + c.inner + " " + std::to_string(choice));
        for (ModsConflict &x : conflicts)
            if (x.inner == c.inner) x.winner = choice, x.resolved = true;
    }
    void KeepWinners() override { calls.push_back("keep"); }
    void LegacyOptions(const ModItem &, Ui &, const Rect &, bool opened) override { legacy++, legacy_opened += opened ? 1 : 0; }
    void BackUsed() override { backs++; }
    void Hints(const std::vector<Hint> &h) override { hints = h; }
    bool Called(const std::string &what) const {
        for (const std::string &c : calls)
            if (c == what) return true;
        return false;
    }
};

// ---------------------------------------------------------------- a page on a headless context
struct Bench {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    uint64_t now = 1000;
    std::function<void(Ui &, const ShellCtx &, PageRect)> page;
    std::vector<std::string> opened;
    std::string arg;
    bool entered = true;

    Bench() {
        FontSpec spec;
        spec.scale = 0.5f; // small bakes: the checks do not look at pixels
        fonts = BuildFonts(spec);
        ctx = ImGui::CreateContext(fonts ? fonts->atlas : nullptr);
        ImGui::SetCurrentContext(ctx); // CreateContext keeps another current context current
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
    static void OnOpen(void *self, const char *id) { static_cast<Bench *>(self)->opened.push_back(id ? id : ""); }
    // One frame, 100 ms after the last; the page fills the stage between a header and a hint bar, as in the shell.
    void Frame(Input in = Input()) {
        ImGui::SetCurrentContext(ctx);
        now += 100;
        in.now_ms = now;
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        ShellCtx c = {};
        c.open = OnOpen;
        c.self = this;
        c.arg = arg.empty() ? nullptr : arg.c_str();
        c.entered = entered ? 1 : 0;
        entered = false;
        page(ui, c, PageRect{0, ui.theme.m.header, ui.W(), ui.H() - ui.theme.m.header - ui.theme.m.hint_bar});
        ui.EndFrame();
        ImGui::Render();
    }
    void Press(Pad b) {
        Input in;
        in.pressed = Bit(b);
        in.pad_present = true;
        Frame(in);
        Frame(); // what the press did is drawn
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
};

// ---------------------------------------------------------------- 2. the Settings page
static void test_settings_page() {
    Bench b;
    FakeSettings src;
    SettingsText text;
    text.start_note = "Changes are saved at once and apply when the game starts.";
    SettingsState st;
    b.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { settings_view(ui, c, r, src, text, st); };

    // "settings/graphics": that tab, the focus on its entry
    b.arg = "graphics";
    b.Settle();
    CHECK(st.selected == "graphics" && b.ui.Focus() == "settings.side:graphics");
    b.Press(Pad::Up); // the focus selects
    CHECK(st.selected == "screen" && b.ui.Focus() == "settings.side:screen");

    // into the rows: the first one; a toggle
    b.Press(Pad::Right);
    CHECK_FOCUS(b, "set:screen:FULLSCREEN");
    b.Press(Pad::Accept);
    CHECK(src.sets.size() == 1 && src.sets[0] == "screen:FULLSCREEN=0");
    // a choice: its list in a modal, the chosen one first
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:screen:WINDOW");
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("choice:set:screen:WINDOW"));
    b.Press(Pad::Down);
    b.Press(Pad::Accept);
    CHECK(!b.ui.AnyModal() && src.v["WINDOW"] == "1080");

    // the cascade: the rows that hang on HDR are not there, nor the heading that has only them, until it is on
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:screen:HDR");
    b.Focus("set:screen:HDR_PEAK"); // not a stop: the focus cannot go there
    CHECK(b.ui.Focus() != "set:screen:HDR_PEAK");
    b.Focus("set:screen:HDR");
    CHECK_FOCUS(b, "set:screen:HDR");
    b.Press(Pad::Accept);
    CHECK(src.v["HDR"] == "1");
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:screen:HDR_PEAK");
    b.Press(Pad::Right); // a slider: left and right are its own
    CHECK(src.v["HDR_PEAK"] == "450" && b.ui.Focus() == "set:screen:HDR_PEAK");
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:screen:HDR_UI");

    // Back from a row: the list of tabs, and the shell is told the press was used; from there it is the shell's
    b.Press(Pad::Back);
    CHECK(b.ui.Focus() == "settings.side:screen" && src.backs == 1);
    b.Press(Pad::Back);
    CHECK(src.backs == 1);

    // RB / LB step through the tabs, around the ends
    b.Press(Pad::RB);
    CHECK(st.selected == "graphics" && b.ui.Focus() == "settings.side:graphics");
    b.Press(Pad::LB);
    b.Press(Pad::LB);
    CHECK(st.selected == "advanced");
    b.Press(Pad::RB);
    b.Press(Pad::RB);
    CHECK(st.selected == "graphics");

    // a slider with an automatic value; a row the environment fixed takes the focus and no press; an action
    b.Press(Pad::Right);
    CHECK_FOCUS(b, "set:graphics:QUALITY");
    b.Press(Pad::Down);
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:graphics:FPS");
    b.Press(Pad::Left); // automatic already
    CHECK(src.v["FPS"].empty());
    b.Press(Pad::Right);
    CHECK(src.v["FPS"] == "60");
    b.Press(Pad::Left);
    CHECK(src.v["FPS"] == "59");
    const size_t before = src.sets.size();
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "set:graphics:VSYNC");
    b.Press(Pad::Accept);
    CHECK(src.sets.size() == before);
    b.Press(Pad::Down); // the graphics card is only shown: no stop
    CHECK_FOCUS(b, "set:graphics:##autoset");
    b.Press(Pad::Accept);
    CHECK(src.sets.back() == "graphics:##autoset=press");

    // bindings: A captures a cell, X clears it; while the runtime captures, no press is the page's
    b.Press(Pad::Back);
    b.Press(Pad::Down);
    CHECK(st.selected == "controls");
    b.Press(Pad::Right);
    CHECK_FOCUS(b, "set:controls:BIND_A#0");
    b.Press(Pad::Right);
    b.Press(Pad::X);
    CHECK(src.sets.back() == "controls:BIND_A=clear:1");
    b.Press(Pad::Accept);
    CHECK(src.sets.back() == "controls:BIND_A=capture:1");
    src.capturing = true, src.capture_cell = 1;
    const size_t frozen = src.sets.size();
    const int backs = src.backs;
    b.Press(Pad::Accept);
    b.Press(Pad::X);
    b.Press(Pad::RB);
    CHECK(src.sets.size() == frozen && st.selected == "controls");
    b.Press(Pad::Back); // Esc cancels the capture in the runtime: not a way out of the page
    CHECK(src.backs == backs + 1 && b.ui.Focus() == "set:controls:BIND_A#1");
    src.capturing = false;
    b.Press(Pad::Down);
    b.Press(Pad::Right); // the stick's cell takes the focus but no press
    CHECK_FOCUS(b, "set:controls:BIND_STICK#2");
    b.Press(Pad::Accept);
    CHECK(src.sets.size() == frozen);

    // a mod's tab of the in-game menu: the source draws it, told when it comes on
    b.Press(Pad::Back);
    b.Press(Pad::Down);
    CHECK(st.selected == "mod0" && src.embedded > 0 && src.embedded_entered == 1);

    // Advanced: a locked row, and the reset asks first
    b.Press(Pad::Down);
    CHECK(st.selected == "advanced");
    b.Press(Pad::Right);
    CHECK_FOCUS(b, "set:advanced:TURBO");
    const size_t locked = src.sets.size();
    b.Press(Pad::Accept);
    CHECK(src.sets.size() == locked);
    b.Press(Pad::Down);
    CHECK_FOCUS(b, std::string("set:advanced:") + kSetResetId);
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("settings.reset") && src.resets == 0);
    b.Press(Pad::Accept); // Cancel has the focus
    CHECK(!b.ui.AnyModal() && src.resets == 0);
    b.Press(Pad::Accept);
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(!b.ui.AnyModal() && src.resets == 1 && src.sets.size() == locked);

    // a tab that went away (a mod turned off) leaves the page on a tab that is there
    st.selected = "mod0";
    src.mod_tab = false;
    b.Settle();
    CHECK(st.selected == "screen");
}

// ---------------------------------------------------------------- 3. the Mods page
static void test_mods_page() {
    Bench b;
    FakeMods src;
    ModsText text;
    text.risk = "Mods are made by other people.";
    ModsPageState st;
    b.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { mods_view(ui, c, r, src, text, st); };
    b.Settle();
    CHECK(src.enters == 1);

    // a line: X turns it off, its switch is a stop of its own, Y turns them all off and back on in their order
    b.Focus("mods.line:better-tracks");
    CHECK(src.hints.size() == 2 && src.hints[0].button == Pad::X && src.hints[1].label == text.all_off);
    b.Press(Pad::X);
    CHECK(src.Called("toggle better-tracks 0"));
    b.Press(Pad::Right); // Update, then the switch
    CHECK_FOCUS(b, "mods.upd:better-tracks");
    b.Press(Pad::Accept);
    CHECK(src.Called("update better-tracks"));
    b.Press(Pad::Right);
    CHECK_FOCUS(b, "mods.sw:better-tracks");
    b.Press(Pad::Accept);
    CHECK(src.At("better-tracks")->enabled);
    src.calls.clear();
    b.Press(Pad::Y);
    CHECK(src.calls.size() == 2 && !src.At("better-tracks")->enabled && !src.At("photo-mode")->enabled);
    CHECK(st.turned_off.size() == 2 && src.hints.back().label == text.all_on);
    b.Press(Pad::Y);
    CHECK(src.calls.size() == 4 && src.calls[2] == "toggle better-tracks 1" && src.calls[3] == "toggle photo-mode 1" && st.turned_off.empty());

    // the filters: a chip each; Updates is there while a mod has one
    b.Focus("mods.filter:" + std::to_string(static_cast<int>(ModsFilter::Off)));
    b.Press(Pad::Accept);
    CHECK(st.filter == ModsFilter::Off);
    b.Focus("mods.line:better-tracks"); // not in this list: the focus cannot go there
    CHECK(b.ui.Focus() != "mods.line:better-tracks" && st.drawer.empty());
    b.Focus("mods.filter:" + std::to_string(static_cast<int>(ModsFilter::Updates)));
    b.Press(Pad::Accept);
    CHECK(st.filter == ModsFilter::Updates);
    src.At("better-tracks")->has_update = false;
    b.Settle();
    CHECK(st.filter == ModsFilter::All);

    // Options: a mod's own page is the shell's to open; the older kind is drawn here, Back leaves it
    b.Focus("mods.opt:photo-mode");
    b.Press(Pad::Accept);
    CHECK(b.opened.size() == 1 && b.opened[0] == "mod:photo-mode/options");
    src.At("old-plugin")->enabled = true; // Options only while a mod is on
    b.Settle();
    b.Focus("mods.opt:old-plugin");
    b.Press(Pad::Accept);
    CHECK(st.legacy == "old-plugin" && src.legacy > 0 && src.legacy_opened == 1);
    b.Press(Pad::Back);
    CHECK(st.legacy.empty() && src.backs == 1);

    // A on a line: its details in a drawer, which has the input; Back closes it
    b.Focus("mods.line:photo-mode");
    b.Press(Pad::Accept);
    CHECK(st.drawer == "photo-mode");
    b.Settle();
    CHECK_FOCUS(b, "mods.d.on");
    b.Press(Pad::Accept);
    CHECK(!src.At("photo-mode")->enabled);
    b.Settle();
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() != "mods.d.options"); // off: no Options
    b.Focus("mods.d.on");
    b.Press(Pad::Accept);
    CHECK(src.At("photo-mode")->enabled);
    b.Settle();
    b.Press(Pad::Down);
    CHECK_FOCUS(b, "mods.d.options");
    b.Press(Pad::Accept);
    CHECK(b.opened.size() == 2);
    // Contents: the mod's files in the explorer, nothing above its folder; Back closes it, the drawer stays
    b.Focus("mods.d.contents");
    b.Press(Pad::Accept);
    CHECK(st.explorer.open && st.explorer_for == 3);
    b.Settle();
    CHECK(st.explorer.path == "/game/mods/photo-mode" && st.explorer.lines.size() == 3 && !src.hints.empty());
    b.Press(Pad::Back);
    CHECK(!st.explorer.open && st.drawer == "photo-mode" && src.backs == 2);
    b.Settle();
    CHECK_FOCUS(b, "mods.d.contents"); // the drawer has its focus back
    b.Press(Pad::Back);
    CHECK(st.drawer.empty() && src.backs == 3);
    b.Settle();
    CHECK_FOCUS(b, "mods.line:photo-mode"); // the list has its focus back

    // a mod from GameBanana: its page there, from its details
    b.Focus("mods.line:better-tracks");
    b.Press(Pad::Accept);
    b.Settle();
    b.Focus("mods.d.page");
    b.Press(Pad::Accept);
    CHECK(src.Called("url https://gamebanana.com/mods/600123"));
    b.Press(Pad::Back);
    CHECK(st.drawer.empty());

    // Delete asks first
    b.Focus("mods.line:music-pack");
    b.Press(Pad::Accept);
    b.Settle();
    b.Focus("mods.d.remove");
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("mods.remove") && src.mods.size() == 4);
    b.Press(Pad::Accept); // Cancel
    CHECK(!b.ui.AnyModal() && src.mods.size() == 4 && st.drawer == "music-pack");
    b.Press(Pad::Accept);
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(src.Called("remove music-pack") && src.mods.size() == 3 && st.drawer.empty());

    // "mods/<mod>" opens on that mod's details; a mod that is not there opens the list
    b.arg = "old-plugin";
    b.entered = true;
    b.Settle();
    CHECK(st.drawer == "old-plugin" && src.enters == 2);
    b.Press(Pad::Back);
    b.arg = "gone";
    b.entered = true;
    b.Settle();
    CHECK(st.drawer.empty());
    b.arg.clear();

    // the import: the buttons open the file explorer (a zip, then a folder), then the pick with the risk to accept,
    // then its result
    b.Focus("mods.get.zip");
    b.Press(Pad::Accept);
    CHECK(st.explorer.open && st.explorer_for == 1);
    b.Settle();
    CHECK(st.explorer.path == "/home/deck/Downloads" && st.explorer.lines.size() == 1); // the zip, not the picture
    b.Press(Pad::Accept);
    CHECK(!st.explorer.open && src.Called("picked zip /home/deck/Downloads/a-mod.zip"));
    b.Focus("mods.get.folder");
    b.Press(Pad::Accept);
    b.Settle();
    b.Press(Pad::X);
    CHECK(!st.explorer.open && src.Called("picked folder /home/deck/Downloads"));
    src.explorer = false; // no explorer: the system's dialog
    b.Focus("mods.get.zip");
    b.Press(Pad::Accept);
    b.Press(Pad::Right);
    b.Press(Pad::Accept);
    CHECK(src.Called("pick zip") && src.Called("pick folder") && !st.explorer.open);
    src.explorer = true;
    b.opened.clear();
    b.Focus("mods.get.online"); // GameBanana's page is the shell's to open
    b.Press(Pad::Accept);
    CHECK(b.opened.size() == 1 && b.opened[0] == "get_mods");
    src.imp.state = ModsImport::Picked, src.imp.path = "C:/Downloads/a-mod.zip";
    b.Settle();
    b.Focus("mods.get.go"); // not before the risk is accepted: no stop
    CHECK(b.ui.Focus() != "mods.get.go");
    b.Focus("mods.get.ack");
    CHECK_FOCUS(b, "mods.get.ack");
    b.Press(Pad::Accept);
    CHECK(src.Called("ack"));
    b.Focus("mods.get.go");
    b.Press(Pad::Accept);
    CHECK(src.Called("import"));
    src.imp.state = ModsImport::Running;
    b.Settle();
    b.Focus("mods.get.cancel");
    b.Press(Pad::Accept);
    CHECK(src.Called("cancel"));
    src.imp.state = ModsImport::Variants, src.imp.variants = {"Day", "Night"};
    b.Settle();
    b.Focus("mods.get.variant:1");
    b.Press(Pad::Accept);
    CHECK(src.Called("variant Night"));
    src.imp.state = ModsImport::Failed, src.imp.message = "This is not a mod.";
    b.Settle();
    b.Focus("mods.get.back");
    b.Press(Pad::Accept);
    CHECK(src.Called("clear") && src.imp.state == ModsImport::Idle);
    src.imp.blocked = "Game files not set up";
    b.Settle();
    b.Focus("mods.get.zip");
    CHECK(b.ui.Focus() != "mods.get.zip"); // nothing to import with: no buttons
    src.imp.blocked.clear();

    // a conflict: the question lists who can win
    ModsConflict c;
    c.archive = "ui/menu.szs", c.inner = "layout/title.bflyt", c.choices = {"better-tracks", "photo-mode", "Original"}, c.winner = 1;
    src.conflicts = {c};
    b.Settle();
    b.Focus("mods.conflicts");
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("mods.conflict"));
    b.Press(Pad::Down); // from the shown winner to the original file
    b.Press(Pad::Accept);
    CHECK(src.Called("winner layout/title.bflyt 2") && !b.ui.AnyModal());
    b.Settle();
    b.Focus("mods.conflicts");
    CHECK(b.ui.Focus() != "mods.conflicts"); // none left to ask
}

// ---------------------------------------------------------------- 4. the pictures
struct Shot {
    Ui ui;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 0;
    int frame = 0;
    std::string title, icon, focus, arg;
    std::map<std::string, float> scroll; // scroll viewers moved before the second frame
    std::function<void(Ui &, const ShellCtx &, PageRect)> page;
};

static void shot_setup(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts; // the harness builds it
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

// The page between the header and the hint bar the shell draws around it. Two frames a second apart: the second has
// the focus where the picture wants it.
static void shot_draw(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    s.now += 1000;
    Input in;
    in.now_ms = s.now;
    in.pad_present = true;
    Ui &ui = s.ui;
    ui.BeginFrame(ImGui::GetBackgroundDrawList(), static_cast<float>(s.w), static_cast<float>(s.h), in);
    ui.RectFill(0, 0, ui.W(), ui.H(), ui.theme.pal.background);
    ui.PageHeader(s.icon, s.title);
    if (s.frame == 1 && !s.focus.empty()) ui.SetFocus(s.focus);
    if (s.frame == 1 && !s.scroll.empty()) {
        FocusMemo memo = ui.Remember();
        memo.scroll = s.scroll;
        ui.Restore(memo);
    }
    ShellCtx c = {};
    c.arg = s.arg.empty() ? nullptr : s.arg.c_str();
    c.entered = s.frame == 0;
    s.page(ui, c, PageRect{0, ui.theme.m.header, ui.W(), ui.H() - ui.theme.m.header - ui.theme.m.hint_bar});
    ui.HintBar({{Pad::Back, ui.strings.back}, {Pad::Accept, ui.strings.ok}});
    ui.EndFrame();
    s.frame++;
}

static uitest::Image shoot(const std::string &what, Scheme scheme, int w, int h) {
    Shot s;
    s.w = w, s.h = h;
    s.ui.theme = Theme(scheme, Contrast::Normal);
    FakeSettings settings;
    SettingsText stext;
    stext.start_note = "Changes are saved at once and apply when the game starts.";
    SettingsState sst;
    FakeMods mods;
    ModsText mtext;
    ModsPageState mst;
    if (what == "settings" || what == "settings_controls") {
        s.title = "Settings", s.icon = "settings";
        s.arg = what == "settings" ? "graphics" : "controls";
        s.focus = what == "settings" ? "set:graphics:QUALITY" : "set:controls:BIND_A#0";
        if (what == "settings") settings.v["QUALITY"] = "custom";
        if (what == "settings" && scheme == Scheme::Light) settings.mod_tab = false; // the page as the runtime has it; the dark one shows a mod's tab
        else settings.capturing = true, settings.capture_cell = 1;
        s.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { settings_view(ui, c, r, settings, stext, sst); };
    } else {
        s.title = "Mods", s.icon = "package";
        s.focus = "mods.line:photo-mode";
        if (what == "mods_drawer") s.arg = "photo-mode", s.focus = "mods.d.on";
        else if (what == "mods_drawer_gb") s.arg = "better-tracks", s.focus = "mods.d.on";
        else if (what == "mods_drawer_gb_about") s.arg = "better-tracks", s.scroll["mods.drawer.body:better-tracks"] = 1000; // scrolled to its page and description
        else mods.merging = true;
        s.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { mods_view(ui, c, r, mods, mtext, mst); };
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

    test_rows_logic();
    test_settings_page();
    test_mods_page();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);

    // Text is rasterised by stb_truetype and the ring's colours go through sin and cos: a C library may round those
    // differently, so a few edge pixels may differ a little between systems (as the kit's own goldens).
    uitest::GoldenOptions opt;
    opt.tolerance = 8;
    opt.max_ratio = 0.004;
    const struct {
        const char *what;
        Scheme scheme;
        const char *name;
    } shots[] = {{"settings", Scheme::Light, "pages_settings"},
                 {"settings", Scheme::Dark, "pages_settings_dark"},
                 {"settings_controls", Scheme::Light, "pages_settings_controls"},
                 {"mods", Scheme::Light, "pages_mods"},
                 {"mods", Scheme::Dark, "pages_mods_dark"},
                 {"mods_drawer", Scheme::Light, "pages_mods_drawer"},
                 {"mods_drawer_gb", Scheme::Light, "pages_mods_drawer_gb"},
                 {"mods_drawer_gb_about", Scheme::Dark, "pages_mods_drawer_gb_dark"}};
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
