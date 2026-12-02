// A mod's own texts (mod_text.h): the catalogs of <mod folder>/i18n, read lazily, and the lookup along the chain.
//
// A catalog is kept as its file: the parser decodes every string where it stands (a JSON string never grows when its
// escapes are resolved) and ends it with a NUL in the place of its closing quote, so an entry is two offsets into the
// file's bytes, found through an open-addressing table of the keys' hashes. Nothing here trusts the file: every read
// is inside the buffer, and what does not fit the limits is left out before it is stored.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mod_text.h"

// Declared here and not through host.h: this file builds alone for its tests (tests/runtime/test_ui_registry.py).
void rt_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

typedef struct { uint32_t key, text; } Entry;   // offsets into data

struct ModTextCat {
    char *data;        // the file, its strings decoded in place
    size_t bytes;      // its size
    Entry *entries;
    uint32_t *slots;   // an entry's index + 1; 0 free
    uint32_t n, mask;
};

static void cat_free(ModTextCat *c) {
    if (!c) return;
    free(c->data), free(c->entries), free(c->slots);
    free(c);
}

static uint32_t hash_of(const char *s) {   // FNV-1a
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

// An id's rule (registry.c ui_id_ok), on n bytes that need no NUL.
static int key_ok(const char *key, size_t n) {
    if (!n || n >= MOD_TEXT_KEY_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        char c = key[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '-' || c == ':' || c == '/'))
            return 0;
    }
    return 1;
}

// Well-formed UTF-8 without a NUL: no overlong form, no surrogate, nothing past U+10FFFF.
static int utf8_ok(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n;) {
        unsigned c = s[i];
        size_t len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        if (!c || !len || len > n - i) return 0;
        uint32_t u = len == 1 ? c : c & (0xffu >> (len + 1));
        for (size_t k = 1; k < len; k++) {
            if ((s[i + k] & 0xc0) != 0x80) return 0;
            u = u << 6 | (s[i + k] & 0x3f);
        }
        if ((len == 2 && u < 0x80) || (len == 3 && u < 0x800) || (len == 4 && u < 0x10000) || u > 0x10ffff ||
            (u >= 0xd800 && u < 0xe000))
            return 0;
        i += len;
    }
    return 1;
}

// ---- the parser: { "key": "text", ... } and nothing else
typedef struct {
    unsigned char *p, *end;
    int line;
    const char *err;   // the first thing that was wrong, in English for the log
} Parse;

static void skip_space(Parse *z) {
    for (; z->p < z->end; z->p++) {
        unsigned char c = *z->p;
        if (c == '\n') z->line++;
        else if (c != ' ' && c != '\t' && c != '\r') break;
    }
}

static int hex4(Parse *z, unsigned *out) {
    unsigned u = 0;
    if (z->end - z->p < 4) return 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = z->p[i];
        unsigned d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 16;
        if (d > 15) return 0;
        u = u << 4 | d;
    }
    z->p += 4;
    *out = u;
    return 1;
}

static size_t utf8_put(unsigned char *d, unsigned u) {
    if (u < 0x80) return d[0] = (unsigned char)u, 1;
    if (u < 0x800) return d[0] = (unsigned char)(0xc0 | u >> 6), d[1] = (unsigned char)(0x80 | (u & 0x3f)), 2;
    if (u < 0x10000)
        return d[0] = (unsigned char)(0xe0 | u >> 12), d[1] = (unsigned char)(0x80 | (u >> 6 & 0x3f)),
               d[2] = (unsigned char)(0x80 | (u & 0x3f)), 3;
    return d[0] = (unsigned char)(0xf0 | u >> 18), d[1] = (unsigned char)(0x80 | (u >> 12 & 0x3f)),
           d[2] = (unsigned char)(0x80 | (u >> 6 & 0x3f)), d[3] = (unsigned char)(0x80 | (u & 0x3f)), 4;
}

// The JSON string at z->p, decoded where it stands and NUL-terminated (what is written never passes what was read:
// an escape is longer than what it stands for, and the NUL lands on the closing quote at the latest). NULL with
// z->err when it is not one.
static char *string(Parse *z, size_t *len) {
    if (z->p >= z->end || *z->p != '"') {
        z->err = "a text in double quotes is expected here";
        return NULL;
    }
    unsigned char *start = ++z->p, *d = start;
    for (;;) {
        if (z->p >= z->end) return z->err = "the file ends inside a text", NULL;
        unsigned c = *z->p++;
        if (c == '"') break;
        if (c < 0x20) return z->err = "a line ends inside a text (a closing quote is missing, or write \\n for a new line)", NULL;
        if (c != '\\') {
            *d++ = (unsigned char)c;
            continue;
        }
        if (z->p >= z->end) return z->err = "the file ends inside a text", NULL;
        c = *z->p++;
        if (c == '"' || c == '\\' || c == '/') *d++ = (unsigned char)c;
        else if (c == 'n') *d++ = '\n';
        else if (c == 't') *d++ = '\t';
        else if (c == 'r') *d++ = '\r';
        else if (c == 'b') *d++ = '\b';
        else if (c == 'f') *d++ = '\f';
        else if (c == 'u') {
            unsigned u, lo;
            if (!hex4(z, &u)) return z->err = "\\u needs four hexadecimal digits", NULL;
            if (u >= 0xd800 && u < 0xdc00) {   // the first half of a pair: with its second half, else U+FFFD
                unsigned char *back = z->p;
                if (z->end - z->p >= 6 && z->p[0] == '\\' && z->p[1] == 'u' && (z->p += 2, hex4(z, &lo)) && lo >= 0xdc00 && lo < 0xe000)
                    u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
                else z->p = back, u = 0xfffd;
            } else if (u >= 0xdc00 && u < 0xe000) {
                u = 0xfffd;
            }
            d += utf8_put(d, u);
        } else {
            return z->err = "an escape JSON does not have follows a backslash", NULL;
        }
    }
    *d = 0;
    *len = (size_t)(d - start);
    return (char *)start;
}

