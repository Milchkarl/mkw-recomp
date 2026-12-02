// Test of the UI kit (runtime/ui/kit) with no window, GPU or back end:
//   1. checks of its logic on a headless ImGui context: the theme's contrast rule, the stage fit, wrap and trim, the
//      toast timing, the focus, navigation, pointer, modal, keyboard and number pad behaviour driven through kit::Input with
//      an injected clock, and the controllers' families, layouts and glyphs (kit_pads.h);
//   2. every page of the kit's gallery (kit_gallery.h) rasterised on the CPU (tests/ui/harness) at 960 x 540 and
//      compared with its golden PNG, some of them in the dark theme too.
// Usage: t_ui_kit GOLDEN_DIR OUT_DIR [--full]     (UPDATE_GOLDEN=1 rewrites the goldens; --full also writes each
//        page at 1920 x 1080 to OUT_DIR as <name>.full.png, to look at, never compared)
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "golden.h"
#include "raster.h"

#include "kit.h"
#include "kit_gallery.h"
#include "kit_icons.h"
#include "kit_pads.h"
#include "kit_theme_file.h"

using namespace kit;

static int g_fails = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            g_fails++;                                                       \
        }                                                                    \
    } while (0)

// ---------------------------------------------------------------- logic, no drawing
static void test_theme() {
    const uint32_t light = BasePalette(Scheme::Light).background;
    CHECK(Theme(Scheme::Light, Contrast::Normal).pal.background == light);
    CHECK(Theme(Scheme::Light, Contrast::Normal).pal.surface == 0xFFFFFFFF);
    CHECK(Theme(Scheme::Dark, Contrast::Normal).pal.accent == 0xFF5CB8FF);
    // white cards cannot get whiter: at a higher contrast the light background moves down instead
    CHECK(Theme(Scheme::Light, Contrast::Higher).pal.surface == 0xFFFFFFFF);
    CHECK(Luminance(Theme(Scheme::Light, Contrast::Higher).pal.background) < Luminance(light));
    for (Scheme scheme : {Scheme::Light, Scheme::Dark})
        for (Contrast contrast : {Contrast::Low, Contrast::Normal, Contrast::High, Contrast::Higher}) {
            const Palette p = Theme(scheme, contrast).pal;
            for (uint32_t ground : {p.background, p.surface, p.surface_alt, p.modal, p.focus_fill, p.toast}) {
                CHECK(ContrastRatio(p.text, ground) >= 4.5);
                CHECK(ContrastRatio(p.text_muted, ground) >= 4.5);
            }
            CHECK(p.accent == BasePalette(scheme).accent); // the accent never moves
            CHECK(p.on_glyph == p.background);
        }
    CHECK(std::fabs(ContrastRatio(0xFF000000, 0xFFFFFFFF) - 21.0) < 0.01);

    Stage st = FitStage(1920, 1080);
    CHECK(st.scale == 1 && st.w == 1920 && st.h == 1080);
    st = FitStage(1280, 800); // 16:10: 1728 units wide
    CHECK(std::fabs(st.w - 1728) < 0.01f && std::fabs(st.h - 1080) < 0.01f);
    st = FitStage(800, 1000); // narrower than 1600 units: it scales by its width
    CHECK(std::fabs(st.w - 1600) < 0.01f && st.h > 1080);

    CHECK(TileGradient("#3").from == 0xFF10B981);
    CHECK(TileGradient("Play").from == TileGradient("Play").from);
    CHECK(HasIcon("settings") && HasIcon("fill.gamepad") && !HasIcon("nope") && IconCount() >= 38);
}

