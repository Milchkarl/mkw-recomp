// The UI kit's toast stack: what is on screen and when each card comes and goes (in 240 ms sliding from 120 units
// right, opaque in 200 ms; out in 220 ms, gone at 260 ms). No ImGui and no clock: Ui draws from it (kit_layers.cpp),
// the caller passes the time.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/cards.h, commit 77bbef6; after the launcher's
// Controls/ToastHost.xaml), released under MIT in this repo by its author. Changed here: no launcher list to follow
// (every toast is added by the caller and stays its own time), the constants moved to the Theme.
//
// Threads: Add from any thread; everything else on the thread that draws.
#pragma once

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "kit_anim.h"
#include "kit_theme.h"

namespace kit {

enum class ToastKind : uint8_t { Info, Success, Warning, Error, Update };

struct ToastSpec {
    std::string id; // the same id replaces the card shown (a progress); empty: always a new card
    std::string title, body;
    std::string icon; // empty: the kind's
    ToastKind kind = ToastKind::Info;
    uint32_t stay_ms = 5000;
    // In the disc's place, when set: a person (a disc in the name's colour with its first letter) and / or a picture,
    // by the host's handle (Ui::toast_image resolves it every frame it is drawn), round or a rounded square.
    bool avatar = false;
    std::string avatar_name = {}; // (initialised: the struct is still filled in braces, field by field)
    uint32_t image = 0;
    bool image_round = false;
    // The card can be pressed (a tap, a click, Pad::Select): Ui::TakeToastPress answers its id once, and it goes.
    // Needs an id.
    bool pressable = false;
};

struct ToastCard {
    ToastSpec toast;
    uint64_t expires_at = 0;
    uint64_t appeared = 0;
    uint64_t left = 0; // 0: on screen; else when it started to go
};

struct ToastAnim {
    float alpha = 1; // 0..1
    float shift = 0; // stage units to the right
};

class ToastStack {
  public:
    void Add(ToastSpec t) {
        std::lock_guard<std::mutex> lock(lock_);
        if (waiting_.size() < 16) waiting_.push_back(std::move(t));
    }
    // A card (by id) goes now.
    void Dismiss(const std::string &id) {
        std::lock_guard<std::mutex> lock(lock_);
        dismissed_.push_back(id);
    }

    // The waiting toasts become cards, a toast whose time is over fades, a faded one is taken out.
    void Tick(uint64_t now, const Motion &motion) {
        std::vector<ToastSpec> waiting;
        std::vector<std::string> dismissed;
        {
            std::lock_guard<std::mutex> lock(lock_);
            waiting.swap(waiting_);
            dismissed.swap(dismissed_);
        }
        for (ToastSpec &t : waiting) {
            auto it = t.id.empty() ? cards_.end()
                                   : std::find_if(cards_.begin(), cards_.end(), [&](const ToastCard &c) { return !c.left && c.toast.id == t.id; });
            if (it == cards_.end()) {
                ToastCard c;
                c.appeared = now ? now : 1;
                cards_.push_back(std::move(c));
                it = cards_.end() - 1;
            }
            it->expires_at = now + t.stay_ms;
            it->toast = std::move(t);
        }
        for (ToastCard &c : cards_) {
            const bool told = std::find(dismissed.begin(), dismissed.end(), c.toast.id) != dismissed.end();
            if (!c.left && (now >= c.expires_at || (told && !c.toast.id.empty()))) c.left = now ? now : 1;
        }
        const uint64_t gone = static_cast<uint64_t>(motion.toast_gone);
        cards_.erase(std::remove_if(cards_.begin(), cards_.end(), [&](const ToastCard &c) { return c.left && now - c.left >= gone; }), cards_.end());
    }
    const std::vector<ToastCard> &Cards() const { return cards_; }
    void Clear() { cards_.clear(); }

    static ToastAnim Anim(const ToastCard &c, uint64_t now, const Motion &motion) {
        ToastAnim a;
        if (c.appeared && !c.left) {
            const float in = now > c.appeared ? static_cast<float>(now - c.appeared) : 0.0f;
            a.shift = 120 * (1 - EaseOutCubic(in / motion.toast_in));
            a.alpha = std::min(1.0f, in / motion.toast_fade);
        }
        if (c.left) {
            const float out = now > c.left ? static_cast<float>(now - c.left) : 0.0f;
            a.alpha = 1 - std::min(1.0f, out / motion.toast_out);
        }
        return a;
    }

  private:
    std::mutex lock_;
    std::vector<ToastSpec> waiting_;     // under lock_
    std::vector<std::string> dismissed_; // under lock_
    std::vector<ToastCard> cards_;       // the drawing thread's
};

} // namespace kit
