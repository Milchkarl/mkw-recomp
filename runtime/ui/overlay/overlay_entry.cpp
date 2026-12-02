// The game's own text entry in the native overlay (overlay_entry.h): a request becomes the kit's keyboard (its number
// pad for digits), and what closes the keyboard becomes the request's answer.
#include "overlay_entry.h"

namespace overlay {

namespace {
const char *const kOwner = "ov.entry";
}

EntryAnswer Entry::Frame(kit::Ui &ui, const EntryAsk *ask) {
    EntryAnswer answer;
    if (up_ && (!ask || ask->serial != serial_)) { // withdrawn, or the game already asks something else
        ui.CloseKeyboard();
        ui.PollKeyboard(kOwner); // nobody waits for it
        up_ = false;
    }
    if (!ask) return answer;
    if (!up_) {
        kit::KeyboardSpec k;
        k.owner = kOwner;
        k.title = ask->title;
        k.text = ask->text;
        k.charset = ask->digits ? kit::Charset::Digits : kit::Charset::Any;
        k.max_length = ask->max_length;
        k.min_length = ask->min_length;
        k.password = ask->password;
        ui.OpenKeyboard(k);
        up_ = true;
        serial_ = ask->serial;
        return answer;
    }
    const kit::KeyboardResult r = ui.PollKeyboard(kOwner);
    if (r.state == kit::KeyboardResult::Open) return answer;
    // OK with the text, or cancelled (None: the keyboard went without an answer, which is no confirmation either)
    answer.done = true;
    answer.serial = serial_;
    answer.confirmed = r.state == kit::KeyboardResult::Accepted;
    if (answer.confirmed) answer.text = r.text;
    up_ = false;
    return answer;
}

} // namespace overlay
