// Test of the native Get Mods page (runtime/ui/pages: get_mods_view.cpp, get_mods_parse.cpp) on a headless ImGui
// context, with no window, GPU, process or runtime: the page is driven over a fake GameBanana source through the kit's
// input, then drawn at 960 x 540 against golden PNGs.
//   1. the parsing of gamebanana.py's event lines, the 1-Click link, the categories and the sizes;
//   2. the page: the first ask, the cards, the orders, the search through the on-screen keyboard, the pages (buttons and
//      LB / RB), the categories, the NSFW choice (what the pictures are asked as), a mod's drawer, its screenshots
//      enlarged, an install behind its question (and the risk), its progress and its end, the 1-Click link, a failed
//      list and the retry, the page's hints and Back;
//   3. the pictures against golden PNGs (pages_get_mods*).
//   t_pages_get_mods GOLDEN_DIR OUT_DIR [--full]    (--full writes each picture at 1920 x 1080 to OUT_DIR, to look at)
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "get_mods_view.h"
#include "golden.h"
#include "imgui.h"
#include "kit.h"
#include "pages.h"
#include "raster.h"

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
#define CHECK_FOCUS(b, id)                                                                                         \
    do {                                                                                                           \
        if ((b).ui.Focus() != (id)) {                                                                              \
            std::printf("FAIL %s:%d: focus is \"%s\", wanted \"%s\"\n", __FILE__, __LINE__, (b).ui.Focus().c_str(), (id)); \
            g_fails++;                                                                                             \
        }                                                                                                          \
    } while (0)

// ---------------------------------------------------------------- 1. the parsing
static void test_parse() {
    GbResult r;
    CHECK(GbApplyLine(r, "mod\t11\tRainbow Road\tmkfan\t128\t4000\tTracks\thttps://gamebanana.com/mods/11\thttps://images.gamebanana.com/a.jpg\tshow\t0"));
    CHECK(GbApplyLine(r, "mod\t14\tSpicy\tsomeone\t3\t90\tSkins\thttps://gamebanana.com/mods/14\thttps://images.gamebanana.com/b.jpg\twarn\t1"));
    CHECK(GbApplyLine(r, "mod\t15\tOld row\tsomeone\t3\t90\tSkins\thttps://gamebanana.com/mods/15")); // fewer fields: shown, not rated, no picture
    CHECK(GbApplyLine(r, "page\t2\t45"));
    CHECK(r.listing.cards.size() == 3 && r.listing.page == 2 && r.listing.total == 45 && r.listing.Pages() == 3);
    const GbCard &a = r.listing.cards[0], &b = r.listing.cards[1], &c = r.listing.cards[2];
    CHECK(a.id == 11 && a.name == "Rainbow Road" && a.likes == 128 && a.views == 4000 && a.category == "Tracks" && !a.Mature());
    CHECK(b.rated && b.Mature() && b.vis == "warn" && c.vis == "show" && c.thumb.empty() && !c.Mature());
    CHECK(GbCategories(r.listing.cards) == std::vector<std::string>({"Tracks", "Skins"}));

    GbResult m;
    CHECK(GbApplyLine(m, "info\t11\tRainbow Road\tmkfan\tCC BY 4.0\thttps://gamebanana.com/mods/11\t1.2\tshow\t"));
    CHECK(GbApplyLine(m, "text\tFirst line\\nsecond line"));
    CHECK(GbApplyLine(m, "file\t111\tRoad.zip\t12900000\tclean\tMain file"));
    CHECK(GbApplyLine(m, "file\t112\tOld.zip\t1000\tinfected\t"));
    CHECK(GbApplyLine(m, "image\thttps://images.gamebanana.com/s1.jpg\thttps://images.gamebanana.com/f1.jpg"));
    CHECK(m.detail.id == 11 && m.detail.author == "mkfan" && m.detail.version == "1.2" && m.detail.text == "First line\nsecond line");
    CHECK(m.detail.files.size() == 2 && m.detail.files[0].clean && !m.detail.files[1].clean && m.detail.files[1].note.empty());
    CHECK(m.detail.shots.size() == 1 && m.detail.full[0].find("f1.jpg") != std::string::npos && !m.detail.Mature());
    CHECK(GbApplyLine(m, "info\t11\tX\ty\tz\thttps://gamebanana.com/mods/11\t1\thide\tCrude humor") && m.detail.Mature());

    GbResult d;
    CHECK(GbApplyLine(d, "progress\t5242880\t10485760") && d.dl_done == 5242880 && d.dl_size == 10485760);
    CHECK(GbApplyLine(d, "done\tC:/games/mods/.downloads/Road.zip") && d.dl_path == "C:/games/mods/.downloads/Road.zip");
    CHECK(GbApplyLine(d, "error\tunsafe\tGameBanana's scan says nothing") && d.error == "unsafe: GameBanana's scan says nothing");
    CHECK(!GbApplyLine(d, "") && !GbApplyLine(d, "nonsense\t1") && !GbApplyLine(d, "mod\t1\tshort"));

    CHECK(GbSizeText(12900000) == "12.3 MB" && GbSizeText(340 * 1024) == "340 KB" && GbSizeText(1) == "1 KB");
    int mod = 0, file = 0;
    CHECK(GbParseLink("mkw-recomp:https://gamebanana.com/mmdl/111,Mod,11", &mod, &file) && mod == 11 && file == 111);
    CHECK(GbParseLink("https://gamebanana.com/mmdl/5,Mod,9", &mod, &file) && mod == 9 && file == 5);
    CHECK(!GbParseLink("https://gamebanana.com/mmdl/5,Mod,9x", &mod, &file) && !GbParseLink("https://example.com/mmdl/5,Mod,9", &mod, &file));
    CHECK(!GbParseLink("mkw-recomp:https://gamebanana.com/mmdl/0,Mod,9", &mod, &file) && !GbParseLink("", &mod, &file));
    GbListing empty;
    CHECK(empty.Pages() == 1);
}