// A community theme (kit_theme_file.h): ours over the dark base, a Base16 scheme, and what a broken file keeps.
static void test_theme_file() {
    ThemeFile f;
    CHECK(ParseThemeIni("[colors]\naccent = #FF5A5A ; red\n[theme]\nname = \"Midnight\"\nbase = dark\n"
                        "[shape]\nradius_card = 6\nring = 99\n[colors]\ntext = #12\nnope = #000000\n", &f));
    CHECK(f.name == "Midnight" && f.base == Scheme::Dark);
    CHECK(f.pal.accent == 0xFFFF5A5A && f.pal.background == BasePalette(Scheme::Dark).background); // base read first
    CHECK(f.shape.radius_card == 6 && f.shape.ring == Metrics().ring && f.shape.row == Metrics().row);
    CHECK(f.warnings.size() == 3); // ring out of range, text not a colour, nope unknown
    const Theme t = MakeTheme(f, Contrast::Higher);
    CHECK(t.pal.accent == 0xFFFF5A5A && t.m.radius_card == 6 && ContrastRatio(t.pal.text, t.pal.background) >= 4.5);
    CHECK(!ParseThemeIni("[theme]\nname = empty\n", &f));
    CHECK(ColorKeys().size() == 25 && ShapeKeys().size() == 11);

    // Base16, the newer layout (palette:, variant:) and the older one (scheme:, base00: "...")
    const char *gruvbox = "system: \"base16\"\nname: \"Gruvbox dark\"\nauthor: \"Dawid Kurek\"\nvariant: \"dark\"\npalette:\n"
                          "  base00: \"#282828\"\n  base01: \"#3c3836\"\n  base02: \"#504945\"\n  base03: \"#665c54\"\n"
                          "  base04: \"#bdae93\"\n  base05: \"#d5c4a1\"\n  base06: \"#ebdbb2\"\n  base07: \"#fbf1c7\"\n"
                          "  base08: \"#fb4934\"\n  base09: \"#fe8019\"\n  base0A: \"#fabd2f\"\n  base0B: \"#b8bb26\"\n"
                          "  base0C: \"#8ec07c\"\n  base0D: \"#83a598\"\n  base0E: \"#d3869b\"\n  base0F: \"#d65d0e\"\n";
    CHECK(ParseBase16(gruvbox, &f) && f.name == "Gruvbox dark" && f.base == Scheme::Dark);
    CHECK(f.pal.background == 0xFF282828 && f.pal.accent == 0xFF83A598 && f.pal.bad == 0xFFFB4934 && f.pal.text == 0xFFD5C4A1);
    const char *old = "scheme: \"Solarized Light\"\nbase00: \"fdf6e3\"\nbase01: \"eee8d5\"\nbase02: \"93a1a1\"\n"
                      "base03: \"839496\"\nbase04: \"657b83\"\nbase05: \"586e75\"\nbase06: \"073642\"\nbase07: \"002b36\"\n"
                      "base08: \"dc322f\"\nbase09: \"cb4b16\"\nbase0A: \"b58900\"\nbase0B: \"859900\"\nbase0C: \"2aa198\"\n"
                      "base0D: \"268bd2\"\nbase0E: \"6c71c4\"\nbase0F: \"d33682\"\n";
    CHECK(ParseBase16(old, &f) && f.base == Scheme::Light && f.pal.background == 0xFFFDF6E3);
    const Palette p = MakeTheme(f, Contrast::Normal).pal;
    for (uint32_t ground : {p.background, p.surface, p.modal, p.focus_fill, p.toast}) CHECK(ContrastRatio(p.text, ground) >= 4.5);
    CHECK(!ParseBase16("scheme: \"half\"\nbase00: \"000000\"\n", &f) && !f.warnings.empty());
}

static void test_motion() {
    CHECK(EaseOutCubic(0) == 0 && EaseOutCubic(1) == 1 && EaseOutCubic(0.5f) > 0.5f);
    CHECK(Smooth(0.5f) == 0.5f && EaseInOutCubic(0.5f) == 0.5f);
    Spring sc;
    sc.target = 300;
    for (int i = 0; i < 60; ++i) Glide(sc, 1 / 60.0f, 1000);
    CHECK(sc.pos == 300 && sc.vel == 0); // settles on the target exactly
    sc.target = 5000;
    for (int i = 0; i < 120; ++i) Glide(sc, 1 / 60.0f, 1000);
    CHECK(sc.pos == 1000); // the end is a wall
    Tween tw;
    CHECK(tw.To(1, 1000, 120) == 1); // the first target is taken at once
    CHECK(tw.To(0, 2000, 120) == 1 && std::fabs(tw.Value(2060, 120) - 0.5f) < 0.01f && tw.Value(2120, 120) == 0);

    const Motion mo;
    ToastStack stack;
    stack.Add({"a", "Title", "", "", ToastKind::Info, 1000});
    stack.Tick(5000, mo);
    CHECK(stack.Cards().size() == 1);
    ToastAnim a = ToastStack::Anim(stack.Cards()[0], 5000, mo);
    CHECK(a.shift == 120 && a.alpha == 0);
    a = ToastStack::Anim(stack.Cards()[0], 5240, mo);
    CHECK(a.shift == 0 && a.alpha == 1);
    stack.Add({"a", "Again", "", "", ToastKind::Info, 1000}); // the same id replaces the card
    stack.Tick(5500, mo);
    CHECK(stack.Cards().size() == 1 && stack.Cards()[0].toast.title == "Again");
    stack.Tick(6500, mo); // its time is over: it fades 220 ms, is gone at 260
    CHECK(stack.Cards().size() == 1 && stack.Cards()[0].left == 6500);
    CHECK(std::fabs(ToastStack::Anim(stack.Cards()[0], 6610, mo).alpha - 0.5f) < 0.01f);
    stack.Tick(6760, mo);
    CHECK(stack.Cards().empty());
}

