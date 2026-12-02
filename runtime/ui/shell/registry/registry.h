// The UI registry (registry.c): what the pages of the runtime and of the mods' plugins registered (pages, sidebar
// entries, tabs, home items, toasts, welcome steps, questions, documents), and the build pass that turns a page's
// build callback into a flat array of descriptors for the renderer (ui/kit) to walk. Plain C, no UI library, bounded
// memory: fixed tables, one arena per pass, every limit checked where input enters. plugin/ui_ext.c is the plugins'
// way in (mkw_ui.h); the renderer and the runtime's own pages (owner UI_OWNER_CORE) call it directly.
//
// Threads: registering, removing, listing, toasts, questions, documents and notices from any thread (one lock, never
// held while a callback of a plugin's runs). ui_pass_*, ui_reg_build, ui_reg_canvas, ui_reg_event, ui_reg_activate
// and ui_reg_ask_answer are the UI thread's.
//
// Faults: build, a canvas's draw, activate and a question's answer run under plat_guard_run. A fault closes that
// owner for good (UI_OWNER_FAULTED): its registrations and pending events go, later ones are refused, one UiNotice is
// queued and its fault callback runs, guarded too. Nothing of the registry is locked or half written at that point: a
// callback writes only into its pass, which is emptied.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "mkw_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

#define UI_OWNER_ANY 0xffffffffu   // ui_reg_list: every owner's
#define UI_CORE_PREFIX "core:"     // before a page id of the runtime's own (MkwUiApi.open, a toast's page)

enum {
    UI_OWNER_CORE = 0,     // the runtime's own pages: never closed, never guarded against
    UI_OWNERS = 33,        // 0 and one per plugin slot (plugin.c MAX_PLUGINS)

    UI_ID_MAX = 64,        // with the NUL; ui_id_ok
    UI_TITLE_MAX = 128,
    UI_TEXT_MAX = 256,     // a subtitle, a toast's text, a text row's value, an event's text
    UI_STRING_MAX = 1024,  // a builder string

    UI_REGS = 384,         // every registration of every owner
    UI_OWNER_PAGES = 32, UI_OWNER_NAVS = 48, UI_OWNER_TABS = 4, UI_OWNER_HOME = 8, UI_OWNER_TOASTS = 4,
    UI_OWNER_WELCOMES = 2,
    UI_ASKS = 8, UI_OWNER_ASKS = 2,                             // questions waiting or shown (MkwUiApi.ask)
    UI_DOCS = 16, UI_OWNER_DOCS = 4, UI_DOC_MAX = 256 * 1024,   // documents, and one's bytes without the NUL

    UI_PASS_ITEMS = 512, UI_PASS_ARENA = 64 * 1024, UI_PASS_EVENTS = 32, UI_PASS_CANVASES = 8,
    UI_CHOICES = 64, UI_ACTIONS = 4, UI_ANSWERS = 4, UI_FORMAT_ARGS = 16,
    UI_CANVAS_VTX = 32768, UI_CANVAS_IDX = 98304, UI_CANVAS_CMD = 256,
    UI_EVENTS = 64, UI_NOTICES = 8, UI_NAVS = 8,
};

// 1 to 63 of letters, digits and . _ - : /
int ui_id_ok(const char *id);
// src into dst (cap bytes, NUL-terminated), cut at a whole UTF-8 character; control characters other than '\n' become
// spaces and bytes that are not UTF-8 '?'. Reads src no further than it writes. Returns the length.
size_t ui_str_copy(char *dst, size_t cap, const char *src);
// text into dst (cap bytes, NUL-terminated, cut at a whole UTF-8 character) with every {name} that is one of the n
// names (at most UI_FORMAT_ARGS are looked at) replaced by its value (NULL: nothing); a brace that opens no such name
// stays as written. Bytes are copied as they are (ui_str_copy cleans what reaches a descriptor). Returns the length.
size_t ui_str_format(char *dst, size_t cap, const char *text, const char *const *names, const char *const *values, int n);