static uint32_t *slot_of(const ModTextCat *c, const char *key) {
    for (uint32_t at = hash_of(key) & c->mask;; at = (at + 1) & c->mask) {
        uint32_t *s = &c->slots[at];
        if (!*s || !strcmp(c->data + c->entries[*s - 1].key, key)) return s;
    }
}

// Reads the object in c->data into c's entries. NULL done, else what was wrong (z->line says where). *left_out: the
// entries that did not fit a rule; *past: those after the first MOD_TEXT_KEYS.
static const char *parse(ModTextCat *c, int *line, uint32_t *left_out, uint32_t *past) {
    Parse z = {(unsigned char *)c->data, (unsigned char *)c->data + c->bytes, 1, NULL};
    uint32_t cap = 0;
    if (z.end - z.p >= 3 && z.p[0] == 0xef && z.p[1] == 0xbb && z.p[2] == 0xbf) z.p += 3;   // a byte order mark
    skip_space(&z);
    if (z.p >= z.end || *z.p != '{') z.err = "the file must be one object: { \"key\": \"text\", ... }";
    else z.p++;
    for (int first = 1; !z.err; first = 0) {
        skip_space(&z);
        if (z.p < z.end && *z.p == '}' && first) {
            z.p++;
            break;
        }
        size_t klen = 0, tlen = 0;
        char *key = string(&z, &klen), *text = NULL;
        if (!key) break;
        skip_space(&z);
        if (z.p >= z.end || *z.p != ':') {
            z.err = "a colon is expected after a key";
            break;
        }
        z.p++;
        skip_space(&z);
        if (z.p < z.end && *z.p != '"') {
            z.err = "a key's value must be a text in double quotes (no number, list or object)";
            break;
        }
        if (!(text = string(&z, &tlen))) break;
        if (!tlen) {
            // an empty text: the entry is not translated, the chain goes on
        } else if (!key_ok(key, klen) || strlen(key) != klen || tlen >= MOD_TEXT_VALUE_MAX || !utf8_ok((unsigned char *)text, tlen)) {
            ++*left_out;
        } else if (c->n >= MOD_TEXT_KEYS) {
            ++*past;
        } else {
            if (c->n == cap) {
                cap = cap ? cap * 2 : 256;
                Entry *more = realloc(c->entries, cap * sizeof *more);
                if (!more) {
                    z.err = "no memory";
                    break;
                }
                c->entries = more;
            }
            c->entries[c->n++] = (Entry){(uint32_t)(key - c->data), (uint32_t)(text - c->data)};
        }
        skip_space(&z);
        if (z.p < z.end && *z.p == ',') {
            z.p++;
            continue;
        }
        if (z.p < z.end && *z.p == '}') {
            z.p++;
            break;
        }
        z.err = z.p < z.end ? "a comma or the closing } is expected after a text" : "the file ends before the closing }";
    }
    if (!z.err) {
        skip_space(&z);
        if (z.p < z.end) z.err = "something follows the closing }";
    }
    *line = z.line;
    if (z.err) return z.err;

    uint32_t size = 16;
    while (size < c->n * 2) size *= 2;
    c->slots = calloc(size, sizeof *c->slots);
    if (!c->slots) return "no memory";
    c->mask = size - 1;
    for (uint32_t i = 0; i < c->n; i++) *slot_of(c, c->data + c->entries[i].key) = i + 1;   // a key written twice: the last
    return NULL;
}