// ---------------------------------------------------------------- behaviour, on a headless context
struct Bench {
    FontSet *fonts = nullptr;
    ImGuiContext *ctx = nullptr;
    Ui ui;
    KitGallery g;
    uint64_t now = 1000;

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
    // One frame, 100 ms after the last.
    void Frame(Input in = Input()) {
        ImGui::SetCurrentContext(ctx);
        now += 100;
        in.now_ms = now;
        ImGui::NewFrame();
        kit_gallery_frame(&ui, &g, ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        ImGui::Render();
    }
    void Press(Pad b) {
        Input in;
        in.pressed = Bit(b);
        in.pad_present = true;
        Frame(in);
        Frame(); // what the press did is drawn
    }
    void Tap(float x, float y, float drag_to_y = -1) {
        Input in;
        in.pointer_valid = true;
        in.pointer_x = x, in.pointer_y = y;
        in.pointer_down = true;
        Frame(in);
        if (drag_to_y >= 0) {
            in.pointer_y = drag_to_y;
            Frame(in);
        }
        in.pointer_down = false;
        Frame(in);
        Frame();
    }
    void Open(const char *page) {
        for (int i = 0; i < kit_gallery_pages(); ++i)
            if (!strcmp(kit_gallery_page_name(i), page)) g.page = i;
        Frame();
        Frame();
    }
};

static void test_text() {
    Bench b;
    CHECK(b.fonts && b.fonts->nunito);
    if (!b.fonts) return;
    ImFont *f = FontFor(b.fonts, Weight::Regular, 30);
    CHECK(f != nullptr && FontFor(b.fonts, Weight::Bold, 500) != nullptr); // a size with no bake: the largest
    const float size = Px(30, 0.5f);
    const std::string text = "The quick brown fox jumps over the lazy dog";
    const float full = Measure(f, 30, 0.5f, text.c_str()).x;
    CHECK(full > 100);
    CHECK(Trim(f, size, text, full + 1) == text);
    const std::string cut = Trim(f, size, text, full / 2);
    CHECK(cut.size() < text.size() && cut.size() > 3 && cut.compare(cut.size() - 3, 3, "\xE2\x80\xA6") == 0);
    CHECK(f->CalcTextSizeA(size, 1e9f, 0, cut.c_str()).x <= full / 2);
    const auto lines = Wrap(f, size, text, full / 3);
    CHECK(lines.size() >= 3);
    for (const auto &line : lines) CHECK(f->CalcTextSizeA(size, 1e9f, 0, line.first, line.second).x <= full / 3 + 0.5f);
    const std::string para = "one\n\ntwo";
    CHECK(Wrap(f, size, para, 1000).size() == 3); // a line break starts a line; an empty paragraph is an empty line
    CHECK(b.ui.TextWidth(Weight::Regular, 30, "") == 0);
}

static void test_rows() {
    Bench b;
    b.Open("rows");
    CHECK(b.ui.Focus() == "r.toggle");
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "r.toggle2");
    CHECK(!b.g.toggle_off);
    b.Press(Pad::Accept);
    CHECK(b.g.toggle_off);
    b.Press(Pad::Down); // the choice
    CHECK(b.ui.Focus() == "r.choice");
    b.Press(Pad::Down); // the range: left and right are its own
    CHECK(b.ui.Focus() == "r.range");
    const float before = b.g.volume;
    b.Press(Pad::Right);
    CHECK(b.g.volume == before + 5 && b.ui.Focus() == "r.range");
    b.Press(Pad::Left);
    b.Press(Pad::Left);
    CHECK(b.g.volume == before - 5);
    // nothing under the kit takes Back or Y: they are the page's
    Input in;
    in.pressed = Bit(Pad::Back) | Bit(Pad::Y);
    b.Frame(in);
    CHECK(b.ui.Pressed(Pad::Back) && b.ui.Pressed(Pad::Y) && !b.ui.Pressed(Pad::Accept));
    b.Frame();
    CHECK(!b.ui.Pressed(Pad::Back));

    // the choice row: A opens its list as a modal, which takes the input; choosing closes it and gives the focus back
    b.Press(Pad::Up);
    CHECK(b.ui.Focus() == "r.choice" && b.g.choice == 1);
    b.Press(Pad::Accept);
    CHECK(b.ui.AnyModal() && b.ui.ModalOpen("choice:r.choice"));
    CHECK(b.ui.Focus() == "modal:choice:r.choice.choice:1"); // the selected option
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "modal:choice:r.choice.choice:2");
    b.Press(Pad::Accept);
    CHECK(!b.ui.AnyModal() && b.g.choice == 2 && b.ui.Focus() == "r.choice");
    b.Press(Pad::Accept);
    CHECK(b.ui.AnyModal());
    in = Input();
    in.pressed = Bit(Pad::Back); // Back closes the modal, and is not the page's
    b.Frame(in);
    CHECK(!b.ui.AnyModal() && !b.ui.Pressed(Pad::Back));
    b.Frame();
    CHECK(b.g.choice == 2 && b.ui.Focus() == "r.choice");

    // a held direction repeats: first after 340 ms, then faster
    in = Input();
    in.held = Bit(Pad::Down);
    b.Frame(in);
    const std::string first = b.ui.Focus();
    CHECK(first == "r.range");
    for (int i = 0; i < 3; ++i) b.Frame(in); // 300 ms: not yet
    CHECK(b.ui.Focus() == first);
    b.Frame(in);
    CHECK(b.ui.Focus() != first);
    b.Frame();
}