// ---- owners
enum { UI_OWNER_CLOSED, UI_OWNER_OPEN, UI_OWNER_FAULTED };
// Opens owner (1..UI_OWNERS-1) as name (the mod, for notices); 0 when it faulted before or is out of range.
int ui_reg_owner_open(uint32_t owner, const char *name);
// Its registrations, events, questions, documents and fault callback go and later ones are refused, until it is
// opened again.
void ui_reg_owner_close(uint32_t owner);
int ui_reg_owner_state(uint32_t owner);
// The name an open owner was opened with (the mod's folder) into out: the shell finds "mod:<folder>/<page>" by it and
// names a home item's page with it. 1 when owner is open and has one, else 0 and "".
int ui_reg_owner_name(uint32_t owner, char *out, size_t cap);
void ui_reg_owner_on_fault(uint32_t owner, void (*cb)(void *user), void *user);

// ---- registrations. kind is mkw_ui.h's MKW_UI_PAGE .. MKW_UI_WELCOME; one record serves all six.
typedef struct UiReg {
    uint32_t serial;       // this registration, from set until it is removed (never reused; never 0)
    uint32_t rev;          // counts its updates
    uint32_t owner, kind;
    uint32_t variant;      // PAGE: MKW_UI_LAYOUT_*; TAB: MKW_UI_TAB_*; HOME_ITEM: MKW_UI_HOME_*; WELCOME:
                           // MKW_UI_WELCOME_* (flags)
    uint32_t flags, tone;  // MKW_UI_* flags, MKW_UI_TONE_*
    int32_t order, badge;
    float seconds;         // TOAST: how long, 0 the renderer's default
    uint32_t present;      // PAGE: MKW_UI_PRESENT_* (how it is opened: in the page's place, or as a drawer)
    uint32_t button;       // HOME_ITEM SHORTCUT: MKW_UI_BUTTON_* (NONE .. X); 0 for every other registration
    uint32_t icon_kind, icon_texture;   // PAGE: the icon of a drawer's header
    char id[UI_ID_MAX];
    char parent[UI_ID_MAX];   // NAV_ITEM: its page's id
    char page[UI_ID_MAX];     // TAB, HOME_ITEM, TOAST, WELCOME: the page of the same owner to open; "" none (a home
                              // item's and a toast's may be "core:<a page of the runtime's>")
    char icon[UI_ID_MAX];     // icon_kind NAMED: the icon's name; AVATAR: the person's name (cut at 63 bytes)
    char title[UI_TITLE_MAX]; // NAV_ITEM: its label
    char text[UI_TEXT_MAX];   // HOME_ITEM: subtitle; TOAST: text; PAGE: a drawer's subtitle (the header's right)
    // "" or a key of the owner's catalogs (mkw_ui.h MkwUiApi.text): what ui_reg_list, ui_reg_get and ui_reg_find give
    // then has title (text) in the menu language of that moment, and the title (text) set here when no catalog has
    // the key. So nothing that draws a registration knows of keys.
    char title_key[UI_ID_MAX], text_key[UI_ID_MAX];
    MkwUiBuildFn build;      // PAGE, NAV_ITEM, TAB (with page ""): ui_reg_build calls it; the renderer never does
    void (*activate)(void *user);   // HOME_ITEM, TOAST: ui_reg_activate calls it
    void *user;
} UiReg;

