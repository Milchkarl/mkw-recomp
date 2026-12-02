// The settings rows without drawing (settings_rows.h): the recorder's row copied, the values a press sends, the rows a
// page shows. Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/settings.h, commit 77bbef6), released
// under MIT in this repo by its author.
#include "settings_rows.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace pages {

const char *const kSetResetId = "##reset";
const char *const kSetBindHeaderId = "##bind_header";

namespace {

// p as a string of at most kMaxSetText bytes, cut before a character it would split.
std::string Cut(const char *p) {
    if (!p) return std::string();
    size_t n = strnlen(p, kMaxSetText + 1);
    if (n > kMaxSetText) {
        n = kMaxSetText;
        while (n > 0 && (static_cast<unsigned char>(p[n]) & 0xC0) == 0x80) --n;
    }
    return std::string(p, n);
}

bool IsSetting(const SetRow &r) { return r.kind == MKW_SET_TOGGLE || r.kind == MKW_SET_CHOICE || r.kind == MKW_SET_SLIDER; }

} // namespace

bool CopySetRow(const MkwSettingRow *given, SetRow &out) {
    if (!given || given->size < offsetof(MkwSettingRow, id)) return false;
    MkwSettingRow r;
    memset(&r, 0, sizeof r);
    memcpy(&r, given, std::min<size_t>(given->size, sizeof r));
    SetRow x;
    x.kind = r.kind;
    x.flags = r.flags;
    x.capture_cell = r.capture_cell;
    x.id = Cut(r.id);
    x.label = Cut(r.label);
    x.desc = Cut(r.desc);
    x.note = Cut(r.note);
    x.value = Cut(r.value);
    x.value_text = Cut(r.value_text);
    x.fmt = Cut(r.fmt);
    if (r.kind == MKW_SET_CHOICE && r.n_choices > 0 && r.choice_values) {
        const size_t n = std::min<size_t>(static_cast<size_t>(r.n_choices), kMaxSetChoices);
        for (size_t i = 0; i < n; ++i) {
            x.values.push_back(Cut(r.choice_values[i]));
            x.names.push_back(r.choice_names && r.choice_names[i] ? Cut(r.choice_names[i]) : x.values.back());
        }
    }
    const int n = static_cast<int>(x.values.size());
    x.current = r.current >= 0 && r.current < n ? r.current : -1;
    x.def = r.def >= 0 && r.def < n ? r.def : -1;
    x.num = r.num, x.lo = r.lo, x.hi = r.hi, x.step = r.step, x.auto_start = r.auto_start;
    if (!(x.step > 0)) x.step = 1;
    if (!(x.hi > x.lo)) x.hi = x.lo;
    for (int i = 0; i < 3; ++i) {
        x.cells[i] = Cut(r.cells[i]);
        x.cell_enabled[i] = r.cell_enabled[i] != 0;
    }
    out = std::move(x);
    return true;
}

std::string SetNumber(double n, double step) {
    char out[48];
    if (step >= 1) snprintf(out, sizeof out, "%ld", std::lround(n));
    else snprintf(out, sizeof out, "%g", std::round(n / step) * step);
    return out;
}

std::string ToggleFlip(const SetRow &r) { return r.value == "1" ? "0" : "1"; }

bool ChoiceStep(const SetRow &r, int dir, std::string &out) {
    const int n = static_cast<int>(r.values.size());
    if (n <= 0 || dir == 0) return false;
    const int cur = r.current;
    const int next = cur < 0 ? 0 : std::clamp(cur + (dir < 0 ? -1 : 1), 0, n - 1);
    if (next == cur) return false;
    out = r.values[static_cast<size_t>(next)];
    return true;
}

bool SliderAuto(const SetRow &r) { return r.Has(MKW_SETF_AUTO) && r.value.empty(); }

