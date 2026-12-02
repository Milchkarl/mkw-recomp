// The UI registry and its build pass (registry.h).
//
// Two rules keep a plugin's fault from costing more than its own pages:
//   - memory of a plugin's (the strings and lists it passes, its callbacks) is read only while the lock is free: a
//     registration arrives as a UiReg its caller already copied, a builder call writes only into the pass. A fault
//     while reading then abandons a call that holds nothing (plat_guard_run leaves locks as they are);
//   - a pass is the UI thread's alone, and a faulted one is emptied, so the renderer never walks half a build.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/platform.h"
#include "registry.h"
#include "registry_tex.h"

typedef struct {
    UiReg r;
    uint64_t seq;   // age: the order among equals, and the oldest toast
    int used;
} Slot;

typedef struct {
    uint32_t serial, type;
    int32_t ivalue;
    double num;
    char id[UI_ID_MAX];
    char text[UI_TEXT_MAX];
} Event;

static struct {
    PlatMutex lock;
    Slot regs[UI_REGS];
    uint32_t next_serial;
    uint64_t next_seq;
    uint32_t version;   // __atomic access
    struct {
        int state;
        char name[UI_ID_MAX];
        void (*fault)(void *user);
        void *fault_user;
    } owners[UI_OWNERS];
    Event events[UI_EVENTS];
    int nevents;
    UiNotice notices[UI_NOTICES];
    int nnotices;
    struct { uint32_t owner; char id[UI_ID_MAX]; } navs[UI_NAVS];
    int nnavs;
    UiAsk asks[UI_ASKS];   // oldest first
    int nasks;
    uint32_t next_token;
    struct {
        uint32_t owner, rev;   // rev 0: free
        char id[UI_ID_MAX];
        char *text;            // malloc, NUL-terminated
    } docs[UI_DOCS];
    uint32_t next_doc_rev;
    void (*log)(const char *text);
    void (*wake)(void);
    const char *(*i18n)(const char *key);
    const char *(*mod_text)(uint32_t owner, const char *key);
    const char *(*language)(void);
    const char *lang_seen;   // __atomic access: the menu language at the last ui_reg_version
    UiTextures tex;
    int unguarded;
} G;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    if (!G.log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    G.log(line);
}

static void changed(void) { __atomic_add_fetch(&G.version, 1, __ATOMIC_RELEASE); }

int ui_id_ok(const char *id) {
    if (!id || !*id) return 0;
    size_t n = 0;
    for (; id[n]; n++) {
        char c = id[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                 c == '-' || c == ':' || c == '/';
        if (!ok || n == UI_ID_MAX - 1) return 0;
    }
    return 1;
}

size_t ui_str_copy(char *dst, size_t cap, const char *src) {
    size_t n = 0;
    if (!cap) return 0;
    for (const unsigned char *s = (const unsigned char *)(src ? src : ""); *s;) {
        unsigned c = *s;
        size_t len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        int ok = len != 0;
        for (size_t i = 1; ok && i < len; i++) ok = (s[i] & 0xc0) == 0x80;   // a NUL ends the test: no read past it
        if (!ok) len = 1;
        if (n + len >= cap) break;
        if (!ok) dst[n++] = '?';
        else if ((c < 0x20 && c != '\n') || c == 0x7f) dst[n++] = ' ';
        else memcpy(dst + n, s, len), n += len;
        s += len;
    }
    dst[n] = 0;
    return n;
}

size_t ui_str_format(char *dst, size_t cap, const char *text, const char *const *names, const char *const *values, int n) {
    size_t at = 0;
    int cut = 0;
    if (!cap) return 0;
    if (n < 0 || !names || !values) n = 0;
    if (n > UI_FORMAT_ARGS) n = UI_FORMAT_ARGS;
    for (const char *s = text ? text : ""; *s && !cut;) {
        const char *from = s, *close = s + 1;
        size_t len = 1;   // of from: one byte of text, or the whole value of a name
        int value = 0;
        if (*s == '{') {
            while (*close && *close != '}' && *close != '{' && close - s < UI_ID_MAX) close++;
            size_t name_len = (size_t)(close - s - 1);
            for (int i = 0; *close == '}' && name_len && i < n && !value; i++)
                if (names[i] && !strncmp(names[i], s + 1, name_len) && !names[i][name_len])
                    from = values[i] ? values[i] : "", value = 1;
        }
        if (value) {   // (the value is the caller's memory: read no further than what is written)
            for (len = 0; from[len]; len++)
                if (len == cap - 1 - at) {
                    cut = 1;
                    break;
                }
        } else if (at == cap - 1) {
            cut = 1, len = 0;
        }
        memcpy(dst + at, from, len);
        at += len;
        s = value ? close + 1 : s + 1;
    }
    if (cut) {   // not inside a character: back to the start of one that did not fit whole
        size_t k = at, tail = 0;
        while (k > 0 && tail < 3 && ((unsigned char)dst[k - 1] & 0xc0) == 0x80) k--, tail++;
        if (k > 0) {
            unsigned char lead = (unsigned char)dst[k - 1];
            size_t need = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1;
            if (need > tail + 1) at = k - 1;
        }
    }
    dst[at] = 0;
    return at;
}

// ---- hooks
void ui_reg_set_log(void (*line)(const char *text)) { G.log = line; }
void ui_reg_set_wake(void (*wake)(void)) { G.wake = wake; }
void ui_reg_set_i18n(const char *(*text)(const char *key)) { G.i18n = text; }
const char *ui_reg_i18n(const char *key) { return G.i18n && key && *key ? G.i18n(key) : NULL; }
void ui_reg_set_mod_text(const char *(*text)(uint32_t owner, const char *key), const char *(*language)(void)) {
    G.mod_text = text, G.language = language;
}
const char *ui_reg_mod_text(uint32_t owner, const char *key) { return G.mod_text && key && *key ? G.mod_text(owner, key) : NULL; }
void ui_reg_set_textures(const UiTextures *t) { G.tex = t ? *t : (UiTextures){0}; }
const UiTextures *ui_reg_textures(void) { return &G.tex; }
void ui_reg_set_guard(int on) { G.unguarded = !on; }

static int guarded(void (*fn)(void *), void *arg, PlatCrash *why) {
    if (!G.unguarded) return plat_guard_run(fn, arg, why);
    fn(arg);
    return 1;
}

uint32_t ui_reg_version(void) {
    const char *(*language)(void) = G.language;
    if (language) {   // titles with a key read differently in another menu language: a change, as an update of each
        const char *now = language(), *seen = __atomic_exchange_n(&G.lang_seen, now, __ATOMIC_ACQ_REL);
        if (seen && seen != now) changed();
    }
    return __atomic_load_n(&G.version, __ATOMIC_ACQUIRE);
}

void ui_reg_invalidate(void) {
    changed();
    if (G.wake) G.wake();
}

// ---- owners (lock held for the *_locked ones)
static int owner_open_locked(uint32_t owner) {
    return owner == UI_OWNER_CORE || (owner < UI_OWNERS && G.owners[owner].state == UI_OWNER_OPEN);
}

static void events_drop_locked(uint32_t serial) {
    int n = 0;
    for (int i = 0; i < G.nevents; i++)
        if (G.events[i].serial != serial) G.events[n++] = G.events[i];
    G.nevents = n;
}

static void slot_free_locked(Slot *s) {
    events_drop_locked(s->r.serial);
    s->used = 0;
}

static int owner_clear_locked(uint32_t owner) {
    int n = 0;
    for (int i = 0; i < UI_REGS; i++)
        if (G.regs[i].used && G.regs[i].r.owner == owner) slot_free_locked(&G.regs[i]), n++;
    int k = 0;
    for (int i = 0; i < G.nnavs; i++)
        if (G.navs[i].owner != owner) G.navs[k++] = G.navs[i];
    G.nnavs = k;
    k = 0;
    for (int i = 0; i < G.nasks; i++)
        if (G.asks[i].owner != owner) G.asks[k++] = G.asks[i];
        else n++;
    G.nasks = k;
    for (int i = 0; i < UI_DOCS; i++)
        if (G.docs[i].rev && G.docs[i].owner == owner) {
            free(G.docs[i].text);
            G.docs[i].text = NULL, G.docs[i].rev = 0;
            n++;
        }
    return n;
}

int ui_reg_owner_open(uint32_t owner, const char *name) {
    if (!owner || owner >= UI_OWNERS) return 0;
    char copy[UI_ID_MAX];
    ui_str_copy(copy, sizeof copy, name);
    plat_mutex_lock(&G.lock);
    int ok = G.owners[owner].state != UI_OWNER_FAULTED;
    if (ok) {
        G.owners[owner].state = UI_OWNER_OPEN;
        memcpy(G.owners[owner].name, copy, sizeof copy);
    }
    plat_mutex_unlock(&G.lock);
    return ok;
}

void ui_reg_owner_close(uint32_t owner) {
    if (!owner || owner >= UI_OWNERS) return;
    plat_mutex_lock(&G.lock);
    if (G.owners[owner].state == UI_OWNER_OPEN) G.owners[owner].state = UI_OWNER_CLOSED;
    G.owners[owner].fault = NULL;
    int n = owner_clear_locked(owner);
    plat_mutex_unlock(&G.lock);
    ui_tex_drop(owner);
    if (n) changed();
}

int ui_reg_owner_state(uint32_t owner) {
    if (owner == UI_OWNER_CORE) return UI_OWNER_OPEN;
    if (owner >= UI_OWNERS) return UI_OWNER_CLOSED;
    plat_mutex_lock(&G.lock);
    int s = G.owners[owner].state;
    plat_mutex_unlock(&G.lock);
    return s;
}

int ui_reg_owner_name(uint32_t owner, char *out, size_t cap) {
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!owner || owner >= UI_OWNERS) return 0;
    plat_mutex_lock(&G.lock);
    int open = G.owners[owner].state == UI_OWNER_OPEN;
    if (open) snprintf(out, cap, "%s", G.owners[owner].name);
    plat_mutex_unlock(&G.lock);
    return open && out[0];
}

