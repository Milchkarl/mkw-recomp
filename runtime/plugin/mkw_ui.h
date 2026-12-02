// mkw-recomp plugin extension "ui", version 1: a mod's pages, tabs, home-screen items and toasts, drawn by the runtime
// in its own look. A plugin includes this header instead of mkw_plugin.h (it brings it along) and links against
// nothing of mkw-recomp.
//
// How a plugin gets the table (MkwUiApi):
//   - in the game: mkw_ui_get(api) from mkw_plugin_init or later, which asks MkwPluginApi.extension("ui", 1). A named
//     extension and not a new MKW_PLUGIN_API_VERSION, so this surface does not depend on the API's number;
//   - in both processes: the optional export mkw_ui_init below. The start screen is its own process, before any game:
//     mkw_plugin_init is not called there and no game entry exists, which is why the export gets MkwUiApi and not
//     MkwPluginApi (most of that table could only be NULL there). The start screen loads the library of a mod the
//     player has enabled only when its file exports mkw_ui_init; in the game it is called after mkw_plugin_init
//     returned 0, with the same table extension("ui", 1) gives.
//
// Declarative: the plugin registers pages, tabs and items by id, and each page has a build callback that only appends
// descriptors (rows, buttons, lists, cards, text, images, a canvas) through MkwUiBuilder. The runtime lays them out
// and draws them with its theme, focus, controller, touch and DPI handling; no UI library object crosses the boundary.
// What the player did comes back by id in the next build: a row function returns 1 and updates the value it was
// given, was_activated(id) says a button was pressed. One frame later than an immediate-mode widget would say it,
// and for that: nothing of the plugin runs while the runtime draws, a build that faults leaves nothing half open, and
// the plugin needs no callback per widget whose user pointer could outlive what it points to.
//
// Threads: every MkwUiApi entry may be called from any thread, at any time after the table was handed out; the
// runtime copies every string before the call returns. build, a canvas's draw, activate and a question's answer run
// on the runtime's UI thread (the start screen's, the present thread in the game): they must not wait, and they run
// no guest code.
//
// Faults: every callback of a plugin runs guarded (platform.h plat_guard_run). An access violation, an illegal
// instruction or a division by zero inside one ends that callback, removes everything the plugin registered, refuses
// what it registers afterwards until the next start, tells the player once and calls on_fault's callback. Not covered,
// as for an overlay drawing (mkw_plugin.h overlay_on_fault): a stack overflow, a wait that never ends, a C++ exception
// that leaves the callback, memory spoiled before the fault, and the plugin's own threads.
//
// Text is UTF-8. Sizes (spacer, image, canvas) are in units of a picture 1080 lines high: the runtime scales them
// (MkwUiBuilder.scale).
//
// The look is the runtime's and will change: what a descriptor names is what it means (a heading, a toggle, a dock
// entry, a drawer, a tone), not how it is drawn. Widths, the home's tiles, the dock, the hint bar's buttons and the
// sizes quoted below describe today's look; a later one may place and size them otherwise and keeps every entry of
// version 1 working. A plugin that needs exact pixels draws them in a canvas.
//
// Languages: a mod ships its texts as catalogs and the runtime picks the text, so no table of translations is
// compiled into a plugin and a translator edits a file. (Added within version 1: MKW_UI_HAS(ui, MkwUiApi, text).)
//   - the files: <mod folder>/i18n/<lang>.json beside mod.json and plugin/, one per language, <lang> spelled exactly
//     as the runtime's menu languages: en ja fr de it es nl pt pt-BR ru zh-Hans zh-Hant ko es-419 ca gl eu pl tr uk th
//     vi id ar hi (pt is Portugal's Portuguese, es Spain's Spanish, es-419 Latin America's). A file of another name
//     is never read;
//   - a file: one flat JSON object of strings, UTF-8 (a byte order mark is accepted), the usual JSON escapes:
//         { "ghosts.title": "Ghosts", "ghosts.saved": "{n} saved" }
//     A key is 1 to 63 of letters, digits and . _ - : / (an id's rule). A text is up to 4095 bytes; "" means "not
//     translated". A file is at most 1 MiB and 8192 entries, and the files of one mod the runtime holds at once (the
//     languages the player went through since the plugin's UI opened) 4 MiB. gettext .po is not read: the runtime's
//     own .po files are compiled into it by its build and it has no parser for them, and one bounded format means one
//     set of rules; a .po turns into such a file with a few lines of script;
//   - which text: the menu language of the moment a text is asked for (it follows the player changing it in the
//     start screen or in the game, with nothing for the plugin to do), then that language's base when its code has
//     a region or a script ("pt-BR" -> pt.json, "es-419" -> es.json, "zh-Hant" -> zh.json), then en.json, then the
//     fallback the plugin passes: keep the English there, or in en.json and pass NULL or the key;
//   - when: a file is read the first time a text is asked for in its language, once per opening of the plugin's UI
//     (so a file edited on disk shows after the mod was turned off and on, or at the next start). A file that is not
//     such an object (the log names the line), too large, or unreadable is ignored as a whole and logged once; an
//     entry that breaks a rule above is left out, counted in one log line;
//   - where a key goes: MkwUiApi.text and format from any thread, MkwUiBuilder.tr and trf in a build, and the
//     *_key field of a page, a sidebar entry, a tab and a home item, whose title the runtime then reads again in
//     every language it draws in. No function reads a key out of an ordinary text: there is no "@key" inside a
//     string, so what a player typed is never looked up. A toast and a question are worded when they are sent:
//     pass them text's or format's result;
//   - {name} in a text is a place for a value (format, trf). Plurals are the mod's: two keys ("ghosts.one",
//     "ghosts.other") and its own choice between them;
//   - Arabic and Hindi: the runtime shapes no text while it draws. Its own ar and hi texts are prepared by its build
//     (Arabic letters already joined, as Arabic Presentation Forms-B; each Devanagari syllable as one character of
//     its font: tools/i18n/arabic.py, devanagari.py). An ar.json or hi.json written in plain Unicode is read and
//     looked up like any other but drawn letter by letter, unjoined: prepare it the same way, or leave it out and
//     those players read en.json.
// i18n(ctx, key) is something else: the runtime's own text for a key of its catalog ("back", "ok"...), where a plugin
// wants the exact wording of the runtime. MkwUiApi.language names the menu language for what a catalog cannot do.
//
// Limits (a call past one is refused and logged, never fatal): ids 1 to 63 of letters, digits and . _ - : /; a
// title 127 bytes, a subtitle or toast text 255, a builder string 1023 (longer text is cut at a character). Per
// plugin 32 pages, 48 sidebar entries, 4 tabs, 8 home items, 4 toasts shown at once (a fifth replaces the oldest),
// 2 welcome steps, 2 questions waiting (MkwUiApi.ask) and 4 documents of 256 KiB each. Per build 512 descriptors and
// 64 KiB of text, 64 choices in a row, 4 actions in a list item, 4 answers to a question, 8 canvases; a canvas 32768
// vertices, 98304 indices and 256 commands per frame. A catalog's limits are under "Languages" above; format and trf
// look at 16 names and give at most 1023 bytes (trf) or what the plugin's buffer holds (format).
//
// Growing: the two tables and every struct carry their size and only grow at their end. Everything below the line
// "added within version 1" of a table came after the first runtime with this header was built: test it with
// MKW_UI_HAS before calling it when the plugin must also run on that first runtime.
#ifndef MKW_UI_H
#define MKW_UI_H

