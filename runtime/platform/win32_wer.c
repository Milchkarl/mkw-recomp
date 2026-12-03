// Windows: the newest crash record Windows Error Reporting kept of a program (plat_last_crash_record, platform.h).
// A fast fail (0xC0000409: a stack cookie, a C runtime check, a driver's __fastfail) ends the process without any
// exception handler of ours running, and its mkw.log ends with no error line (#927 #979 #1025 #1032). Windows still
// writes "Application Error" (event 1000) to the Application log with the faulting module, its offset and the code:
// the next start copies it into its own log. wevtapi.dll is loaded on first use, so the build links nothing more.
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <winevt.h>

#include "platform.h"

typedef EVT_HANDLE(WINAPI *EvtQueryFn)(EVT_HANDLE, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL(WINAPI *EvtNextFn)(EVT_HANDLE, DWORD, EVT_HANDLE *, DWORD, DWORD, PDWORD);
typedef BOOL(WINAPI *EvtRenderFn)(EVT_HANDLE, EVT_HANDLE, DWORD, DWORD, PVOID, PDWORD, PDWORD);
typedef BOOL(WINAPI *EvtCloseFn)(EVT_HANDLE);

// The text of <Data Name='name'>…</Data> (or of the attribute name='…' when attr) in an event's XML, "" when absent.
// EvtRender quotes attributes with ' (as Get-WinEvent's ToXml(), checked on Windows 11 26100); " is taken as well.
static void xml_field(const char *xml, const char *name, int attr, char *out, size_t cap) {
    char pat[64];
    const char *p = NULL;
    for (int q = 0; q < 2 && !p; q++) {
        char c = q ? '"' : '\'';
        if (!attr) snprintf(pat, sizeof pat, "Name=%c%s%c>", c, name, c);
        else snprintf(pat, sizeof pat, "%s=%c", name, c);
        p = strstr(xml, pat);
    }
    size_t n = 0;
    if (p)
        for (p += strlen(pat); *p && *p != '<' && *p != '\'' && *p != '"' && n + 1 < cap; p++) out[n++] = *p;
    out[n] = 0;
}

int plat_last_crash_record(const char *exe_name, unsigned max_age_hours, char *out, size_t cap) {
    out[0] = 0;
    HMODULE w = LoadLibraryW(L"wevtapi.dll");
    if (!w) return 0;
    EvtQueryFn query = (EvtQueryFn)(void *)GetProcAddress(w, "EvtQuery");
    EvtNextFn next = (EvtNextFn)(void *)GetProcAddress(w, "EvtNext");
    EvtRenderFn render = (EvtRenderFn)(void *)GetProcAddress(w, "EvtRender");
    EvtCloseFn close = (EvtCloseFn)(void *)GetProcAddress(w, "EvtClose");
    if (!query || !next || !render || !close) return FreeLibrary(w), 0;
    wchar_t xpath[256];
    swprintf(xpath, sizeof xpath / sizeof *xpath,
             L"*[System[Provider[@Name='Application Error'] and (EventID=1000) and "
             L"TimeCreated[timediff(@SystemTime) <= %llu]]]",
             (unsigned long long)max_age_hours * 3600000ull);
    EVT_HANDLE q = query(NULL, L"Application", xpath, EvtQueryChannelPath | EvtQueryReverseDirection);
    int found = 0;
    for (int seen = 0; q && !found && seen < 64; seen++) {   // newest first; other programs' crashes are skipped
        EVT_HANDLE ev;
        DWORD got = 0;
        if (!next(q, 1, &ev, 2000, 0, &got) || !got) break;
        static wchar_t wxml[16384];
        static char xml[32768];
        DWORD used = 0, props = 0;
        if (render(NULL, ev, EvtRenderEventXml, sizeof wxml, wxml, &used, &props) &&
            WideCharToMultiByte(CP_UTF8, 0, wxml, -1, xml, (int)sizeof xml, NULL, NULL)) {
            char app[128], when[40], mod[160], off[40], code[24];
            xml_field(xml, "AppName", 0, app, sizeof app);
            if (!_stricmp(app, exe_name)) {
                xml_field(xml, "SystemTime", 1, when, sizeof when);
                xml_field(xml, "ModuleName", 0, mod, sizeof mod);
                xml_field(xml, "FaultingOffset", 0, off, sizeof off);
                xml_field(xml, "ExceptionCode", 0, code, sizeof code);
                const char *o = off;
                while (o[0] == '0' && o[1]) o++;   // 00000000000ee223 -> ee223
                snprintf(out, cap, "%.19s UTC: exception 0x%s in %s+0x%s", when, code, mod, o);
                found = 1;
            }
        }
        close(ev);
    }
    if (q) close(q);
    FreeLibrary(w);
    return found;
}