void ui_reg_owner_on_fault(uint32_t owner, void (*cb)(void *user), void *user) {
    if (!owner || owner >= UI_OWNERS) return;
    plat_mutex_lock(&G.lock);
    G.owners[owner].fault = cb, G.owners[owner].fault_user = user;
    plat_mutex_unlock(&G.lock);
}

static void notice_locked(uint32_t owner, uint32_t kind, const char *detail) {
    if (G.nnotices == UI_NOTICES) {   // the oldest goes: the newest says what is wrong now
        memmove(G.notices, G.notices + 1, sizeof G.notices[0] * (UI_NOTICES - 1));
        G.nnotices--;
    }
    UiNotice *n = &G.notices[G.nnotices++];
    n->owner = owner, n->kind = kind;
    memcpy(n->mod, owner < UI_OWNERS ? G.owners[owner].name : "", sizeof n->mod);
    ui_str_copy(n->detail, sizeof n->detail, detail);
}

void ui_reg_notice(uint32_t owner, uint32_t kind, const char *detail) {
    char copy[sizeof G.notices[0].detail];
    ui_str_copy(copy, sizeof copy, detail);
    plat_mutex_lock(&G.lock);
    notice_locked(owner, kind, copy);
    plat_mutex_unlock(&G.lock);
    ui_reg_invalidate();
}

int ui_reg_notice_take(UiNotice *out) {
    plat_mutex_lock(&G.lock);
    int got = G.nnotices > 0;
    if (got) {
        *out = G.notices[0];
        memmove(G.notices, G.notices + 1, sizeof G.notices[0] * (size_t)--G.nnotices);
    }
    plat_mutex_unlock(&G.lock);
    return got;
}

struct FaultCall { void (*cb)(void *user); void *user; };   // any void (*)(void *user) of a plugin's
static void call_fault(void *p) {
    struct FaultCall *c = p;
    c->cb(c->user);
}

// A callback of owner's faulted: everything of it goes, for good.
static void owner_faulted(uint32_t owner, const char *what, const PlatCrash *why) {
    if (!owner || owner >= UI_OWNERS) return;   // the runtime's own pages are not guarded against: not reached
    char detail[sizeof G.notices[0].detail];
    snprintf(detail, sizeof detail, "%s: %s at %s+%#llx, address %#llx", what, why->what ? why->what : "fault",
             why->module ? why->module : "?", (unsigned long long)why->offset, (unsigned long long)why->addr);
    plat_mutex_lock(&G.lock);
    int first = G.owners[owner].state != UI_OWNER_FAULTED;
    struct FaultCall c = {G.owners[owner].fault, G.owners[owner].fault_user};
    G.owners[owner].state = UI_OWNER_FAULTED;
    G.owners[owner].fault = NULL;
    owner_clear_locked(owner);
    char name[UI_ID_MAX];
    memcpy(name, G.owners[owner].name, sizeof name);
    if (first) notice_locked(owner, UI_NOTICE_FAULT, detail);
    plat_mutex_unlock(&G.lock);
    ui_tex_drop(owner);
    ui_reg_invalidate();
    say("ui: the mod %s faulted in %s: its pages, tabs and items are off until the next start", name, detail);
    PlatCrash again = {0};
    if (first && c.cb && !guarded(call_fault, &c, &again))
        say("ui: the mod %s: its on_fault callback faulted too (%s+%#llx)", name, again.module ? again.module : "?",
            (unsigned long long)again.offset);
}

// ---- registrations
static int kind_cap(uint32_t kind) {
    return kind == MKW_UI_PAGE ? UI_OWNER_PAGES : kind == MKW_UI_NAV_ITEM ? UI_OWNER_NAVS
         : kind == MKW_UI_TAB ? UI_OWNER_TABS : kind == MKW_UI_HOME_ITEM ? UI_OWNER_HOME
         : kind == MKW_UI_WELCOME ? UI_OWNER_WELCOMES : UI_OWNER_TOASTS;
}

static Slot *find_locked(uint32_t owner, uint32_t kind, const char *id, const char *parent) {
    for (int i = 0; i < UI_REGS; i++) {
        Slot *s = &G.regs[i];
        if (s->used && s->r.owner == owner && s->r.kind == kind && !strcmp(s->r.id, id) &&
            (!parent || !strcmp(s->r.parent, parent)))
            return s;
    }
    return NULL;
}

static Slot *serial_locked(uint32_t serial) {
    for (int i = 0; serial && i < UI_REGS; i++)
        if (G.regs[i].used && G.regs[i].r.serial == serial) return &G.regs[i];
    return NULL;
}

// What cannot be registered, whatever is there already; r is the caller's own copy.
static const char *reg_invalid(const UiReg *r) {
    if (r->owner >= UI_OWNERS) return "no such owner";
    if (r->kind < MKW_UI_PAGE || r->kind > MKW_UI_WELCOME) return "no such kind";
    if (!ui_id_ok(r->id)) return "the id must be 1 to 63 of letters, digits and . _ - : /";
    if (r->page[0] && !ui_id_ok(r->page)) return "the page's id is not an id";
    if (r->icon_kind > MKW_UI_ICON_AVATAR) return "no such icon kind";
    if (r->tone > MKW_UI_TONE_ERROR) return "no such tone";
    if (r->flags & ~(uint32_t)(MKW_UI_DISABLED | MKW_UI_BUSY | MKW_UI_HIDDEN)) return "unknown flags";
    if ((r->title_key[0] && !ui_id_ok(r->title_key)) || (r->text_key[0] && !ui_id_ok(r->text_key)))
        return "a text key must be 1 to 63 of letters, digits and . _ - : /";
    switch (r->kind) {
    case MKW_UI_PAGE:
        if (r->variant != MKW_UI_LAYOUT_CONTENT && r->variant != MKW_UI_LAYOUT_SIDEBAR_CONTENT) return "no such layout";
        if (r->variant == MKW_UI_LAYOUT_CONTENT && !r->build) return "a content page needs build";
        if (!strncmp(r->id, UI_CORE_PREFIX, sizeof UI_CORE_PREFIX - 1)) return "a page's id must not start with core:";
        if (r->present > MKW_UI_PRESENT_DRAWER) return "no such way to present a page";
        break;
    case MKW_UI_NAV_ITEM:
        if (!ui_id_ok(r->parent)) return "a sidebar entry needs its page's id";
        if (strchr(r->id, '/')) return "a sidebar entry's id has no '/'";
        if (!r->build) return "a sidebar entry needs build";
        break;
    case MKW_UI_TAB:
        if (r->variant != MKW_UI_TAB_OVERLAY) return "no such place for a tab";
        if (!r->page[0] && !r->build) return "a tab needs a page or build";
        if (!r->title[0] && !r->title_key[0]) return "a tab needs a title";
        break;
    case MKW_UI_HOME_ITEM:
        if (r->variant < MKW_UI_HOME_DOCK || r->variant > MKW_UI_HOME_SHORTCUT) return "no such home item kind";
        if (!r->title[0] && !r->title_key[0] && r->icon_kind == MKW_UI_ICON_NONE) return "a home item needs a title or an icon";
        if (r->variant == MKW_UI_HOME_SHORTCUT && r->button > MKW_UI_BUTTON_X) return "no such button for a shortcut";
        if (r->variant == MKW_UI_HOME_SHORTCUT && !r->title[0] && !r->title_key[0]) return "a shortcut needs a title";
        break;
    case MKW_UI_WELCOME:
        if (r->variant & ~(uint32_t)(MKW_UI_WELCOME_REQUIRED | MKW_UI_WELCOME_DONE)) return "unknown welcome flags";
        if (!r->page[0] || !strncmp(r->page, UI_CORE_PREFIX, sizeof UI_CORE_PREFIX - 1))
            return "a welcome step needs a page of the plugin's";
        break;
    default:
        if (!r->title[0] && !r->text[0]) return "a toast needs a title or a text";
        if (!(r->seconds >= 0 && r->seconds <= 600)) return "a toast lasts 0 to 600 seconds";
    }
    return NULL;
}