#include "mkw_plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MKW_UI_EXT_NAME "ui"
#define MKW_UI_VERSION 1

// 1 when the runtime's table (a const MkwUiApi * or a const MkwUiBuilder *) has the entry: its size reaches it.
// MKW_UI_HAS(ui, MkwUiApi, data_dir), MKW_UI_HAS(b, MkwUiBuilder, ask).
#define MKW_UI_HAS(table, type, entry) ((table)->size >= offsetof(type, entry) + sizeof((table)->entry))

enum { MKW_UI_HOST_LAUNCHER = 1, MKW_UI_HOST_GAME = 2 };   // MkwUiApi.host: the start screen's process, the game's

enum {   // what a registration is: MkwUiApi.remove's kind
    MKW_UI_ANY,         // remove: whatever has the id
    MKW_UI_PAGE,
    MKW_UI_NAV_ITEM,    // id "page/entry" for remove
    MKW_UI_TAB,
    MKW_UI_HOME_ITEM,
    MKW_UI_TOAST,
    MKW_UI_WELCOME,     // MkwUiApi.welcome
    MKW_UI_ASK,         // MkwUiApi.ask: a question still waiting or shown goes without an answer
    MKW_UI_DOCUMENT,    // MkwUiApi.document_set
};

enum { MKW_UI_TONE_NORMAL, MKW_UI_TONE_DIM, MKW_UI_TONE_INFO, MKW_UI_TONE_OK, MKW_UI_TONE_WARN, MKW_UI_TONE_ERROR };

enum {   // flags of a registration
    MKW_UI_DISABLED = 1,   // shown greyed out, not activated
    MKW_UI_BUSY = 2,       // shown with the runtime's spinner
    MKW_UI_HIDDEN = 4,     // registered but not shown: cheaper to flip than remove and register again
};

// An icon, wherever one is taken (a sidebar entry, a tab, a home item, a toast, a card, a list item):
//   NAMED    an icon of the runtime's set by name ("people", "gear"...); an unknown name draws no icon;
//   TEXTURE  texture_create's handle, drawn square with slightly rounded corners;
//   AVATAR   a person: a disc in a colour picked from name with name's first letter on it, and texture (when it is
//            not 0 and still alive) drawn round over the disc. name NULL or "": a plain disc.
// A texture the runtime cannot resolve (destroyed, not uploaded yet) draws as if it were 0.
enum { MKW_UI_ICON_NONE, MKW_UI_ICON_NAMED, MKW_UI_ICON_TEXTURE, MKW_UI_ICON_AVATAR };
typedef struct MkwUiIcon {
    uint32_t kind;        // MKW_UI_ICON_*
    uint32_t texture;     // TEXTURE, AVATAR: texture_create's handle
    const char *name;     // NAMED: the icon's name; AVATAR: the person's name
} MkwUiIcon;