// The catalog of lang, or NULL: no such file (silent: most languages have none), or one that is ignored (logged).
static ModTextCat *load(ModText *t, const char *lang) {
    char path[sizeof t->dir + MOD_TEXT_LANG_MAX + 8];
    snprintf(path, sizeof path, "%s/%s.json", t->dir, lang);
    int64_t size = plat_file_size(path);
    if (size < 0) return NULL;
    if (size > MOD_TEXT_FILE_MAX) {
        rt_log("mod %s: i18n/%s.json is larger than %d KiB: ignored", t->mod, lang, MOD_TEXT_FILE_MAX / 1024);
        return NULL;
    }
    if (t->bytes + (size_t)size > MOD_TEXT_TOTAL_MAX) {
        rt_log("mod %s: i18n/%s.json: the mod's catalogs in use would pass %d MiB with it: ignored", t->mod, lang,
               MOD_TEXT_TOTAL_MAX / (1024 * 1024));
        return NULL;
    }
    uint64_t got = 0;
    uint8_t *data = plat_file_read(path, &got);
    ModTextCat *c = data && got <= MOD_TEXT_FILE_MAX ? calloc(1, sizeof *c) : NULL;   // (a file that grew meanwhile)
    if (!c) {
        free(data);
        rt_log("mod %s: i18n/%s.json is empty or cannot be read: ignored", t->mod, lang);
        return NULL;
    }
    c->data = (char *)data, c->bytes = (size_t)got;
    int line = 1;
    uint32_t left_out = 0, past = 0;
    const char *err = parse(c, &line, &left_out, &past);
    if (err) {
        rt_log("mod %s: i18n/%s.json, line %d: %s: the file is ignored", t->mod, lang, line, err);
        cat_free(c);
        return NULL;
    }
    t->bytes += c->bytes;
    char note[200] = "";
    if (left_out)
        snprintf(note, sizeof note, "; %u left out (a key must be 1 to %d of letters, digits and . _ - : /, a text UTF-8 of at most %d bytes)",
                 left_out, MOD_TEXT_KEY_MAX - 1, MOD_TEXT_VALUE_MAX - 1);
    if (past) rt_log("mod %s: i18n/%s.json: what follows its first %d texts is ignored", t->mod, lang, MOD_TEXT_KEYS);
    rt_log("mod %s: i18n/%s.json: %u texts%s", t->mod, lang, c->n, note);
    return c;
}

static int lang_ok(const char *lang) {
    size_t n = 0;
    for (; lang[n]; n++) {
        char c = lang[n];
        if (n >= MOD_TEXT_LANG_MAX - 1 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (n && ((c >= '0' && c <= '9') || c == '-'))))
            return 0;
    }
    return n >= 2;
}

// The catalog of lang as it was found the first time it was looked for (lock held).
static ModTextCat *cat_of(ModText *t, const char *lang) {
    for (int i = 0; i < t->nlangs; i++)
        if (!strcmp(t->langs[i].lang, lang)) return t->langs[i].cat;
    if (t->nlangs == MOD_TEXT_LANGS) return NULL;
    int at = t->nlangs++;
    snprintf(t->langs[at].lang, sizeof t->langs[at].lang, "%s", lang);
    return t->langs[at].cat = load(t, lang);
}

// The chain of lang: itself, its base language, English; each once, only those that have a catalog (lock held).
static void chain_set(ModText *t, const char *lang) {
    char base[MOD_TEXT_LANG_MAX];
    snprintf(base, sizeof base, "%s", lang);
    char *dash = strchr(base, '-');
    if (dash) *dash = 0;
    const char *const want[3] = {lang, dash && lang_ok(base) ? base : lang, "en"};
    t->nchain = 0;
    for (int i = 0; i < 3; i++) {
        int seen = 0;
        for (int k = 0; k < i; k++) seen |= !strcmp(want[k], want[i]);
        ModTextCat *c = seen ? NULL : cat_of(t, want[i]);
        if (c) t->chain[t->nchain++] = c;
    }
    snprintf(t->chain_lang, sizeof t->chain_lang, "%s", lang);
}

void mod_text_open(ModText *t, const char *mod, const char *mod_dir) {
    plat_mutex_lock(&t->lock);
    for (int i = 0; i < t->nlangs; i++) cat_free(t->langs[i].cat);
    t->nlangs = t->nchain = 0;
    t->bytes = 0;
    t->chain_lang[0] = 0;
    snprintf(t->mod, sizeof t->mod, "%s", mod ? mod : "");
    int n = mod_dir && *mod_dir ? snprintf(t->dir, sizeof t->dir, "%s/i18n", mod_dir) : 0;
    if (n <= 0 || (size_t)n >= sizeof t->dir) t->dir[0] = 0;
    plat_mutex_unlock(&t->lock);
}

const char *mod_text_get(ModText *t, const char *lang, const char *key) {
    char k[MOD_TEXT_KEY_MAX];
    size_t n = 0;
    if (!t || !key) return NULL;
    while (n < sizeof k && key[n]) n++;   // the key is the caller's memory: copied, and no further than a key goes
    if (!key_ok(key, n)) return NULL;
    memcpy(k, key, n), k[n] = 0;
    if (!lang || !lang_ok(lang)) lang = "en";
    const char *text = NULL;
    plat_mutex_lock(&t->lock);
    if (t->dir[0]) {
        if (strcmp(t->chain_lang, lang)) chain_set(t, lang);
        for (int i = 0; i < t->nchain && !text; i++) {
            const ModTextCat *c = t->chain[i];
            uint32_t s = *slot_of(c, k);
            if (s) text = c->data + c->entries[s - 1].text;
        }
    }
    plat_mutex_unlock(&t->lock);
    return text;
}