uint32_t ui_reg_set(const UiReg *in, const char **why) {
    const char *no = in ? reg_invalid(in) : "no registration";
    uint32_t serial = 0;
    if (!no) {
        plat_mutex_lock(&G.lock);
        Slot *s = find_locked(in->owner, in->kind, in->id, in->kind == MKW_UI_NAV_ITEM ? in->parent : NULL);
        if (!owner_open_locked(in->owner)) no = "its plugin's UI is closed (it faulted, declined or was disabled)";
        else if (in->kind == MKW_UI_NAV_ITEM && !find_locked(in->owner, MKW_UI_PAGE, in->parent, NULL))
            no = "a sidebar entry's page must be registered first";
        else if (!s) {
            // the runtime's own pages are few and known: only the table bounds them
            int have = 0, cap = in->owner == UI_OWNER_CORE ? UI_REGS : kind_cap(in->kind);
            Slot *oldest = NULL;
            for (int i = 0; i < UI_REGS; i++) {
                Slot *t = &G.regs[i];
                if (!t->used) {
                    if (!s) s = t;
                } else if (t->r.owner == in->owner && t->r.kind == in->kind) {
                    have++;
                    if (!oldest || t->seq < oldest->seq) oldest = t;
                }
            }
            if (have >= cap && in->kind == MKW_UI_TOAST) {   // the newest toast is the one to show
                slot_free_locked(oldest);
                s = oldest;
            } else if (have >= cap) {
                no = "too many of this kind for one plugin";
            } else if (!s) {
                no = "the registry is full";
            }
            if (!no) {
                memset(s, 0, sizeof *s);
                s->used = 1;
                s->seq = ++G.next_seq;
                if (!++G.next_serial) ++G.next_serial;
                s->r.serial = G.next_serial;
            }
        }
        if (!no) {
            uint32_t rev = s->r.rev + 1;
            serial = s->r.serial;
            // field by field: the strings are cut again here, so no caller can leave one unterminated
            s->r = (UiReg){.serial = serial, .rev = rev, .owner = in->owner, .kind = in->kind, .variant = in->variant,
                           .flags = in->flags, .tone = in->tone, .order = in->order, .badge = in->badge,
                           .seconds = in->seconds, .icon_kind = in->icon_kind,
                           .icon_texture = ui_tex_own(in->owner, in->icon_texture),
                           .present = in->kind == MKW_UI_PAGE ? in->present : 0,
                           .button = in->kind == MKW_UI_HOME_ITEM && in->variant == MKW_UI_HOME_SHORTCUT ? in->button : 0,
                           .build = in->build, .activate = in->activate, .user = in->user};
            memcpy(s->r.id, in->id, sizeof s->r.id);       // ui_id_ok: terminated
            if (in->kind == MKW_UI_NAV_ITEM) memcpy(s->r.parent, in->parent, sizeof s->r.parent);   // ui_id_ok too
            memcpy(s->r.page, in->page, sizeof s->r.page); // "" or ui_id_ok
            memcpy(s->r.title_key, in->title_key, sizeof s->r.title_key);   // "" or ui_id_ok
            memcpy(s->r.text_key, in->text_key, sizeof s->r.text_key);
            char tmp[UI_TEXT_MAX];
            memcpy(tmp, in->icon, sizeof in->icon), tmp[sizeof in->icon - 1] = 0;
            ui_str_copy(s->r.icon, sizeof s->r.icon, tmp);
            memcpy(tmp, in->title, sizeof in->title), tmp[sizeof in->title - 1] = 0;
            ui_str_copy(s->r.title, sizeof s->r.title, tmp);
            memcpy(tmp, in->text, sizeof in->text), tmp[sizeof in->text - 1] = 0;
            ui_str_copy(s->r.text, sizeof s->r.text, tmp);
        }
        plat_mutex_unlock(&G.lock);
    }
    if (why) *why = no;
    if (serial) ui_reg_invalidate();
    return serial;
}

int ui_reg_remove(uint32_t owner, uint32_t kind, const char *id) {
    if (!id || !*id || kind > MKW_UI_DOCUMENT) return 0;
    size_t len = strlen(id);
    if (len >= 2 * UI_ID_MAX) return 0;
    int n = 0;
    plat_mutex_lock(&G.lock);
    if (kind == MKW_UI_ANY || kind == MKW_UI_ASK) {
        int k = 0;
        for (int i = 0; i < G.nasks; i++)
            if (G.asks[i].owner == owner && !strcmp(G.asks[i].id, id)) n++;
            else G.asks[k++] = G.asks[i];
        G.nasks = k;
    }
    if (kind == MKW_UI_ANY || kind == MKW_UI_DOCUMENT)
        for (int i = 0; i < UI_DOCS; i++)
            if (G.docs[i].rev && G.docs[i].owner == owner && !strcmp(G.docs[i].id, id)) {
                free(G.docs[i].text);
                G.docs[i].text = NULL, G.docs[i].rev = 0;
                n++;
            }
    for (int i = 0; i < UI_REGS && kind <= MKW_UI_WELCOME; i++) {
        Slot *s = &G.regs[i];
        if (!s->used || s->r.owner != owner) continue;
        int hit = 0, any = kind == MKW_UI_ANY;
        if (s->r.kind == MKW_UI_NAV_ITEM) {   // "page/entry"; and with its page when that goes (an entry has one)
            size_t pl = strlen(s->r.parent);
            if (any || kind == MKW_UI_NAV_ITEM)
                hit = len > pl && !memcmp(id, s->r.parent, pl) && id[pl] == '/' && !strcmp(id + pl + 1, s->r.id);
            if (any || kind == MKW_UI_PAGE) hit |= !strcmp(s->r.parent, id);
        } else if (any || kind == s->r.kind) {
            hit = !strcmp(s->r.id, id);
        }
        if (hit) slot_free_locked(s), n++;
    }
    plat_mutex_unlock(&G.lock);
    if (n) ui_reg_invalidate();
    return n;
}

int ui_reg_remove_serial(uint32_t serial) {
    plat_mutex_lock(&G.lock);
    Slot *s = serial_locked(serial);
    if (s) {
        if (s->r.kind == MKW_UI_PAGE)   // its sidebar entries have no page left
            for (int i = 0; i < UI_REGS; i++) {
                Slot *t = &G.regs[i];
                if (t->used && t->r.owner == s->r.owner && t->r.kind == MKW_UI_NAV_ITEM && !strcmp(t->r.parent, s->r.id))
                    slot_free_locked(t);
            }
        slot_free_locked(s);
    }
    plat_mutex_unlock(&G.lock);
    if (s) ui_reg_invalidate();
    return s != NULL;
}

// r is a copy on its way out: its title and text in the menu language, where it has keys and its owner's catalogs
// have them. Without the lock: a catalog may be read from the disk here.
static void localise(UiReg *r) {
    const char *t;
    if (r->title_key[0] && (t = ui_reg_mod_text(r->owner, r->title_key)) && *t) ui_str_copy(r->title, sizeof r->title, t);
    if (r->text_key[0] && (t = ui_reg_mod_text(r->owner, r->text_key)) && *t) ui_str_copy(r->text, sizeof r->text, t);
}

int ui_reg_list(uint32_t kind, uint32_t owner, const char *parent, UiReg *out, int max) {
    uint64_t seq[UI_REGS];
    int n = 0;
    if (!out || max <= 0) return 0;
    if (max > UI_REGS) max = UI_REGS;
    plat_mutex_lock(&G.lock);
    for (int i = 0; i < UI_REGS && n < max; i++) {
        const Slot *s = &G.regs[i];
        if (!s->used || s->r.kind != kind || (owner != UI_OWNER_ANY && s->r.owner != owner) ||
            (parent && strcmp(s->r.parent, parent)))
            continue;
        int at = n++;   // insertion sort: by order, owner, age
        for (; at > 0; at--) {
            const UiReg *p = &out[at - 1];
            if (p->order < s->r.order || (p->order == s->r.order &&
                (p->owner < s->r.owner || (p->owner == s->r.owner && seq[at - 1] < s->seq))))
                break;
            out[at] = out[at - 1], seq[at] = seq[at - 1];
        }
        out[at] = s->r, seq[at] = s->seq;
    }
    plat_mutex_unlock(&G.lock);
    for (int i = 0; i < n; i++) localise(&out[i]);
    return n;
}

