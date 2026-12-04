// Linux: a power profile held for the process through power-profiles-daemon's HoldProfile (D-Bus, system bus), the
// call a game makes to have the "performance" profile while it runs. libdbus-1 is loaded at run time (SDL3 loads it
// too), so a system without it only loses the hold. The daemon drops the hold when our connection closes (the process
// ends, a crash included), on ReleaseProfile, or when the user picks another profile.
// API: https://freedesktop-team.pages.debian.net/power-profiles-daemon/gdbus-org.freedesktop.UPower.PowerProfiles.html
// (its bus name before 0.21 was net.hadess.PowerProfiles; tuned's ppd shim answers the same calls).
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

// The few libdbus types used, by their ABI (dbus-errors.h, dbus-protocol.h, dbus-shared.h of libdbus-1.so.3).
typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;
typedef struct {
    const char *name, *message;
    unsigned int dummy;   // dummy1..dummy5, one bit each
    void *padding1;
} DBusError;
enum { DBUS_BUS_SYSTEM = 1, DBUS_TYPE_INVALID = 0, DBUS_TYPE_STRING = 's', DBUS_TYPE_UINT32 = 'u' };

static struct {
    void (*error_init)(DBusError *);
    void (*error_free)(DBusError *);
    DBusConnection *(*bus_get_private)(int, DBusError *);
    void (*set_exit_on_disconnect)(DBusConnection *, unsigned);
    DBusMessage *(*new_method_call)(const char *, const char *, const char *, const char *);
    unsigned (*append_args)(DBusMessage *, int, ...);
    DBusMessage *(*send_block)(DBusConnection *, DBusMessage *, int, DBusError *);
    unsigned (*get_args)(DBusMessage *, DBusError *, int, ...);
    void (*unref)(DBusMessage *);
    DBusConnection *conn;
    const char *dest, *path;   // the daemon's bus name and object that answered
    uint32_t cookie;
    int open;                  // 1 connected, -1 unavailable
} D;

static const char *const NAMES[][2] = {
    {"org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles"},
    {"net.hadess.PowerProfiles", "/net/hadess/PowerProfiles"},
};

static int dbus_open(char *why, size_t n) {
    if (D.open) return D.open > 0;
    D.open = -1;
    void *lib = plat_lib_open("libdbus-1.so.3");
    if (!lib) return snprintf(why, n, "no libdbus-1.so.3"), 0;
#define SYM(f, s) *(void **)&D.f = plat_lib_sym(lib, s)
    SYM(error_init, "dbus_error_init");
    SYM(error_free, "dbus_error_free");
    SYM(bus_get_private, "dbus_bus_get_private");
    SYM(set_exit_on_disconnect, "dbus_connection_set_exit_on_disconnect");
    SYM(new_method_call, "dbus_message_new_method_call");
    SYM(append_args, "dbus_message_append_args");
    SYM(send_block, "dbus_connection_send_with_reply_and_block");
    SYM(get_args, "dbus_message_get_args");
    SYM(unref, "dbus_message_unref");
#undef SYM
    if (!D.error_init || !D.error_free || !D.bus_get_private || !D.set_exit_on_disconnect || !D.new_method_call ||
        !D.append_args || !D.send_block || !D.get_args || !D.unref)
        return snprintf(why, n, "libdbus-1 lacks a function"), 0;
    DBusError e;
    D.error_init(&e);
    D.conn = D.bus_get_private(DBUS_BUS_SYSTEM, &e);
    if (!D.conn) {
        snprintf(why, n, "no system bus (%s)", e.message ? e.message : "?");
        D.error_free(&e);
        return 0;
    }
    D.set_exit_on_disconnect(D.conn, 0);   // libdbus would end the process if the bus went away
    D.open = 1;
    return 1;
}

// One call to the daemon: HoldProfile (profile set) or ReleaseProfile (cookie). 1 when it answered.
static int call(const char *dest, const char *path, const char *profile, const char *reason, const char *app,
                char *why, size_t n) {
    char iface[64];
    snprintf(iface, sizeof iface, "%s", dest);   // the interface is named as the bus name
    DBusMessage *m = D.new_method_call(dest, path, iface, profile ? "HoldProfile" : "ReleaseProfile");
    if (!m) return snprintf(why, n, "no message"), 0;
    int ok = profile ? D.append_args(m, DBUS_TYPE_STRING, &profile, DBUS_TYPE_STRING, &reason, DBUS_TYPE_STRING, &app,
                                     DBUS_TYPE_INVALID)
                     : D.append_args(m, DBUS_TYPE_UINT32, &D.cookie, DBUS_TYPE_INVALID);
    DBusError e;
    D.error_init(&e);
    DBusMessage *r = ok ? D.send_block(D.conn, m, 2000, &e) : NULL;
    D.unref(m);
    if (!r) {
        snprintf(why, n, "%s", e.message ? e.message : ok ? "no answer" : "arguments");
        D.error_free(&e);
        return 0;
    }
    uint32_t cookie = 0;
    if (profile && !D.get_args(r, &e, DBUS_TYPE_UINT32, &cookie, DBUS_TYPE_INVALID)) {
        snprintf(why, n, "answer without a cookie (%s)", e.message ? e.message : "?");
        D.error_free(&e);
        D.unref(r);
        return 0;
    }
    D.unref(r);
    if (profile) D.cookie = cookie;
    return 1;
}

int plat_power_hold(const char *profile, const char *reason, const char *app, char *why, size_t n) {
    if (D.dest) return 1;   // held already
    if (!dbus_open(why, n)) return 0;
    char first[200] = "";
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        if (call(NAMES[i][0], NAMES[i][1], profile, reason, app, why, n)) {
            D.dest = NAMES[i][0], D.path = NAMES[i][1];
            snprintf(why, n, "%s, cookie %u", D.dest, D.cookie);
            return 1;
        }
        if (!i) snprintf(first, sizeof first, "%s", why);
    }
    snprintf(why, n, "%s", first);   // the current name's answer says more than the old one's
    return 0;
}

void plat_power_release(void) {
    char why[200];
    if (D.dest && call(D.dest, D.path, NULL, NULL, NULL, why, sizeof why)) D.dest = NULL;
}
