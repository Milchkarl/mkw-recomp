// Test of the native UI's smaller core pages (runtime/ui/pages: setup, update, profiles, whats_new, about, tools and
// the titles) on a headless ImGui context, with no window, GPU or runtime: each page's drawing function is fed a fake
// snapshot of the state the runtime would give it. Logic first (what a press answers, what a disabled button does,
// the on-screen keyboard and the confirmation of the profiles page), then every page as a golden image at 960 x 540.
//   t_pages_misc GOLDEN_DIR OUT_DIR
// menu_text is the English of i18n/ui/mkw.pot (the test builds it into stub_text.cpp), so a changed English text is a
// changed golden.
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>

#include "about_view.h"
#include "golden.h"
#include "imgui.h"
#include "kit.h"
#include "pages.h"
#include "profiles_view.h"
#include "raster.h"
#include "setup_view.h"
#include "tools_view.h"
#include "kit_doc.h"
#include "update_view.h"
#include "whats_new_notes.h"
#include "whats_new_view.h"

using namespace kit;
using namespace pages;

static int g_fails = 0;
#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
            g_fails++;                                                             \
        }                                                                          \
    } while (0)

// ---------------------------------------------------------------- a headless rig around one kit::Ui
struct Rig {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    int w, h;
    uint64_t now = 1000;
    PageRect rect;

    Rig(int w_, int h_, Scheme scheme = Scheme::Light) : w(w_), h(h_) {
        FontSpec spec;
        spec.scale = static_cast<float>(h) / 1080.0f;
        fonts = BuildFonts(spec);
        ctx = ImGui::CreateContext(fonts ? fonts->atlas : nullptr);
        ImGui::SetCurrentContext(ctx);
        ImGuiIO &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        io.DisplaySize = ImVec2(static_cast<float>(w), static_cast<float>(h));
        io.DeltaTime = 1.0f / 60.0f;
        unsigned char *px = nullptr;
        int aw = 0, ah = 0;
        io.Fonts->GetTexDataAsRGBA32(&px, &aw, &ah);
        ui.SetFonts(fonts);
        ui.theme = Theme(scheme, Contrast::Normal);
        // the content area the shell leaves: below its header, above its hint bar
        rect = PageRect{0, ui.theme.m.header, 1920, 1080 - ui.theme.m.header - ui.theme.m.hint_bar};
    }
    ~Rig() {
        ImGui::DestroyContext(ctx);
        FreeFonts(fonts);
    }
    // One frame a second after the last: the page's body between the header and the hint bar the shell would draw.
    void Frame(const std::function<void(Ui &)> &body, const char *title_id, Input in = Input()) {
        ImGui::SetCurrentContext(ctx);
        now += 1000;
        in.now_ms = now;
        in.pad_present = true;
        ImGui::NewFrame();
        ui.BeginFrame(ImGui::GetBackgroundDrawList(), static_cast<float>(w), static_cast<float>(h), in);
        ui.RectFill(0, 0, ui.W(), ui.H(), ui.theme.pal.background);
        body(ui);
        const char *t = pages::title(title_id);
        ui.PageHeader("home", t ? t : "");
        ui.HintBar({{Pad::Back, ui.strings.back}, {Pad::Accept, ui.strings.ok}});
        ui.EndFrame();
        ImGui::Render();
    }
    void Settle(const std::function<void(Ui &)> &body, const char *title_id) {
        Frame(body, title_id);
        Frame(body, title_id);
    }
    void Press(Pad b, const std::function<void(Ui &)> &body, const char *title_id) {
        Input in;
        in.pressed = Bit(b);
        Frame(body, title_id, in);
        Frame(body, title_id);
    }
    // A key typed on a physical keyboard, for the on-screen keyboard's field.
    void Key(uint32_t hid, const std::function<void(Ui &)> &body, const char *title_id) {
        Input in;
        in.keys.push_back({hid, false});
        Frame(body, title_id, in);
    }
    uitest::Image Picture() {
        uitest::Image img(w, h);
        uitest::raster_draw_data(ImGui::GetDrawData(), img, IM_COL32(0, 0, 0, 255));
        return img;
    }
};

static std::string g_gold, g_out;
static uitest::GoldenOptions g_opt;

static void golden(Rig &r, const std::string &name) {
    if (!uitest::golden_check(g_gold, g_out, "pages_misc_" + name, r.Picture(), g_opt)) g_fails++;
}

// ---------------------------------------------------------------- fake states
static FoundDump found(const char *kind, const char *version, const char *path) {
    FoundDump d = {};
    snprintf(d.kind, sizeof d.kind, "%s", kind);
    snprintf(d.version, sizeof d.version, "%s", version);
    snprintf(d.path, sizeof d.path, "%s", path);
    return d;
}