enum { MKW_UI_BADGE_NONE = 0, MKW_UI_BADGE_DOT = -1 };   // a badge: a count above 0, a dot, or none

struct MkwUiBuilder;
typedef void (*MkwUiBuildFn)(const struct MkwUiBuilder *b, void *user);

// ---- registrations. Each starts with size (sizeof of the plugin's struct: the runtime reads what is below it) and is
// set again with the same id to change it (a badge's count, a title, HIDDEN): the runtime keeps a copy.

enum {
    MKW_UI_LAYOUT_CONTENT = 1,           // one scrolling column: build's descriptors
    MKW_UI_LAYOUT_SIDEBAR_CONTENT = 2,   // [sidebar | content]: the page's nav items on the left, the selected one's
                                         // descriptors on the right; build may be NULL
};
// How a page comes on screen when the runtime opens it (MkwUiApi.open, a home item, a shortcut, a toast, a welcome
// step, Mods > the mod > Options), set by the page itself and not by whoever opens it. Added within version 1: a
// runtime from before it opens every page as PAGE, so a DRAWER page must also read well full width.
//   PAGE    over the page shown, full width, under the runtime's header with the title, Back to the page under it
//           (in the game: over the overlay's tab, its title where the tab's content starts);
//   DRAWER  a panel from the right over whatever is on screen (the home, a page; in the game the overlay's tab or the
//           page over it), which stays drawn, dimmed, beside it: a header (icon, title, and subtitle muted at its
//           right: "5 of 8 saved"), a rule, the content scrolling under it and the panel's own hints at its bottom
//           (Back, OK). While it is open it has the focus and every button and the pointer: what is under it takes no
//           input. Back (B, Esc, a click beside the panel) closes it and gives the focus back to what is under it,
//           where it was; so does MkwUiApi.open(ctx, NULL). One drawer at a time: a DRAWER page opened while one is up
//           takes its place, and a PAGE opened from a drawer (a button of it naming "core:settings") closes the
//           drawer first. The content is drawn by the same widgets as a full page, in a narrower column (a panel
//           760 units wide, its column about 650, of a picture 1080 lines high): a CONTENT page's build in one
//           scrolling column; a SIDEBAR_CONTENT page shows no sidebar there, only its own build and then its first
//           entry that is not HIDDEN. The page is read again from the registry each frame, so registering it again
//           changes its header at once (a subtitle's count).
enum { MKW_UI_PRESENT_PAGE = 0, MKW_UI_PRESENT_DRAWER = 1 };

// A page: the mod's Options page (the runtime opens the plugin's page with the id "options" from Mods > the mod >
// Options), a tab's content, or a page another one opens (MkwUiApi.open). An id must not start with "core:".
typedef struct MkwUiPage {
    uint32_t size, layout;      // MKW_UI_LAYOUT_*
    const char *id, *title;
    MkwUiBuildFn build;         // CONTENT: the page. SIDEBAR_CONTENT: optional, drawn above the selected entry's
    void *user;
    uint32_t flags, pad;        // MKW_UI_*
    // ---- added within version 1 (read when size reaches it)
    const char *title_key;      // NULL, or the key of the title in the mod's catalogs (see "Languages"): the runtime
                                // shows that text in the menu language of each frame, and title when no catalog has it
    // ---- added within version 1, later (read when size reaches present; a smaller struct is a PAGE)
    uint32_t present;           // MKW_UI_PRESENT_*: how MkwUiApi.open, a home item, a shortcut or a toast shows it.
                                // Another value is refused. A tab's page is drawn in its tab whatever this says
    uint32_t pad2;
    MkwUiIcon icon;             // DRAWER: the icon before the title in its header (NONE: the runtime's own)
    const char *subtitle, *subtitle_key;   // DRAWER: the muted text at the header's right ("5 of 8 saved"), at most
                                           // 255 bytes; subtitle_key as title_key, for subtitle. NULL: none
} MkwUiPage;

// An entry of a SIDEBAR_CONTENT page's sidebar, with the content shown while it is selected. The page must be
// registered first (else the entry is refused) and goes with its entries when it is removed. Entries are shown only
// by a SIDEBAR_CONTENT page: those of a CONTENT page are accepted and kept (the page may change its layout by being
// registered again) but not drawn.
typedef struct MkwUiNavItem {
    uint32_t size, flags;       // MKW_UI_*
    const char *page;           // the page's id
    const char *id, *label;     // id: unique in its page
    MkwUiIcon icon;
    int32_t badge, order;       // order: ascending among the page's entries; equal ones in registration order
    MkwUiBuildFn build;
    void *user;
    // ---- added within version 1
    const char *label_key;      // as MkwUiPage.title_key, for label
} MkwUiNavItem;

enum { MKW_UI_TAB_OVERLAY = 1 };   // MkwUiTab.where: the in-game overlay's tab row (0 means the same)
// A tab ("Replays"). Its content is a page of the plugin's (page) or, with page NULL, build's descriptors in a
// CONTENT layout. The page may be of either layout (a SIDEBAR_CONTENT page shows its sidebar inside the tab) and may
// be registered after the tab: until it is there the tab shows nothing.
typedef struct MkwUiTab {
    uint32_t size, where;       // MKW_UI_TAB_*
    const char *id, *title;
    MkwUiIcon icon;
    int32_t badge, order;       // order: among the mods' tabs; the runtime's own tabs keep their places
    uint32_t flags, pad;
    const char *page;
    MkwUiBuildFn build;
    void *user;
    // ---- added within version 1
    const char *title_key;      // as MkwUiPage.title_key; a tab needs title or title_key
} MkwUiTab;

