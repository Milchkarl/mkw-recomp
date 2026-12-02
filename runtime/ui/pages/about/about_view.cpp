// The "about" page: the program and its version, that it is a fan project with none of the game's files, the licences of
// the code and the fonts it carries (the texts themselves are in licenses/ beside the program) and the credits: the
// recompilation it is built on, and "UI ported from MKWMP" for the look of this screen.
#include "about_view.h"

#include "pages_layout.h"

extern "C" {
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

// Names of software and their licences are what they are called, not words to translate.
const struct {
    const char *name, *licence;
} kLicences[] = {
    {"mkw-recomp", "MIT"},
    {"MKWMP (the UI of this screen)", "MIT"},
    {"Dear ImGui", "MIT"},
    {"Nunito", "SIL Open Font License 1.1"},
    {"Roboto", "Apache License 2.0"},
    {"Noto Sans Arabic, Noto Sans Devanagari", "SIL Open Font License 1.1"},
};

}  // namespace

AboutOut about_view(Ui &ui, AboutView &v, const PageRect &r) {
    AboutOut out;
    const Palette &p = ui.theme.pal;
    const TypeScale &t = ui.theme.type;
    const lay::Column c = lay::column(ui, r, 1100);
    const float off = lay::begin_scroll(ui, "about", r);
    float y = r.y + 16 - off;

    ui.Text(Weight::ExtraBold, t.display, c.x0, y, p.text, "MKW Recomp");
    y += t.display * kLine;
    y += lay::para(ui, T(UI_LAUNCH_SUBTITLE), c.x0, y, c.x1, p.text_muted, t.body, t.body_line) + 6;
    const std::string version = v.game_version.empty() ? lay::fmt(menu_text(UI_TOOLS_VERSION), v.version.c_str())
                                                       : lay::fmt(menu_text(UI_MENU_VERSION), v.version.c_str(), v.game_version.c_str());
    y += lay::para(ui, version, c.x0, y, c.x1, p.accent, t.body, t.body_line) + 24;
    y += lay::para(ui, T(UI_ABOUT_NOT_AFFILIATED), c.x0, y, c.x1, p.text, t.body, t.body_line) + 4;

    y += ui.Section(T(UI_ABOUT_LICENCES), c.x0, y, c.x1);
    for (size_t i = 0; i < sizeof kLicences / sizeof *kLicences; ++i) {
        RowSpec s;
        s.id = "about.lic." + std::to_string(i);
        s.label = kLicences[i].name;
        s.kind = RowKind::Value;
        s.value = kLicences[i].licence;
        s.is_default = i == 0;
        y += ui.Row(s, c.x0, y, c.x1).h;
    }
    if (v.licence_files) {
        RowSpec s;
        s.id = "about.files";
        s.icon = "folder";
        s.label = T(UI_ABOUT_LICENCE_FILES);
        const Reply a = ui.ActionRow(s, c.x0, y, c.x1);
        if (a.activated) out.open_licences = true;
        y += a.h;
    }

    y += ui.Section(T(UI_ABOUT_CREDITS), c.x0, y, c.x1);
    RowSpec recomp;
    recomp.id = "about.recomp";
    recomp.icon = "globe";
    recomp.label = "mkw-recomp";
    recomp.kind = RowKind::Chevron;
    recomp.captions.push_back({T(UI_ABOUT_CREDIT_RECOMP), 0});
    const Reply a = ui.ActionRow(recomp, c.x0, y, c.x1);
    if (a.activated) out.open_recomp = true;
    y += a.h;
    RowSpec mkwmp;
    mkwmp.id = "about.mkwmp";
    mkwmp.icon = "globe";
    mkwmp.label = "MKWMP";
    mkwmp.kind = RowKind::Plain;   // the credit the licence asks for; no link to the project itself
    mkwmp.captions.push_back({T(UI_ABOUT_CREDIT_UI), 0});
    y += ui.ActionRow(mkwmp, c.x0, y, c.x1).h;
    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