static SetupView setup_fresh() {
    SetupView v;
    v.game_dir = "C:\\Users\\Player\\Games\\MKW";
    v.found = {found("nup", "1.8.0", "D:\\Dumps\\Mario Kart World.nup"), found("folder", "1.0.0", "E:\\mkw\\dump")};
    return v;
}

static SetupView setup_running() {
    SetupView v = setup_fresh();
    v.source = v.found[0].path;
    v.st.running = 1;
    v.st.step = 4;
    v.st.done[0] = 1, v.st.done[1] = 2, v.st.done[2] = 1, v.st.done[3] = 1;
    v.st.progress = 1200, v.st.total = 3000;
    return v;
}

static SetupView setup_failed() {
    SetupView v = setup_fresh();
    v.source = "D:\\Dumps\\broken";
    v.st.finished = -1;
    snprintf(v.st.code, sizeof v.st.code, "nogame");
    snprintf(v.st.error, sizeof v.st.error, "D:\\Dumps\\broken");
    return v;
}

static SetupView setup_ready() {
    SetupView v = setup_fresh();
    v.ready = true;
    v.game_version = "1.8.0";
    v.port = "0.1.21";
    v.setup_mode = "link";
    v.setup_source = "D:\\Dumps\\Mario Kart World.nup";
    return v;
}

static UpdateView update_view_of(int phase) {
    UpdateView v;
    v.version = "0.1.20";
    v.u.phase = phase;
    snprintf(v.u.tag, sizeof v.u.tag, "v0.1.21");
    v.u.bytes = 187ll << 20;
    return v;
}

// update.py releases's file for three releases, the newest a prerelease (the notes in CHANGELOG.md's shape, with the
// sections release-template.md adds to every release)
static const char kReleaseCache[] =
    "# mkw-recomp release notes, written by tools/prepare/update.py releases\n"
    "release\tv0.1.21\t2026-12-04\t1\n"
    "|**Gamepad first.** The start screen is now made for the couch: every page works with a controller, and What's new\n"
    "|shows the notes here instead of on the web.\n"
    "|\n"
    "|## Changes\n"
    "|\n"
    "|#### For players\n"
    "|\n"
    "|- **What's new reads the release notes**: every release with its date, the one you play marked.\n"
    "|- **Folders open in the start screen's own browser**, with a controller or the mouse.\n"
    "|- **Fewer stutters at the first race** on 1.8.0.\n"
    "|\n"
    "|## Tested before publishing\n"
    "|\n"
    "|- CI builds of this branch.\n"
    "|\n"
    "|## Install\n"
    "|\n"
    "|- Windows 10/11 x64: unpack the zip into a folder and run `mkw.exe`.\n"
    "release\tv0.1.20\t2026-11-29\t0\n"
    "|Racing wheels, 2-player split screen at the chosen resolution, and plugin API 5 and 6.\n"
    "|\n"
    "|## Changes\n"
    "|\n"
    "|#### For players\n"
    "|\n"
    "|- **Racing wheels and 2-player split screen**: force feedback on known wheels, and split screen at the\n"
    "|  chosen resolution.\n"
    "|- **The start screen's Report a bug button opens the issue form.** A known problem opens its issue.\n"
    "|- **The memory leak at 1440p is fixed** (`MKW_UPDATE_REPO` still picks the releases asked).\n"
    "|\n"
    "|#### For developers\n"
    "|\n"
    "|- `fill_crash` also fills the crash a `plat_guard_run` catches in a plugin.\n"
    "|\n"
    "|## Known issues\n"
    "|\n"
    "|- A wheel the game does not know may push the wrong way until it is set up.\n"
    "|\n"
    "|## Reporting a problem\n"
    "|\n"
    "|Open an issue with the bug form and attach the logs.\n"
    "release\tv0.1.19\t2026-11-28\t0\n"
    "|Plugin API 6: a mod's own pages in the start screen.\n";

static WhatsNewView whats_new_of(int phase) {
    WhatsNewView v;
    v.version = "0.1.20";
    v.u = update_view_of(phase).u;
    if (phase == UPDATE_IDLE || phase == UPDATE_CURRENT) v.u.tag[0] = 0;
    v.releases = MergeReleases(ParseReleaseCache(kReleaseCache), true, {}, v.version);
    if (phase == UPDATE_IDLE || phase == UPDATE_CURRENT) v.releases.erase(v.releases.begin());   // nothing newer
    v.running = RunningRelease(v.releases, v.version);
    v.highlights = phase == UPDATE_IDLE || phase == UPDATE_CURRENT ? "" : ReleaseHighlights(v.releases[0].notes);
    return v;
}

static ProfilesView profiles_of() {
    ProfilesView v;
    v.list = {{"", "Mario", true}, {"1", "Luigi", false}, {"2", "Peach", false}};
    return v;
}

static ToolsView tools_of() {
    ToolsView v;
    v.player_name = "Mario";
    v.player_dir = true;
    v.version = "0.1.20";
    v.job.job = 1;
    v.job.phase = TOOL_DONE;
    snprintf(v.job.line, sizeof v.job.line, "C:/Users/Player/Games/MKW/backups/Mario-2026-11-29.zip");
    v.shortcut_note = "";
    return v;
}

