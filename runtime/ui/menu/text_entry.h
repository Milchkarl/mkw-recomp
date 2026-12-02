// The overlay's text entry (text_entry.cpp) for the software keyboard (swkbd_sdl.c): the request a guest thread waits
// on, and its two front ends on the present path. The classic menu (menu.cpp) draws a numeric keypad of Dear ImGui's
// own widgets; the native overlay (ui/overlay) takes the request and shows the UI kit's number pad or keyboard instead.
// Either is used with a controller, the mouse or the keyboard.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { TEXT_ENTRY_DIGITS = 0, TEXT_ENTRY_TEXT = 1 };   // what is asked for: digits alone (a number pad), or any text
#define TEXT_ENTRY_PROMPT_BYTES (0x101 * 3 + 1)        // a prompt of 0x100 UTF-16 units as UTF-8
#define TEXT_ENTRY_TEXT_BYTES (500 * 3 + 1)            // the software keyboard's longest text (500 units) as UTF-8

// Shows the entry and waits for the player, on the calling thread (any thread but the present path's). prompt and
// initial are UTF-8; of a request for digits only the digits of initial are kept. max_len counts characters. Returns 1
// with the text in out (UTF-8, NUL-terminated), 0 when cancelled, -1 when nothing draws it (no window, no frame
// presented within 3 s, or a request for text with no front end that has a keyboard): the caller answers otherwise.
int text_entry_ask(int kind, const char *prompt, const char *initial, int min_len, int max_len, int password, char *out,
                   size_t cap);
// The same for digits alone.
int text_entry_keypad(const char *prompt, const char *initial, int min_len, int max_len, int password, char *out,
                      size_t cap);
// 1 when the front end drawing in this run shows a keyboard for TEXT_ENTRY_TEXT (the native overlay said so with
// text_entry_native); 0: only the number pad can be drawn.
int text_entry_has_keyboard(void);

// ---- for menu.cpp, present path
int text_entry_up(void);                                   // an entry is waiting: lay out a frame, give it the input
// The classic keypad in the current ImGui frame; called when the native overlay did not draw this frame.
void text_entry_draw(float width, float height, float scale);
// 1 in the poll where it went up (menu.cpp drops stale input then)
int text_entry_opened(void);
void text_entry_test(uint64_t frame);   // MKW_KEYPAD_TEST=<frame>: asks for a code at that frame (each presented frame)

// ---- for ui/overlay, present path: the native front end
typedef struct {
    unsigned serial;                        // of this request: the answer names it
    int kind, min_len, max_len, password;
    char prompt[TEXT_ENTRY_PROMPT_BYTES];
    char text[TEXT_ENTRY_TEXT_BYTES];       // the starting text
} TextEntryAsk;
void text_entry_native(int on);             // the native overlay draws (1) or cannot (0: its fonts were not made)
// The request waiting, copied into ask: 1, and it counts as drawn from now on; 0 when none waits.
int text_entry_pending(TextEntryAsk *ask);
// The player's answer to request serial: confirmed 1 with the text (UTF-8), 0 cancelled. Nothing when that request is
// gone (it was withdrawn).
void text_entry_answer(unsigned serial, int confirmed, const char *text);

#ifdef __cplusplus
}
#endif