// Adds r, or updates the registration with its owner, kind and id (and parent, for a sidebar entry); serial and rev
// of r are ignored. Returns the serial, or 0 with *why (may be NULL) a constant English reason for the log: a bad id,
// kind or variant, a closed owner, a sidebar entry without its page, a page without build, a limit.
uint32_t ui_reg_set(const UiReg *r, const char **why);
// Removes owner's registrations with that id of kind (MKW_UI_ANY: any kind; a page takes its sidebar entries along;
// one entry is "page/entry"; MKW_UI_ASK a question, without an answer; MKW_UI_DOCUMENT a document). Returns how many
// went.
int ui_reg_remove(uint32_t owner, uint32_t kind, const char *id);
int ui_reg_remove_serial(uint32_t serial);   // a toast that was shown; 1 when it was there
// Bumped by every change of what the lists below return (a menu language that changed is one: titles with a key read
// differently; noticed here, so whoever keeps a list by this number makes it again), and by ui_reg_invalidate.
uint32_t ui_reg_version(void);
void ui_reg_invalidate(void);
// Copies the registrations of kind (owner UI_OWNER_ANY: every owner's; parent NULL: any, else the sidebar entries of
// that page) into out, by order, then owner, then age. Returns how many (at most max). HIDDEN ones are included.
int ui_reg_list(uint32_t kind, uint32_t owner, const char *parent, UiReg *out, int max);
int ui_reg_get(uint32_t serial, UiReg *out);                                          // 1 when it is there
int ui_reg_find(uint32_t owner, uint32_t kind, const char *id, UiReg *out);           // 1 found (out may be NULL)

// ---- the build pass: what the renderer reads
enum {   // UiItem.kind
    UI_ITEM_SECTION = 1,   // label
    UI_ITEM_TEXT,          // label (the paragraph), style: tone
    UI_ITEM_BUSY,          // label
    UI_ITEM_SPACER,        // h
    UI_ITEM_IMAGE,         // texture, w, h
    UI_ITEM_TOGGLE,        // id, label, desc, ivalue 0 / 1
    UI_ITEM_CHOICE,        // id, label, desc, names[n_names], ivalue the current index or -1
    UI_ITEM_RANGE,         // id, label, desc, num in lo..hi by step, fmt
    UI_ITEM_TEXT_FIELD,    // id, label, value (the text), desc (the hint), ivalue the most bytes, style: MKW_INPUT_*,
                           // lo / hi: the fewest and the most characters the keyboard accepts, fmt: its rule line
    UI_ITEM_ACTION,        // id, label, value, desc
    UI_ITEM_BUTTON,        // id, label, style: MKW_UI_BUTTON_*
    UI_ITEM_CARD,          // id, label (title), value (text), icon, style: tone
    UI_ITEM_LIST_BEGIN,    // id, value: the text of an empty list; ivalue: how many items follow
    UI_ITEM_LIST_ITEM,     // id, label (title), value (detail), desc (a second line), icon, ivalue the badge,
                           // names[n_names] the actions, style: tone, flags: UI_ITEMF_BUSY
    UI_ITEM_LIST_END,
    UI_ITEM_CANVAS,        // id, w, h (w 0: the page's width); ui_reg_canvas with this item's index draws it
    UI_ITEM_PROGRESS,      // label, value (the text at the right), num 0..1 or -1 (no end known), style: tone
    UI_ITEM_ASK,           // id, label (title), value (text), names[n_names] the answers, style: MKW_UI_BUTTON_* of the
                           // first; the answer is an UI_EV_ACTIVATE with ivalue the answer's index, -1 dismissed
    UI_ITEM_DOCUMENT,      // id: the document's (ui_reg_doc_rev / ui_reg_doc_copy with the pass's owner)
};
enum { UI_ITEMF_DISABLED = 1, UI_ITEMF_IN_LIST = 2, UI_ITEMF_BUSY = 4 };

// One descriptor. The strings are the pass's, never NULL ("" for none), valid until the pass is built again or freed.
typedef struct UiItem {
    uint16_t kind, flags;
    uint32_t style;
    const char *id, *label, *desc, *value, *fmt, *icon;   // icon: a NAMED icon's name, an AVATAR's person
    const char *const *names;
    int32_t n_names, ivalue;
    double num, lo, hi, step;
    uint32_t icon_kind, texture;   // texture: a TEXTURE's or an AVATAR's handle, an IMAGE's
    float w, h;
} UiItem;