// ---------------------------------------------------------------- logic
static void test_titles() {
    CHECK(pages::title("mod:photo-mode/options") == nullptr);
    CHECK(pages::title("nope") == nullptr);
    CHECK(pages::title(nullptr) == nullptr);
    CHECK(!strcmp(pages::title("settings"), "Settings") && !strcmp(pages::title("settings/graphics"), "Settings"));
    CHECK(!strcmp(pages::title("mods"), "Mods") && !strcmp(pages::title("mods/photo-mode"), "Mods"));
    CHECK(!strcmp(pages::title("setup"), "Game files") && !strcmp(pages::title("update"), "Updates"));
    CHECK(!strcmp(pages::title("profiles"), "Profiles") && !strcmp(pages::title("whats_new"), "What's new"));
    CHECK(!strcmp(pages::title("about"), "About") && !strcmp(pages::title("tools"), "Tools") && pages::title("home") != nullptr);
    CHECK(pages::title("settingsx") == nullptr);   // not a page of that name
}

// The reading of the releases and of the changelog, and the kit's reading of their Markdown.
static void test_whats_new_notes() {
    const std::vector<ReleaseNote> rel = ParseReleaseCache(kReleaseCache);
    CHECK(rel.size() == 3);
    CHECK(rel[0].version == "0.1.21" && rel[0].date == "2026-12-04" && rel[0].prerelease && rel[0].published);
    CHECK(rel[1].version == "0.1.20" && !rel[1].prerelease && rel[1].notes.find("## Changes\n\n#### For players") != std::string::npos);
    CHECK(rel[2].notes == "Plugin API 6: a mod's own pages in the start screen.");
    CHECK(ParseReleaseCache("|stray\nrelease\t\t\t0\n|no tag\nnoise\n").empty());
    CHECK(ParseReleaseCache("release\tv1.0.0\r\n|a\r\n|\r\n|b\r\n")[0].notes == "a\n\nb");   // Windows line ends

    // the sections every release repeats and what was tested go; the summary, the changes and the known issues stay
    const std::string own = ReleaseOwnNotes(rel[1].notes);
    CHECK(own.find("Reporting a problem") == std::string::npos && own.find("Open an issue") == std::string::npos);
    CHECK(own.find("## Known issues\n\n- A wheel the game does not know") != std::string::npos && own.find("#### For developers") != std::string::npos);
    const std::string own0 = ReleaseOwnNotes(rel[0].notes);
    CHECK(own0.find("Tested") == std::string::npos && own0.find("Install") == std::string::npos && own0.find("CI builds") == std::string::npos);
    CHECK(own0.size() > 9 && own0.compare(own0.size() - 9, 9, "on 1.8.0.") == 0);
    CHECK(ReleaseOwnNotes("## Install\n\n```\n## Changes\n```\n## Changes\n\n- kept") == "## Changes\n\n- kept");   // a fence is not a heading

    // highlights: the bold lead-ins, without their last stop; else the items; else the first paragraph
    CHECK(ReleaseHighlights(rel[1].notes) ==
          "- Racing wheels and 2-player split screen\n- The start screen's Report a bug button opens the issue form\n"
          "- The memory leak at 1440p is fixed\n");
    CHECK(ReleaseHighlights("Intro.\n\n- one\n- two\n- three", 2) == "- one\n- two\n");
    CHECK(ReleaseHighlights("Just a **paragraph** here.\n\nAnd another.") == "Just a paragraph here.");
    CHECK(ReleaseHighlights("") == "");

    // the changelog: its introduction left out, a heading that is no version kept in its section, a date after one
    const char *log = "# Changelog\n\nIntro text.\n\n## [1.3.0] - 2026-11-19\n\n- **New**: x\n\n## Notes\n\nkept\n\n"
                      "```\n## 9.9.9 in a fence\n```\n\n## v1.2.0\n\nOlder.\n";
    const std::vector<ReleaseNote> cl = ParseChangelog(log);
    CHECK(cl.size() == 2 && cl[0].version == "1.3.0" && cl[0].date == "2026-11-19" && !cl[0].published);
    CHECK(cl[0].notes.find("## Notes\n\nkept") != std::string::npos && cl[0].notes.find("## 9.9.9 in a fence") != std::string::npos);
    CHECK(cl[1].version == "1.2.0" && cl[1].date.empty() && cl[1].notes == "Older.");

    // the release in use: the same version, else the one git describe's version starts with (the longest)
    std::vector<ReleaseNote> ladder(3);
    ladder[0].version = "0.1.20", ladder[1].version = "0.1.20-fork", ladder[2].version = "0.1.2";
    CHECK(RunningRelease(ladder, "0.1.20") == 0 && RunningRelease(ladder, "v0.1.20-fork") == 1);
    CHECK(RunningRelease(ladder, "0.1.20-fork-5-g1c15097") == 1 && RunningRelease(ladder, "0.1.20-3-gabc") == 0);
    CHECK(RunningRelease(ladder, "0.1.21") == -1 && RunningRelease(ladder, "0.1.2x") == -1 && RunningRelease(ladder, "dev") == -1);

    // the list: the releases, with a build that is none on top as not released; offline at first, the changelog
    std::vector<ReleaseNote> merged = MergeReleases(rel, true, ParseChangelog("## 0.1.22\n\nNext.\n\n## 0.1.20\n\nOld text."), "0.1.22-2-gabc");
    CHECK(merged.size() == 4 && merged[0].version == "0.1.22" && merged[0].unreleased && !merged[0].published);
    CHECK(merged[1].notes.find("Install") == std::string::npos);
    merged = MergeReleases(rel, true, cl, "0.1.20");
    CHECK(merged.size() == 3 && !merged[0].unreleased);
    merged = MergeReleases({}, false, cl, "1.3.0");
    CHECK(merged.size() == 2 && !merged[0].unreleased && merged[0].date == "2026-11-19");
    CHECK(MergeReleases({}, true, cl, "1.3.0").size() == 1);   // known, none published: only the build's own section

    // the kit's Markdown: headings by their hashes, items with their level and number, bold spans, links and code
    const std::vector<DocBlock> b = ParseDoc("## Changes\n\n#### For players\n\n- **Bold lead.** Then\n  more text\n"
                                             "  - nested\n1. first\n\n---\nA [link](https://x.org) and `code`, \\*star\\*.\n");
    CHECK(b.size() == 6);
    CHECK(b[0].kind == DocBlock::Heading && b[1].kind == DocBlock::Subheading);
    CHECK(b[2].kind == DocBlock::Item && b[2].depth == 0 && b[2].spans.size() == 2 && b[2].spans[0].bold && b[2].spans[0].text == "Bold lead.");
    CHECK(b[2].spans[1].text == " Then more text" && b[3].depth == 1 && b[4].number == "1.");
    CHECK(b[5].kind == DocBlock::Para && b[5].spans.size() == 1 && b[5].spans[0].text == "A link (https://x.org) and code, *star*.");
    const std::vector<DocSpan> s = ParseSpans("**[bold link](u)** and __b__ `**not**`");
    CHECK(s.size() == 4 && s[0].bold && s[0].text == "bold link" && !s[1].bold && s[1].text == " (u) and " && s[2].bold && s[2].text == "b");
    CHECK(s[3].text == " **not**" && !s[3].bold);
}