enum { MKW_UI_HOME_DOCK = 1, MKW_UI_HOME_CARD = 2, MKW_UI_HOME_SIDEBAR = 3, MKW_UI_HOME_SHORTCUT = 4 };
// A controller button a SHORTCUT home item answers to. Not the style of a button (MKW_UI_BUTTON_NORMAL ...), whose
// enum shares the prefix. On a keyboard: Y is F and X is X, the keys the runtime's own hints name for those buttons.
enum { MKW_UI_BUTTON_NONE = 0, MKW_UI_BUTTON_Y = 1, MKW_UI_BUTTON_X = 2 };
// Something on the home screen: an icon in the dock, a card, an entry of the side panel ("Replays" with a count), or
// a shortcut (added within version 1: a runtime from before it refuses that kind, so register a DOCK item instead
// when home_item returns 0 for it).
// Activated, the runtime opens page (a page of the plugin's, shown as that page's MkwUiPage.present says: a DRAWER
// page as the drawer over the home) when it is set, then calls activate when it is set.
// The badge: each shows the count (99+ past 99) or the dot.
// A CARD shows as a chip of the top bar, before the SIDEBAR entries (its subtitle is not drawn there): the home's tiles
// are always the runtime's three (Play, Get Mods, Game files).
// A SHORTCUT is a hint of the home screen's hint bar at the bottom: button's glyph (as the controller in use draws it,
// or the key on a keyboard), the title and the badge, at the left of the runtime's own hints (Back, OK), in order.
// Pressing that button on the home screen while nothing is over it (no page, drawer, question or keyboard), or a
// click or a tap on the hint, activates it as any home item. The runtime uses neither Y nor X on its home screen.
// Of two shortcuts with the same button the first in order has it; the other is shown without a glyph and is
// activated only by a click or a tap. button NONE: the same, a hint for the pointer only. DISABLED: shown, not
// activated. A shortcut needs a title (or title_key); its icon, subtitle and tone are not shown. The in-game overlay
// has no home screen: it shows no home item.
typedef struct MkwUiHomeItem {
    uint32_t size, kind;        // MKW_UI_HOME_*
    const char *id, *title, *subtitle;
    MkwUiIcon icon;
    int32_t badge, order;
    uint32_t flags, tone;       // MKW_UI_*; MKW_UI_TONE_* of the badge and the subtitle
    const char *page;
    void (*activate)(void *user);
    void *user;
    // ---- added within version 1
    const char *title_key, *subtitle_key;   // as MkwUiPage.title_key, for title and for subtitle
    // ---- added within version 1, later (read when size reaches it; a smaller struct has none)
    uint32_t button;            // SHORTCUT: MKW_UI_BUTTON_*; another value is refused. The other kinds: not read
} MkwUiHomeItem;

// A toast. One with the id of a toast still shown replaces it in place (a download's progress, an item that changed);
// id NULL: every call is a new toast. The runtime removes it after seconds (0: its default).
// A toast with page or activate can be pressed while its card shows: a tap or a click on the card, or the button the
// card names (View / Select / -, F2 on a keyboard). Pressed, the card goes, the runtime opens page (a page of the
// plugin's, or "core:..." as MkwUiApi.open) when it is set, then calls activate when it is set; a toast that timed
// out or was removed (MkwUiApi.remove) is not pressed any more. In the game the controller and the pointer are the
// game's while the overlay is closed: a toast is then only shown, and can be pressed once the player opened the
// overlay while its card is still there (give such a toast the seconds for that).
typedef struct MkwUiToast {
    uint32_t size, tone;        // MKW_UI_TONE_*
    const char *id, *title, *text;
    MkwUiIcon icon;
    float seconds;
    uint32_t pad;
    const char *page;           // pressed: as a home item
    void (*activate)(void *user);
    void *user;
} MkwUiToast;

// A step of the start screen's welcome: a page of the plugin's the start screen opens by itself, for what must be
// settled before the player plays (a consent, a sign-in). Register it in mkw_ui_init: the start screen decides what
// it shows first right after that call. While the step is not DONE:
//   - REQUIRED: the start screen opens page over the home at every start (once the game files are set up) and
//     whenever the player presses Play, instead of starting the game; a start that would skip the start screen
//     (Steam's Big Picture, MKW_START_SCREEN) shows it. The player can always leave the page (Back) and reach the rest
//     of the start screen, the Mods page included: only Play waits;
//   - not REQUIRED: the start screen opens page over the home once per player profile (the runtime remembers that it
//     did, in the mod's settings file under the key "mkw.welcome.<id>"), and never holds Play.
// The plugin says when the step is done by setting it again with DONE (or removing it): the runtime keeps no answer
// of its own, so the plugin decides per player (MkwUiBuilder.profile_name, setting_get) and may take DONE back (a
// server asked for the consent again). Steps are shown in order, one at a time; the page stays open when its step
// becomes DONE: close it with MkwUiApi.open(ctx, NULL). In the game a welcome is kept and not shown.
enum { MKW_UI_WELCOME_REQUIRED = 1, MKW_UI_WELCOME_DONE = 2 };
typedef struct MkwUiWelcome {
    uint32_t size, flags;       // MKW_UI_WELCOME_*
    const char *id;
    const char *page;           // the page of the plugin's to show; it may be registered after the step
    int32_t order;              // ascending among every mod's steps
    uint32_t pad;
} MkwUiWelcome;

