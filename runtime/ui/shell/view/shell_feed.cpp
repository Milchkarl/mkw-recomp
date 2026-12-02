// The registry's toasts, fault notices and questions as the kit's toasts and modals (shell_feed.h).
#include "shell_feed.h"

#include <algorithm>
#include <string>
#include <vector>

#include "shell_modpage.h"

extern "C" {
#include "ui_text.h"
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
}

namespace shell {

namespace {

kit::ToastKind ToastKindOf(uint32_t tone) {
    switch (tone) {
    case MKW_UI_TONE_OK: return kit::ToastKind::Success;
    case MKW_UI_TONE_WARN: return kit::ToastKind::Warning;
    case MKW_UI_TONE_ERROR: return kit::ToastKind::Error;
    default: return kit::ToastKind::Info;
    }
}

} // namespace

void ToastFeed::Feed(kit::Ui &ui, const char *tag) {
    UiNotice notice;
    while (ui_reg_notice_take(&notice)) {
        rt_log("%s: mod %s: %s", tag, notice.mod, notice.detail);
        if (notice.kind != UI_NOTICE_FAULT) continue; // a declined mkw_ui_init is the log's: the mod chose it
        kit::ToastSpec t;
        t.id = std::string("fault:") + notice.mod;
        t.title = notice.mod;
        t.body = menu_text(UI_SHELL_MOD_FAULT);
        t.kind = kit::ToastKind::Error;
        t.stay_ms = 9000;
        ui.Toast(t);
    }
    // the pressable ones still registered: gone from the registry (the mod removed it, or went): the card goes too;
    // the card gone (its time is over): the registration goes
    std::vector<std::string> gone, added;
    for (auto it = shown_.begin(); it != shown_.end();) {
        Shown &s = it->second;
        const auto &cards = ui.toasts.Cards();
        const bool card = std::any_of(cards.begin(), cards.end(), [&](const kit::ToastCard &c) { return !c.left && c.toast.id == it->first; });
        s.on_screen = s.on_screen || card;
        UiReg now;
        if (!ui_reg_get(s.serial, &now)) {
            gone.push_back(it->first);
            it = shown_.erase(it);
        } else if ((s.on_screen && !card) || ui.Now() > s.until) {
            ui_reg_remove_serial(s.serial);
            it = shown_.erase(it);
        } else {
            ++it;
        }
    }
    const uint32_t version = ui_reg_version();
    UiReg toasts[UI_OWNER_TOASTS * 8];
    const int n = version == seen_ ? 0 : ui_reg_list(MKW_UI_TOAST, UI_OWNER_ANY, nullptr, toasts, static_cast<int>(sizeof toasts / sizeof *toasts));
    for (int i = 0; i < n; ++i) {
        const UiReg &r = toasts[i];
        kit::ToastSpec t;
        // the same id of the same mod replaces the card still shown (a download's progress)
        t.id = "mod:" + std::to_string(r.owner) + ":" + r.id;
        const bool pressable = r.page[0] || r.activate;
        const auto was = shown_.find(t.id);
        if (was != shown_.end() && was->second.serial == r.serial && was->second.rev == r.rev) continue; // its card is up as it is
        t.title = r.title;
        t.body = r.text;
        t.icon = NamedIcon(r.icon_kind, r.icon);
        if (r.icon_kind == MKW_UI_ICON_AVATAR) t.avatar = t.image_round = true, t.avatar_name = r.icon;
        if (r.icon_kind == MKW_UI_ICON_AVATAR || r.icon_kind == MKW_UI_ICON_TEXTURE) t.image = r.icon_texture;
        t.kind = ToastKindOf(r.tone);
        t.stay_ms = r.seconds > 0 ? static_cast<uint32_t>(std::clamp(r.seconds, 1.0f, 60.0f) * 1000) : 5000;
        t.pressable = pressable;
        ui.Toast(t);
        added.push_back(t.id);
        if (!pressable) {
            ui_reg_remove_serial(r.serial); // the kit's stack shows it from here on
            continue;
        }
        Shown &s = shown_[t.id];
        s.serial = r.serial, s.rev = r.rev;
        s.until = ui.Now() + t.stay_ms + 2000;
        s.on_screen = false;
    }
    for (const std::string &id : gone) // (not one whose id a new toast just took: that one replaces the card)
        if (std::find(added.begin(), added.end(), id) == added.end()) ui.toasts.Dismiss(id);
    seen_ = ui_reg_version();
}

bool ToastFeed::TakePress(kit::Ui &ui, UiReg *out) {
    const std::string id = ui.TakeToastPress();
    if (id.empty()) return false;
    const auto it = shown_.find(id);
    if (it == shown_.end()) return false;
    const uint32_t serial = it->second.serial;
    shown_.erase(it);
    return ui_reg_get(serial, out) != 0; // (gone meanwhile: the mod removed it, nothing is pressed)
}

void AskFeed::Frame(kit::Ui &ui, int (*copy)(const char *utf8)) {
    const kit::ModalResult res = ui.PollModal(ModalId());
    if (token_ && (res.state == kit::ModalResult::Action || res.state == kit::ModalResult::Dismissed)) {
        const int32_t answer = res.state == kit::ModalResult::Action ? res.index : -1;
        if (kind_ == UI_ASK_URL && answer == 0 && copy) copy(text_.c_str());
        ui_reg_ask_answer(token_, answer);
        token_ = 0;
    } else if (token_ && res.state == kit::ModalResult::None) {
        token_ = 0; // closed under us: shown again below
    }
    UiAsk ask;
    if (!ui_reg_ask_peek(&ask)) {
        if (token_) ui.CloseModal(ModalId()); // taken away (the mod removed it, or went)
        token_ = 0;
        return;
    }
    if (ask.token == token_) return;
    kit::ModalSpec m;
    m.id = ModalId();
    if (ask.kind == UI_ASK_URL) {
        m.title = menu_text(UI_SHELL_URL_TITLE);
        m.paras.push_back({ask.text, kit::ModalPara::Plain});
        if (copy) m.actions.push_back({menu_text(UI_SHELL_URL_COPY), kit::ButtonKind::Primary, true, ""});
        m.bottom = ui.strings.back;
    } else {
        m.title = ask.title;
        m.body = ask.text;
        for (int i = 0; i < ask.n_answers; ++i) {
            const kit::ButtonKind kind = i > 0 || ask.style == MKW_UI_BUTTON_NORMAL ? kit::ButtonKind::Outline
                                         : ask.style == MKW_UI_BUTTON_DANGER ? kit::ButtonKind::Danger : kit::ButtonKind::Primary;
            m.actions.push_back({ask.answers[i], kind, true, ""});
        }
        m.bottom = ui.strings.cancel;
    }
    ui.CloseModal(ModalId()); // (another question's card, when this one took its place)
    ui.OpenModal(m);
    token_ = ask.token, kind_ = ask.kind, text_ = ask.text;
}

} // namespace shell