static void test_setup() {
    {   // a copy chosen: Set up is the default and asks for the setup
        Rig r(960, 540);
        SetupView v = setup_fresh();
        v.source = "D:\\Dumps\\Mario Kart World.nup";
        SetupOut got;
        auto body = [&](Ui &ui) {
            const SetupOut o = setup_view(ui, v, r.rect);
            got.start |= o.start, got.cancel |= o.cancel, got.pick_folder |= o.pick_folder, got.finish |= o.finish;
        };
        r.Settle(body, "setup");
        CHECK(r.ui.Focus() == "setup.go");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.start && !got.cancel && !got.pick_folder);
    }
    {   // nothing found and nothing chosen: Choose folder first, and Set up cannot be pressed
        Rig r(960, 540);
        SetupView v;
        SetupOut got;
        auto body = [&](Ui &ui) {
            const SetupOut o = setup_view(ui, v, r.rect);
            got.start |= o.start, got.pick_folder |= o.pick_folder, got.pick_file |= o.pick_file;
        };
        r.Settle(body, "setup");
        CHECK(r.ui.Focus() == "setup.pick_folder");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.pick_folder && !got.start);
        r.Press(Pad::Right, body, "setup");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.pick_file);
    }
    {   // the first copy of a known version is chosen when none is
        Rig r(960, 540);
        SetupView v = setup_fresh();
        v.found.insert(v.found.begin(), found("nup", "?", "D:\\Dumps\\unknown.nup"));
        r.Settle([&](Ui &ui) { setup_view(ui, v, r.rect); }, "setup");
        CHECK(v.source == "D:\\Dumps\\Mario Kart World.nup");
    }
    {   // a setup under way: only Cancel works, the rest is shut
        Rig r(960, 540);
        SetupView v = setup_running();
        SetupOut got;
        auto body = [&](Ui &ui) {
            const SetupOut o = setup_view(ui, v, r.rect);
            got.start |= o.start, got.cancel |= o.cancel;
        };
        r.Settle(body, "setup");
        CHECK(r.ui.Focus() == "setup.cancel");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.cancel && !got.start);
    }
    {   // a failed setup: Try again, with the reason in the menu language
        Rig r(960, 540);
        SetupView v = setup_failed();
        SetupOut got;
        auto body = [&](Ui &ui) {
            const SetupOut o = setup_view(ui, v, r.rect);
            got.start |= o.start, got.open_log |= o.open_log;
        };
        r.Settle(body, "setup");
        CHECK(r.ui.Focus() == "setup.retry");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.start);
        r.Press(Pad::Right, body, "setup");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.open_log);
        const std::string why = setup_error_text(v.st);
        CHECK(why.find("Set up failed: no exefs/main and romfs/ in D:\\Dumps\\broken") == 0);
        SetupState unknown = {};
        snprintf(unknown.code, sizeof unknown.code, "newcode");
        snprintf(unknown.error, sizeof unknown.error, "a newer prepare.py said this");
        CHECK(setup_error_text(unknown) == "Set up failed: a newer prepare.py said this");   // an unknown code: the detail alone
    }
    {   // a setup that finished: Done
        Rig r(960, 540);
        SetupView v = setup_ready();
        v.st.finished = 1;
        for (int &d : v.st.done) d = 1;
        SetupOut got;
        auto body = [&](Ui &ui) { got.finish |= setup_view(ui, v, r.rect).finish; };
        r.Settle(body, "setup");
        CHECK(r.ui.Focus() == "setup.done");
        r.Press(Pad::Accept, body, "setup");
        CHECK(got.finish);
    }
    {   // a set up game: the setup folded under Set up again until it is asked for
        Rig r(960, 540);
        SetupView v = setup_ready();
        auto body = [&](Ui &ui) { setup_view(ui, v, r.rect); };
        r.Settle(body, "setup");
        CHECK(!v.expanded);
        r.ui.SetFocus("setup.again");
        r.Press(Pad::Accept, body, "setup");
        CHECK(v.expanded);
        CHECK(setup_state_text(v) == "Game files ready (version 1.8.0)");
        v.gone = "D:\\Dumps\\Mario Kart World.nup";
        CHECK(setup_state_text(v) == "Game files not found");
    }
}

