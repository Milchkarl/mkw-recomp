// The settings rows of the native Settings page, without any drawing (settings_rows.cpp): a row of the settings
// recorder (ui/menu/option_rows.h OptSink, plugin/mkw_plugin.h MkwSettingRow) copied into strings of its own, what a
// press on it sends back with the semantics of the runtime's own menu (ui/menu/option_rows.cpp: opt_choice_list,
// opt_slider, opt_slider_auto), and which rows a page shows (the launcher hides a setting that depends on another one
// instead of greying it). No UI library, no cfg, no OS: the tests check the same stepping and cascades the page uses.
//
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/settings.h, commit 77bbef6), released under MIT
// in this repo by its author. New here: the visibility rules and the list of what a page lays out.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "mkw_plugin.h"

namespace pages {

struct SetRow {
    uint32_t kind = 0, flags = 0; // MKW_SET_*, MKW_SETF_*
    int capture_cell = -1;
    std::string id, label, desc, note, value, value_text, fmt;
    std::vector<std::string> values, names; // CHOICE
    int current = -1, def = -1;
    double num = 0, lo = 0, hi = 0, step = 1, auto_start = 0; // SLIDER
    std::string cells[3];                                    // BIND
    bool cell_enabled[3] = {false, false, false};

    bool Has(uint32_t f) const { return (flags & f) != 0; }
    bool Off() const { return Has(MKW_SETF_DISABLED); }
};

constexpr size_t kMaxSetRows = 400;  // of one tab (Controls with its bindings is the longest, about 80)
constexpr size_t kMaxSetChoices = 128; // of one choice (window sizes, graphics cards, languages)
constexpr size_t kMaxSetText = 1024; // of one string of a row, in bytes

// The recorder's row in strings of its own, cut at whole UTF-8 characters. false: not a row.
bool CopySetRow(const MkwSettingRow *given, SetRow &out);

// A slider's number as the runtime writes it to mkw.ini: whole for a step of 1 or more, else "%g" on the step.
std::string SetNumber(double n, double step);
// TOGGLE: the switch's other state (value "1" is on).
std::string ToggleFlip(const SetRow &r);
// CHOICE, left (-1) or right (+1): the neighbour, stopping at the ends; a value not in the list goes to the first.
// false: nothing changes.
bool ChoiceStep(const SetRow &r, int dir, std::string &out);
// The slider is at its automatic value (below lo).
bool SliderAuto(const SetRow &r);
// SLIDER, left (-1) or right (+1); held: the direction has been held over a second (ten steps at a time: always with
// an automatic value, else only over a range of more than 40 steps). "" is the automatic value. false: no change.
bool SliderStep(const SetRow &r, int dir, bool held, std::string &out);
// The value a pointer put the thumb on (`at`, in lo - step .. hi for a slider with an automatic value, where anything
// below lo - step / 2 is automatic; else lo .. hi), on the step. false: the same value.
bool SliderAt(const SetRow &r, double at, std::string &out);
// BIND: what a press on a cell sends.
std::string BindCapture(int cell);
std::string BindClear(int cell);

// The Advanced tab's "Reset all settings to defaults": its "press" is refused, the page asks and resets itself.
extern const char *const kSetResetId;
// INFO: the binding rows' column titles (cells 0..2), not a row.
extern const char *const kSetBindHeaderId;

// ---- what a page shows
// A row the environment fixed, or one of a tab drawn dim (Advanced, Hacks: the hacks an online mod locked, a Vulkan
// layer that is not installed): shown greyed with its reason. A greyed row of the players' tabs depends on another
// setting of the page (the HDR rows while HDR is off, FSR's sharpness with another upscaler): hidden until it applies,
// as the launcher's game settings (VisibleWhen) do.
bool SetRowLocked(const SetRow &r);
bool SetRowVisible(const SetRow &r);
// The indexes of the rows to lay out, in order: the visible ones, without a group heading that has no row left under
// it and without the column titles of binding rows that are not there.
std::vector<int> SetLayout(const std::vector<SetRow> &rows);
// The value is not the default's: the accent dot before the label. Never for what is not a setting.
bool SetRowChanged(const SetRow &r);

// A stable key for a core tab of the recorder (0 "screen", 1 "graphics", 2 "sound", 3 "controls", 4 "general",
// 5 "advanced", 6 "hacks"; a tab a later runtime appends: "tab7"...), its page id being "settings/<key>", and the
// kit's icon for it.
std::string SetTabKey(int tab);
const char *SetTabIcon(int tab);

} // namespace pages