int ui_reg_get(uint32_t serial, UiReg *out) {
    plat_mutex_lock(&G.lock);
    const Slot *s = serial_locked(serial);
    if (s && out) *out = s->r;
    plat_mutex_unlock(&G.lock);
    if (s && out) localise(out);
    return s != NULL;
}

int ui_reg_find(uint32_t owner, uint32_t kind, const char *id, UiReg *out) {
    if (!id) return 0;
    plat_mutex_lock(&G.lock);
    const Slot *s = find_locked(owner, kind, id, NULL);
    if (s && out) *out = s->r;
    plat_mutex_unlock(&G.lock);
    if (s && out) localise(out);
    return s != NULL;
}

// ---- navigation requests
int ui_reg_nav_request(uint32_t owner, const char *page_id) {
    char id[UI_ID_MAX] = "";
    if (page_id && *page_id) {
        if (!ui_id_ok(page_id)) return 0;
        memcpy(id, page_id, strlen(page_id) + 1);
    }
    plat_mutex_lock(&G.lock);
    int core = !strncmp(id, UI_CORE_PREFIX, sizeof UI_CORE_PREFIX - 1) && id[sizeof UI_CORE_PREFIX - 1];
    int ok = owner_open_locked(owner) && G.nnavs < UI_NAVS && (!id[0] || core || find_locked(owner, MKW_UI_PAGE, id, NULL));
    if (ok) {
        G.navs[G.nnavs].owner = owner;
        memcpy(G.navs[G.nnavs++].id, id, sizeof id);
    }
    plat_mutex_unlock(&G.lock);
    if (ok) ui_reg_invalidate();
    return ok;
}

int ui_reg_nav_take(uint32_t *owner, char id[UI_ID_MAX]) {
    plat_mutex_lock(&G.lock);
    int got = G.nnavs > 0;
    if (got) {
        *owner = G.navs[0].owner;
        memcpy(id, G.navs[0].id, UI_ID_MAX);
        memmove(G.navs, G.navs + 1, sizeof G.navs[0] * (size_t)--G.nnavs);
    }
    plat_mutex_unlock(&G.lock);
    return got;
}

// ---- events
void ui_reg_event(uint32_t serial, const char *item_id, uint32_t type, int32_t ivalue, double num, const char *text) {
    if (!ui_id_ok(item_id) || (type != UI_EV_ACTIVATE && type != UI_EV_VALUE)) return;
    Event e = {.serial = serial, .type = type, .ivalue = ivalue, .num = num};
    memcpy(e.id, item_id, strlen(item_id) + 1);
    ui_str_copy(e.text, sizeof e.text, text);
    plat_mutex_lock(&G.lock);
    if (serial_locked(serial)) {
        if (G.nevents == UI_EVENTS)   // a content that is never built again: its oldest event goes
            memmove(G.events, G.events + 1, sizeof G.events[0] * (size_t)--G.nevents);
        G.events[G.nevents++] = e;
    }
    plat_mutex_unlock(&G.lock);
}

void ui_reg_events_drop(uint32_t serial) {
    plat_mutex_lock(&G.lock);
    events_drop_locked(serial);
    plat_mutex_unlock(&G.lock);
}

// ---- the build pass
typedef struct {
    int item;
    MkwUiDrawFn draw;
    void *user;
} Canvas;

struct UiPass {
    MkwUiBuilder b;   // first: what the callback gets is the pass
    uint32_t serial, owner;
    UiItem items[UI_PASS_ITEMS];
    int n, dropped, disabled, list;   // list: the open list's LIST_BEGIN item + 1, 0 none
    uint64_t ns;
    Event events[UI_PASS_EVENTS];
    int nevents;
    Canvas canvases[UI_PASS_CANVASES];
    int ncanvases;
    size_t used;
    int oom;
    char language[UI_ID_MAX], profile_name[UI_TITLE_MAX];
    // a canvas's frame (allocated at the first one)
    MkwDrawVert *vtx;
    uint16_t *idx;
    MkwDrawCmd *cmd;
    uint32_t n_vtx, n_idx, n_cmd;
    float cw, ch;
    MkwUiCanvas canvas;
    _Alignas(16) char arena[UI_PASS_ARENA];
};

static _Thread_local UiPass *t_pass;     // the pass whose build callback runs on this thread
static _Thread_local UiPass *t_canvas;   // the pass whose canvas draws on this thread

// The pass of a builder call, when the call is allowed: b is what this thread's running build got.
static UiPass *pass_of(const MkwUiBuilder *b) { return b && (const void *)b == (const void *)t_pass ? t_pass : NULL; }

static void *arena(UiPass *p, size_t n, size_t align) {
    size_t at = (p->used + align - 1) & ~(align - 1);
    if (at > sizeof p->arena || n > sizeof p->arena - at) {
        p->oom = 1;
        return NULL;
    }
    p->used = at + n;
    return p->arena + at;
}

// s cut to max bytes (with the NUL) into the arena; "" costs nothing. Never NULL: without room it is "" and oom is set.
static const char *pstr(UiPass *p, const char *s, size_t max) {
    if (!s || !*s) return "";
    char tmp[UI_STRING_MAX];
    size_t n = ui_str_copy(tmp, max < sizeof tmp ? max : sizeof tmp, s);
    char *d = arena(p, n + 1, 1);
    if (!d) return "";
    memcpy(d, tmp, n + 1);
    return d;
}

static const char *const *pnames(UiPass *p, const char *const *names, int n) {
    const char **d = arena(p, sizeof(char *) * (size_t)n, _Alignof(char *));
    for (int i = 0; d && i < n; i++) d[i] = pstr(p, names[i], UI_TITLE_MAX);
    return d;
}

// A new descriptor, or NULL when the pass is full. id NULL: it takes no input.
static UiItem *item_new(UiPass *p, uint16_t kind, const char *id) {
    // (inside a list the last place stays free for its end, so the renderer never sees a list left open)
    if (p->n >= UI_PASS_ITEMS - (p->list ? 1 : 0) || (id && !ui_id_ok(id))) {
        p->dropped++;
        return NULL;
    }
    UiItem *it = &p->items[p->n];
    *it = (UiItem){.kind = kind, .flags = (uint16_t)((p->disabled ? UI_ITEMF_DISABLED : 0) | (p->list ? UI_ITEMF_IN_LIST : 0)),
                   .id = "", .label = "", .desc = "", .value = "", .fmt = "", .icon = ""};
    if (id) it->id = pstr(p, id, UI_ID_MAX);
    return it;
}

// The descriptor is whole (its strings fitted): it counts. Else the arena goes back to mark and it is left out.
static int item_done(UiPass *p, size_t mark) {
    if (p->oom) {
        p->oom = 0, p->used = mark, p->dropped++;
        return 0;
    }
    p->n++;
    return 1;
}

static void item_icon(UiPass *p, UiItem *it, const MkwUiIcon *icon) {
    if (!icon) return;
    MkwUiIcon ic = *icon;
    if (ic.kind == MKW_UI_ICON_NAMED) it->icon_kind = ic.kind, it->icon = pstr(p, ic.name, UI_ID_MAX);
    else if (ic.kind == MKW_UI_ICON_TEXTURE) it->icon_kind = ic.kind, it->texture = ui_tex_own(p->owner, ic.texture);
    else if (ic.kind == MKW_UI_ICON_AVATAR)
        it->icon_kind = ic.kind, it->texture = ui_tex_own(p->owner, ic.texture), it->icon = pstr(p, ic.name, UI_ID_MAX);
}

static const Event *event_of(const UiPass *p, const char *id, uint32_t type) {
    for (int i = 0; id && i < p->nevents; i++)
        if (p->events[i].type == type && !strcmp(p->events[i].id, id)) return &p->events[i];
    return NULL;
}

static void b_plain(const MkwUiBuilder *b, uint16_t kind, uint32_t style, const char *text) {
    UiPass *p = pass_of(b);
    if (!p) return;
    size_t mark = p->used;
    UiItem *it = item_new(p, kind, NULL);
    if (!it) return;
    it->style = style;
    it->label = pstr(p, text, UI_STRING_MAX);
    item_done(p, mark);
}