static void test_update() {
    {   // an offer: Update, then the notes beside it
        Rig r(960, 540);
        UpdateView v = update_view_of(UPDATE_OFFER);
        UpdateOut got;
        auto body = [&](Ui &ui) {
            const UpdateOut o = update_view(ui, v, r.rect);
            got.fetch |= o.fetch, got.notes |= o.notes, got.check |= o.check;
        };
        r.Settle(body, "update");
        CHECK(r.ui.Focus() == "update.now");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.fetch && !got.notes);
        r.Press(Pad::Right, body, "update");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.notes);
    }
    {   // an update that is set up beside: Restart with it
        Rig r(960, 540);
        UpdateView v = update_view_of(UPDATE_PREPARED);
        UpdateOut got;
        auto body = [&](Ui &ui) { got.restart |= update_view(ui, v, r.rect).restart; };
        r.Settle(body, "update");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.restart);
    }
    {   // a failed download: the reason and Try again
        Rig r(960, 540);
        UpdateView v = update_view_of(UPDATE_FAILED);
        snprintf(v.u.error, sizeof v.u.error, "the download did not match its checksum");
        UpdateOut got;
        auto body = [&](Ui &ui) { got.fetch |= update_view(ui, v, r.rect).fetch; };
        r.Settle(body, "update");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.fetch);
    }
    {   // up to date: Check now, a page to What's new, and Undo behind a question
        Rig r(960, 540);
        UpdateView v = update_view_of(UPDATE_CURRENT);
        v.previous = "v0.1.19";
        UpdateOut got;
        auto body = [&](Ui &ui) {
            const UpdateOut o = update_view(ui, v, r.rect);
            got.check |= o.check, got.whats_new |= o.whats_new, got.undo |= o.undo;
        };
        r.Settle(body, "update");
        CHECK(r.ui.Focus() == "update.check");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.check);
        r.Press(Pad::Down, body, "update");
        r.Press(Pad::Accept, body, "update");
        CHECK(got.whats_new && !got.undo);
        r.Press(Pad::Down, body, "update");
        r.Press(Pad::Accept, body, "update");   // opens the question
        CHECK(r.ui.ModalOpen("update.undo.ask") && !got.undo);
        r.Press(Pad::Back, body, "update");     // not now
        CHECK(!r.ui.ModalOpen("update.undo.ask") && !got.undo);
        r.Press(Pad::Accept, body, "update");
        r.Press(Pad::Up, body, "update");       // the question starts on Cancel: Undo is above it
        r.Press(Pad::Accept, body, "update");
        CHECK(got.undo);
    }
    {   // another program owns updates: no Check now
        Rig r(960, 540);
        UpdateView v = update_view_of(UPDATE_IDLE);
        v.managed = true;
        r.Settle([&](Ui &ui) { update_view(ui, v, r.rect); }, "update");
        CHECK(r.ui.Focus() == "update.news");
    }
}