// A question asked from any thread, over whatever the player is looking at (a modal card): title, text, 1 to 4
// answers as buttons and the runtime's Cancel under them. answer(user, id, i) runs once on the UI thread, guarded: i
// is the answer's index, or -1 when the player dismissed the question (Cancel, Back). One question shows at a time;
// asked again with the id of one still waiting or shown, it replaces that one. It goes without an answer when the
// plugin removes it (MkwUiApi.remove, MKW_UI_ASK), when its UI closes and when the host ends. In the game it shows
// while the overlay is open and waits while it is closed. For a question that belongs to a page prefer
// MkwUiBuilder.ask, which needs no callback.
typedef struct MkwUiAsk {
    uint32_t size, style;       // MKW_UI_BUTTON_* of the first answer (DANGER for "Delete")
    const char *id, *title, *text;
    const char *const *answers;
    uint32_t n_answers, pad;
    void (*answer)(void *user, const char *id, int32_t answer);
    void *user;
} MkwUiAsk;

// ---- a canvas: a box of a page the plugin fills with its own triangles (a camera picture, a chart), for what the
// descriptors cannot say. draw runs each frame the box is on screen, guarded as every callback.
typedef struct MkwUiCanvas {
    uint32_t size;
    float width, height;    // the box, in pixels; the origin is its top left
    float scale;            // the runtime's UI scale: 1 at 1080 lines
    float dt;               // seconds since this canvas's last frame, 0.0001 to 0.1
    // Draws the lists in order (MkwOverlay.triangles's layout and rules: the runtime copies them before it returns, a
    // command that reaches outside its list or names no texture of the plugin's is left out). Coordinates are the
    // box's; nothing is drawn outside it whatever a command's clip says.
    void (*triangles)(const struct MkwUiCanvas *c, const MkwDrawList *lists, int n);
} MkwUiCanvas;
typedef void (*MkwUiDrawFn)(const MkwUiCanvas *c, void *user);

enum { MKW_UI_BUTTON_NORMAL, MKW_UI_BUTTON_PRIMARY, MKW_UI_BUTTON_DANGER };   // button's style

// More flags of a text row, beside mkw_plugin.h's MKW_INPUT_PASSWORD (1) and MKW_INPUT_DIGITS (2): what the
// on-screen keyboard offers and what the runtime lets into the plugin's buffer.
enum {
    MKW_INPUT_NAME = 4,   // a name: A-Z a-z 0-9 _ -
    MKW_INPUT_CODE = 8,   // a code: A-Z 0-9, letters typed in lower case become capitals
};

// The rules of row_text2's field, beyond its flags.
typedef struct MkwUiTextRule {
    uint32_t size, flags;       // MKW_INPUT_*
    int32_t min_chars;          // the keyboard's OK waits for this many characters; 0: none (an empty text is always
                                // accepted when min_chars is 0)
    int32_t max_chars;          // the keyboard takes no more; 0: as many as buf holds
    const char *rule;           // a line the keyboard shows beside the title ("3 to 16 letters, digits, _ and -")
} MkwUiTextRule;

// An item of a list for list_item2: what list_item takes, plus a second line, a tone and flags.
typedef struct MkwUiListItem {
    uint32_t size, flags;       // MKW_UI_DISABLED, MKW_UI_BUSY (the runtime's spinner in the icon's place)
    const char *id, *title;
    const char *detail;         // at the right ("Saved", "1:02.3")
    const char *subtitle;       // a second line under the title, muted; NULL: none
    MkwUiIcon icon;             // AVATAR for a person
    int32_t badge;
    uint32_t tone;              // MKW_UI_TONE_* of detail, and of the state dot on the icon (NORMAL: no dot, detail
                                // in the runtime's usual colour; DIM: no dot, detail muted)
    const char *const *actions;
    int32_t n_actions;
    uint32_t pad;
} MkwUiListItem;