// ---------------------------------------------------------------- the fake source
static GbCard Card(int id, const char *name, const char *author, const char *category, int likes, bool rated = false) {
    GbCard c;
    c.id = id, c.name = name, c.author = author, c.category = category, c.likes = likes, c.rated = rated;
    c.thumb = "https://images.gamebanana.com/t" + std::to_string(id) + ".jpg";
    c.url = "https://gamebanana.com/mods/" + std::to_string(id);
    c.vis = rated ? "warn" : "show";
    return c;
}

struct FakeSource final : GetModsSource {
    std::vector<std::string> calls; // "browse mario|0|1", "open 11", "install 11 111", "mature 1", "url ..." ...
    GbListing list;
    std::map<int, GbDetail> details;
    GbInstall inst;
    std::string blocked, install_blocked;
    bool fail = false, show = false, acked = false, slow = false, texture = false;
    int link_mod = 0, link_file = 0, backs = 0, enters = 0;
    std::vector<Hint> hints;
    std::vector<std::pair<std::string, bool>> pictures; // what was asked: url, blur

    FakeSource() {
        GbDetail a;
        a.state = GbDetail::Ready, a.id = 11, a.name = "Rainbow Road Remix", a.author = "mkfan", a.license = "CC BY 4.0", a.version = "1.2";
        a.url = "https://gamebanana.com/mods/11";
        a.text = "Rainbow Road with a new final stretch, new music and a shortcut for the brave.\nWorks with the other track mods.";
        a.files = {{111, 12900000, true, "RainbowRoad_v1.2.zip", "The main file"}, {112, 1000000, false, "RainbowRoad_old.zip", ""}};
        for (int i = 1; i <= 4; ++i) {
            a.shots.push_back("https://images.gamebanana.com/s" + std::to_string(i) + ".jpg");
            a.full.push_back("https://images.gamebanana.com/f" + std::to_string(i) + ".jpg");
        }
        details[11] = a;
        GbDetail b = a;
        b.id = 14, b.name = "Spicy Peach Skin", b.author = "someone", b.ratings = "Crude humor", b.files = {{141, 2000000, true, "Peach.zip", ""}};
        b.shots.resize(2), b.full.resize(2);
        details[14] = b;
    }
    void Enter() override { enters++; }
    std::string Blocked() override { return blocked; }
    std::string InstallBlocked() override { return install_blocked; }
    void Browse(const std::string &query, GbSort sort, int page) override {
        calls.push_back("browse " + query + "|" + std::to_string(static_cast<int>(sort)) + "|" + std::to_string(page));
        list = GbListing();
        list.page = page, list.total = 45;
        if (fail) {
            list.state = GbListing::Failed, list.error = "timed out";
            return;
        }
        list.state = GbListing::Ready;
        if (page == 1)
            list.cards = {Card(11, "Rainbow Road Remix", "mkfan", "Tracks", 128),
                          Card(12, "Retro Karts", "olddriver", "Karts", 76),
                          Card(13, "Better Menu", "uifan", "Other", 0),
                          Card(14, "Spicy Peach Skin", "someone", "Skins", 9, true),
                          Card(15, "Neon Highway", "glow", "Tracks", 4),
                          Card(16, "Shell Sound Pack", "audio", "Music", 31),
                          Card(17, "A Mod With A Very Long Name That Needs Two Lines", "writer", "Tracks", 2),
                          Card(18, "Tiny Fix", "small", "Other", 1)};
        else
            list.cards = {Card(21, "Page Two Mod", "second", "Tracks", 5)};
        if (query == "none") list.cards.clear();
    }
    GbListing Listing() override { return list; }
    void Open(int mod) override { calls.push_back("open " + std::to_string(mod)); }
    GbDetail Detail(int mod) override {
        GbDetail d = details.count(mod) ? details[mod] : GbDetail();
        if (slow) d.state = GbDetail::Loading;
        return d;
    }
    ImTextureID Picture(const std::string &url, bool blur, float *w, float *h) override {
        pictures.push_back({url, blur});
        if (!texture) return 0;
        *w = 640, *h = 360;
        return static_cast<ImTextureID>(1);
    }
    bool ShowMature() override { return show; }
    void SetShowMature(bool on) override {
        calls.push_back(std::string("mature ") + (on ? "1" : "0"));
        show = on;
    }
    bool RiskAcked() override { return acked; }
    void AckRisk() override {
        calls.push_back("ack");
        acked = true;
    }
    void Install(int mod, const GbFile &f) override { calls.push_back("install " + std::to_string(mod) + " " + std::to_string(f.id)); }
    GbInstall InstallState() override { return inst; }
    void CancelInstall() override { calls.push_back("cancel"); }
    void ClearInstall() override {
        calls.push_back("clear");
        inst = GbInstall();
    }
    bool TakeLink(int *mod, int *file) override {
        if (!link_mod) return false;
        *mod = link_mod, *file = link_file;
        link_mod = link_file = 0;
        return true;
    }
    void OpenUrl(const std::string &u) override { calls.push_back("url " + u); }
    void BackUsed() override { backs++; }
    void Hints(const std::vector<Hint> &h) override { hints = h; }
    int Count(const std::string &what) const {
        int n = 0;
        for (const std::string &c : calls) n += c == what ? 1 : 0;
        return n;
    }
    bool Asked(const std::string &url, bool blur) const {
        for (const auto &p : pictures)
            if (p.first == url && p.second == blur) return true;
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
        ImGui::SetCurrentContext(ctx); // CreateContext does not switch while another context is current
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
    void Key(uint32_t hid) {
        Input in;
        in.keys.push_back({hid, false});
        Frame(in);
    }
    void Focus(const std::string &id) {
        ImGui::SetCurrentContext(ctx);
        ui.SetFocus(id);
        Frame();
    }
    void Settle() {
        Frame();
        Frame();
        Frame();
    }
};

// ---------------------------------------------------------------- 2. the page
static void test_page() {
    Bench b;
    FakeSource src;
    GetModsText text;
    GetModsState st;
    b.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { get_mods_view(ui, c, r, src, text, st); };

    // the first frame asks for the first page of the most downloaded; the cards are tiles; nothing is asked twice
    b.Settle();
    CHECK(src.enters == 1 && src.Count("browse |0|1") == 1 && src.calls.size() == 1);
    CHECK_FOCUS(b, "gm.card:11");
    b.Settle();
    CHECK(src.Count("browse |0|1") == 1);
    // the pictures: a mature mod's is asked blurred, the others sharp
    CHECK(src.Asked("https://images.gamebanana.com/t14.jpg", true) && src.Asked("https://images.gamebanana.com/t11.jpg", false));
    CHECK(!src.Asked("https://images.gamebanana.com/t14.jpg", false));
    CHECK(!src.hints.empty() && src.hints.back().button == Pad::Y && src.hints.back().label == "NSFW mods: Obfuscate");

    // the NSFW choice: the button, and Y; the picture is then asked sharp
    b.Focus("gm.mature");
    b.Press(Pad::Accept);
    CHECK(src.show && src.Count("mature 1") == 1 && src.hints.back().label == "NSFW mods: Show");
    src.pictures.clear();
    b.Settle();
    CHECK(src.Asked("https://images.gamebanana.com/t14.jpg", false) && !src.Asked("https://images.gamebanana.com/t14.jpg", true));
    b.Press(Pad::Y);
    CHECK(!src.show && src.Count("mature 0") == 1);
    src.pictures.clear();
    b.Settle();
    CHECK(src.Asked("https://images.gamebanana.com/t14.jpg", true));

    // the orders: a chip each; the same order is not asked again
    b.Focus("gm.sort:0");
    b.Press(Pad::Accept);
    CHECK(src.calls.size() == 3 || src.Count("browse |0|1") == 1);
    b.Focus("gm.sort:1");
    b.Press(Pad::Accept);
    CHECK(st.sort == GbSort::New && src.Count("browse |1|1") == 1);
    b.Focus("gm.sort:2");
    b.Press(Pad::Accept);
    CHECK(st.sort == GbSort::Likes && src.Count("browse |2|1") == 1);

    // the categories of the page: a chip each; one filters the cards, All brings them back
    b.Settle();
    CHECK(GbCategories(src.list.cards).size() == 5);
    b.Focus("gm.cat:3"); // All, Tracks, Karts, Other, Skins ...
    b.Press(Pad::Accept);
    CHECK(st.category == "Other" && GbFiltered(src.list.cards, st.category).size() == 2);
    b.Settle();
    CHECK(b.ui.Focus().rfind("gm.cat:", 0) == 0);
    b.Focus("gm.cat:0");
    b.Press(Pad::Accept);
    CHECK(st.category.empty());

    // the pages: Next, Previous, and LB / RB
    CHECK(src.list.Pages() == 3);
    b.Focus("gm.next");
    b.Press(Pad::Accept);
    CHECK(st.page == 2 && src.Count("browse |2|2") == 1);
    b.Settle();
    CHECK_FOCUS(b, "gm.card:21");
    CHECK(src.hints[0].button == Pad::LB && src.hints[1].button == Pad::RB);
    b.Press(Pad::RB);
    CHECK(st.page == 3 && src.Count("browse |2|3") == 1);
    b.Settle();
    b.Press(Pad::LB);
    b.Press(Pad::LB);
    CHECK(st.page == 1 && src.Count("browse |2|1") == 2); // the Likes order was asked once before
    b.Press(Pad::LB); // the first page has no previous
    CHECK(st.page == 1);
    b.Settle();

    // the search, through the on-screen keyboard: it has no orders, and starts at the first page
    b.Focus("gm.search");
    b.Press(Pad::Accept);
    CHECK(b.ui.KeyboardOpen());
    b.Key(16), b.Key(4), b.Key(21), b.Key(12), b.Key(18); // m a r i o
    b.Key(40);                                            // Enter
    b.Frame();
    CHECK(!b.ui.KeyboardOpen() && st.query == "mario" && st.page == 1 && src.Count("browse mario|2|1") == 1);
    b.Settle();
    CHECK(!b.ui.ModalOpen("x") && src.list.state == GbListing::Ready);
    // a search with no mods: said so
    st.query = "none";
    b.Settle();
    CHECK(src.Count("browse none|2|1") == 1 && src.list.cards.empty());
    st.query.clear();
    b.Settle();
    CHECK(src.Count("browse |2|1") == 3);

    // A on a card: its page is asked for and opens in a drawer; Back closes it
    st.sort = GbSort::Downloads;
    b.Settle();
    b.Focus("gm.card:11");
    b.Press(Pad::Accept);
    CHECK(st.drawer == 11 && src.Count("open 11") == 1);
    b.Settle();
    CHECK_FOCUS(b, "gm.file:111");
    b.Press(Pad::Back);
    CHECK(st.drawer == 0 && src.backs == 1);
    b.Settle();
    CHECK_FOCUS(b, "gm.card:11");

    // the drawer: the unsafe file cannot be asked for; the clean one asks first, with the risk to accept
    b.Press(Pad::Accept);
    b.Settle();
    b.Focus("gm.file:112"); // it reads but is not offered

    b.Press(Pad::Accept);
    CHECK(!b.ui.ModalOpen("gm.confirm"));
    b.Focus("gm.file:111");
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("gm.confirm") && src.Count("install 11 111") == 0);
    b.Press(Pad::Up); // the focus starts on Cancel
    b.Press(Pad::Accept); // "I understand": the first time it is the button that accepts the risk, and installs
    CHECK(!b.ui.AnyModal() && src.acked && src.Count("ack") == 1 && src.Count("install 11 111") == 1);
    // the second time the button is the install
    b.Focus("gm.file:111");
    b.Press(Pad::Accept);
    CHECK(b.ui.ModalOpen("gm.confirm"));
    b.Press(Pad::Accept); // Cancel, where the focus starts
    CHECK(!b.ui.AnyModal() && src.Count("install 11 111") == 1);
    b.Focus("gm.file:111");
    b.Press(Pad::Accept);
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(src.Count("install 11 111") == 2 && src.Count("ack") == 1);