static void test_profiles() {
    Rig r(960, 540);
    ProfilesView v = profiles_of();
    ProfilesOut got;
    auto body = [&](Ui &ui) {
        const ProfilesOut o = profiles_view(ui, v, r.rect);
        if (o.pick >= 0) got.pick = o.pick;
        if (o.rename >= 0) got.rename = o.rename, got.rename_to = o.rename_to;
        if (o.remove >= 0) got.remove = o.remove;
        if (o.create) got.create = true, got.create_name = o.create_name;
    };
    r.Settle(body, "profiles");
    CHECK(r.ui.Focus() == "profiles.0.pick");   // the one playing
    r.Press(Pad::Accept, body, "profiles");
    CHECK(got.pick == -1);                      // already the one
    r.Press(Pad::Down, body, "profiles");
    CHECK(r.ui.Focus() == "profiles.0.rename");
    r.Press(Pad::Down, body, "profiles");
    CHECK(r.ui.Focus() == "profiles.1.pick");
    r.Press(Pad::Accept, body, "profiles");
    CHECK(got.pick == 1);

    // rename: the on-screen keyboard starts with the name, a typed letter is added, Enter accepts
    r.ui.SetFocus("profiles.2.rename");
    r.Press(Pad::Accept, body, "profiles");
    CHECK(r.ui.KeyboardOpen());
    r.Key(28, body, "profiles");   // y
    r.Key(40, body, "profiles");   // Enter
    r.Frame(body, "profiles");
    CHECK(!r.ui.KeyboardOpen() && got.rename == 2 && got.rename_to == "Peachy");

    // remove: asks first; Cancel (Back) keeps it, the question's button removes
    r.ui.SetFocus("profiles.1.remove");
    r.Press(Pad::Accept, body, "profiles");
    CHECK(r.ui.ModalOpen("profiles.1.ask") && got.remove == -1);
    r.Press(Pad::Back, body, "profiles");
    CHECK(!r.ui.ModalOpen("profiles.1.ask") && got.remove == -1);
    r.Press(Pad::Accept, body, "profiles");
    r.Press(Pad::Up, body, "profiles");   // the question starts on Cancel: Remove is above it
    r.Press(Pad::Accept, body, "profiles");
    CHECK(got.remove == 1);

    // the first player has no Remove
    r.ui.SetFocus("profiles.0.rename");
    r.Press(Pad::Right, body, "profiles");
    CHECK(r.ui.Focus() != "profiles.0.remove");

    // new: a name from the keyboard
    r.ui.SetFocus("profiles.new");
    r.Press(Pad::Accept, body, "profiles");
    CHECK(r.ui.KeyboardOpen());
    r.Key(11, body, "profiles");   // h
    r.Key(12, body, "profiles");   // i
    r.Key(40, body, "profiles");
    r.Frame(body, "profiles");
    CHECK(got.create && got.create_name == "hi");

    // sixteen players: no New profile
    ProfilesView full = profiles_of();
    full.max = 3;
    Rig r2(960, 540);
    r2.Settle([&](Ui &ui) { profiles_view(ui, full, r2.rect); }, "profiles");
    r2.ui.SetFocus("profiles.2.remove");
    r2.Press(Pad::Down, [&](Ui &ui) { profiles_view(ui, full, r2.rect); }, "profiles");
    CHECK(r2.ui.Focus() != "profiles.new");
}

