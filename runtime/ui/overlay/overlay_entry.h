// The game's own text entry in the native overlay (overlay_entry.cpp): when the game asks for text (nn::swkbd, through
// ui/menu/text_entry.h) the overlay shows the UI kit's number pad, for a number or a code, or its keyboard, for any
// other text, in the theme of the rest of the overlay, instead of the classic menu's keypad. No SDL, no Vulkan and no
// runtime here: the host (overlay_host.cpp) hands the request in and the answer back, and a test drives it on a
// headless context.
#pragma once

#include <string>

#include "kit.h"

namespace overlay {

// What is asked, as the request of text_entry.h says it.
struct EntryAsk {
    unsigned serial = 0;   // of the request: a new one is another question
    bool digits = true;    // the number pad; false: the keyboard
    bool password = false; // the field shows dots
    int min_length = 0, max_length = 32;
    std::string title;     // the game's prompt
    std::string text;      // the starting text
};

struct EntryAnswer {
    bool done = false;      // the player answered request `serial` this frame
    unsigned serial = 0;
    bool confirmed = false; // OK; false: cancelled (B, Esc, a tap beside the sheet)
    std::string text;
};

class Entry {
  public:
    // One frame, between BeginFrame and EndFrame of a kit::Ui that draws nothing else. ask: the request waiting, null
    // when none is (one that was up is withdrawn: its sheet goes, unanswered). The answer is given once.
    EntryAnswer Frame(kit::Ui &ui, const EntryAsk *ask);
    bool Up() const { return up_; }

  private:
    bool up_ = false;     // the kit's keyboard is open for request serial_
    unsigned serial_ = 0;
};

} // namespace overlay