typedef struct UiPass UiPass;   // one page's descriptors of one frame; the renderer keeps one per content it shows
UiPass *ui_pass_new(void);      // NULL without memory (about 150 KiB; a canvas adds 0.9 MiB at its first frame)
void ui_pass_free(UiPass *p);
const UiItem *ui_pass_items(const UiPass *p, int *n);
int ui_pass_dropped(const UiPass *p);       // descriptors the last build left out (a limit, a bad id): say so once
uint64_t ui_pass_build_ns(const UiPass *p); // how long the last build's callback took
uint32_t ui_pass_owner(const UiPass *p);    // whose build the pass last ran (for a document's lookup)

typedef struct UiBuildInfo {
    uint32_t host;       // MKW_UI_HOST_*
    float scale;
    int opened;          // the content came on screen with this frame
    const char *language, *profile_name;
} UiBuildInfo;
enum { UI_BUILD_FAULT = -1, UI_BUILD_GONE = 0, UI_BUILD_OK = 1 };
// Empties p, hands it the events posted for serial since its last build and runs the registration's build callback.
// GONE: no such registration or no build (p is empty); FAULT: the callback faulted, its owner is closed (p is empty).
int ui_reg_build(UiPass *p, uint32_t serial, const UiBuildInfo *info);

// What the player did with a descriptor of serial's content: the next build of serial reports it and drops it.
enum {
    UI_EV_ACTIVATE = 1,   // ivalue 0: the row, button, card or list item itself; 1 + i: a list item's action i; for
                          // an UI_ITEM_ASK: the answer's index, -1 dismissed
    UI_EV_VALUE,          // TOGGLE: ivalue 0 / 1; CHOICE: ivalue the index; RANGE: num; TEXT_FIELD: text
};
void ui_reg_event(uint32_t serial, const char *item_id, uint32_t type, int32_t ivalue, double num, const char *text);
void ui_reg_events_drop(uint32_t serial);   // the content left the screen: what was not built for is forgotten

// A canvas's frame: runs the draw callback of p's item (a UI_ITEM_CANVAS of the last build of p) for a box of
// width x height pixels and gives what it drew, checked: every index inside its list's vertices, every command inside
// its list, clips cut to the box. Coordinates are the box's (the renderer adds its place and scissors to it); texture
// handles are the plugin's and still the renderer's to resolve. out is p's until its next canvas or build.
// 1 drawn (maybe nothing), 0 not a canvas, -1 the callback faulted (as ui_reg_build).
typedef struct UiCanvasDraw {
    const MkwDrawVert *vtx;
    const uint16_t *idx;
    const MkwDrawCmd *cmd;   // vtx_offset and idx_offset are into vtx and idx above
    uint32_t n_vtx, n_idx, n_cmd;
} UiCanvasDraw;
int ui_reg_canvas(UiPass *p, int item, float width, float height, float scale, float dt, UiCanvasDraw *out);

// A home item or a toast was activated: runs its activate callback, guarded. 1 ran, 0 it has none or is gone,
// -1 it faulted. Opening UiReg.page is the caller's.
int ui_reg_activate(uint32_t serial);

// ---- questions (MkwUiApi.ask, and the address MkwUiApi.open_url could not open): a short queue the host shows one
// at a time as a modal.
enum { UI_ASK_QUESTION, UI_ASK_URL };   // URL: text is an address to show; the host words it and offers to copy it
typedef struct UiAsk {
    uint32_t token;        // this question, from ui_reg_ask until it is answered or removed (never 0, never reused)
    uint32_t owner, kind;  // UI_ASK_*
    uint32_t style;        // MKW_UI_BUTTON_* of the first answer
    int32_t n_answers;     // 1..UI_ANSWERS (URL: 0)
    char id[UI_ID_MAX];
    char title[UI_TITLE_MAX];
    char text[UI_STRING_MAX];
    char answers[UI_ANSWERS][UI_TITLE_MAX];
    void (*answer)(void *user, const char *id, int32_t answer);   // may be NULL
    void *user;
} UiAsk;
// Queues a (token ignored), or replaces the question of the same owner and id in its place. Returns the token, or 0
// with *why (may be NULL): a closed owner, a bad id, no title and no text, no answer, a limit.
uint32_t ui_reg_ask(const UiAsk *a, const char **why);
// The oldest question into out; 1 when there is one. It stays the oldest until it is answered or removed.
int ui_reg_ask_peek(UiAsk *out);
// The player's answer (an index, or -1: dismissed): the question goes and its callback runs, guarded. 1 ran, 0 the
// question is gone or has no callback, -1 the callback faulted (its owner is closed as for any fault).
int ui_reg_ask_answer(uint32_t token, int32_t answer);