static void test_keyboard() {
    Bench b;
    b.Open("rows");
    b.ui.SetFocus("r.text");
    b.Frame();
    CHECK(b.ui.Focus() == "r.text");
    b.Press(Pad::Accept);
    CHECK(b.ui.KeyboardOpen());
    CHECK(b.ui.Focus() == "kb:1:0"); // q
    Input in;
    in.keys.push_back({42, false}); // Backspace: "Player On"
    in.keys.push_back({4, true});   // A
    in.keys.push_back({44, false}); // Space: not in a gamertag
    in.keys.push_back({45, true});  // _
    b.Frame(in);
    b.Press(Pad::Accept); // q
    CHECK(b.ui.PollKeyboard("r.text").state == KeyboardResult::Open);
    b.Press(Pad::Start);  // OK
    CHECK(!b.ui.KeyboardOpen());
    CHECK(b.g.name == "Player OnA_q");
    CHECK(b.ui.Focus() == "r.text");
    b.Press(Pad::Accept);
    b.Press(Pad::X);    // backspace
    b.Press(Pad::Back); // cancel: the text stays as it was
    CHECK(!b.ui.KeyboardOpen() && b.g.name == "Player OnA_q");
}

// Digits alone open the number pad: 1 to 9, then Backspace, 0 and OK, worked with a controller, the keys and the pointer.
static void test_keypad() {
    Bench b;
    b.Open("keypad"); // "1234" of four to six digits
    CHECK(b.ui.KeyboardOpen() && b.ui.KeyboardShown());
    CHECK(b.ui.Focus() == "kb:0:0"); // on 1
    b.Press(Pad::Accept);
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "12341");
    b.Press(Pad::Right);
    CHECK(b.ui.Focus() == "kb:0:1");
    for (int i = 0; i < 3; ++i) b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "kb:3:1"); // 0, under 8
    b.Press(Pad::Left);
    CHECK(b.ui.Focus() == "kb:3:0"); // Backspace
    b.Press(Pad::Accept);
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "1234");
    b.Press(Pad::Down); // four rows and no more
    CHECK(b.ui.Focus() == "kb:3:0");
    // a physical keyboard: digits of the row and of its own number pad are typed, letters are not, and no more than six
    Input in;
    in.keys.push_back({36, false}); // 7
    in.keys.push_back({4, false});  // a
    in.keys.push_back({98, false}); // keypad 0
    in.keys.push_back({38, false}); // 9: the seventh
    b.Frame(in);
    b.Frame();
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "123470" && b.ui.hands() == Hands::Keyboard);
    in = Input();
    in.keys.push_back({42, false}); // Backspace
    b.Frame(in);
    b.Frame();
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "12347");
    // the pointer: the keys are 232 x 82 in columns of 240 and rows of 90, in the card centred on the stage (its title
    // line, the field and the keys over its footer of 96)
    const float card_h = 40 + 24 * 1.364f + 8 + 88 + 16 + 4 * 90 + 16 + 96;
    const float keys_y = std::round((1080 - card_h) / 2) + 40 + 24 * 1.364f + 8 + 88 + 16, keys_x = (1920 - 3 * 240) / 2.0f;
    const auto key_x = [&](int c) { return keys_x + static_cast<float>(c) * 240 + 120; };
    const auto key_y = [&](int r) { return keys_y + static_cast<float>(r) * 90 + 45; };
    b.Tap(key_x(1), key_y(1)); // 5
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "123475" && b.ui.Focus() == "kb:1:1");
    b.Tap(key_x(2), key_y(0)); // 3: full
    CHECK(b.ui.PollKeyboard("gallery.keypad").text == "123475");
    b.Tap(key_x(2), key_y(3)); // OK
    CHECK(!b.ui.KeyboardOpen());
    KeyboardResult r = b.ui.PollKeyboard("gallery.keypad");
    CHECK(r.state == KeyboardResult::Accepted && r.text == "123475");
    for (int i = 0; i < 4; ++i) b.Frame(); // the sheet slides away
    CHECK(!b.ui.KeyboardShown());

    // again, empty: X deletes nothing, Enter needs its digits, Esc cancels; a password shows no digit (same keys)
    KeyboardSpec k;
    k.owner = "pin";
    k.charset = Charset::Digits;
    k.max_length = 4, k.min_length = 1;
    k.password = true;
    b.ui.OpenKeyboard(k);
    b.Frame();
    b.Frame();
    CHECK(b.ui.Focus() == "kb:0:0");
    b.Press(Pad::X);
    in = Input();
    in.keys.push_back({40, false}); // Enter: nothing typed yet
    b.Frame(in);
    CHECK(b.ui.KeyboardOpen());
    b.Press(Pad::Accept); // 1
    in = Input();
    in.keys.push_back({88, false}); // keypad Enter
    b.Frame(in);
    r = b.ui.PollKeyboard("pin");
    CHECK(r.state == KeyboardResult::Accepted && r.text == "1");
    b.ui.OpenKeyboard(k);
    b.Frame();
    in = Input();
    in.keys.push_back({41, false}); // Esc
    b.Frame(in);
    CHECK(b.ui.PollKeyboard("pin").state == KeyboardResult::Cancelled && !b.ui.KeyboardOpen());
    b.ui.OpenKeyboard(k);
    b.Frame();
    b.Press(Pad::Back); // B cancels too
    CHECK(b.ui.PollKeyboard("pin").state == KeyboardResult::Cancelled);
}