static void test_others() {
    {   // what's new: Update on the release offered starts it; the notes read down, block by block
        Rig r(960, 540);
        WhatsNewView v = whats_new_of(UPDATE_OFFER);
        WhatsNewOut got;
        auto body = [&](Ui &ui) {
            const WhatsNewOut o = whats_new_view(ui, v, r.rect);
            got.update_now |= o.update_now, got.update |= o.update, got.all |= o.all;
        };
        r.Settle(body, "whats_new");
        CHECK(r.ui.Focus() == "whats_new.update");
        r.Press(Pad::Accept, body, "whats_new");
        CHECK(got.update_now && !got.update);
        r.Press(Pad::Down, body, "whats_new");
        CHECK(r.ui.Focus() == "whats_new.r0");
        r.Press(Pad::Down, body, "whats_new");
        CHECK(r.ui.Focus() == "whats_new.r0.0");
        for (int i = 0; i < 40 && r.ui.Focus() != "whats_new.all"; ++i) r.Press(Pad::Down, body, "whats_new");
        CHECK(r.ui.Focus() == "whats_new.all");   // every block on the way, then the link at the end
        r.Press(Pad::Accept, body, "whats_new");
        CHECK(got.all);
    }
    {   // a download under way: the button goes to the update page; while a setup runs, Update cannot start
        Rig r(960, 540);
        WhatsNewView v = whats_new_of(UPDATE_FETCHING);
        WhatsNewOut got;
        auto body = [&](Ui &ui) {
            const WhatsNewOut o = whats_new_view(ui, v, r.rect);
            got.update_now |= o.update_now, got.update |= o.update;
        };
        r.Settle(body, "whats_new");
        r.Press(Pad::Accept, body, "whats_new");
        CHECK(got.update && !got.update_now);
        v = whats_new_of(UPDATE_OFFER);
        v.setup_running = true;
        got = WhatsNewOut();
        r.ui.SetFocus("whats_new.update");
        r.Press(Pad::Accept, body, "whats_new");
        CHECK(!got.update_now && !got.update);
    }
    {   // nothing offered: the newest release has the focus; nothing known yet: the link
        Rig r(960, 540);
        WhatsNewView v = whats_new_of(UPDATE_IDLE);
        auto body = [&](Ui &ui) { whats_new_view(ui, v, r.rect); };
        r.Settle(body, "whats_new");
        CHECK(r.ui.Focus() == "whats_new.r0");
        Rig r2(960, 540);
        WhatsNewView none;
        none.version = "0.1.20";
        none.loading = true;
        r2.Settle([&](Ui &ui) { whats_new_view(ui, none, r2.rect); }, "whats_new");
        CHECK(r2.ui.Focus() == "whats_new.all");
    }
    {   // about: the licence folder only when it is there
        Rig r(960, 540);
        AboutView v;
        v.version = "0.1.20";
        AboutOut got;
        auto body = [&](Ui &ui) {
            const AboutOut o = about_view(ui, v, r.rect);
            got.open_licences |= o.open_licences, got.open_recomp |= o.open_recomp;
        };
        r.Settle(body, "about");
        r.ui.SetFocus("about.files");   // not there: the focus stays where it is
        r.Frame(body, "about");
        CHECK(r.ui.Focus() != "about.files");
        v.licence_files = true;
        r.ui.SetFocus("about.files");
        r.Settle(body, "about");
        r.Press(Pad::Accept, body, "about");
        CHECK(got.open_licences);
    }
    {   // tools: the last run's notice, backup, and the keys to the rest
        Rig r(960, 540);
        ToolsView v = tools_of();
        v.last.kind = LASTRUN_KNOWN;
        v.last.issue = 612;
        ToolsOut got;
        auto body = [&](Ui &ui) {
            const ToolsOut o = tools_view(ui, v, r.rect);
            got.lastrun_open |= o.lastrun_open, got.lastrun_dismiss |= o.lastrun_dismiss, got.backup |= o.backup;
            got.updates |= o.updates, got.report |= o.report;
        };
        r.Settle(body, "tools");
        CHECK(r.ui.Focus() == "tools.lastrun");
        r.Press(Pad::Accept, body, "tools");
        CHECK(got.lastrun_open && !got.lastrun_dismiss);
        r.Press(Pad::Right, body, "tools");
        r.Press(Pad::Accept, body, "tools");
        CHECK(got.lastrun_dismiss);
        r.ui.SetFocus("tools.backup");
        r.Press(Pad::Accept, body, "tools");
        CHECK(got.backup);
        v.job.phase = TOOL_RUNNING;   // one job at a time
        got.backup = false;
        r.Settle(body, "tools");
        r.ui.SetFocus("tools.backup");
        r.Press(Pad::Accept, body, "tools");
        CHECK(!got.backup);
    }
}

// ---------------------------------------------------------------- the pages as pictures
static void shoot(const std::string &name, const char *page, Scheme scheme, const std::function<void(Ui &, const PageRect &)> &draw,
                  const std::function<void(Rig &, const std::function<void(Ui &)> &)> &script = nullptr) {
    Rig r(960, 540, scheme);
    auto body = [&](Ui &ui) { draw(ui, r.rect); };
    r.Settle(body, page);
    if (script) script(r, body);
    golden(r, name);
    // the same twice: no state of the day in the picture
    Rig again(960, 540, scheme);
    auto body2 = [&](Ui &ui) { draw(ui, again.rect); };
    again.Settle(body2, page);
    if (script) script(again, body2);
    if (again.Picture().rgba != r.Picture().rgba) {
        std::printf("FAIL pages_misc_%s: two renders differ\n", name.c_str());
        g_fails++;
    }
}