// ---- the builder: what build gets. Valid during that call only, on its thread; every entry takes b back. The calls
// are the page top to bottom. An id names a descriptor for the player's input: unique within one build (list items
// too), stable between builds. A row function returns 1 in the build after the player changed its row and has then
// written the new value where the plugin's current one was; the plugin stores it (MkwUiApi.setting_set) or acts on it.
typedef struct MkwUiBuilder {
    uint32_t size;          // sizeof(MkwUiBuilder) of the runtime: an entry is there when its offset is below size
    uint32_t host;          // MKW_UI_HOST_*
    float scale;            // the UI scale: 1 at 1080 lines (the runtime applies it; here for a canvas's textures)
    int32_t opened;         // 1 in the first build after the page, tab or entry came on screen, else 0
    const char *language;       // the menu language now ("en", "pt-BR"...)
    const char *profile_name;   // the player now (the start screen's Profiles page may change it between builds)

    // -- text and layout
    void (*section)(const struct MkwUiBuilder *b, const char *title);            // a group heading
    void (*text)(const struct MkwUiBuilder *b, uint32_t tone, const char *text); // a paragraph, wrapped; '\n' breaks
    void (*busy)(const struct MkwUiBuilder *b, const char *text);                // the runtime's spinner and text
    void (*spacer)(const struct MkwUiBuilder *b, float height);
    void (*image)(const struct MkwUiBuilder *b, uint32_t texture, float width, float height);
    // on != 0: what follows is greyed out and inert, until disabled(b, 0) or the build's end. Not nested.
    void (*disabled)(const struct MkwUiBuilder *b, int on);

    // -- rows: label left, value right, desc (may be NULL) in the description pane
    int (*row_toggle)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *desc, int *on);
    // One of n names (1 to 64); *current its index (out of range: none shown).
    int (*row_choice)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *desc,
                      const char *const *names, int n, int *current);
    // *value in lo..hi by step, shown with fmt (printf with one double conversion, "%.0f %%"; NULL: "%g").
    int (*row_range)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *desc, double lo,
                     double hi, double step, const char *fmt, double *value);
    // A one-line text: buf (cap bytes with the NUL, at most 256) holds the current text and gets the player's when
    // they leave the field. flags: MKW_INPUT_* (PASSWORD, DIGITS, NAME, CODE). hint shows while it is empty. The
    // keyboard takes cap - 1 characters at most, and what does not fit buf's bytes is cut at a whole character.
    int (*row_text)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *buf,
                    int cap, uint32_t flags);
    // A row that does something: value (may be NULL) is shown at its right ("Signed in as ..."). 1: pressed.
    int (*row_action)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *value,
                      const char *desc);

    // -- other widgets
    int (*button)(const struct MkwUiBuilder *b, const char *id, const char *label, uint32_t style);   // 1: pressed
    // A card: title, text, an icon (may be NULL), coloured by tone. 1: pressed.
    int (*card)(const struct MkwUiBuilder *b, const char *id, const char *title, const char *text,
                const MkwUiIcon *icon, uint32_t tone);
    // A list (ghosts, replays, saves): list_item calls between the two. empty_text shows when there is none.
    // list_item returns 0, 1 when the item itself was pressed, 2 + i when its action i (0 to 3) was. Not nested.
    void (*list_begin)(const struct MkwUiBuilder *b, const char *id, const char *empty_text);
    int (*list_item)(const struct MkwUiBuilder *b, const char *id, const char *title, const char *detail,
                     const MkwUiIcon *icon, int32_t badge, const char *const *actions, int n_actions);
    void (*list_end)(const struct MkwUiBuilder *b);
    // The box of MkwUiCanvas above, width x height units (width 0: the page's width).
    void (*canvas)(const struct MkwUiBuilder *b, const char *id, float width, float height, MkwUiDrawFn draw,
                   void *user);
    // 1 when the descriptor with this id was pressed since the last build (what button and row_action return).
    int (*was_activated)(const struct MkwUiBuilder *b, const char *id);

    // ---- added within version 1 (MKW_UI_HAS(b, MkwUiBuilder, entry))
    // list_item with MkwUiListItem's extras (an avatar, a second line, a tone); the same return values.
    int (*list_item2)(const struct MkwUiBuilder *b, const MkwUiListItem *item);
    // row_text with a rule (may be NULL: as row_text with flags 0).
    int (*row_text2)(const struct MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *buf,
                     int cap, const MkwUiTextRule *rule);
    // A bar that shows how far something is, or how loud: label left, the bar, text (may be NULL: "42 %", "3 of
    // 12") at its right, the bar coloured by tone (NORMAL: the accent). fraction 0 to 1; below 0 (or not a number):
    // the runtime's spinner instead of a bar, for work whose end is not known. A shown page is built every frame, so
    // a level meter only needs its current value here.
    void (*progress)(const struct MkwUiBuilder *b, const char *label, float fraction, const char *text,
                     uint32_t tone);
    // A question over the page (a modal card): title, text, 1 to 4 answers as buttons (style: MKW_UI_BUTTON_* of the
    // first, DANGER for "Delete") and the runtime's Cancel under them, where the focus starts. Call it in every build
    // while the question stands: it returns 0 while the player has not answered, 1 + i in the one build after they
    // pressed answer i, -1 in the one build after they dismissed it (Cancel, Back). A build that no longer calls it
    // takes the question away. One question shows at a time: the first of a build.
    int (*ask)(const struct MkwUiBuilder *b, const char *id, const char *title, const char *text,
               const char *const *answers, int n, uint32_t style);
    // The document doc_id (MkwUiApi.document_set) at this place of the page, as long as it is: the page scrolls
    // through it, a controller's directions move down it block by block. Nothing is shown while no such document is
    // set.
    void (*document)(const struct MkwUiBuilder *b, const char *doc_id);
    // MkwUiApi.text for the plugin whose build this is: the text of key in the mod's catalogs in the menu language
    // (see "Languages" at the top), or fallback as it was passed (NULL too) when no catalog has it. Pass the result
    // where a descriptor takes a text: b->button(b, "watch", b->tr(b, "replay.watch", "Watch"), MKW_UI_BUTTON_PRIMARY).
    const char *(*tr)(const struct MkwUiBuilder *b, const char *key, const char *fallback);
    // tr with every {name} of the text that is one of the n names replaced by its value, as MkwUiApi.format: the
    // result (at most 1023 bytes, cut at a character) is the build's, valid until build returns.
    //     const char *names[] = {"n"}, *values[] = {count};
    //     b->text(b, MKW_UI_TONE_DIM, b->trf(b, "ghosts.saved", "{n} saved", names, values, 1));
    const char *(*trf)(const struct MkwUiBuilder *b, const char *key, const char *fallback, const char *const *names,
                       const char *const *values, int n);
} MkwUiBuilder;