static void test_pointer() {
    Bench b;
    b.Open("rows");
    CHECK(b.g.toggle_on);
    b.Tap(960, 271); // on the first row
    CHECK(!b.g.toggle_on && b.ui.Focus() == "r.toggle" && b.ui.hands() == Hands::Mouse);
    b.Tap(960, 271, 271 + 40); // a drag past the slop: no click
    CHECK(!b.g.toggle_on);
    b.Tap(960, 271, 271 + 6); // within the slop: a tap
    CHECK(b.g.toggle_on);
    // a tap inside one frame (pressed and released together), as a touch screen may report it
    Input in;
    in.pointer_valid = true;
    in.pointer_touch = true;
    in.pointer_x = 960, in.pointer_y = 271;
    in.pointer_pressed = in.pointer_released = true;
    b.Frame(in);
    b.Frame();
    CHECK(!b.g.toggle_on && b.ui.hands() == Hands::Touch);
    // a tap on a hint is that button: B is the page's here
    b.Frame();
}

// A hint is a button for the pointer: a tap on it presses its button; one without a button (Pad::Count) answers
// HintPressed by its id instead; a hint's badge or dot widens it.
static void test_hints() {
    Bench b;
    bool y_pressed = false, replays = false;
    const auto frame = [&](Input in) {
        ImGui::SetCurrentContext(b.ctx);
        b.now += 100;
        in.now_ms = b.now;
        ImGui::NewFrame();
        b.ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        y_pressed = b.ui.Pressed(Pad::Y), replays = b.ui.HintPressed("replays");
        Hint y{Pad::Y, "Ghosts"};
        y.badge = "2";
        Hint r{Pad::Count, "Replays"};
        r.dot = true, r.id = "replays";
        b.ui.HintRow({y, r}, 1800, 1000);
        b.ui.EndFrame();
        ImGui::Render();
    };
    const auto tap = [&](float x) {
        Input in;
        in.pointer_valid = true;
        in.pointer_x = x, in.pointer_y = 1000;
        in.pointer_down = true;
        frame(in);
        in.pointer_down = false;
        frame(in); // the release acts as this frame begins
    };
    frame(Input());
    frame(Input());
    const float em = b.ui.theme.type.hint, replays_w = 28 + b.ui.TextWidth(Weight::Regular, em, "Replays") + 10 + 16;
    tap(1800 - 6);
    CHECK(replays && !y_pressed);
    frame(Input());
    CHECK(!replays); // once
    tap(1800 - replays_w - 6 - 10); // the badge's end of Ghosts
    CHECK(y_pressed && !replays);
    tap(1800 - replays_w - 3); // between them: nothing
    CHECK(!y_pressed && !replays);
}

static void test_groups() {
    Bench b;
    b.Open("sidebar");
    CHECK(b.ui.Focus() == "s.toggle" && b.g.sidebar == 1);
    b.Press(Pad::Left); // into the list: its selected entry, whatever is nearest
    CHECK(b.ui.Focus() == "gallery.side:screen");
    b.Press(Pad::Down); // the focus selects
    CHECK(b.ui.Focus() == "gallery.side:graphics" && b.g.sidebar == 2);
    b.Press(Pad::Right); // back into the pane: where its focus was
    CHECK(b.ui.Focus() == "s.toggle");
    b.Press(Pad::Down);
    b.Press(Pad::Down);
    CHECK(b.ui.Focus() == "s.range");
    b.Press(Pad::Left); // the range's own
    CHECK(b.ui.Focus() == "s.range");
    b.Press(Pad::Up);
    b.Press(Pad::Left);
    CHECK(b.ui.Focus() == "gallery.side:graphics");
    b.Press(Pad::Right);
    CHECK(b.ui.Focus() == "s.choice");

    // leaving a page and coming back: the focus is given back
    const FocusMemo memo = b.ui.Remember();
    b.Open("home");
    CHECK(b.ui.Focus() == "t.play");
    b.Press(Pad::Right);
    CHECK(b.ui.Focus() == "t.mods");
    b.Press(Pad::Down); // the dock
    CHECK(b.ui.Focus().rfind("d.", 0) == 0);
    b.Press(Pad::Right);
    b.Press(Pad::Up); // back to the tile it left, not the one above
    CHECK(b.ui.Focus() == "t.mods");
    b.Open("sidebar");
    b.ui.Restore(memo);
    b.Frame();
    CHECK(b.ui.Focus() == "s.choice");
}

