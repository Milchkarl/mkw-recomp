// A mod's own texts (mod_text.c): the catalogs it ships as <mod folder>/i18n/<lang>.json, read when a text is first
// asked for in a language and looked up along the runtime's chain: the menu language, its base language ("pt-BR" ->
// "pt", "es-419" -> "es", "zh-Hant" -> "zh"), then English ("en"). The store behind MkwUiApi.text / format, the
// builder's tr / trf and the *_key fields of a registration (mkw_ui.h says what a mod author needs to know).
//
// A catalog is one flat JSON object of strings, UTF-8: { "ghosts.title": "Ghosts", "ghosts.count": "{n} saved" }.
// Bounded where it enters: a file over MOD_TEXT_FILE_MAX, one that is not such an object (the line is logged) or one
// that would take a mod's catalogs past MOD_TEXT_TOTAL_MAX is ignored as a whole, logged once; an entry whose key is
// not an id (1 to 63 of letters, digits and . _ - : /), whose text is empty, longer than MOD_TEXT_VALUE_MAX - 1 bytes
// or not UTF-8 is left out and counted in one log line; so are the entries past MOD_TEXT_KEYS. A language whose file
// is missing or ignored costs one look at the disk per mod_text_open.
//
// Threads: any. A text's pointer stays valid, its bytes unchanged, until the next mod_text_open of the same ModText.
#pragma once

#include <stddef.h>

#include "platform/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    MOD_TEXT_FILE_MAX = 1024 * 1024,        // one catalog file's bytes
    MOD_TEXT_TOTAL_MAX = 4 * 1024 * 1024,   // the files of one mod kept at once (a player who went through languages)
    MOD_TEXT_KEYS = 8192,                   // entries of one catalog
    MOD_TEXT_KEY_MAX = 64,                  // a key with its NUL: an id's limit (registry.h UI_ID_MAX)
    MOD_TEXT_VALUE_MAX = 4096,              // a text with its NUL
    MOD_TEXT_LANG_MAX = 16,                 // a language code with its NUL
    MOD_TEXT_LANGS = 32,                    // languages looked for per mod_text_open (the runtime has 25, and bases)
};

typedef struct ModTextCat ModTextCat;

// One mod's catalogs. Zero-initialised storage is a valid one without a folder: every text is then missing.
typedef struct ModText {
    PlatMutex lock;
    char mod[64];                           // for the log
    char dir[PLAT_PATH_MAX * 2 + 8];        // <mod folder>/i18n
    struct {
        char lang[MOD_TEXT_LANG_MAX];
        ModTextCat *cat;                    // NULL: no such file, or it was ignored
    } langs[MOD_TEXT_LANGS];                // what was looked for since mod_text_open
    int nlangs;
    size_t bytes;                           // of the files kept
    char chain_lang[MOD_TEXT_LANG_MAX];     // the language chain[] was made for
    ModTextCat *chain[3];
    int nchain;
} ModText;

// Starts over for the mod whose folder is mod_dir: what was read before is freed (every pointer mod_text_get gave is
// dead) and the files are read again when asked for. Reads nothing itself.
void mod_text_open(ModText *t, const char *mod, const char *mod_dir);
// The text of key in lang (one of the runtime's menu languages; anything that is no language code reads as "en")
// along the chain; NULL when no catalog of the chain has it (or key is not a key).
const char *mod_text_get(ModText *t, const char *lang, const char *key);

#ifdef __cplusplus
}
#endif