static void test_pictures() {
    const Scheme light = Scheme::Light, dark = Scheme::Dark;
    SetupView s_first = setup_fresh(), s_running = setup_running(), s_failed = setup_failed(), s_ready = setup_ready();
    shoot("setup_first", "setup", light, [&](Ui &ui, const PageRect &r) { setup_view(ui, s_first, r); });
    shoot("setup_first_dark", "setup", dark, [&](Ui &ui, const PageRect &r) { setup_view(ui, s_first, r); });
    shoot("setup_running", "setup", light, [&](Ui &ui, const PageRect &r) { setup_view(ui, s_running, r); });
    shoot("setup_failed", "setup", light, [&](Ui &ui, const PageRect &r) { setup_view(ui, s_failed, r); });
    shoot("setup_ready", "setup", light, [&](Ui &ui, const PageRect &r) { setup_view(ui, s_ready, r); });

    UpdateView offer = update_view_of(UPDATE_OFFER), fetching = update_view_of(UPDATE_FETCHING), prepared = update_view_of(UPDATE_PREPARED);
    UpdateView failed = update_view_of(UPDATE_FAILED), current = update_view_of(UPDATE_CURRENT), preparing = update_view_of(UPDATE_PREPARING);
    fetching.u.done = 80ll << 20, fetching.u.total = 187ll << 20;
    preparing.u.step = 4, preparing.u.done = 1200, preparing.u.total = 3000;
    snprintf(failed.u.error, sizeof failed.u.error, "the download did not match its checksum");
    current.previous = "v0.1.19";
    current.just_updated = "v0.1.20";
    shoot("update_offer", "update", light, [&](Ui &ui, const PageRect &r) { update_view(ui, offer, r); });
    shoot("update_fetching", "update", light, [&](Ui &ui, const PageRect &r) { update_view(ui, fetching, r); });
    shoot("update_preparing", "update", light, [&](Ui &ui, const PageRect &r) { update_view(ui, preparing, r); });
    shoot("update_prepared", "update", light, [&](Ui &ui, const PageRect &r) { update_view(ui, prepared, r); });
    shoot("update_failed", "update", dark, [&](Ui &ui, const PageRect &r) { update_view(ui, failed, r); });
    shoot("update_current", "update", light, [&](Ui &ui, const PageRect &r) { update_view(ui, current, r); });

    ProfilesView profiles = profiles_of();
    shoot("profiles", "profiles", light, [&](Ui &ui, const PageRect &r) { profiles_view(ui, profiles, r); });
    shoot("profiles_remove", "profiles", light, [&](Ui &ui, const PageRect &r) { profiles_view(ui, profiles, r); },
          [&](Rig &r, const std::function<void(Ui &)> &body) {
              r.ui.SetFocus("profiles.2.remove");
              r.Press(Pad::Accept, body, "profiles");
              r.Frame(body, "profiles");
          });
    shoot("profiles_keyboard", "profiles", light, [&](Ui &ui, const PageRect &r) { profiles_view(ui, profiles, r); },
          [&](Rig &r, const std::function<void(Ui &)> &body) {
              r.ui.SetFocus("profiles.1.rename");
              r.Press(Pad::Accept, body, "profiles");
              r.Frame(body, "profiles");
          });

    WhatsNewView news = whats_new_of(UPDATE_OFFER), news_dark = whats_new_of(UPDATE_OFFER);
    WhatsNewView news_current = whats_new_of(UPDATE_IDLE), current_dark = whats_new_of(UPDATE_IDLE), loading;
    loading.version = "0.1.20";
    loading.loading = true;
    shoot("whats_new", "whats_new", light, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, news, r); });
    shoot("whats_new_dark", "whats_new", dark, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, news_dark, r); });
    shoot("whats_new_current", "whats_new", light, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, news_current, r); });
    shoot("whats_new_current_dark", "whats_new", dark, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, current_dark, r); });
    shoot("whats_new_loading", "whats_new", light, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, loading, r); });
    // read down to the end of the first release's notes: the page scrolled with the focus, the bar beside the block it is on
    shoot("whats_new_scrolled", "whats_new", light, [&](Ui &ui, const PageRect &r) { whats_new_view(ui, news_current, r); },
          [&](Rig &r, const std::function<void(Ui &)> &body) {
              r.ui.SetFocus("whats_new.r0.9");
              r.Frame(body, "whats_new");
              r.Settle(body, "whats_new");
          });
    AboutView about;
    about.version = "0.1.20";
    about.game_version = "1.8.0";
    about.licence_files = true;
    ToolsView tools = tools_of();
    tools.last.kind = LASTRUN_CRASH;
    tools.shortcut_note = "Shortcut made: C:\\Users\\Player\\Desktop\\Mario Kart World.lnk";
    shoot("about", "about", light, [&](Ui &ui, const PageRect &r) { about_view(ui, about, r); });
    shoot("about_dark", "about", dark, [&](Ui &ui, const PageRect &r) { about_view(ui, about, r); });
    shoot("tools", "tools", light, [&](Ui &ui, const PageRect &r) { tools_view(ui, tools, r); });
}

int main(int argc, char **argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s GOLDEN_DIR OUT_DIR\n", argv[0]);
        return 2;
    }
    g_gold = argv[1], g_out = argv[2];
    g_opt.tolerance = 8;
    g_opt.max_ratio = 0.004;   // anti-aliased edges move a pixel between compilers' libm (as the kit's test)

    test_titles();
    test_whats_new_notes();
    test_setup();
    test_update();
    test_profiles();
    test_others();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);
    test_pictures();
    std::printf(g_fails ? "FAILED %d\n" : "ok\n", g_fails);
    return g_fails ? 1 : 0;
}
