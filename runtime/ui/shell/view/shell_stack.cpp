// The native start screen's page stack (shell_stack.h).
#include "shell_stack.h"

#include <cstring>

namespace shell {

namespace {

const struct {
    const char *word;
    Route::Kind kind;
    bool takes_arg;
} kCore[] = {
    {"home", Route::Home, false},         {"settings", Route::Settings, true}, {"mods", Route::Mods, true},
    {"setup", Route::Setup, false},       {"update", Route::Update, false},    {"profiles", Route::Profiles, false},
    {"whats_new", Route::WhatsNew, false}, {"about", Route::About, false},      {"tools", Route::Tools, false},
    {"get_mods", Route::GetMods, true},
};

const float kSlideFrom = 56; // PageHost.cs: the page comes in from 56 units beside its place

} // namespace

Route ParseRoute(const std::string &id) {
    Route r;
    if (id.empty() || id.size() > 127) return r;
    const size_t slash = id.find('/');
    const std::string base = id.substr(0, slash), arg = slash == std::string::npos ? std::string() : id.substr(slash + 1);
    if (slash != std::string::npos && arg.empty()) return r; // "settings/": a part that names nothing
    if (base.compare(0, 4, "mod:") == 0) {
        // a mod's page needs both parts: the folder, and the page the mod registered
        if (base.size() == 4 || arg.empty()) return r;
        r.kind = Route::Mod;
        r.mod = base.substr(4);
    } else {
        for (const auto &c : kCore)
            if (base == c.word) {
                if (!arg.empty() && !c.takes_arg) return r;
                r.kind = c.kind;
            }
        if (r.kind == Route::None) return r;
    }
    r.id = id;
    r.base = base;
    r.arg = arg;
    return r;
}

bool Stack::Reset(const std::string &root_id, uint64_t now_ms) {
    Route route = ParseRoute(root_id);
    const bool known = route.kind != Route::None;
    if (!known) route = ParseRoute("home");
    entries_.clear();
    Entry e;
    e.route = route;
    entries_.push_back(e);
    last_ = Nav::None;
    since_ = now_ms;
    return known;
}

bool Stack::Push(const std::string &id, uint64_t now_ms) {
    const Route route = ParseRoute(id);
    if (route.kind == Route::None || entries_.size() >= kMaxDepth) return false;
    if (!entries_.empty() && entries_.back().route.id == route.id) return false;
    Entry e;
    e.route = route;
    entries_.push_back(e);
    last_ = Nav::Forward;
    since_ = now_ms;
    return true;
}

bool Stack::Pop(uint64_t now_ms) {
    if (entries_.size() <= 1) return false;
    entries_.pop_back();
    entries_.back().entered = true;
    last_ = Nav::Back;
    since_ = now_ms;
    return true;
}

bool Stack::Replace(const std::string &id, uint64_t now_ms) {
    const Route route = ParseRoute(id);
    if (route.kind == Route::None || entries_.empty()) return false;
    Entry e;
    e.route = route;
    entries_.back() = e;
    last_ = Nav::Forward;
    since_ = now_ms;
    return true;
}

Slide Stack::SlideAt(uint64_t now_ms, const kit::Motion &motion) const {
    Slide s;
    if (last_ == Nav::None) return s;
    const float slide = kit::Progress(now_ms, since_, motion.page_slide), fade = kit::Progress(now_ms, since_, motion.page_fade);
    s.running = slide < 1 || fade < 1;
    if (!s.running) return s;
    s.dx = (last_ == Nav::Forward ? kSlideFrom : -kSlideFrom) * (1 - kit::EaseOutCubic(slide));
    s.alpha = fade;
    return s;
}

} // namespace shell