    // the install: a card with the progress; Cancel; the end is a toast and the result is cleared
    src.inst.state = GbInstall::Downloading, src.inst.file = "RainbowRoad_v1.2.zip", src.inst.done = 5 << 20, src.inst.size = 12 << 20;
    b.Settle();
    CHECK(b.ui.ModalOpen("gm.progress"));
    b.Press(Pad::Accept); // its only button: Cancel
    CHECK(src.Count("cancel") == 1);
    src.inst.state = GbInstall::Importing;
    b.Settle();
    CHECK(b.ui.ModalOpen("gm.progress"));
    src.inst.state = GbInstall::Done, src.inst.message = "Rainbow Road Remix imported";
    b.Settle();
    CHECK(!b.ui.ModalOpen("gm.progress") && src.Count("clear") == 1);
    src.inst.state = GbInstall::Failed, src.inst.message = "GameBanana did not answer: md5";
    b.Settle();
    CHECK(src.Count("clear") == 2);
    src.inst.state = GbInstall::Variants;
    b.Settle();
    CHECK(src.Count("clear") == 3 && !b.opened.empty() && b.opened.back() == "mods");

    // the page's other rows of the drawer: GameBanana's page is opened (only its own address)
    b.Focus("gm.d.open");
    b.Press(Pad::Accept);
    CHECK(src.Count("url https://gamebanana.com/mods/11") == 1);

