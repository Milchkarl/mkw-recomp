// The "profiles" page: each player of the install as a row (its name, Playing or Play as), Rename and Remove under it,
// and New profile; names are typed on the kit's on-screen keyboard, a removal asks first. The same things as the start
// screen's Profiles page (ui/launcher/launcher_players.cpp); profiles.cpp makes the changes from what this answers.
#include "profiles_view.h"

#include "pages_layout.h"

extern "C" {
#include "players.h"
#include "ui_text.h"
}

using namespace kit;

namespace pages {

namespace {

std::string T(UiTextId id) { return menu_text(id); }

KeyboardSpec keyboard(const std::string &owner, const std::string &text) {
    KeyboardSpec k;
    k.owner = owner;
    k.title = T(UI_PLAYER_NAME_HINT);
    k.text = text;
    k.max_length = PLAYER_NAME_CHARS;
    k.min_length = 1;
    return k;
}

ButtonSpec small(const std::string &id, const std::string &label, ButtonKind kind, const char *icon) {
    ButtonSpec b;
    b.id = id;
    b.label = label;
    b.kind = kind;
    b.icon = icon;
    b.height = 62, b.min_width = 0, b.pad = 28, b.em = 24;
    return b;
}

}  // namespace

ProfilesOut profiles_view(Ui &ui, ProfilesView &v, const PageRect &r) {
    ProfilesOut out;
    const Palette &p = ui.theme.pal;
    const lay::Column c = lay::column(ui, r, 1100);
    const float off = lay::begin_scroll(ui, "profiles", r);
    float y = r.y + 16 - off;
    y += lay::para(ui, T(UI_PLAYER_NOTE), c.x0, y, c.x1) + 20;

    for (size_t i = 0; i < v.list.size(); ++i) {
        const ProfileItem &it = v.list[i];
        const std::string key = "profiles." + std::to_string(i);
        RowSpec row;
        row.id = key + ".pick";
        row.icon = "user";
        row.label = it.name;
        row.kind = RowKind::Value;
        row.value = T(it.active ? UI_PLAYER_CHOSEN : UI_PLAYER_CHOOSE);
        row.check = it.active;
        row.is_default = it.active;
        const Reply a = ui.ActionRow(row, c.x0, y, c.x1);
        if (a.activated && !it.active) out.pick = static_cast<int>(i);
        y += a.h + 8;

        float x = c.x0 + ui.theme.m.row_pad;
        const Reply rn = ui.Button(small(key + ".rename", T(UI_PLAYER_RENAME), ButtonKind::Outline, "keyboard"), x, y);
        if (rn.activated) ui.OpenKeyboard(keyboard(key + ".kb", it.name));
        x += rn.w + 20;
        if (!it.id.empty()) {   // the first player is the profile folder itself: it stays
            const Reply rm = ui.Button(small(key + ".remove", T(UI_PLAYER_REMOVE), ButtonKind::Danger, "trash"), x, y);
            if (rm.activated) {
                ModalSpec m;
                m.id = key + ".ask";
                m.title = T(UI_PLAYER_REMOVE);
                m.body = lay::fmt(menu_text(UI_PLAYER_CONFIRM), it.name.c_str());
                ModalAction go;
                go.label = T(UI_PLAYER_REMOVE);
                go.kind = ButtonKind::Danger;
                m.actions.push_back(go);
                m.bottom = T(UI_LAUNCH_CANCEL);
                ui.OpenModal(m);
            }
        }
        y += 62 + 24;

        const KeyboardResult kb = ui.PollKeyboard(key + ".kb");
        if (kb.state == KeyboardResult::Accepted) out.rename = static_cast<int>(i), out.rename_to = kb.text;
        const ModalResult ask = ui.PollModal(key + ".ask");
        if (ask.state == ModalResult::Action && ask.index == 0) out.remove = static_cast<int>(i);
    }

    if (static_cast<int>(v.list.size()) < v.max) {
        RowSpec add;
        add.id = "profiles.new";
        add.icon = "plus";
        add.label = T(UI_PLAYER_NEW);
        const Reply a = ui.ActionRow(add, c.x0, y, c.x1);
        if (a.activated) ui.OpenKeyboard(keyboard("profiles.new.kb", ""));
        y += a.h;
        const KeyboardResult kb = ui.PollKeyboard("profiles.new.kb");
        if (kb.state == KeyboardResult::Accepted) out.create = true, out.create_name = kb.text;
    }
    if (v.failed) y += lay::para(ui, T(UI_PLAYER_FAILED), c.x0, y + 16, c.x1, p.bad) + 16;
    lay::end_scroll(ui, y, off, r);
    return out;
}

}  // namespace pages