// ---- the table. Every entry takes ctx back: the plugin it is, so the runtime needs no table per plugin.
typedef struct MkwUiApi {
    uint32_t size;          // sizeof(MkwUiApi) of the runtime: an entry is there when its offset is below size
    uint32_t version;       // MKW_UI_VERSION of the runtime
    uint32_t host;          // MKW_UI_HOST_*
    uint32_t pad;
    void *ctx;
    const char *port_version, *mod_dir, *mod_name;   // as MkwPluginApi's
    // The menu language and the player at the time the table was handed out; a build gets the current ones.
    const char *language, *profile_name;

    void (*log)(void *ctx, const char *fmt, ...);   // the process's log (mkw.log, launcher.log), prefixed with the mod
    // This mod's settings for the player playing (the next start's player, in the start screen): the same file as
    // MkwPluginApi.setting_get / setting_set, so what a page stores in the start screen the plugin reads in the game.
    // Keys that start with "mkw." are the runtime's own (a welcome step's "shown once").
    int (*setting_get)(void *ctx, const char *key, char *out, size_t cap);
    int (*setting_set)(void *ctx, const char *key, const char *value);
    // The runtime's text for key in the menu language, NULL when it has none: the runtime's until the language
    // changes, so pass it on at once.
    const char *(*i18n)(void *ctx, const char *key);

    // Each registers or, with an id already there, updates; 1 done, 0 refused (logged with the reason).
    int (*page)(void *ctx, const MkwUiPage *page);
    int (*nav_item)(void *ctx, const MkwUiNavItem *item);
    int (*tab)(void *ctx, const MkwUiTab *tab);
    int (*home_item)(void *ctx, const MkwUiHomeItem *item);
    int (*toast)(void *ctx, const MkwUiToast *toast);
    // Takes away what this plugin registered with the id (kind MKW_UI_*; a page's sidebar entries go with it, one
    // entry is "page/entry"). Returns how many registrations went. A callback of one that went is not called again
    // once remove returned, except one already running.
    int (*remove)(void *ctx, uint32_t kind, const char *id);
    // A thread of the plugin's changed what a build would say: build again soon (the runtime builds a shown page
    // every frame it draws; this wakes one that waits for input).
    void (*invalidate)(void *ctx);
    // Shows a page over the current one (page_id NULL: back to the one before, or the drawer open closes). 1 asked.
    // page_id is a page of the plugin's, which comes as its MkwUiPage.present says (a DRAWER page as the drawer over
    // what is on screen), or "core:" and a page id of the runtime's own for the player to go on there: "core:settings",
    // "core:settings/<tab>" ("core:settings/hacks"), "core:mods", and in the start screen also "core:profiles",
    // "core:setup", "core:update", "core:tools", "core:about", "core:whats_new", "core:get_mods". One the host does
    // not have is logged and ignored.
    int (*open)(void *ctx, const char *page_id);

    // Images for MkwUiIcon, MkwUiBuilder.image and a canvas's commands, as MkwPluginApi.texture_create (RGBA8,
    // straight alpha, copied; 0 when refused). In the game these are that table's textures.
    uint32_t (*texture_create)(void *ctx, int width, int height, const uint8_t *rgba, int row_bytes, int flags);
    int (*texture_update)(void *ctx, uint32_t texture, const uint8_t *rgba, int row_bytes);
    void (*texture_destroy)(void *ctx, uint32_t texture);

    // cb(user) once, on the UI thread, after a fault in a callback removed the plugin's registrations (cb NULL:
    // nothing is told). One callback is kept: a second call replaces the first. It is forgotten once it ran, and
    // whenever the plugin's UI closes (what on_close tells of): set it again in each mkw_ui_init. After a fault
    // nothing can be registered until the next start, but on_close still runs when the host ends.
    void (*on_fault)(void *ctx, void (*cb)(void *user), void *user);
    // cb(user) when this host is done with the plugin's UI: the start screen ends (Play or Quit; on Windows its
    // process then waits for the game's with the library still loaded, so stop your threads here), the player
    // disabled the mod on the Mods page, or the game ends. Registrations are gone when it returns. In the start screen
    // mkw_ui_init is called again if the player enables the mod again.
    // One callback is kept (a second call replaces the first, cb NULL takes it away) and it runs at most once: the
    // runtime forgets it when it calls it, so a plugin whose mkw_ui_init runs again sets it again there. It is not
    // called when the plugin's mkw_ui_init declined or faulted before setting it, nor for a UI that never opened.
    void (*on_close)(void *ctx, void (*cb)(void *user), void *user);

    // ---- added within version 1 (MKW_UI_HAS(ui, MkwUiApi, entry))
    // The folder for this mod's own files of the player playing (the next start's player, in the start screen) into
    // out: <player folder>/mod-data/<mod folder>, beside mod-settings. Outside the mod's folder, so it survives an
    // update or a new import of the mod (which replace that folder), and inside the player's, so each player profile
    // has its own. Made when asked for. UTF-8, '/' between its parts, no '/' at its end. 1 done; 0 when there is no
    // player folder, the folder cannot be made or cap is too small (out is then ""). Ask again rather than keep the
    // path in the start screen: the Profiles page may change the player.
    int (*data_dir)(void *ctx, char *out, size_t cap);
    // Opens an http:// or https:// address in the player's browser (through Steam's own in Big Picture and Gaming
    // Mode). 1: handed to the system. 0: it could not be (or is no such address), and for an address that is one the
    // runtime then shows it to the player to read or copy, so the plugin has nothing more to do.
    int (*open_url)(void *ctx, const char *url);
    // Puts text (at most 4095 bytes) on the system's clipboard; 1 done.
    int (*clipboard_set)(void *ctx, const char *utf8);
    // Asks the player a question (MkwUiAsk); 1 waiting or shown, 0 refused.
    int (*ask)(void *ctx, const MkwUiAsk *ask);
    // Sets or updates a step of the start screen's welcome (MkwUiWelcome); 1 done, 0 refused.
    int (*welcome)(void *ctx, const MkwUiWelcome *welcome);
    // A long text for MkwUiBuilder.document, kept by the runtime under id until it is set again, removed (utf8 NULL,
    // or MkwUiApi.remove with MKW_UI_DOCUMENT) or the plugin's UI closes: len bytes of UTF-8 (at most 256 KiB;
    // longer is cut at a character), copied. For what a builder string cannot hold (a privacy policy). Lines are
    // read as plain Markdown: "# " and "## " (and deeper) start a heading, "- " or "* " a list item, an empty line
    // ends a paragraph, the lines of a paragraph are joined; "**" is dropped and "[text](address)" shows as
    // "text (address)". Everything else is shown as written. 1 done, 0 refused.
    int (*document_set)(void *ctx, const char *id, const char *utf8, size_t len);
    // The mod's own text for key in the menu language of this moment, from its catalogs <mod folder>/i18n/<lang>.json
    // ("Languages" at the top: the format, the limits, the chain menu language -> base language -> en.json). Returns
    // fallback exactly as it was passed (NULL too) when no catalog of the chain has the key, when key is not a key
    // (NULL, empty, over 63 bytes, another character) and when the plugin's UI is closed.
    // A text of a catalog is the runtime's, read-only, and stays valid with the same bytes until this plugin's UI
    // closes (on_close has run; the host ended, or the player turned the mod off): also after the menu language
    // changed, when a new call gives the other language's text at another address. So a pointer may be kept through
    // a build or handed to another thread, but a text shown again later is asked for again, to follow the language.
    // Any thread; the first call in a language reads its files (some milliseconds), the later ones are a lookup.
    const char *(*text)(void *ctx, const char *key, const char *fallback);
    // text(ctx, key, fallback) into out (cap bytes with the NUL; cut at a whole character) with every {name} that is
    // one of the n names replaced by its value: "{n} saved" with names {"n"} and values {"3"} gives "3 saved". A
    // name is matched whole and as written; a brace that opens no name of the list stays in the text; a value NULL is
    // nothing; at most 16 names are looked at. Values are text: a number is the plugin's to print, in the form it
    // wants. Returns the bytes written without the NUL; 0 and "" when there is neither a text nor a fallback.
    size_t (*format)(void *ctx, const char *key, const char *fallback, const char *const *names,
                     const char *const *values, int n, char *out, size_t cap);
} MkwUiApi;

// The export, optional: MKW_PLUGIN_EXPORT int mkw_ui_init(const MkwUiApi *ui, uint32_t ui_version, const char **message).
// ui_version is the runtime's MKW_UI_VERSION (ui->version); ui stays valid until the process ends. Return 0 to go on;
// anything else declines (logged with message): the plugin's UI is left out, the plugin itself goes on.
typedef int (*MkwUiInit)(const MkwUiApi *ui, uint32_t ui_version, const char **message);

// In the game: the table from the plugin API's, NULL on a runtime without the extension (its table ends before
// extension) or without this version of it.
static inline const MkwUiApi *mkw_ui_get(const MkwPluginApi *api) {
    if (!api || api->size < offsetof(MkwPluginApi, extension) + sizeof api->extension || !api->extension) return NULL;
    return (const MkwUiApi *)api->extension(MKW_UI_EXT_NAME, MKW_UI_VERSION);
}

#ifdef __cplusplus
}
#endif

#endif