    // the screenshots: A enlarges one, Right goes to the next, Back closes the viewer and not the drawer
    b.Focus("gm.shot:0");
    b.Press(Pad::Accept);
    CHECK(st.viewer == 0);
    b.Settle();
    b.Focus("gm.v.next");
    b.Press(Pad::Accept);
    CHECK(st.viewer == 1);
    b.Press(Pad::Back);
    CHECK(st.viewer == -1 && st.drawer == 11 && src.backs == 2);
    // a mature mod's pictures are asked blurred in the drawer, and its original is never asked
    st.drawer = 14;
    src.pictures.clear();
    b.Settle();
    CHECK(src.Asked("https://images.gamebanana.com/s1.jpg", true) && !src.Asked("https://images.gamebanana.com/s1.jpg", false));
    b.Focus("gm.shot:0");
    b.Press(Pad::Accept);
    b.Settle();
    CHECK(st.viewer == 0 && !src.Asked("https://images.gamebanana.com/f1.jpg", false) && !src.Asked("https://images.gamebanana.com/f1.jpg", true));
    b.Press(Pad::Back);
    st.drawer = 0;
    b.Settle();

    // the 1-Click link: the mod's page opens, and when it is there the question about that file
    st.drawer = 0;
    src.acked = true;
    src.link_mod = 11, src.link_file = 111;
    b.entered = true;
    b.Settle();
    CHECK(st.drawer == 11 && b.ui.ModalOpen("gm.confirm") && src.link_mod == 0);
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    CHECK(src.Count("install 11 111") == 3);
    // a link to a file that is not offered says so, and asks nothing
    st.drawer = 0;
    src.link_mod = 11, src.link_file = 112;
    b.entered = true;
    b.Settle();
    CHECK(st.drawer == 11 && !b.ui.AnyModal() && st.link_file == 0);
    b.Press(Pad::Back);
    // a link while no game files are there: the page opens, nothing is asked
    src.install_blocked = "no game files";
    src.link_mod = 11, src.link_file = 111;
    b.entered = true;
    b.Settle();
    CHECK(st.drawer == 11 && !b.ui.ModalOpen("gm.confirm"));
    b.Press(Pad::Back);
    src.install_blocked.clear();