bool SliderStep(const SetRow &r, int dir, bool held, std::string &out) {
    if (dir == 0 || !(r.step > 0)) return false;
    dir = dir < 0 ? -1 : 1;
    const double eps = r.step * 0.01;
    if (r.Has(MKW_SETF_AUTO)) {
        const int steps = held ? 10 : 1;
        if (SliderAuto(r)) {
            if (dir < 0) return false; // left stops at automatic
            out = SetNumber(std::clamp(r.auto_start, r.lo, r.hi), r.step);
            return true;
        }
        const double v = r.num;
        double n = v + dir * r.step * steps;
        if (n < r.lo - eps) {
            if (dir < 0 && std::fabs(v - r.lo) < eps) { // left from the lowest: automatic
                out.clear();
                return true;
            }
            n = r.lo;
        } else if (n > r.hi + eps) {
            n = r.hi;
        }
        if (std::fabs(n - v) < eps) return false;
        out = SetNumber(n, r.step);
        return true;
    }
    const int steps = held && (r.hi - r.lo) > 40 * r.step ? 10 : 1;
    const double v = r.num;
    double n = std::round(v / r.step) * r.step + dir * r.step * steps;
    n = std::clamp(n, r.lo, r.hi);
    if (std::fabs(n - v) < eps) return false;
    out = SetNumber(n, r.step);
    return true;
}

bool SliderAt(const SetRow &r, double at, std::string &out) {
    if (!(r.hi > r.lo) || !(r.step > 0)) return false;
    if (r.Has(MKW_SETF_AUTO) && at < r.lo - r.step / 2) {
        if (SliderAuto(r)) return false;
        out.clear();
        return true;
    }
    double n = r.lo + std::round((at - r.lo) / r.step) * r.step;
    n = std::clamp(n, r.lo, r.hi);
    if (!SliderAuto(r) && std::fabs(n - r.num) < r.step * 0.01) return false;
    out = SetNumber(n, r.step);
    return true;
}

std::string BindCapture(int cell) { return "capture:" + std::to_string(cell); }
std::string BindClear(int cell) { return "clear:" + std::to_string(cell); }

bool SetRowLocked(const SetRow &r) { return r.Off() && (r.Has(MKW_SETF_ENV) || r.Has(MKW_SETF_DIM)); }

bool SetRowVisible(const SetRow &r) {
    if (r.kind == MKW_SET_GROUP || r.kind == MKW_SET_TEXT) return true;
    return !r.Off() || SetRowLocked(r);
}

std::vector<int> SetLayout(const std::vector<SetRow> &rows) {
    std::vector<int> out;
    const int n = static_cast<int>(rows.size());
    // something is left under a heading (up to the next one): a paragraph, or a row that shows
    auto shows = [&](int from) {
        for (int i = from; i < n && rows[static_cast<size_t>(i)].kind != MKW_SET_GROUP; ++i) {
            const SetRow &r = rows[static_cast<size_t>(i)];
            if (r.kind == MKW_SET_TEXT || (SetRowVisible(r) && r.id != kSetBindHeaderId)) return true;
        }
        return false;
    };
    auto binds_after = [&](int from) {
        for (int i = from; i < n; ++i)
            if (rows[static_cast<size_t>(i)].kind == MKW_SET_BIND && SetRowVisible(rows[static_cast<size_t>(i)])) return true;
        return false;
    };
    bool group_shown = true; // the rows before the first heading
    for (int i = 0; i < n; ++i) {
        const SetRow &r = rows[static_cast<size_t>(i)];
        if (r.kind == MKW_SET_GROUP) {
            group_shown = shows(i + 1);
            if (group_shown) out.push_back(i);
            continue;
        }
        if (!group_shown || !SetRowVisible(r)) continue;
        if (r.kind == MKW_SET_INFO && r.id == kSetBindHeaderId && !binds_after(i + 1)) continue;
        out.push_back(i);
    }
    return out;
}

bool SetRowChanged(const SetRow &r) { return IsSetting(r) && !r.Has(MKW_SETF_DEFAULT) && !r.Off(); }

std::string SetTabKey(int tab) {
    static const char *const kKeys[] = {"screen", "graphics", "sound", "controls", "general", "advanced", "hacks"};
    if (tab >= 0 && tab < static_cast<int>(sizeof kKeys / sizeof *kKeys)) return kKeys[tab];
    return "tab" + std::to_string(tab);
}

const char *SetTabIcon(int tab) {
    static const char *const kIcons[] = {"fullscreen", "star", "volume", "gamepad", "globe", "settings", "flag"};
    return tab >= 0 && tab < static_cast<int>(sizeof kIcons / sizeof *kIcons) ? kIcons[tab] : "settings";
}

} // namespace pages