// Up and down stay in a list while it has a stop that way, however far (a row's description pushes the next row down
// past the entries of the column beside it), and leave it only at its end.
static void test_list_ends() {
    Bench b;
    auto frame = [&](Pad press) {
        Input in;
        if (press != Pad::Count) in.pressed = Bit(press), in.pad_present = true;
        ImGui::SetCurrentContext(b.ctx);
        b.now += 100;
        in.now_ms = b.now;
        ImGui::NewFrame();
        b.ui.BeginFrame(ImGui::GetBackgroundDrawList(), 1920, 1080, in);
        b.ui.BeginGroup("side");
        for (int i = 0; i < 9; ++i) b.ui.Stop("side:" + std::to_string(i), Rect{60, 120.0f + 110 * i, 400, 220.0f + 110 * i});
        b.ui.EndGroup();
        b.ui.BeginGroup("list");
        b.ui.Stop("row:0", Rect{480, 100, 1800, 204});   // a description of 500 under it
        b.ui.Stop("row:1", Rect{480, 720, 1800, 824});
        b.ui.Stop("row:2", Rect{480, 840, 1800, 944});
        b.ui.EndGroup();
        b.ui.EndFrame();
        ImGui::Render();
    };
    frame(Pad::Count);
    b.ui.SetFocus("row:0");
    frame(Pad::Count);
    frame(Pad::Down);
    CHECK(b.ui.Focus() == "row:1"); // not side:1 to side:4, nearer
    frame(Pad::Down);
    CHECK(b.ui.Focus() == "row:2");
    frame(Pad::Up);
    frame(Pad::Up);
    CHECK(b.ui.Focus() == "row:0");
    frame(Pad::Up); // the list's top: nothing above in it, nor in the column beside it
    CHECK(b.ui.Focus() == "row:0");
    b.ui.SetFocus("row:2");
    frame(Pad::Count);
    frame(Pad::Down); // the list's end: the column beside it has a stop lower down
    CHECK(b.ui.Focus() == "side:8");
    frame(Pad::Up); // in the column, as before
    CHECK(b.ui.Focus() == "side:7");
}

static void test_modal() {
    Bench b;
    b.Open("modal");
    CHECK(b.ui.ModalOpen("gallery.confirm"));
    CHECK(b.ui.Focus() == "modal:gallery.confirm.bottom"); // Cancel first
    b.Press(Pad::Up); // the disabled action is no stop
    CHECK(b.ui.Focus() == "modal:gallery.confirm.action:0");
    // a second modal over it: a stack
    ModalSpec m;
    m.id = "second";
    m.title = "Sure?";
    m.actions.push_back({"Yes", ButtonKind::Primary, true, ""});
    m.bottom = "No";
    b.ui.OpenModal(m);
    b.Frame();
    b.Frame();
    CHECK(b.ui.Focus() == "modal:second.bottom" && b.ui.ModalOpen("gallery.confirm"));
    b.Press(Pad::Up);
    b.Press(Pad::Accept);
    ModalResult r = b.ui.PollModal("second");
    CHECK(r.state == ModalResult::Action && r.index == 0);
    CHECK(b.ui.PollModal("second").state == ModalResult::None);
    // the one under it has its focus back
    CHECK(b.ui.ModalOpen("gallery.confirm") && b.ui.Focus() == "modal:gallery.confirm.action:0");
    b.Tap(60, 60); // beside the card: dismissed
    r = b.ui.PollModal("gallery.confirm");
    CHECK(r.state == ModalResult::Dismissed && !b.ui.AnyModal());
    CHECK(b.ui.Focus() == "under.row");

    // two instances do not share anything
    Bench other;
    other.Open("home");
    CHECK(other.ui.Focus() == "t.play" && b.ui.Focus() == "under.row");
}