static void b_section(const MkwUiBuilder *b, const char *title) { b_plain(b, UI_ITEM_SECTION, 0, title); }
static void b_text(const MkwUiBuilder *b, uint32_t tone, const char *text) {
    b_plain(b, UI_ITEM_TEXT, tone <= MKW_UI_TONE_ERROR ? tone : MKW_UI_TONE_NORMAL, text);
}
static void b_busy(const MkwUiBuilder *b, const char *text) { b_plain(b, UI_ITEM_BUSY, 0, text); }

static float size_ok(float v) { return v >= 0 && v <= 8192 ? v : 0; }   // NaN too: 0

static void b_spacer(const MkwUiBuilder *b, float height) {
    UiPass *p = pass_of(b);
    UiItem *it = p ? item_new(p, UI_ITEM_SPACER, NULL) : NULL;
    if (it) it->h = size_ok(height), p->n++;
}

static void b_image(const MkwUiBuilder *b, uint32_t texture, float width, float height) {
    UiPass *p = pass_of(b);
    UiItem *it = p ? item_new(p, UI_ITEM_IMAGE, NULL) : NULL;
    if (it) it->texture = ui_tex_own(p->owner, texture), it->w = size_ok(width), it->h = size_ok(height), p->n++;
}

static void b_disabled(const MkwUiBuilder *b, int on) {
    UiPass *p = pass_of(b);
    if (p) p->disabled = on != 0;
}

// The start of every row: its descriptor with id, label and desc.
static UiItem *row_new(UiPass *p, uint16_t kind, const char *id, const char *label, const char *desc) {
    UiItem *it = item_new(p, kind, id ? id : "");
    if (!it) return NULL;
    it->label = pstr(p, label, UI_TITLE_MAX);
    it->desc = pstr(p, desc, UI_STRING_MAX);
    return it;
}

static int b_row_toggle(const MkwUiBuilder *b, const char *id, const char *label, const char *desc, int *on) {
    UiPass *p = pass_of(b);
    if (!p || !on) {
        if (p) p->dropped++;
        return 0;
    }
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_TOGGLE, id, label, desc);
    if (!it) return 0;
    const Event *e = event_of(p, id, UI_EV_VALUE);
    if (e) *on = e->ivalue != 0;
    it->ivalue = *on != 0;
    return item_done(p, mark) && e;
}

static int b_row_choice(const MkwUiBuilder *b, const char *id, const char *label, const char *desc,
                        const char *const *names, int n, int *current) {
    UiPass *p = pass_of(b);
    if (!p || !current || !names || n < 1 || n > UI_CHOICES) {
        if (p) p->dropped++;
        return 0;
    }
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_CHOICE, id, label, desc);
    if (!it) return 0;
    const Event *e = event_of(p, id, UI_EV_VALUE);
    if (e && (e->ivalue < 0 || e->ivalue >= n)) e = NULL;   // the list changed under the player's pick
    if (e) *current = e->ivalue;
    it->names = pnames(p, names, n);
    it->n_names = n;
    it->ivalue = *current >= 0 && *current < n ? *current : -1;
    return item_done(p, mark) && e;
}

// printf with exactly one double conversion and nothing else that reads an argument: what the renderer may hand to
// snprintf with one double.
static int fmt_ok(const char *f) {
    int conv = 0;
    for (; *f; f++) {
        if (*f != '%') continue;
        if (*++f == '%') continue;
        while (*f == '-' || *f == '+' || *f == ' ' || *f == '0' || *f == '#') f++;
        while (*f >= '0' && *f <= '9') f++;
        if (*f == '.') f++;
        while (*f >= '0' && *f <= '9') f++;
        if (*f != 'f' && *f != 'F' && *f != 'g' && *f != 'G' && *f != 'e' && *f != 'E') return 0;   // the NUL too
        conv++;
    }
    return conv == 1;
}

static int b_row_range(const MkwUiBuilder *b, const char *id, const char *label, const char *desc, double lo,
                       double hi, double step, const char *fmt, double *value) {
    UiPass *p = pass_of(b);
    if (!p || !value || !(lo < hi) || !(hi - lo <= 1e15) || !(lo >= -1e15)) {   // NaN and infinities too
        if (p) p->dropped++;
        return 0;
    }
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_RANGE, id, label, desc);
    if (!it) return 0;
    const Event *e = event_of(p, id, UI_EV_VALUE);
    if (e && !(e->num >= lo && e->num <= hi)) e = NULL;
    if (e) *value = e->num;
    double v = *value;
    it->lo = lo, it->hi = hi;
    it->step = step > 0 && step <= hi - lo ? step : (hi - lo) / 100;
    it->num = v >= lo && v <= hi ? v : v > hi ? hi : lo;   // a NaN shows as lo
    char f[64];
    ui_str_copy(f, sizeof f, fmt);
    it->fmt = pstr(p, fmt && strlen(f) < sizeof f - 1 && fmt_ok(f) ? f : "%g", sizeof f);   // a cut format is not used
    return item_done(p, mark) && e;
}

// 1 when a field with flags takes the byte c (a character set is ASCII; without one every character is taken).
static int input_ok(uint32_t flags, unsigned char c) {
    int digit = c >= '0' && c <= '9', letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (flags & MKW_INPUT_DIGITS) return digit;
    if (flags & MKW_INPUT_CODE) return digit || letter;
    if (flags & MKW_INPUT_NAME) return digit || letter || c == '_' || c == '-';
    return 1;
}

// A text row. What the player typed goes through the field's rules once more here (the keyboard keeps them, an event
// from anywhere else must too): characters outside the set are left out, a code's letters become capitals, and no
// more than max_chars characters are taken.
static int text_row(const MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *buf, int cap,
                    uint32_t flags, int min_chars, int max_chars, const char *rule) {
    UiPass *p = pass_of(b);
    if (!p || !buf || cap < 2) {
        if (p) p->dropped++;
        return 0;
    }
    if (cap > UI_TEXT_MAX) cap = UI_TEXT_MAX;
    flags &= MKW_INPUT_PASSWORD | MKW_INPUT_DIGITS | MKW_INPUT_NAME | MKW_INPUT_CODE;
    if (max_chars <= 0 || max_chars > cap - 1) max_chars = cap - 1;
    if (min_chars < 0) min_chars = 0;
    if (min_chars > max_chars) min_chars = max_chars;
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_TEXT_FIELD, id, label, hint);
    if (!it) return 0;
    const Event *e = event_of(p, id, UI_EV_VALUE);
    if (e) {
        char in[UI_TEXT_MAX], out[UI_TEXT_MAX];
        ui_str_copy(in, sizeof in, e->text);
        size_t n = 0;
        int chars = 0;
        for (const unsigned char *s = (const unsigned char *)in; *s && chars < max_chars;) {
            size_t len = *s < 0x80 ? 1 : (*s & 0xe0) == 0xc0 ? 2 : (*s & 0xf0) == 0xe0 ? 3 : 4;   // ui_str_copy: whole
            if (len == 1 && !input_ok(flags, *s)) {
                s++;
                continue;
            }
            if (len > 1 && (flags & (MKW_INPUT_DIGITS | MKW_INPUT_NAME | MKW_INPUT_CODE))) {
                s += len;
                continue;
            }
            memcpy(out + n, s, len);
            if ((flags & MKW_INPUT_CODE) && !(flags & MKW_INPUT_DIGITS) && out[n] >= 'a' && out[n] <= 'z') out[n] -= 'a' - 'A';
            n += len, s += len, chars++;
        }
        out[n] = 0;
        ui_str_copy(buf, (size_t)cap, out);
    }
    char cur[UI_TEXT_MAX];   // the plugin's buffer may lack its NUL: no read past cap
    size_t n = 0;
    while (n < (size_t)cap - 1 && buf[n]) n++;
    memcpy(cur, buf, n), cur[n] = 0;
    it->value = pstr(p, cur, UI_TEXT_MAX);
    it->ivalue = cap - 1;
    it->style = flags;
    it->lo = min_chars, it->hi = max_chars;
    it->fmt = pstr(p, rule, UI_TEXT_MAX);
    return item_done(p, mark) && e;
}

static int b_row_text(const MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *buf, int cap,
                      uint32_t flags) {
    return text_row(b, id, label, hint, buf, cap, flags, 0, 0, NULL);
}

static int b_row_text2(const MkwUiBuilder *b, const char *id, const char *label, const char *hint, char *buf, int cap,
                       const MkwUiTextRule *rule) {
    MkwUiTextRule r = {0};
    uint32_t size = 0;
    if (rule) memcpy(&size, rule, sizeof size);
    if (rule && size >= offsetof(MkwUiTextRule, flags) + sizeof r.flags) memcpy(&r, rule, size < sizeof r ? size : sizeof r);
    return text_row(b, id, label, hint, buf, cap, r.flags, r.min_chars, r.max_chars, r.rule);
}