    // "get_mods/<id>" opens that mod's page
    b.arg = "14";
    b.entered = true;
    b.Settle();
    CHECK(st.drawer == 14);
    b.Press(Pad::Back);
    b.arg.clear();

    // a mod's page still loading: a spinner, no files, Back closes
    src.slow = true;
    b.Focus("gm.card:12");
    b.Press(Pad::Accept);
    b.Settle();
    CHECK(st.drawer == 12 && b.ui.Focus().rfind("gm.file:", 0) != 0);
    b.Press(Pad::Back);
    src.slow = false;
    CHECK(st.drawer == 0);

    // a list that did not come: the error and Try again, which asks again
    src.fail = true;
    st.asked = false;
    b.Settle();
    CHECK(src.list.state == GbListing::Failed);
    b.Focus("gm.retry");
    src.fail = false;
    const int before = src.Count("browse |0|1");
    b.Press(Pad::Accept);
    b.Settle();
    CHECK(src.Count("browse |0|1") == before + 1 && src.list.state == GbListing::Ready);

    // nothing can be listed without the tools: said, and nothing is asked
    FakeSource none;
    none.blocked = "The setup's tools are missing.";
    GetModsState st2;
    Bench b2;
    b2.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { get_mods_view(ui, c, r, none, text, st2); };
    b2.Settle();
    CHECK(none.calls.empty());
}