// ---------------------------------------------------------------- controllers and glyphs
static void test_pads() {
    // SDL3's SDL_GamepadType by number (SDL_gamepad.h)
    CHECK(PadFamilyFromSdlType(0) == PadFamily::Generic && PadFamilyFromSdlType(1) == PadFamily::Generic);
    CHECK(PadFamilyFromSdlType(2) == PadFamily::Xbox360 && PadFamilyFromSdlType(3) == PadFamily::Xbox);
    CHECK(PadFamilyFromSdlType(4) == PadFamily::PS3 && PadFamilyFromSdlType(5) == PadFamily::PS4 && PadFamilyFromSdlType(6) == PadFamily::PS5);
    CHECK(PadFamilyFromSdlType(7) == PadFamily::SwitchPro && PadFamilyFromSdlType(8) == PadFamily::JoyConLeft);
    CHECK(PadFamilyFromSdlType(9) == PadFamily::JoyConRight && PadFamilyFromSdlType(10) == PadFamily::JoyConPair);
    CHECK(PadFamilyFromSdlType(11) == PadFamily::Generic && PadFamilyFromSdlType(12) == PadFamily::Generic);
    CHECK(PadFamilyFromSdlType(-1) == PadFamily::Generic && PadFamilyFromSdlType(99) == PadFamily::Generic);
    for (int i = 0; i < static_cast<int>(PadFamily::Count); ++i) CHECK(PadFamilyName(static_cast<PadFamily>(i))[0] != 0);

    // pad_layout: the right-hand button accepts on a Switch controller, the bottom one elsewhere
    CHECK(DefaultFaceLayout(PadFamily::Xbox) == FaceLayout::SouthAccepts && DefaultFaceLayout(PadFamily::PS5) == FaceLayout::SouthAccepts);
    CHECK(DefaultFaceLayout(PadFamily::SwitchPro) == FaceLayout::EastAccepts && DefaultFaceLayout(PadFamily::JoyConLeft) == FaceLayout::EastAccepts);
    CHECK(DefaultFaceLayout(PadFamily::Keyboard) == FaceLayout::SouthAccepts);
    CHECK(GlyphFor(Pad::Accept, FaceLayout::SouthAccepts) == Glyph::South && GlyphFor(Pad::Back, FaceLayout::SouthAccepts) == Glyph::East);
    CHECK(GlyphFor(Pad::X, FaceLayout::SouthAccepts) == Glyph::West && GlyphFor(Pad::Y, FaceLayout::SouthAccepts) == Glyph::North);
    CHECK(GlyphFor(Pad::Accept, FaceLayout::EastAccepts) == Glyph::East && GlyphFor(Pad::Back, FaceLayout::EastAccepts) == Glyph::South);
    CHECK(GlyphFor(Pad::X, FaceLayout::EastAccepts) == Glyph::North && GlyphFor(Pad::Y, FaceLayout::EastAccepts) == Glyph::West);
    CHECK(GlyphFor(Pad::LB, FaceLayout::EastAccepts) == Glyph::L1 && GlyphFor(Pad::Start, FaceLayout::SouthAccepts) == Glyph::Start);
    CHECK(GlyphFor(Pad::Up, FaceLayout::SouthAccepts) == Glyph::Up && GlyphFor(Pad::Count, FaceLayout::SouthAccepts) == Glyph::None);

    // widths: a disc, a pill for two letters, nothing for no glyph; one letter on a Switch shoulder is a disc
    CHECK(ButtonGlyphWidth(PadFamily::Xbox, Glyph::South, 42) == 42 && ButtonGlyphWidth(PadFamily::Xbox, Glyph::L1, 42) == 68);
    CHECK(ButtonGlyphWidth(PadFamily::PS4, Glyph::R2, 21) == 34 && ButtonGlyphWidth(PadFamily::SwitchPro, Glyph::L1, 42) == 42);
    CHECK(ButtonGlyphWidth(PadFamily::SwitchPro, Glyph::L2, 42) == 68 && ButtonGlyphWidth(PadFamily::JoyConLeft, Glyph::L1, 42) == 68);
    CHECK(ButtonGlyphWidth(PadFamily::PS5, Glyph::Touchpad, 42) == 68 && ButtonGlyphWidth(PadFamily::PS5, Glyph::L3, 42) == 42);
    CHECK(ButtonGlyphWidth(PadFamily::Xbox, Glyph::None, 42) == 0 && ButtonGlyphWidth(PadFamily::Keyboard, Glyph::MouseLeft, 42) == 42);
    CHECK(ButtonGlyphWidth(PadFamily::Keyboard, Glyph::Up, 42) == 42); // no name: a key cap is as wide as it is high

    Bench b;
    // the hint bar follows the family the host sets, and the keyboard once a key is used
    CHECK(b.ui.Family() == PadFamily::Generic && b.ui.Layout() == FaceLayout::SouthAccepts);
    b.ui.SetPadFamily(PadFamily::SwitchPro);
    CHECK(b.ui.Layout() == FaceLayout::EastAccepts && b.ui.GlyphFamily() == PadFamily::SwitchPro);
    b.ui.SetPadFamily(PadFamily::PS4, FaceLayout::EastAccepts); // pad_layout = nintendo on another controller
    CHECK(b.ui.Family() == PadFamily::PS4 && b.ui.Layout() == FaceLayout::EastAccepts);
    b.Open("rows");
    CHECK(std::fabs(b.ui.ButtonGlyphWidth(PadFamily::PS4, Glyph::L1) - 68) < 0.01f && b.ui.ButtonGlyphWidth(PadFamily::Keyboard, Glyph::South, 42, "Enter") > 42);
    Input in;
    in.pressed = Bit(Pad::Down);
    in.from_keyboard = true;
    b.Frame(in);
    CHECK(b.ui.hands() == Hands::Keyboard && b.ui.GlyphFamily() == PadFamily::Keyboard && b.ui.Family() == PadFamily::PS4);
    b.Press(Pad::Down);
    CHECK(b.ui.GlyphFamily() == PadFamily::PS4);
    b.ui.SetPadFamily(PadFamily::Keyboard); // button_icons = keyboard: key caps whatever is held
    CHECK(b.ui.GlyphFamily() == PadFamily::Keyboard);
    b.ui.SetPadFamily(PadFamily::Generic);
    // the two pages draw within what a 16-bit index reaches, without the host's leave to start a new vertex range
    for (const char *page : {"pads", "glyphs"}) {
        b.Open(page);
        CHECK(ImGui::GetBackgroundDrawList()->VtxBuffer.Size > 1000 && ImGui::GetBackgroundDrawList()->VtxBuffer.Size < 60000);
    }
}

