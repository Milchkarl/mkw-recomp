// The UI kit's core (kit.h): the frame, input (buttons with repeat, the pointer's tap and drag, the sticks), stops,
// layers and groups, spatial navigation, painting in stage units, the focus ring and the scroll viewer.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/page.cpp: Paint, Text*, Rect*, Vtx*, FocusRing,
// AddStop, Nearest, HandleNav, HandlePointer, StickScroll, BeginScroll / EndScroll, commit 77bbef6; after the
// launcher's Input/FocusNav.cs, Tap.cs, ScrollMotion.cs and Controls/FocusRing.cs), released under MIT in this repo by
// its author.
#include "kit.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "kit_icons.h"

namespace kit {

namespace {

constexpr float kTwoPi = 6.2831853f;
constexpr uint32_t kDirections = Bit(Pad::Up) | Bit(Pad::Down) | Bit(Pad::Left) | Bit(Pad::Right);

uint32_t Uid(int kind, const std::string &id) {
    const std::string full = (kind == 1 ? "\x01modal:" : kind == 2 ? "\x01keyboard:" : "\x01page:") + id;
    return Fnv1a(full.c_str());
}

void VtxAlpha(ImDrawVert &v, float k) {
    const uint32_t a = (v.col >> IM_COL32_A_SHIFT) & 0xFF;
    v.col = (v.col & ~IM_COL32_A_MASK) | (static_cast<uint32_t>(static_cast<float>(a) * std::clamp(k, 0.0f, 1.0f) + 0.5f) << IM_COL32_A_SHIFT);
}

} // namespace

Ui::Ui() {
    Layer base;
    base.uid = Uid(0, "");
    stack_.push_back(base);
}

Ui::~Ui() = default;

// ================================================================ the frame
void Ui::BeginFrame(ImDrawList *dl, float pixel_w, float pixel_h, const Input &input) {
    dl_ = dl;
    stage_ = FitStage(pixel_w, pixel_h, theme.m);
    last_now_ = now_;
    now_ = input.now_ms;
    dt_ = input.dt > 0 ? input.dt : frame_ && now_ > last_now_ ? static_cast<float>(now_ - last_now_) / 1000.0f : 0.0f;
    dt_ = std::clamp(dt_, 0.0f, 0.1f);
    ring_angle_ = static_cast<float>(now_ % static_cast<uint64_t>(std::max(1.0f, theme.motion.ring_turn))) / std::max(1.0f, theme.motion.ring_turn) * kTwoPi;
    alpha_ = 1;
    animating_ = false;
    unhandled_ = 0;
    dismissed_layer_.clear();
    events_.clear();
    hints_pressed_.clear();
    pad_present_ = input.pad_present;

    // the input acts on what the last frame drew
    prev_stops_.swap(stops_);
    prev_hints_.swap(hints_);
    prev_regions_.swap(regions_);
    stops_.clear();
    hints_.clear();
    regions_.clear();
    ProcessInput(input);

    drawing_ = true;
    seen_.clear();
    open_.clear();
    closed_.clear();
    region_stack_.clear();
    group_.clear();
    clip_y0_ = -FLT_MAX, clip_y1_ = FLT_MAX;
    PushLayer("", Rect{0, 0, stage_.w, stage_.h}, false, 0);
}

void Ui::EndFrame() {
    if (!drawing_) return;
    while (!region_stack_.empty()) EndScroll(0); // a viewer left open: closed for the caller
    while (open_.size() > 1) PopLayer();
    DrawModals();
    DrawKeyboard();
    DrawToasts();
    open_.clear();
    group_.clear();

    // the layers of the next frame's input: what was drawn, without what closed while it was
    stack_.clear();
    for (const Layer &l : seen_)
        if (std::find(closed_.begin(), closed_.end(), l.uid) == closed_.end()) stack_.push_back(l);
    for (auto it = mem_.begin(); it != mem_.end();) {
        const uint32_t uid = it->first;
        const bool alive = std::any_of(stack_.begin(), stack_.end(), [uid](const Layer &l) { return l.uid == uid; });
        it = alive ? std::next(it) : mem_.erase(it);
    }
    // the focus is never lost: the layer on top has it on one of its stops
    const uint32_t top = stack_.back().uid;
    LayerMem &m = mem_[top];
    if (!FindStop(stops_, m.focus, top)) {
        if (const StopBox *d = DefaultStop(stops_, top)) {
            m.focus = d->id;
            if (!d->group.empty()) m.groups[d->group] = d->id;
            focus_at_ = now_;
            animating_ = true;
        }
    }
    if ((frame_ & 511) == 511) {
        for (auto it = tweens_.begin(); it != tweens_.end();) it = it->second.used + 600 < frame_ ? tweens_.erase(it) : std::next(it);
    }
    ++frame_;
    drawing_ = false;
    dl_ = nullptr;
}

// ================================================================ layers, groups, focus
void Ui::PushLayer(const std::string &id, const Rect &body, bool scrim, int kind) {
    Layer l;
    l.id = id;
    l.uid = Uid(kind, id);
    l.body = body;
    l.scrim = scrim;
    l.kind = kind;
    l.saved_group = group_;
    group_.clear();
    seen_.push_back(l);
    open_.push_back(static_cast<int>(seen_.size()) - 1);
}

void Ui::PopLayer() {
    if (open_.size() <= 1) return;
    group_ = seen_[static_cast<size_t>(open_.back())].saved_group;
    open_.pop_back();
}

void Ui::BeginLayer(const std::string &id, const Rect &body, bool scrim) {
    if (drawing_) PushLayer(id, body, scrim, 0);
}

void Ui::EndLayer() { PopLayer(); }

void Ui::SetLayerBody(const Rect &body) {
    if (!open_.empty()) seen_[static_cast<size_t>(open_.back())].body = body;
}

void Ui::BeginGroup(const std::string &id) { group_ = id; }
void Ui::EndGroup() { group_.clear(); }

uint32_t Ui::CurrentLayer() const { return drawing_ && !open_.empty() ? seen_[static_cast<size_t>(open_.back())].uid : stack_.back().uid; }

void Ui::DropLayer(uint32_t uid) {
    if (drawing_) {
        closed_.push_back(uid);
        return;
    }
    stack_.erase(std::remove_if(stack_.begin(), stack_.end(), [uid](const Layer &l) { return l.uid == uid && l.kind != 0; }), stack_.end());
    mem_.erase(uid);
}

const std::string &Ui::Focus() const {
    const auto it = mem_.find(stack_.back().uid);
    return it == mem_.end() ? none_ : it->second.focus;
}

bool Ui::Focused(const std::string &id) const {
    const uint32_t cur = CurrentLayer();
    if (cur != stack_.back().uid) return false;
    const auto it = mem_.find(cur);
    return it != mem_.end() && it->second.focus == id;
}

void Ui::MoveFocus(uint32_t layer, const std::string &id, const std::string &group) {
    LayerMem &m = mem_[layer];
    if (m.focus != id) focus_at_ = now_;
    m.focus = id;
    if (!group.empty()) m.groups[group] = id;
}

void Ui::SetFocus(const std::string &id) {
    const uint32_t layer = CurrentLayer();
    const StopBox *s = FindStop(stops_, id, layer);
    if (!s) s = FindStop(prev_stops_, id, layer);
    MoveFocus(layer, id, s ? s->group : std::string());
}

FocusMemo Ui::Remember() const {
    FocusMemo memo;
    const auto it = mem_.find(Uid(0, ""));
    if (it != mem_.end()) memo.focus = it->second.focus, memo.groups = it->second.groups;
    for (const auto &s : scroll_) memo.scroll[s.first] = s.second.target;
    return memo;
}

void Ui::Restore(const FocusMemo &memo) {
    LayerMem &m = mem_[Uid(0, "")];
    if (m.focus != memo.focus) focus_at_ = now_;
    m.focus = memo.focus;
    m.groups = memo.groups;
    for (const auto &s : memo.scroll) {
        Spring &sc = scroll_[s.first];
        sc.pos = sc.target = s.second;
        sc.vel = 0;
    }
}

const Ui::StopBox *Ui::FindStop(const std::vector<StopBox> &stops, const std::string &id, uint32_t layer) const {
    if (id.empty()) return nullptr;
    for (const StopBox &s : stops)
        if (s.layer == layer && s.id == id) return &s;
    return nullptr;
}

// The stop a layer's focus starts on: the one marked default, else the first in reading order (top, then left).
const Ui::StopBox *Ui::DefaultStop(const std::vector<StopBox> &stops, uint32_t layer) const {
    const StopBox *best = nullptr;
    for (const StopBox &s : stops) {
        if (s.layer != layer) continue;
        if (s.flags & kStopDefault) return &s;
        if (!best || s.r.y0 < best->r.y0 - 1 || (std::fabs(s.r.y0 - best->r.y0) <= 1 && s.r.x0 < best->r.x0)) best = &s;
    }
    return best;
}

// The nearest stop of the layer that way from `from`: wholly that way first; sideways, the same line first. Up and down
// stay in from's group while it has a stop wholly that way: a list's next row can be farther than a stop of the column
// beside it (a row's description, shown under it while it has the focus, pushes the rows below down past the sidebar's
// entries), and the move would leave the list in the middle.
const Ui::StopBox *Ui::Nearest(const StopBox &from, Pad dir) const {
    const StopBox *best = nullptr;
    float best_score = FLT_MAX;
    const Rect &f = from.r;
    const float fcx = (f.x0 + f.x1) / 2, fcy = (f.y0 + f.y1) / 2;
    const bool vertical = dir == Pad::Up || dir == Pad::Down;
    // pass 0: wholly that way, in from's group (up and down only); 1: wholly that way; 2: the centre that way
    for (int pass = vertical && !from.group.empty() ? 0 : 1; pass < 3 && !best; ++pass) {
        for (const StopBox &s : prev_stops_) {
            if (s.layer != from.layer || s.id == from.id) continue;
            if (pass == 0 && s.group != from.group) continue;
            const Rect &r = s.r;
            const float cx = (r.x0 + r.x1) / 2, cy = (r.y0 + r.y1) / 2;
            const float hgap = std::max(0.0f, std::max(r.x0 - f.x1, f.x0 - r.x1));
            const float vgap = std::max(0.0f, std::max(r.y0 - f.y1, f.y0 - r.y1));
            float primary = 0, secondary = 0;
            bool ok = false;
            switch (dir) {
            case Pad::Down: ok = pass < 2 ? r.y0 >= f.y1 - 1 : cy > fcy + 1; primary = r.y0 - f.y1; secondary = hgap * 2 + std::fabs(cx - fcx) * 0.05f; break;
            case Pad::Up: ok = pass < 2 ? r.y1 <= f.y0 + 1 : cy < fcy - 1; primary = f.y0 - r.y1; secondary = hgap * 2 + std::fabs(cx - fcx) * 0.05f; break;
            case Pad::Right: ok = pass < 2 ? r.x0 >= f.x1 - 1 : cx > fcx + 1; primary = r.x0 - f.x1; secondary = vgap * 4 + std::fabs(cy - fcy) * 0.5f; break;
            case Pad::Left: ok = pass < 2 ? r.x1 <= f.x0 + 1 : cx < fcx - 1; primary = f.x0 - r.x1; secondary = vgap * 4 + std::fabs(cy - fcy) * 0.5f; break;
            default: break;
            }
            if (!ok) continue;
            const float score = std::max(0.0f, primary) + secondary;
            if (score < best_score) best_score = score, best = &s;
        }
    }
    return best;
}

Reply Ui::Stop(const std::string &id, const Rect &r, unsigned flags) {
    StopBox s;
    s.id = id;
    s.group = group_;
    s.r = r;
    s.vy0 = clip_y0_, s.vy1 = clip_y1_;
    s.layer = CurrentLayer();
    s.flags = flags;
    stops_.push_back(std::move(s));
    Reply reply;
    reply.focused = Focused(id);
    reply.hovered = Hovered(id);
    reply.w = r.W(), reply.h = r.H();
    Event e;
    while (Take(Event::Activate, id)) reply.activated = true;
    while (Take(Event::Clear, id)) reply.cleared = true;
    while (Take(Event::Step, id, &e)) reply.step += e.dir, reply.held = reply.held || e.held;
    while (Take(Event::Tap, id, &e)) reply.tapped = true, reply.tap_x = e.x, reply.tap_y = e.y;
    return reply;
}

void Ui::Emit(int type, const std::string &id, int dir, bool held, float x, float y) {
    Event e;
    e.type = static_cast<Event::Type>(type);
    e.id = id;
    e.dir = dir;
    e.held = held;
    e.x = x, e.y = y;
    events_.push_back(std::move(e));
}

bool Ui::Take(int type, const std::string &id, Event *out) {
    for (size_t i = 0; i < events_.size(); ++i) {
        if (events_[i].type != type || events_[i].id != id) continue;
        if (out) *out = events_[i];
        events_.erase(events_.begin() + static_cast<std::ptrdiff_t>(i));
        return true;
    }
    return false;
}

// ================================================================ input
void Ui::ProcessInput(const Input &in) {
    StickScroll(in);
    HandlePointer(in);
    for (const KeyPress &key : in.keys) {
        hands_ = Hands::Keyboard;
        if (kb_.open) KbKey(key);
    }
    const uint32_t buttons = in.pressed & ~kDirections;
    if (buttons || (in.pressed & kDirections)) hands_ = in.from_keyboard ? Hands::Keyboard : Hands::Gamepad;
    for (int b = 0; b < static_cast<int>(Pad::Count); ++b)
        if (buttons & (1u << b)) HandleButton(static_cast<Pad>(b), false);
    HandleDirections(in);
}

// A direction held repeats: first after 340 ms, then every 95 ms easing to 48 ms over 1.5 s.
void Ui::HandleDirections(const Input &in) {
    uint32_t dirs = in.held & kDirections;
    bool stick = false;
    if (in.stick_y > 0.55f) dirs |= Bit(Pad::Up), stick = true;
    if (in.stick_y < -0.55f) dirs |= Bit(Pad::Down), stick = true;
    if (in.stick_x > 0.55f) dirs |= Bit(Pad::Right), stick = true;
    if (in.stick_x < -0.55f) dirs |= Bit(Pad::Left), stick = true;
    const uint32_t edges = (dirs & ~dirs_prev_) | (in.pressed & kDirections);
    dirs_prev_ = dirs;
    if (edges && stick && !(in.pressed & kDirections) && !(in.held & kDirections)) hands_ = Hands::Gamepad;
    const Motion &mo = theme.motion;
    for (int b = 0; b < 4; ++b) {
        if (!(edges & (1u << b))) continue;
        HandleButton(static_cast<Pad>(b), false);
        rep_dir_ = static_cast<Pad>(b);
        rep_since_ = now_;
        rep_next_ = now_ + static_cast<uint64_t>(mo.repeat_first);
    }
    if (rep_dir_ == Pad::Count) return;
    if (!(dirs & Bit(rep_dir_))) {
        rep_dir_ = Pad::Count;
        return;
    }
    animating_ = true;
    for (int guard = 0; guard < 4 && now_ >= rep_next_; ++guard) {
        const float held_ms = static_cast<float>(now_ - rep_since_);
        HandleButton(rep_dir_, held_ms > 1000);
        const float t = Clamp01((held_ms - mo.repeat_first) / std::max(1.0f, mo.repeat_ramp));
        rep_next_ += static_cast<uint64_t>(std::max(1.0f, Lerp(mo.repeat_slow, mo.repeat_fast, t)));
    }
    if (now_ >= rep_next_) rep_next_ = now_ + static_cast<uint64_t>(mo.repeat_fast); // a long frame: no burst afterwards
}

// Back on the layer on top: the keyboard closes, else the modal answers Dismissed, else it is the page's.
void Ui::BackOnTop() {
    const Layer top = stack_.back();
    if (kb_.open) {
        CloseKeyboard();
    } else if (top.kind == 1) {
        for (const Modal &m : modals_)
            if (Uid(1, m.spec.id) == top.uid) {
                if (m.spec.dismissable) FinishModal(m.spec.id, ModalResult::Dismissed, -1);
                return;
            }
    } else {
        unhandled_ |= Bit(Pad::Back);
    }
}

void Ui::HandleButton(Pad b, bool held) {
    if (kb_.open) { // the keyboard's own buttons: X backspace, Y space, LB shift, Start OK
        switch (b) {
        case Pad::X: KbBackspace(); return;
        case Pad::Y: KbType(" "); return;
        case Pad::LB: KbShift(); return;
        case Pad::Start: KbAccept(); return;
        case Pad::RB: case Pad::Select: return;
        default: break;
        }
    }
    if (b == Pad::Back) {
        BackOnTop();
        return;
    }
    const Layer top = stack_.back();
    const std::string focus = Focus();
    const StopBox *cur = FindStop(prev_stops_, focus, top.uid);
    if (b == Pad::Select && !toast_boxes_.empty()) { // the newest toast that can be pressed, over whatever is up
        PressToast(toast_boxes_.back().first);
        return;
    }
    switch (b) {
    case Pad::Accept:
        if (cur && !(cur->flags & kStopInert)) Emit(Event::Activate, cur->id);
        return;
    case Pad::X:
        if (cur && (cur->flags & kStopClear)) Emit(Event::Clear, cur->id);
        else if (top.kind == 0) unhandled_ |= Bit(b);
        return;
    case Pad::Up: case Pad::Down: case Pad::Left: case Pad::Right: break;
    default:
        if (top.kind == 0) unhandled_ |= Bit(b);
        return;
    }
    if (!cur) { // nothing has the focus yet: the first press gives it to the layer's default
        if (const StopBox *d = DefaultStop(prev_stops_, top.uid)) MoveFocus(top.uid, d->id, d->group);
        return;
    }
    if ((b == Pad::Left || b == Pad::Right) && (cur->flags & kStopStep)) { // the stop's own: a slider moves
        Emit(Event::Step, cur->id, b == Pad::Left ? -1 : 1, held);
        return;
    }
    const StopBox *next = Nearest(*cur, b);
    if (!next) {
        if (top.kind == 0) unhandled_ |= Bit(b);
        return;
    }
    if (!next->group.empty() && next->group != cur->group) { // into another group: where its focus was last
        const LayerMem &m = mem_[top.uid];
        const auto it = m.groups.find(next->group);
        if (it != m.groups.end()) {
            const StopBox *back = FindStop(prev_stops_, it->second, top.uid);
            if (back && back->group == next->group) next = back;
        }
    }
    MoveFocus(top.uid, next->id, next->group);
}

const Ui::StopBox *Ui::StopAt(float x, float y) const {
    const uint32_t top = stack_.back().uid;
    const StopBox *hit = nullptr;
    for (const StopBox &s : prev_stops_)
        if (s.layer == top && x >= s.r.x0 && x < s.r.x1 && y >= std::max(s.r.y0, s.vy0) && y < std::min(s.r.y1, s.vy1)) hit = &s; // the last drawn is on top
    return hit;
}

const Ui::HintBox *Ui::HintAt(float x, float y) const {
    const uint32_t top = stack_.back().uid;
    for (const HintBox &h : prev_hints_)
        if (h.layer == top && h.r.Has(x, y)) return &h;
    return nullptr;
}

bool Ui::HintPressed(const std::string &id) const { return !id.empty() && std::find(hints_pressed_.begin(), hints_pressed_.end(), id) != hints_pressed_.end(); }

const Ui::RegionBox *Ui::RegionAt(float x, float y) const {
    const uint32_t top = stack_.back().uid;
    for (const RegionBox &r : prev_regions_)
        if (r.layer == top && r.r.Has(x, y)) return &r; // an inner viewer was closed, and listed, before the one around it
    return nullptr;
}

// The pointer: everything acts when the press is let go, and only if it was a tap (it stayed within the slop); a drag
// scrolls the viewer it began in and clicks nothing. A stop with kStopTap (a slider) follows the pointer instead.
void Ui::HandlePointer(const Input &in) {
    const float s = stage_.scale;
    const bool down_edge = in.pointer_pressed || (in.pointer_down && !was_down_);
    const bool up_edge = in.pointer_released || (!in.pointer_down && was_down_);
    was_down_ = in.pointer_down;
    const Hands kind = in.pointer_touch ? Hands::Touch : Hands::Mouse;
    if (in.pointer_valid) {
        const float x = in.pointer_x / s, y = in.pointer_y / s;
        if (!mouse_known_) {
            mouse_known_ = true;
            moved_x_ = x, moved_y_ = y;
        } else if (std::fabs(x - moved_x_) + std::fabs(y - moved_y_) > 6 / s) { // only a real movement brings the cursor back
            moved_x_ = x, moved_y_ = y;
            hands_ = kind;
        }
        mx_ = x, my_ = y;
    }
    hover_.clear();
    hover_hint_.clear();
    if (!mouse_known_) return;
    const Layer top = stack_.back();
    if (down_edge && !pressed_) {
        hands_ = kind;
        pressed_ = true;
        dragged_ = false;
        press_x_ = mx_, press_y_ = my_, drag_y_ = my_;
        press_toast_ = ToastBoxAt(mx_, my_); // a card is over everything: the press is its own
        const StopBox *st = press_toast_.empty() ? StopAt(mx_, my_) : nullptr;
        press_id_ = st ? st->id : std::string();
        press_tap_ = st && (st->flags & kStopTap);
        press_scrim_ = !st && press_toast_.empty() && top.scrim && !top.body.Has(mx_, my_);
        press_hint_ = st || !press_toast_.empty() ? std::string() : HintKey(HintAt(mx_, my_));
        if (press_tap_) MoveFocus(top.uid, st->id, st->group);
    }
    if (pressed_ && press_tap_) {
        Emit(Event::Tap, press_id_, 0, false, mx_, my_);
    } else if (pressed_) {
        if (!dragged_ && std::max(std::fabs(mx_ - press_x_), std::fabs(my_ - press_y_)) > theme.m.tap_slop) {
            dragged_ = true; // no click when it is let go
            drag_y_ = press_y_;
            const RegionBox *r = RegionAt(press_x_, press_y_);
            drag_region_ = r ? r->key : std::string();
        }
        if (dragged_ && !drag_region_.empty()) {
            for (const RegionBox &r : prev_regions_) {
                if (r.key != drag_region_) continue;
                Spring &sc = scroll_[r.key];
                sc.target = sc.pos = std::clamp(sc.pos + (drag_y_ - my_), 0.0f, r.max); // the content follows the pointer
                sc.vel = 0;
                scrolled_at_ = now_ ? now_ : 1;
                break;
            }
            drag_y_ = my_;
        }
    }
    if (up_edge && pressed_) {
        pressed_ = false;
        if (!press_toast_.empty()) {
            if (!dragged_ && ToastBoxAt(mx_, my_) == press_toast_) PressToast(press_toast_);
            press_toast_.clear();
        } else if (!press_tap_ && !dragged_) {
            const StopBox *st = StopAt(mx_, my_);
            if (st && st->id == press_id_) { // a tap on a stop: it takes the focus and does what A does
                MoveFocus(top.uid, st->id, st->group);
                if (!(st->flags & kStopInert)) Emit(Event::Activate, st->id);
            } else if (!st && !press_hint_.empty() && HintKey(HintAt(mx_, my_)) == press_hint_) { // a hint: that button pressed
                const HintBox *h = HintAt(mx_, my_);
                if (h->button == Pad::Count) hints_pressed_.push_back(h->id); // one without a button: by its id
                else HandleButton(h->button, false);
            } else if (press_scrim_ && !top.body.Has(mx_, my_)) { // beside the layer on top: it is dismissed
                if (top.kind == 0) dismissed_layer_ = top.id;
                else BackOnTop();
            }
        }
        press_tap_ = false;
        // TODO(native-ui): a flick coasts 0.4 s after the release (ScrollMotion.CoastTime); a drag stops dead here
    }
    if (in.wheel != 0) { // 80 units a notch, added to where it was going
        if (const RegionBox *r = RegionAt(mx_, my_)) {
            Spring &sc = scroll_[r->key];
            sc.target = std::clamp(sc.target - in.wheel * 80.0f, 0.0f, r->max);
            scrolled_at_ = now_ ? now_ : 1;
        }
    }
    if (in.pointer_back) {
        hands_ = Hands::Mouse;
        HandleButton(Pad::Back, false);
    }
    if (hands_ == Hands::Mouse && in.pointer_valid) {
        if (const StopBox *st = StopAt(mx_, my_)) hover_ = st->id;
        else hover_hint_ = HintKey(HintAt(mx_, my_));
    }
}

// The right stick: a speed, squared past the 0.2 dead zone, 1600 units a second at full tilt and up to 2.2 times that
// once held 1.2 s. It scrolls the pane in front whatever has the focus: the largest scrolling viewer of the layer on
// top that is not a navigation list. Like the wheel, it stops the focus pulling the view back until the focus moves.
void Ui::StickScroll(const Input &in) {
    const float tilt = in.scroll_y, mag = std::fabs(tilt);
    if (mag <= 0.2f || kb_.open) {
        stick_since_ = 0;
        return;
    }
    if (!stick_since_) stick_since_ = now_ ? now_ : 1;
    const float held = static_cast<float>(now_ - stick_since_) / 1000.0f;
    const float t = std::min(1.0f, (mag - 0.2f) / 0.8f);
    const float speed = t * t * 1600.0f * (1 + 1.2f * Clamp01(held / 1.2f));
    const uint32_t top = stack_.back().uid;
    const RegionBox *pane = nullptr;
    for (const RegionBox &r : prev_regions_) {
        if (r.layer != top || r.rail || r.max <= 0) continue;
        if (!pane || r.r.W() * r.r.H() > pane->r.W() * pane->r.H()) pane = &r;
    }
    if (!pane) return;
    Spring &sc = scroll_[pane->key];
    sc.target = std::clamp(sc.target - (tilt > 0 ? 1.0f : -1.0f) * speed * dt_, 0.0f, pane->max); // up scrolls up
    scrolled_at_ = now_ ? now_ : 1;
    animating_ = true;
}

// ================================================================ painting
float Ui::TextWidth(Weight w, float em, const std::string &t) const {
    ImFont *f = Font(w, em);
    if (t.empty() || !f) return 0;
    return f->CalcTextSizeA(Px(em, stage_.scale), FLT_MAX, 0, t.c_str()).x / stage_.scale;
}

void Ui::Text(Weight w, float em, float x, float y, uint32_t col, const std::string &t, float a) {
    ImFont *f = Font(w, em);
    if (t.empty() || !f || !dl_) return;
    dl_->AddText(f, Px(em, stage_.scale), P(x, y), C(col, a), t.c_str());
}

void Ui::TextFit(Weight w, float em, float x, float y, uint32_t col, const std::string &t, float max, float a) {
    ImFont *f = Font(w, em);
    if (!f) return;
    Text(w, em, x, y, col, Trim(f, Px(em, stage_.scale), t, std::max(1.0f, max) * stage_.scale), a);
}

std::vector<std::string> Ui::Lines(Weight w, float em, const std::string &t, float max) const {
    std::vector<std::string> out;
    ImFont *f = Font(w, em);
    if (t.empty() || !f) return out;
    for (const auto &line : Wrap(f, Px(em, stage_.scale), t, std::max(1.0f, max) * stage_.scale)) out.emplace_back(line.first, line.second);
    return out;
}

float Ui::TextWrap(Weight w, float em, float x, float y, uint32_t col, const std::string &t, float max, float line_h, float a) {
    const auto lines = Lines(w, em, t, max);
    for (size_t i = 0; i < lines.size(); ++i) Text(w, em, x, y + static_cast<float>(i) * line_h, col, lines[i], a);
    return static_cast<float>(lines.size()) * line_h;
}

void Ui::RectFill(float x0, float y0, float x1, float y1, uint32_t col, float r, float a, ImDrawFlags flags) {
    dl_->AddRectFilled(P(x0, y0), P(x1, y1), C(col, a), r * stage_.scale, flags);
}

void Ui::RectLine(float x0, float y0, float x1, float y1, uint32_t col, float r, float w, float a) {
    const float h = w / 2;
    dl_->AddRect(P(x0 + h, y0 + h), P(x1 - h, y1 - h), C(col, a), std::max(0.0f, r - h) * stage_.scale, 0, w * stage_.scale);
}

void Ui::RectGradient(float x0, float y0, float x1, float y1, uint32_t from, uint32_t to, float r, float a) {
    const int start = dl_->VtxBuffer.Size;
    dl_->AddRectFilled(P(x0, y0), P(x1, y1), IM_COL32_WHITE, r * stage_.scale);
    const float s = stage_.scale, w = std::max(1.0f, (x1 - x0) * s), h = std::max(1.0f, (y1 - y0) * s);
    for (int i = start; i < dl_->VtxBuffer.Size; ++i) {
        ImDrawVert &v = dl_->VtxBuffer[i];
        const float t = Clamp01(((v.pos.x - x0 * s) / w + (v.pos.y - y0 * s) / h) / 2);
        const float va = static_cast<float>((v.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f; // the edge's anti-aliasing
        const auto ch = [&](int shift) { return static_cast<int>(Lerp(static_cast<float>((from >> shift) & 0xFF), static_cast<float>((to >> shift) & 0xFF), t) + 0.5f); };
        const float alpha = Lerp(static_cast<float>(from >> 24), static_cast<float>(to >> 24), t) * va * a * alpha_;
        v.col = IM_COL32(ch(16), ch(8), ch(0), static_cast<int>(alpha + 0.5f));
    }
}

void Ui::Disc(float cx, float cy, float r, uint32_t col, float a) { dl_->AddCircleFilled(P(cx, cy), r * stage_.scale, C(col, a), 64); }

void Ui::Icon(const std::string &name, float x, float y, float size, uint32_t col, float stroke, float a) {
    DrawIcon(dl_, name.c_str(), P(x, y), size * stage_.scale, C(col, a), stroke);
}

void Ui::IconFill(const std::string &name, float x, float y, float size, uint32_t col, uint32_t hole, float a) {
    FillIcon(dl_, name.c_str(), P(x, y), size * stage_.scale, C(col, a), C(hole, a));
}

void Ui::DrawArt(const Art &art, float x, float y, float size, float a) {
    if (!art.Set() || !dl_) return;
    const float r = size / 2;
    if (art.avatar) {
        Disc(x + r, y + r, r, art.name.empty() ? theme.pal.track : DiscColour(art.name.c_str()), a);
        if (!art.image && !art.name.empty()) { // its first letter (a whole character), a capital when it is a-z
            size_t n = 1;
            while (n < art.name.size() && (static_cast<unsigned char>(art.name[n]) & 0xC0) == 0x80) ++n;
            std::string letter = art.name.substr(0, n);
            if (n == 1 && letter[0] >= 'a' && letter[0] <= 'z') letter[0] = static_cast<char>(letter[0] - 'a' + 'A');
            const float em = size * 0.46f, tw = TextWidth(Weight::Bold, em, letter);
            Text(Weight::Bold, em, x + r - tw / 2, y + r - em * kLine / 2, 0xFFFFFFFF, letter, a);
        }
    }
    if (art.image) {
        const float round = art.avatar || art.round ? r : size * 0.18f;
        dl_->AddImageRounded(art.image, P(x, y), P(x + size, y + size), ImVec2(0, 0), ImVec2(1, 1), C(0xFFFFFFFF, a), round * stage_.scale);
    }
}

const std::string &Ui::ToastBoxAt(float x, float y) const {
    for (auto it = toast_boxes_.rbegin(); it != toast_boxes_.rend(); ++it)
        if (it->second.Has(x, y)) return it->first;
    return none_;
}

void Ui::PressToast(const std::string &id) {
    toast_pressed_ = id;
    toasts.Dismiss(id);
    animating_ = true;
}

int Ui::Mark() const { return dl_ ? dl_->VtxBuffer.Size : 0; }

void Ui::Shift(int from, float dx, float dy, float alpha) {
    const float px = dx * stage_.scale, py = dy * stage_.scale;
    for (int i = from; i < dl_->VtxBuffer.Size; ++i) {
        dl_->VtxBuffer[i].pos.x += px;
        dl_->VtxBuffer[i].pos.y += py;
        if (alpha < 1) VtxAlpha(dl_->VtxBuffer[i], alpha);
    }
}

void Ui::ScaleAbout(int from, float cx, float cy, float k) {
    if (std::fabs(k - 1) < 1e-4f) return;
    const float px = cx * stage_.scale, py = cy * stage_.scale;
    for (int i = from; i < dl_->VtxBuffer.Size; ++i) {
        ImVec2 &p = dl_->VtxBuffer[i].pos;
        p.x = px + (p.x - px) * k;
        p.y = py + (p.y - py) * k;
    }
}

// An opacity mask on what was drawn since `from`, fading out over `fade` units at an edge scrolled past (its outer 40%
// clear).
void Ui::FadeEdges(int from, float top, float bottom, float fade, bool at_top, bool at_bottom) {
    if (!(at_top || at_bottom) || bottom <= top) return;
    const float h = bottom - top, edge = std::min(0.45f, fade / h), clear = edge * 0.4f;
    for (int i = from; i < dl_->VtxBuffer.Size; ++i) {
        const float t = (dl_->VtxBuffer[i].pos.y / stage_.scale - top) / h;
        float k = 1;
        if (at_top && t < edge) k = std::min(k, (t - clear) / (edge - clear));
        if (at_bottom && t > 1 - edge) k = std::min(k, ((1 - clear) - t) / (edge - clear));
        if (k < 1) VtxAlpha(dl_->VtxBuffer[i], k);
    }
}

float Ui::TweenTo(const std::string &key, float to, float duration_ms) {
    TweenSlot &slot = tweens_[key];
    slot.used = frame_;
    const float v = slot.tween.To(to, now_, duration_ms);
    if (v != to) animating_ = true;
    return v;
}

// ---------------------------------------------------------------- the focus card
// The gradient of the ring (blue, cyan, blue, violet, pink, blue) over the card's box, turned once every 5 s.
ImU32 Ui::RingColour(float u, float v, float alpha) const {
    const float c = std::cos(ring_angle_), s = std::sin(ring_angle_);
    const float x = u - 0.5f, y = v - 0.5f;
    const float bx = x * c + y * s + 0.5f, by = -x * s + y * c + 0.5f; // the brush's own point (its rotation undone)
    const float t = Clamp01((bx + by) / 2);
    struct StopC {
        float at, r, g, b;
    };
    static const StopC stops[] = {{0, 0x2F, 0x74, 0xFF}, {0.22f, 0x58, 0xD3, 0xFF}, {0.42f, 0x2F, 0x74, 0xFF},
                                  {0.62f, 0x9A, 0x6B, 0xFF}, {0.82f, 0xFF, 0x8B, 0xC2}, {1, 0x2F, 0x74, 0xFF}};
    size_t i = 0;
    while (i + 2 < std::size(stops) && t > stops[i + 1].at) ++i;
    const float k = (t - stops[i].at) / (stops[i + 1].at - stops[i].at);
    return IM_COL32(static_cast<int>(Lerp(stops[i].r, stops[i + 1].r, k)), static_cast<int>(Lerp(stops[i].g, stops[i + 1].g, k)),
                    static_cast<int>(Lerp(stops[i].b, stops[i + 1].b, k)), static_cast<int>(255 * Clamp01(alpha)));
}

void Ui::GradientStroke(float x0, float y0, float x1, float y1, float r, float width, float alpha, float bx0, float by0, float bx1, float by1) {
    const float s = stage_.scale;
    const int start = dl_->VtxBuffer.Size;
    dl_->AddRect(P(x0, y0), P(x1, y1), IM_COL32_WHITE, std::max(0.0f, r) * s, 0, width * s);
    const float w = std::max(1.0f, (bx1 - bx0) * s), h = std::max(1.0f, (by1 - by0) * s);
    for (int i = start; i < dl_->VtxBuffer.Size; ++i) {
        ImDrawVert &vert = dl_->VtxBuffer[i];
        const float va = static_cast<float>((vert.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        vert.col = RingColour((vert.pos.x - bx0 * s) / w, (vert.pos.y - by0 * s) / h, va * alpha * alpha_);
    }
}

// A faint halo (two wider strokes at 13 % and 22 %), the fill, the turning ring, fading in over 140 ms.
void Ui::FocusRing(float x0, float y0, float x1, float y1, float radius, uint32_t fill, float thickness) {
    const float a = 0.2f + 0.8f * Progress(now_, focus_at_, theme.motion.ring_in);
    const float r = std::min(radius, std::min(x1 - x0, y1 - y0) / 2);
    const float th = thickness;
    GradientStroke(x0, y0, x1, y1, r, th + 14, 0.13f * a, x0, y0, x1, y1);
    GradientStroke(x0, y0, x1, y1, r, th + 6, 0.22f * a, x0, y0, x1, y1);
    if (fill) RectFill(x0, y0, x1, y1, fill, r, a);
    GradientStroke(x0 + th / 2, y0 + th / 2, x1 - th / 2, y1 - th / 2, std::max(0.0f, r - th / 2), th, a, x0, y0, x1, y1);
    animating_ = true; // it never stops turning
}

// The wash under the pointer (darker while pressed there), never on the focused stop: its ring is there.
void Ui::HoverFill(const std::string &id, float x0, float y0, float x1, float y1, float r, ImDrawFlags flags) {
    if (!Hovered(id) || Focused(id)) return;
    const bool down = pressed_ && !dragged_ && press_id_ == id;
    dl_->AddRectFilled(P(x0, y0), P(x1, y1), C(down ? theme.pal.pressed : theme.pal.hover), r * stage_.scale, flags);
}

bool Ui::Hovered(const std::string &id) const { return !hover_.empty() && hover_ == id && CurrentLayer() == stack_.back().uid; }

void Ui::Spinner(float cx, float cy, float size) {
    const float k = size / 44, r = 18 * k, s = stage_.scale;
    dl_->AddCircle(P(cx, cy), r * s, C(theme.pal.track), 64, 4 * k * s);
    const uint64_t turn = static_cast<uint64_t>(std::max(1.0f, theme.motion.spinner_turn));
    const float a0 = static_cast<float>(now_ % turn) / static_cast<float>(turn) * kTwoPi - kTwoPi / 4;
    dl_->PathArcTo(P(cx, cy), r * s, a0, a0 + kTwoPi / 4, 24);
    dl_->PathStroke(C(theme.pal.text_muted), 0, 4 * k * s);
    animating_ = true;
}

// A switch, 76 x 42, its left edge at x, centred on cy: the track, the knob (32) sliding 34 in 120 ms.
void Ui::Switch(const std::string &id, float x, float cy, bool on, float a) {
    const float at = TweenTo(id + "#knob", on ? 1.0f : 0.0f, theme.motion.switch_knob);
    RectFill(x, cy - 21, x + 76, cy + 21, on ? theme.pal.accent : theme.pal.track, 21, a);
    Disc(x + 5 + 16 + 34 * at, cy, 16, theme.pal.knob, a);
}

// ================================================================ scrolling
float Ui::BeginScroll(const std::string &key, const Rect &view, const ScrollSpec &spec) {
    Region r;
    r.key = key;
    r.view = view;
    r.spec = spec;
    r.first_stop = stops_.size();
    r.first_vtx = Mark();
    r.clip_y0 = clip_y0_, r.clip_y1 = clip_y1_;
    dl_->PushClipRect(P(view.x0 - spec.bleed, view.y0), P(view.x1 + spec.bleed, view.y1), true);
    clip_y0_ = std::max(clip_y0_, view.y0), clip_y1_ = std::min(clip_y1_, view.y1);
    region_stack_.push_back(std::move(r));
    return scroll_[key].pos;
}

// Keeps the focused stop in view (the edge padding from the edges), glides there, draws the bar. Not while the
// pointer is in use: the wheel or a drag moved the viewer, the focus no longer pulls it back until it moves.
void Ui::EndScroll(float content_height) {
    if (region_stack_.empty()) return;
    const Region r = region_stack_.back();
    region_stack_.pop_back();
    dl_->PopClipRect();
    clip_y0_ = r.clip_y0, clip_y1_ = r.clip_y1;
    Spring &sc = scroll_[r.key];
    const float view = r.view.H(), max = std::max(0.0f, content_height - view);
    const uint32_t layer = CurrentLayer();
    RegionBox box;
    box.key = r.key;
    box.r = r.view;
    box.max = max;
    box.layer = layer;
    box.rail = r.spec.rail;
    regions_.push_back(std::move(box));
    const bool chase = (hands_ == Hands::Gamepad || hands_ == Hands::Keyboard) && focus_at_ >= scrolled_at_;
    const auto mem = mem_.find(layer);
    if (chase && mem != mem_.end() && !mem->second.focus.empty()) {
        for (size_t i = r.first_stop; i < stops_.size(); ++i) {
            const StopBox &s = stops_[i];
            if (s.layer != layer || s.id != mem->second.focus) continue;
            // where it is in the content (the drawn place plus the offset it was drawn at): the target follows it
            const float c0 = s.r.y0 + sc.pos - r.view.y0, c1 = s.r.y1 + sc.pos - r.view.y0;
            const float pad = std::min(r.spec.edge, std::max(0.0f, (view - (c1 - c0)) / 2));
            if (c0 - sc.target < pad) sc.target = c0 - pad;
            else if (c1 - sc.target > view - pad) sc.target = c1 - view + pad;
        }
    }
    const float drawn_at = sc.pos;
    Glide(sc, dt_, max, theme.motion.scroll_glide / 1000.0f);
    if (sc.pos != sc.target || sc.vel != 0) animating_ = true;
    if (r.spec.fade > 0) FadeEdges(r.first_vtx, r.view.y0, r.view.y1, r.spec.fade, drawn_at > 0.5f, drawn_at < max - 0.5f);
    if (r.spec.bar && max > 0) {
        const float track0 = r.view.y0 + 12, track1 = r.view.y1 - 12, th = std::max(40.0f, (track1 - track0) * view / content_height);
        const float ty = track0 + (track1 - track0 - th) * (drawn_at / max);
        RectFill(r.view.x1 - 8, ty, r.view.x1, ty + th, theme.pal.text_faint, 4);
    }
}

} // namespace kit