static int b_row_action(const MkwUiBuilder *b, const char *id, const char *label, const char *value, const char *desc) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_ACTION, id, label, desc);
    if (!it) return 0;
    it->value = pstr(p, value, UI_TEXT_MAX);
    return item_done(p, mark) && event_of(p, id, UI_EV_ACTIVATE);
}

static int b_button(const MkwUiBuilder *b, const char *id, const char *label, uint32_t style) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_BUTTON, id, label, NULL);
    if (!it) return 0;
    it->style = style <= MKW_UI_BUTTON_DANGER ? style : MKW_UI_BUTTON_NORMAL;
    return item_done(p, mark) && event_of(p, id, UI_EV_ACTIVATE);
}

static int b_card(const MkwUiBuilder *b, const char *id, const char *title, const char *text, const MkwUiIcon *icon,
                  uint32_t tone) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_CARD, id, title, NULL);
    if (!it) return 0;
    it->value = pstr(p, text, UI_STRING_MAX);
    it->style = tone <= MKW_UI_TONE_ERROR ? tone : MKW_UI_TONE_NORMAL;
    item_icon(p, it, icon);
    return item_done(p, mark) && event_of(p, id, UI_EV_ACTIVATE);
}

static void b_list_end(const MkwUiBuilder *b) {
    UiPass *p = pass_of(b);
    if (!p || !p->list) return;   // an end without its begin: ignored
    p->list = 0;
    if (p->n < UI_PASS_ITEMS) {   // (begin kept this place free)
        p->items[p->n] = (UiItem){.kind = UI_ITEM_LIST_END, .id = "", .label = "", .desc = "", .value = "", .fmt = "",
                                  .icon = ""};
        p->n++;
    }
}

static void b_list_begin(const MkwUiBuilder *b, const char *id, const char *empty_text) {
    UiPass *p = pass_of(b);
    if (!p) return;
    if (p->list) b_list_end(b);   // no nesting: the open one ends here
    if (p->n >= UI_PASS_ITEMS - 1) {   // room for its end too, so a list is never left open
        p->dropped++;
        return;
    }
    size_t mark = p->used;
    UiItem *it = item_new(p, UI_ITEM_LIST_BEGIN, id ? id : "");
    if (!it) return;
    it->value = pstr(p, empty_text, UI_TEXT_MAX);
    if (item_done(p, mark)) p->list = p->n;
}

static int list_item(UiPass *p, const MkwUiListItem *li) {
    if (!p->list) {   // outside a list
        p->dropped++;
        return 0;
    }
    int n_actions = li->n_actions;
    if (n_actions < 0 || !li->actions) n_actions = 0;
    if (n_actions > UI_ACTIONS) n_actions = UI_ACTIONS;
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_LIST_ITEM, li->id, li->title, li->subtitle);
    if (!it) return 0;
    it->value = pstr(p, li->detail, UI_TEXT_MAX);
    it->ivalue = li->badge;
    it->style = li->tone <= MKW_UI_TONE_ERROR ? li->tone : MKW_UI_TONE_NORMAL;
    if (li->flags & MKW_UI_DISABLED) it->flags |= UI_ITEMF_DISABLED;
    if (li->flags & MKW_UI_BUSY) it->flags |= UI_ITEMF_BUSY;
    item_icon(p, it, &li->icon);
    if (n_actions) it->names = pnames(p, li->actions, n_actions), it->n_names = n_actions;
    if (!item_done(p, mark)) return 0;
    p->items[p->list - 1].ivalue++;
    const Event *e = event_of(p, li->id, UI_EV_ACTIVATE);
    return e && e->ivalue >= 0 && e->ivalue <= n_actions ? 1 + e->ivalue : 0;
}

static int b_list_item(const MkwUiBuilder *b, const char *id, const char *title, const char *detail,
                       const MkwUiIcon *icon, int32_t badge, const char *const *actions, int n_actions) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    MkwUiListItem li = {.size = sizeof li, .id = id, .title = title, .detail = detail, .badge = badge,
                        .actions = actions, .n_actions = n_actions};
    if (icon) li.icon = *icon;
    return list_item(p, &li);
}

static int b_list_item2(const MkwUiBuilder *b, const MkwUiListItem *item) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    MkwUiListItem li = {0};
    uint32_t size = 0;
    if (item) memcpy(&size, item, sizeof size);
    if (size < offsetof(MkwUiListItem, title) + sizeof li.title) {   // not even an id and a title
        p->dropped++;
        return 0;
    }
    memcpy(&li, item, size < sizeof li ? size : sizeof li);
    return list_item(p, &li);
}

static void b_progress(const MkwUiBuilder *b, const char *label, float fraction, const char *text, uint32_t tone) {
    UiPass *p = pass_of(b);
    if (!p) return;
    size_t mark = p->used;
    UiItem *it = item_new(p, UI_ITEM_PROGRESS, NULL);
    if (!it) return;
    it->label = pstr(p, label, UI_TITLE_MAX);
    it->value = pstr(p, text, UI_TEXT_MAX);
    it->num = fraction >= 0 ? (fraction <= 1 ? fraction : 1) : -1;   // a NaN too: no end known
    it->style = tone <= MKW_UI_TONE_ERROR ? tone : MKW_UI_TONE_NORMAL;
    item_done(p, mark);
}

static int b_ask(const MkwUiBuilder *b, const char *id, const char *title, const char *text,
                 const char *const *answers, int n, uint32_t style) {
    UiPass *p = pass_of(b);
    if (!p) return 0;
    if (!answers || n < 1 || n > UI_ANSWERS || !ui_id_ok(id)) {
        p->dropped++;
        return 0;
    }
    const Event *e = event_of(p, id, UI_EV_ACTIVATE);
    if (e) return e->ivalue >= 0 && e->ivalue < n ? 1 + e->ivalue : -1;   // answered: the question is gone
    size_t mark = p->used;
    UiItem *it = row_new(p, UI_ITEM_ASK, id, title, NULL);
    if (!it) return 0;
    it->flags = 0;   // a question is never greyed out, nor part of a list
    it->value = pstr(p, text, UI_STRING_MAX);
    it->names = pnames(p, answers, n), it->n_names = n;
    it->style = style <= MKW_UI_BUTTON_DANGER ? style : MKW_UI_BUTTON_NORMAL;
    item_done(p, mark);
    return 0;
}

static void b_document(const MkwUiBuilder *b, const char *doc_id) {
    UiPass *p = pass_of(b);
    if (!p) return;
    size_t mark = p->used;
    UiItem *it = item_new(p, UI_ITEM_DOCUMENT, doc_id ? doc_id : "");
    if (it) item_done(p, mark);
}

static void b_canvas(const MkwUiBuilder *b, const char *id, float width, float height, MkwUiDrawFn draw, void *user) {
    UiPass *p = pass_of(b);
    if (!p) return;
    if (!draw || p->ncanvases == UI_PASS_CANVASES || !(height > 0)) {
        p->dropped++;
        return;
    }
    size_t mark = p->used;
    UiItem *it = item_new(p, UI_ITEM_CANVAS, id ? id : "");
    if (!it) return;
    it->w = size_ok(width), it->h = size_ok(height);
    if (item_done(p, mark)) p->canvases[p->ncanvases++] = (Canvas){p->n - 1, draw, user};
}

static int b_was_activated(const MkwUiBuilder *b, const char *id) {
    UiPass *p = pass_of(b);
    return p && event_of(p, id, UI_EV_ACTIVATE) != NULL;
}

// The text of key in the pass's owner's catalogs, in the menu language; fallback (as given) when there is none.
static const char *b_tr(const MkwUiBuilder *b, const char *key, const char *fallback) {
    UiPass *p = pass_of(b);
    const char *t = p ? ui_reg_mod_text(p->owner, key) : NULL;
    return t && *t ? t : fallback;
}

// The same with its {names} filled in, in the pass's arena: the build's to use until it returns.
static const char *b_trf(const MkwUiBuilder *b, const char *key, const char *fallback, const char *const *names,
                         const char *const *values, int n) {
    UiPass *p = pass_of(b);
    const char *t = b_tr(b, key, fallback);
    if (!p || !t) return t;
    char tmp[UI_STRING_MAX];
    size_t len = ui_str_format(tmp, sizeof tmp, t, names, values, n);
    char *d = arena(p, len + 1, 1);
    if (!d) {   // no room left in this build: the text as it is in the catalog, and the build says it left something out
        p->oom = 0, p->dropped++;
        return t;
    }
    memcpy(d, tmp, len + 1);
    return d;
}