// ---------------------------------------------------------------- the gallery's pictures
struct Shot {
    Ui ui;
    KitGallery g;
    FontSet *fonts = nullptr;
    int w = 960, h = 540;
    uint64_t now = 0;
    int warm = 0; // frames drawn before the two of the harness: a scroll viewer has reached the focus by then
};

static void shot_setup(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    FontSpec spec;
    spec.scale = static_cast<float>(s.h) / 1080.0f;
    spec.atlas = ImGui::GetIO().Fonts; // the harness builds it
    s.fonts = BuildFonts(spec);
    s.ui.SetFonts(s.fonts);
}

// Two frames a second apart: what animates on opening (a modal's scale, a toast's slide, the keyboard's sheet) has
// arrived by the one that is rasterised.
static void shot_draw(void *user) {
    Shot &s = *static_cast<Shot *>(user);
    Input in;
    in.pad_present = true;
    for (; s.warm > 0; --s.warm) { // drawn and thrown away
        ImDrawList scratch(ImGui::GetDrawListSharedData());
        scratch._ResetForNewFrame();
        scratch.PushTextureID(ImGui::GetIO().Fonts->TexID);
        scratch.PushClipRectFullScreen();
        in.now_ms = s.now += 1000;
        kit_gallery_frame(&s.ui, &s.g, &scratch, static_cast<float>(s.w), static_cast<float>(s.h), in);
    }
    in.now_ms = s.now += 1000;
    kit_gallery_frame(&s.ui, &s.g, ImGui::GetBackgroundDrawList(), static_cast<float>(s.w), static_cast<float>(s.h), in);
}

static uitest::Image shoot(int page, Scheme scheme, Contrast contrast, int w, int h, const char *focus = nullptr, PadFamily family = PadFamily::Generic) {
    Shot s;
    s.w = w, s.h = h;
    s.g.page = page;
    s.ui.theme = Theme(scheme, contrast);
    s.ui.SetPadFamily(family);
    if (focus) s.g.focus = focus, s.warm = 12;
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

    test_theme();
    test_theme_file();
    test_motion();
    test_text();
    test_rows();
    test_keyboard();
    test_keypad();
    test_pointer();
    test_hints();
    test_groups();
    test_list_ends();
    test_modal();
    test_pads();
    std::printf(g_fails ? "FAILED %d checks\n" : "ok checks\n", g_fails);

    // Text is rasterised by stb_truetype and the ring's colours go through sin and cos: a C library may round those
    // differently, so a few edge pixels may differ a little between systems.
    uitest::GoldenOptions opt;
    opt.tolerance = 8;
    opt.max_ratio = 0.004; // anti-aliased edges move a pixel between compilers' libm (sinf/cosf in ImGui's arcs)
    for (int page = 0; page < kit_gallery_pages(); ++page) {
        const std::string name = std::string("kit_") + kit_gallery_page_name(page);
        const uitest::Image img = shoot(page, Scheme::Light, Contrast::Normal, 960, 540);
        if (shoot(page, Scheme::Light, Contrast::Normal, 960, 540).rgba != img.rgba) {
            std::printf("FAIL %s: two renders differ\n", name.c_str());
            g_fails++;
        }
        if (!uitest::golden_check(gold, out, name, img, opt)) g_fails++;
        const std::string pname = kit_gallery_page_name(page);
        if (pname == "rows" || pname == "home" || pname == "modal" || pname == "pads" || pname == "glyphs") {
            if (!uitest::golden_check(gold, out, name + "_dark", shoot(page, Scheme::Dark, Contrast::Normal, 960, 540), opt)) g_fails++;
        }
        if (pname == "rows") {
            if (!uitest::golden_check(gold, out, name + "_higher", shoot(page, Scheme::Light, Contrast::Higher, 960, 540), opt)) g_fails++;
            // scrolled to the binding rows, a controller's cell focused, as two families draw its button and the bar
            if (!uitest::golden_check(gold, out, name + "_bind_ps", shoot(page, Scheme::Light, Contrast::Normal, 960, 540, "r.bind3#2", PadFamily::PS5), opt)) g_fails++;
            if (!uitest::golden_check(gold, out, name + "_bind_switch", shoot(page, Scheme::Dark, Contrast::Normal, 960, 540, "r.bind3#2", PadFamily::SwitchPro), opt)) g_fails++;
        }
        if (full) {
            uitest::png_write(out + "/" + name + ".full.png", shoot(page, Scheme::Light, Contrast::Normal, 1920, 1080));
            uitest::png_write(out + "/" + name + "_dark.full.png", shoot(page, Scheme::Dark, Contrast::Normal, 1920, 1080));
        }
    }
    std::printf(g_fails ? "FAILED %d\n" : "ok\n", g_fails);
    return g_fails ? 1 : 0;
}
