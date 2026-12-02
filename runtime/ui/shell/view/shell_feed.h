// What the UI registry sends up to whichever host is drawing (shell_feed.cpp): the mods' toasts as the kit's cards,
// with the press of one that can be pressed, one notice for a mod whose callback faulted, and the questions asked
// from outside a page (MkwUiApi.ask, an address MkwUiApi.open_url could not open) as the kit's modal. The start
// screen's view (shell_view.cpp) and the in-game overlay (ui/overlay) each keep one of each and call them once a
// frame; the pages a mod asks to open are each host's own to route.
#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "kit.h"
#include "registry.h"

namespace shell {

// The registry's toasts as cards of one kit::Ui.
class ToastFeed {
  public:
    // The registry's toasts become cards of ui's stack; a faulted mod's notice is logged (as "<tag>: mod <name>:
    // ...") and shown once, under the mod's name. A toast that cannot be pressed leaves the registry at once; one
    // that can (it has a page or an activate callback) stays registered while its card shows, so that the mod's
    // remove still takes it away, and leaves when the card went.
    void Feed(kit::Ui &ui, const char *tag);
    // A toast was pressed since the last call (kit::Ui::TakeToastPress): its registration into *out, gone from the
    // registry's lists only once the caller is done (Done). The caller opens out->page and runs its callback
    // (ui_reg_activate(out->serial)).
    bool TakePress(kit::Ui &ui, UiReg *out);
    void Done(const UiReg &pressed) { ui_reg_remove_serial(pressed.serial); }
    // Something of the registry is still on screen as a card (a host that draws only when asked keeps drawing).
    bool Showing() const { return !shown_.empty(); }
    // The registry's version the toasts were last taken at.
    uint32_t Seen() const { return seen_; }

  private:
    struct Shown {
        uint32_t serial = 0, rev = 0;
        uint64_t until = 0; // when its card is surely gone, whatever the stack says
        bool on_screen = false;
    };
    uint32_t seen_ = 0;
    std::map<std::string, Shown> shown_; // the pressable ones, by the card's id
};

// The registry's questions as modals of one kit::Ui, one at a time.
class AskFeed {
  public:
    // Between ui.BeginFrame and ui.EndFrame, while the player can answer. copy: puts an address on the clipboard
    // (the answer to "this address could not be opened"); may be nullptr.
    void Frame(kit::Ui &ui, int (*copy)(const char *utf8));
    // The host's kit::Ui is a new one, or stops taking input: what was shown is asked again later.
    void Reset() { token_ = 0; }
    static const char *ModalId() { return "reg.ask"; }

  private:
    uint32_t token_ = 0; // the question the modal shows
    uint32_t kind_ = 0;
    std::string text_;
};

} // namespace shell
