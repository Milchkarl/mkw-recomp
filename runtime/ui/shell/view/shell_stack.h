// The native start screen's page stack (shell_stack.cpp): page ids parsed into routes, the pages opened one over
// another, what each remembers while another is over it (the focus, the scroll), and the transition of the page that
// just came on top (the launcher's: 56 units from the right going forward, from the left going back, 220 ms cubic
// out, opaque in 180 ms). No drawing, no clock of its own, nothing of SDL or the settings: the view (shell_view.cpp)
// drives it, and a test does.
// After MKWMP's launcher (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/ViewModels/Navigation.cs and
// Controls/PageHost.cs, commit 77bbef6), released under MIT in this repo by its author.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "kit.h"

namespace shell {

// A page id (pages.h ShellCtx.open): "home", "settings", "settings/graphics", "mods/<mod folder>",
// "mod:<mod folder>/<page>" ...
struct Route {
    enum Kind : uint8_t { None, Home, Settings, Mods, Setup, Update, Profiles, WhatsNew, About, Tools, GetMods, Mod };
    Kind kind = None;
    std::string id;   // as it was opened
    std::string base; // up to the first '/': "settings"; a mod's page: "mod:<mod folder>"
    std::string arg;  // after it, "" when there is none: "graphics"; a mod's page: its page id ("options")
    std::string mod;  // a mod's page: the mod's folder
};
// kind None for an id that names no page: an unknown word, an empty part, a mod's page without its page id.
Route ParseRoute(const std::string &id);

enum class Nav : uint8_t { None, Forward, Back };

struct Entry {
    Route route;
    kit::FocusMemo memo; // taken when another page went over it, given back when it is on top again
    bool entered = true; // not drawn yet since it came on top: ShellCtx.entered
};

// Where the page on top is in its transition.
struct Slide {
    float dx = 0;    // stage units to add to its x
    float alpha = 1; // 0..1
    bool running = false;
};

class Stack {
  public:
    enum { kMaxDepth = 16 };

    // Empties the stack and puts root_id at its bottom, without a transition. False (and "home" instead) when
    // root_id names no page.
    bool Reset(const std::string &root_id, uint64_t now_ms);
    // Opens id over the top. False when it names no page, is the page on top already, or the stack is full.
    bool Push(const std::string &id, uint64_t now_ms);
    // Back to the page under the top. False on the root.
    bool Pop(uint64_t now_ms);
    // The page on top goes and id takes its place (a mod's page that is gone: nothing to go back to there).
    bool Replace(const std::string &id, uint64_t now_ms);

    bool Empty() const { return entries_.empty(); }
    size_t Depth() const { return entries_.size(); }
    Entry &Top() { return entries_.back(); }
    const Entry &Top() const { return entries_.back(); }
    Entry &At(size_t i) { return entries_[i]; }
    const Entry &At(size_t i) const { return entries_[i]; }
    Nav Last() const { return last_; }
    void Settle() { last_ = Nav::None; } // the page on top is in its place at once (the page a start opens on)
    Slide SlideAt(uint64_t now_ms, const kit::Motion &motion) const;

  private:
    std::vector<Entry> entries_;
    Nav last_ = Nav::None;
    uint64_t since_ = 0;
};

} // namespace shell