// ---- documents (MkwUiApi.document_set): long text an owner keeps by id for its pages' UI_ITEM_DOCUMENT.
// Sets (or replaces) owner's document id with len bytes of utf8, sanitised as ui_str_copy does and cut at UI_DOC_MAX;
// utf8 NULL removes it. 1 done, 0 with *why (may be NULL).
int ui_reg_doc_set(uint32_t owner, const char *id, const char *utf8, size_t len, const char **why);
// Counts the document's changes: 0 when owner has none with that id, else a number that differs after every set.
uint32_t ui_reg_doc_rev(uint32_t owner, const char *id);
// A copy of its text (NUL-terminated, the caller's to free), with its revision; NULL when there is none.
char *ui_reg_doc_copy(uint32_t owner, const char *id, uint32_t *rev);

// ---- from the registry to the shell
// A page an owner asked to show (MkwUiApi.open; id "": back; "core:<page>": a page of the runtime's own, which the
// host routes or ignores). 1 when one was waiting.
int ui_reg_nav_request(uint32_t owner, const char *page_id);
int ui_reg_nav_take(uint32_t *owner, char id[UI_ID_MAX]);
enum { UI_NOTICE_FAULT = 1, UI_NOTICE_DECLINED };
typedef struct UiNotice {
    uint32_t owner, kind;      // FAULT: a callback faulted; DECLINED: mkw_ui_init said no or faulted
    char mod[UI_ID_MAX];
    char detail[160];          // for the log's reader, English: what faulted and where
} UiNotice;
void ui_reg_notice(uint32_t owner, uint32_t kind, const char *detail);
int ui_reg_notice_take(UiNotice *out);   // the oldest one not shown yet; 1 when there was one

// ---- what the host provides (each may stay unset: then textures are refused, keys have no text, nothing is logged)
void ui_reg_set_log(void (*line)(const char *text));
void ui_reg_set_wake(void (*wake)(void));                       // ui_reg_invalidate: draw a frame soon
void ui_reg_set_i18n(const char *(*text)(const char *key));     // the catalog of the runtime's own chrome
const char *ui_reg_i18n(const char *key);
// The mods' own catalogs (plugin/ui_ext.c over plugin/mod_text.c): text gives owner's text for key in the menu
// language, NULL when it has none, a pointer that stays valid while the owner is open; language gives the menu
// language, the same pointer for as long as it is the same language (menu_lang). Either may be NULL.
void ui_reg_set_mod_text(const char *(*text)(uint32_t owner, const char *key), const char *(*language)(void));
const char *ui_reg_mod_text(uint32_t owner, const char *key);   // NULL: none, or no catalogs were set
typedef struct UiTextures {
    uint32_t (*create)(int width, int height, const uint8_t *rgba, int row_bytes, int flags);
    int (*update)(uint32_t texture, const uint8_t *rgba, int row_bytes);
    void (*destroy)(uint32_t texture);
} UiTextures;
void ui_reg_set_textures(const UiTextures *t);   // copied; NULL: none
const UiTextures *ui_reg_textures(void);         // never NULL; entries may be
void ui_reg_set_guard(int on);                   // 0: callbacks run unguarded, to see a plugin's fault where it happens

#ifdef __cplusplus
}
#endif