UiPass *ui_pass_new(void) { return calloc(1, sizeof(UiPass)); }

void ui_pass_free(UiPass *p) {
    if (!p) return;
    free(p->vtx), free(p->idx), free(p->cmd);
    free(p);
}

const UiItem *ui_pass_items(const UiPass *p, int *n) {
    *n = p->n;
    return p->items;
}

int ui_pass_dropped(const UiPass *p) { return p->dropped; }
uint64_t ui_pass_build_ns(const UiPass *p) { return p->ns; }
uint32_t ui_pass_owner(const UiPass *p) { return p->owner; }

static void pass_reset(UiPass *p) {
    p->n = p->dropped = p->disabled = p->list = p->nevents = p->ncanvases = p->oom = 0;
    p->used = 0, p->ns = 0, p->n_vtx = p->n_idx = p->n_cmd = 0;
    p->serial = 0;
}

struct BuildCall { MkwUiBuildFn fn; UiPass *p; void *user; };
static void call_build(void *arg) {
    struct BuildCall *c = arg;
    c->fn(&c->p->b, c->user);
}

int ui_reg_build(UiPass *p, uint32_t serial, const UiBuildInfo *info) {
    pass_reset(p);
    struct BuildCall c = {NULL, p, NULL};
    plat_mutex_lock(&G.lock);
    const Slot *s = serial_locked(serial);
    if (s && s->r.build) {
        c.fn = s->r.build, c.user = s->r.user;
        p->serial = serial, p->owner = s->r.owner;
        int keep = 0;   // its events move into the pass: reported by this build, gone after it
        for (int i = 0; i < G.nevents; i++) {
            if (G.events[i].serial != serial) G.events[keep++] = G.events[i];
            else if (p->nevents < UI_PASS_EVENTS) p->events[p->nevents++] = G.events[i];
        }
        G.nevents = keep;
    }
    plat_mutex_unlock(&G.lock);
    if (!c.fn) return UI_BUILD_GONE;
    ui_str_copy(p->language, sizeof p->language, info ? info->language : NULL);
    ui_str_copy(p->profile_name, sizeof p->profile_name, info ? info->profile_name : NULL);
    p->b = (MkwUiBuilder){
        .size = sizeof(MkwUiBuilder), .host = info ? info->host : 0, .scale = info ? info->scale : 1,
        .opened = info && info->opened, .language = p->language, .profile_name = p->profile_name,
        .section = b_section, .text = b_text, .busy = b_busy, .spacer = b_spacer, .image = b_image,
        .disabled = b_disabled, .row_toggle = b_row_toggle, .row_choice = b_row_choice, .row_range = b_row_range,
        .row_text = b_row_text, .row_action = b_row_action, .button = b_button, .card = b_card,
        .list_begin = b_list_begin, .list_item = b_list_item, .list_end = b_list_end, .canvas = b_canvas,
        .was_activated = b_was_activated, .list_item2 = b_list_item2, .row_text2 = b_row_text2,
        .progress = b_progress, .ask = b_ask, .document = b_document, .tr = b_tr, .trf = b_trf};
    UiPass *outer = t_pass;   // (a build inside a build is the runtime's own doing: owner 0's pages)
    PlatCrash why = {0};
    uint64_t t0 = plat_now_ns();
    t_pass = p;
    int ok = p->owner == UI_OWNER_CORE ? (call_build(&c), 1) : guarded(call_build, &c, &why);
    if (ok && p->list) b_list_end(&p->b);   // what the callback left open closes here
    t_pass = outer;
    p->ns = plat_now_ns() - t0;
    if (!ok) {
        uint32_t owner = p->owner;
        pass_reset(p);
        owner_faulted(owner, "a page's build", &why);
        return UI_BUILD_FAULT;
    }
    return UI_BUILD_OK;
}

// ---- a canvas's frame. What the plugin hands over is copied first and checked on the copy: its memory may change
// under us (the rule of plugin_overlay.cpp's triangles, whose checks these are).
static void canvas_triangles(const MkwUiCanvas *c, const MkwDrawList *lists, int n) {
    UiPass *p = t_canvas;
    if (!p || c != &p->canvas || !lists || n <= 0) return;
    for (int k = 0; k < n; k++) {
        const MkwDrawList l = lists[k];
        if (!l.vtx || !l.idx || !l.cmd || !l.n_vtx || !l.n_idx || !l.n_cmd) continue;
        if (l.n_vtx > UI_CANVAS_VTX - p->n_vtx || l.n_idx > UI_CANVAS_IDX - p->n_idx) break;   // the frame's all
        uint32_t v0 = p->n_vtx, i0 = p->n_idx;
        memcpy(p->vtx + v0, l.vtx, (size_t)l.n_vtx * sizeof *l.vtx);
        memcpy(p->idx + i0, l.idx, (size_t)l.n_idx * sizeof *l.idx);
        p->n_vtx += l.n_vtx, p->n_idx += l.n_idx;
        for (uint32_t i = 0; i < l.n_cmd && p->n_cmd < UI_CANVAS_CMD; i++) {
            MkwDrawCmd m = l.cmd[i];
            if (!m.idx_count || m.idx_count % 3 || m.idx_offset > l.n_idx || m.idx_count > l.n_idx - m.idx_offset ||
                m.vtx_offset >= l.n_vtx)
                continue;
            if (m.texture && !ui_tex_own(p->owner, m.texture)) continue;   // another mod's texture, or none
            if (!(m.clip[0] > 0)) m.clip[0] = 0;   // NaN too
            if (!(m.clip[1] > 0)) m.clip[1] = 0;
            if (!(m.clip[2] < p->cw)) m.clip[2] = p->cw;
            if (!(m.clip[3] < p->ch)) m.clip[3] = p->ch;
            if (!(m.clip[0] < m.clip[2]) || !(m.clip[1] < m.clip[3])) continue;
            uint32_t room = l.n_vtx - m.vtx_offset, bad = 0;
            const uint16_t *idx = p->idx + i0 + m.idx_offset;
            for (uint32_t j = 0; j < m.idx_count; j++) bad |= idx[j] >= room;
            if (bad) continue;
            m.vtx_offset += v0, m.idx_offset += i0;
            p->cmd[p->n_cmd++] = m;
        }
    }
}

struct DrawCall { MkwUiDrawFn fn; const MkwUiCanvas *c; void *user; };
static void call_draw(void *arg) {
    struct DrawCall *c = arg;
    c->fn(c->c, c->user);
}

int ui_reg_canvas(UiPass *p, int item, float width, float height, float scale, float dt, UiCanvasDraw *out) {
    *out = (UiCanvasDraw){0};
    const Canvas *cv = NULL;
    for (int i = 0; i < p->ncanvases; i++)
        if (p->canvases[i].item == item) cv = &p->canvases[i];
    if (!cv || !(width > 0) || !(height > 0)) return 0;
    if (!p->vtx) {
        p->vtx = malloc(sizeof *p->vtx * UI_CANVAS_VTX);
        p->idx = malloc(sizeof *p->idx * UI_CANVAS_IDX);
        p->cmd = malloc(sizeof *p->cmd * UI_CANVAS_CMD);
        if (!p->vtx || !p->idx || !p->cmd) {
            free(p->vtx), free(p->idx), free(p->cmd);
            p->vtx = NULL, p->idx = NULL, p->cmd = NULL;
            return 0;
        }
    }
    p->n_vtx = p->n_idx = p->n_cmd = 0;
    p->cw = width, p->ch = height;
    p->canvas = (MkwUiCanvas){.size = sizeof(MkwUiCanvas), .width = width, .height = height, .scale = scale,
                              .dt = dt < 0.0001f ? 0.0001f : dt > 0.1f ? 0.1f : dt, .triangles = canvas_triangles};
    struct DrawCall c = {cv->draw, &p->canvas, cv->user};
    UiPass *outer = t_canvas;
    PlatCrash why = {0};
    t_canvas = p;
    int ok = p->owner == UI_OWNER_CORE ? (call_draw(&c), 1) : guarded(call_draw, &c, &why);
    t_canvas = outer;
    if (!ok) {
        uint32_t owner = p->owner;
        pass_reset(p);
        owner_faulted(owner, "a canvas's draw", &why);
        return -1;
    }
    *out = (UiCanvasDraw){p->vtx, p->idx, p->cmd, p->n_vtx, p->n_idx, p->n_cmd};
    return 1;
}