// ---------------------------------------------------------------- 3. the pictures
struct Shot {
    Ui ui;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 0;
    int frame = 0;
    std::string title, icon, focus, arg;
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

// The page between the header and the hint bar the shell draws around it. Two frames a second apart.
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
    s.title = "Get Mods", s.icon = "package";
    FakeSource src;
    GetModsText text;
    GetModsState st;
    s.focus = "gm.card:12";
    if (what == "drawer") s.arg = "11", s.focus = "gm.file:111";
    if (what == "confirm") src.link_mod = 11, src.link_file = 111, src.acked = true;
    if (what == "risk") src.link_mod = 11, src.link_file = 111, text.risk = "Mods are made by other players. A mod can break the game or your save.";
    if (what == "progress") {
        src.inst.state = GbInstall::Downloading, src.inst.file = "RainbowRoad_v1.2.zip", src.inst.done = 5 << 20, src.inst.size = 12 << 20;
    }
    if (what == "failed") src.fail = true;
    s.page = [&](Ui &ui, const ShellCtx &c, PageRect r) { get_mods_view(ui, c, r, src, text, st); };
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

    test_parse();
    test_page();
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
    } shots[] = {{"list", Scheme::Light, "pages_get_mods"},
                 {"list", Scheme::Dark, "pages_get_mods_dark"},
                 {"drawer", Scheme::Light, "pages_get_mods_drawer"},
                 {"confirm", Scheme::Light, "pages_get_mods_confirm"},
                 {"risk", Scheme::Light, "pages_get_mods_risk"},
                 {"progress", Scheme::Light, "pages_get_mods_progress"},
                 {"failed", Scheme::Light, "pages_get_mods_failed"}};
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