int ui_reg_activate(uint32_t serial) {
    struct FaultCall c = {0};
    uint32_t owner = 0;
    plat_mutex_lock(&G.lock);
    const Slot *s = serial_locked(serial);
    if (s && !(s->r.flags & MKW_UI_DISABLED)) c.cb = s->r.activate, c.user = s->r.user, owner = s->r.owner;
    plat_mutex_unlock(&G.lock);
    if (!c.cb) return 0;
    PlatCrash why = {0};
    if (owner == UI_OWNER_CORE) call_fault(&c);
    else if (!guarded(call_fault, &c, &why)) {
        owner_faulted(owner, "an item's activate", &why);
        return -1;
    }
    return 1;
}

// ---- questions
uint32_t ui_reg_ask(const UiAsk *in, const char **why) {
    const char *no = NULL;
    uint32_t token = 0;
    if (!in) no = "no question";
    else if (in->owner >= UI_OWNERS) no = "no such owner";
    else if (!ui_id_ok(in->id)) no = "the id must be 1 to 63 of letters, digits and . _ - : /";
    else if (in->kind > UI_ASK_URL) no = "no such kind of question";
    else if (in->kind == UI_ASK_QUESTION && (in->n_answers < 1 || in->n_answers > UI_ANSWERS)) no = "a question has 1 to 4 answers";
    if (!no) {
        UiAsk a = {.owner = in->owner, .kind = in->kind, .n_answers = in->kind == UI_ASK_QUESTION ? in->n_answers : 0,
                   .style = in->style <= MKW_UI_BUTTON_DANGER ? in->style : MKW_UI_BUTTON_NORMAL, .answer = in->answer,
                   .user = in->user};
        char tmp[UI_STRING_MAX];   // each string cut again here, so no caller can leave one unterminated
        memcpy(a.id, in->id, sizeof a.id);
        memcpy(tmp, in->title, sizeof in->title), tmp[sizeof in->title - 1] = 0;
        ui_str_copy(a.title, sizeof a.title, tmp);
        memcpy(tmp, in->text, sizeof in->text), tmp[sizeof in->text - 1] = 0;
        ui_str_copy(a.text, sizeof a.text, tmp);
        for (int i = 0; i < a.n_answers; i++) {
            memcpy(tmp, in->answers[i], sizeof in->answers[i]), tmp[sizeof in->answers[i] - 1] = 0;
            ui_str_copy(a.answers[i], sizeof a.answers[i], tmp);
            if (!a.answers[i][0]) no = "an answer has no text";
        }
        if (!a.title[0] && !a.text[0]) no = "a question needs a title or a text";
        if (!no) {
            plat_mutex_lock(&G.lock);
            int at = -1, have = 0;
            for (int i = 0; i < G.nasks; i++)
                if (G.asks[i].owner == a.owner) {
                    have++;
                    if (!strcmp(G.asks[i].id, a.id)) at = i;
                }
            if (!owner_open_locked(a.owner)) no = "its plugin's UI is closed (it faulted, declined or was disabled)";
            else if (at < 0 && a.owner != UI_OWNER_CORE && have >= UI_OWNER_ASKS) no = "too many questions waiting for one plugin";
            else if (at < 0 && G.nasks == UI_ASKS) no = "too many questions waiting";
            else {
                if (at < 0) at = G.nasks++;
                if (!++G.next_token) ++G.next_token;
                a.token = token = G.next_token;   // a new token: the host shows the new wording
                G.asks[at] = a;
            }
            plat_mutex_unlock(&G.lock);
        }
    }
    if (why) *why = no;
    if (token) ui_reg_invalidate();
    return token;
}

int ui_reg_ask_peek(UiAsk *out) {
    plat_mutex_lock(&G.lock);
    int got = G.nasks > 0;
    if (got && out) *out = G.asks[0];
    plat_mutex_unlock(&G.lock);
    return got;
}

struct AnswerCall { void (*cb)(void *user, const char *id, int32_t answer); void *user; const char *id; int32_t answer; };
static void call_answer(void *p) {
    struct AnswerCall *c = p;
    c->cb(c->user, c->id, c->answer);
}

int ui_reg_ask_answer(uint32_t token, int32_t answer) {
    UiAsk a = {0};
    int found = 0;
    plat_mutex_lock(&G.lock);
    for (int i = 0; i < G.nasks && !found; i++) {
        if (G.asks[i].token != token) continue;
        a = G.asks[i];
        memmove(G.asks + i, G.asks + i + 1, sizeof G.asks[0] * (size_t)(--G.nasks - i));
        found = 1;
    }
    plat_mutex_unlock(&G.lock);
    if (!found) return 0;
    ui_reg_invalidate();
    if (!a.answer) return 0;
    if (answer < 0 || answer >= a.n_answers) answer = -1;
    struct AnswerCall c = {a.answer, a.user, a.id, answer};
    PlatCrash why = {0};
    if (a.owner == UI_OWNER_CORE) call_answer(&c);
    else if (!guarded(call_answer, &c, &why)) {
        owner_faulted(a.owner, "a question's answer", &why);
        return -1;
    }
    return 1;
}

// ---- documents
int ui_reg_doc_set(uint32_t owner, const char *id, const char *utf8, size_t len, const char **why) {
    const char *no = NULL;
    char *text = NULL;
    if (owner >= UI_OWNERS) no = "no such owner";
    else if (!ui_id_ok(id)) no = "the id must be 1 to 63 of letters, digits and . _ - : /";
    else if (utf8) {
        // the plugin's bytes are read here, before the lock: first as they are (they need no NUL), then sanitised
        if (len > UI_DOC_MAX) {   // cut at a whole character
            len = UI_DOC_MAX;
            while (len && ((unsigned char)utf8[len] & 0xc0) == 0x80) len--;
        }
        char *raw = malloc(len + 1);
        text = malloc(len + 1);
        if (!raw || !text) no = "no memory for the document";
        else {
            memcpy(raw, utf8, len);
            raw[len] = 0;
            ui_str_copy(text, len + 1, raw);   // (a NUL inside ends it)
        }
        free(raw);
    }
    if (no) {
        free(text);
        if (why) *why = no;
        return 0;
    }
    char *old = NULL;
    plat_mutex_lock(&G.lock);
    int at = -1, spare = -1, have = 0;
    for (int i = 0; i < UI_DOCS; i++) {
        if (!G.docs[i].rev) {
            if (spare < 0) spare = i;
        } else if (G.docs[i].owner == owner) {
            have++;
            if (!strcmp(G.docs[i].id, id)) at = i;
        }
    }
    if (!owner_open_locked(owner)) no = "its plugin's UI is closed (it faulted, declined or was disabled)";
    else if (!text) {
        if (at >= 0) old = G.docs[at].text, G.docs[at].text = NULL, G.docs[at].rev = 0;
    } else if (at < 0 && owner != UI_OWNER_CORE && have >= UI_OWNER_DOCS) no = "too many documents for one plugin";
    else if (at < 0 && spare < 0) no = "too many documents";
    else {
        if (at < 0) at = spare;
        old = G.docs[at].text;
        G.docs[at].text = text, text = NULL;
        G.docs[at].owner = owner;
        memcpy(G.docs[at].id, id, strlen(id) + 1);
        if (!++G.next_doc_rev) ++G.next_doc_rev;
        G.docs[at].rev = G.next_doc_rev;
    }
    plat_mutex_unlock(&G.lock);
    free(old);
    free(text);
    if (why) *why = no;
    if (!no) ui_reg_invalidate();
    return !no;
}

uint32_t ui_reg_doc_rev(uint32_t owner, const char *id) {
    uint32_t rev = 0;
    if (!id || !*id) return 0;
    plat_mutex_lock(&G.lock);
    for (int i = 0; i < UI_DOCS && !rev; i++)
        if (G.docs[i].rev && G.docs[i].owner == owner && !strcmp(G.docs[i].id, id)) rev = G.docs[i].rev;
    plat_mutex_unlock(&G.lock);
    return rev;
}

char *ui_reg_doc_copy(uint32_t owner, const char *id, uint32_t *rev) {
    char *copy = NULL;
    if (rev) *rev = 0;
    if (!id || !*id) return NULL;
    plat_mutex_lock(&G.lock);
    for (int i = 0; i < UI_DOCS && !copy; i++) {
        if (!G.docs[i].rev || G.docs[i].owner != owner || strcmp(G.docs[i].id, id)) continue;
        size_t n = strlen(G.docs[i].text);
        copy = malloc(n + 1);
        if (!copy) break;
        memcpy(copy, G.docs[i].text, n + 1);
        if (rev) *rev = G.docs[i].rev;
    }
    plat_mutex_unlock(&G.lock);
    return copy;
}
