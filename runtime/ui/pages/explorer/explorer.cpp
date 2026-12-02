// The native UI's file explorer (explorer.h): a drawer from the right, after MKWMP's picker (PickerSidebar.xaml): the
// header (the icon, what is being chosen, the close button), the path row (Up, the path's box, Go) and its steps, the
// places at the left and the open folder's list at the right, the footer (what is asked for or why a choice cannot be
// taken, "Open in file manager", "Use this folder").
//
// Ported from MKWMP (github.com/anarqz/mkwmp, launcher/src/Mkwmp.App/Views/PickerSidebar.xaml,
// ViewModels/PickerViewModel.cs and launcher/src/Mkwmp.Core/Files/FileBrowser.cs, commit 77bbef6), released under MIT
// in this repo by its author.
#include "explorer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

using namespace kit;

namespace pages {

// ================================================================ paths
namespace {

bool IsSep(char c) { return c == '/' || c == '\\'; }

// "C:" or "C:\..." (a drive letter)
bool HasDrive(const std::string &p) { return p.size() >= 2 && p[1] == ':' && std::isalpha(static_cast<unsigned char>(p[0])); }

bool WindowsPath(const std::string &p) { return HasDrive(p) || p.find('\\') != std::string::npos; }

char SepOf(const std::string &p) { return WindowsPath(p) ? '\\' : '/'; }

// No separator at the end, a root aside ("C:\", "/").
std::string Trim(std::string p) {
    while (p.size() > 1 && IsSep(p.back()) && !(HasDrive(p) && p.size() == 3)) p.pop_back();
    if (HasDrive(p) && p.size() == 2) p += '\\';
    return p;
}

std::string Lower(const std::string &s) {
    std::string out = s;
    for (char &c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The format's first %s or %d given arg (a translation that lost it keeps its words).
std::string Fill(const std::string &fmt, const std::string &arg) {
    size_t at = fmt.find("%s");
    if (at == std::string::npos) at = fmt.find("%d");
    if (at == std::string::npos) return fmt;
    return fmt.substr(0, at) + arg + fmt.substr(at + 2);
}

} // namespace

bool PathIsRoot(const std::string &path) {
    const std::string p = Trim(path);
    return p == "/" || (HasDrive(p) && p.size() == 3) || (p.size() > 2 && p[0] == '\\' && p[1] == '\\' && std::count(p.begin() + 2, p.end(), '\\') <= 1);
}

std::string PathParent(const std::string &path) {
    const std::string p = Trim(path);
    if (p.empty() || PathIsRoot(p)) return "";
    size_t at = p.size();
    while (at > 0 && !IsSep(p[at - 1])) at--;
    if (at == 0) return "";
    std::string parent = p.substr(0, at - 1);
    if (parent.empty()) return "/";
    return Trim(parent);
}

std::string PathJoin(const std::string &dir, const std::string &name) {
    if (dir.empty()) return name;
    const std::string d = Trim(dir);
    return IsSep(d.back()) ? d + name : d + SepOf(d) + name;
}

std::string PathName(const std::string &path) {
    const std::string p = Trim(path);
    if (p == "/") return "/";
    if (HasDrive(p) && p.size() == 3) return p.substr(0, 2);
    size_t at = p.size();
    while (at > 0 && !IsSep(p[at - 1])) at--;
    return p.substr(at);
}

bool PathUnder(const std::string &path, const std::string &folder) {
    if (folder.empty()) return false;
    std::string a = Trim(path), b = Trim(folder);
    if (WindowsPath(a) || WindowsPath(b)) {
        a = Lower(a), b = Lower(b);
        std::replace(a.begin(), a.end(), '/', '\\');
        std::replace(b.begin(), b.end(), '/', '\\');
    }
    if (a.compare(0, b.size(), b) != 0) return false;
    return a.size() == b.size() || IsSep(b.back()) || IsSep(a[b.size()]);
}

bool NaturalLess(const std::string &x, const std::string &y) {
    size_t a = 0, b = 0;
    while (a < x.size() && b < y.size()) {
        const bool da = std::isdigit(static_cast<unsigned char>(x[a])) != 0, db = std::isdigit(static_cast<unsigned char>(y[b])) != 0;
        if (da && db) { // a number against a number: by its value
            size_t ea = a, eb = b;
            while (ea < x.size() && std::isdigit(static_cast<unsigned char>(x[ea]))) ea++;
            while (eb < y.size() && std::isdigit(static_cast<unsigned char>(y[eb]))) eb++;
            size_t sa = a, sb = b;
            while (sa + 1 < ea && x[sa] == '0') sa++;
            while (sb + 1 < eb && y[sb] == '0') sb++;
            if (ea - sa != eb - sb) return ea - sa < eb - sb;
            const int c = x.compare(sa, ea - sa, y, sb, eb - sb);
            if (c != 0) return c < 0;
            a = ea, b = eb;
            continue;
        }
        const int ca = std::tolower(static_cast<unsigned char>(x[a])), cb = std::tolower(static_cast<unsigned char>(y[b]));
        if (ca != cb) return ca < cb;
        a++, b++;
    }
    if (a < x.size() || b < y.size()) return b < y.size();
    return x < y; // equal but for case: a stable order
}

std::string FsSizeText(long long bytes) {
    char out[32];
    if (bytes < 0) return "";
    if (bytes < 1000) snprintf(out, sizeof out, "%lld B", bytes);
    else if (bytes < 1000000) snprintf(out, sizeof out, "%lld KB", (bytes + 999) / 1000);
    else if (bytes < 1000000000) snprintf(out, sizeof out, "%.1f MB", static_cast<double>(bytes) / 1e6);
    else snprintf(out, sizeof out, "%.1f GB", static_cast<double>(bytes) / 1e9);
    return out;
}

std::string FsDateText(long long mtime) {
    if (mtime <= 0) return "";
    const time_t t = static_cast<time_t>(mtime);
    struct tm tm;
#ifdef _WIN32
    if (localtime_s(&tm, &t)) return "";
#else
    if (!localtime_r(&t, &tm)) return "";
#endif
    char out[32];
    strftime(out, sizeof out, "%Y-%m-%d", &tm);
    return out;
}

// ================================================================ the explorer
namespace {

const char *const kLayer = "explorer";
constexpr float kWidth = 1180, kPlaces = 380, kRow = 68, kRowGap = 4, kPlaceRow = 70, kFooter = 112;
constexpr float kModCol = 144, kSizeCol = 108;

enum class Why : uint8_t { Open, Enter, Typed, Back, Refresh };

bool HasExt(const std::string &name, const std::vector<std::string> &exts) {
    if (exts.empty()) return true;
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    const std::string ext = Lower(name.substr(dot + 1));
    for (const std::string &e : exts)
        if (Lower(e) == ext) return true;
    return false;
}

std::string PlaceLabel(const FsPlace &p, const ExplorerText &text) {
    switch (p.kind) {
    case PlaceKind::Home: return text.home;
    case PlaceKind::Downloads: return text.downloads;
    case PlaceKind::Desktop: return text.desktop;
    case PlaceKind::Documents: return text.documents;
    case PlaceKind::Steam: return text.steam;
    case PlaceKind::Root: return text.root;
    case PlaceKind::Computer: return text.computer;
    case PlaceKind::Mount: return p.name.empty() ? PathName(p.path) : p.name;
    case PlaceKind::Network: return Fill(text.network, PathName(p.path));
    case PlaceKind::Removable:
        if (!HasDrive(p.path)) return p.name.empty() ? text.removable : p.name;
        [[fallthrough]];
    case PlaceKind::Drive: return p.name.empty() ? Fill(text.drive, PathName(p.path)) : p.name + " (" + PathName(p.path) + ")";
    }
    return p.name;
}

// The second line of a place: its free space, or which library it is.
std::string PlaceDetail(const FsPlace &p, const ExplorerText &text) {
    if (p.kind == PlaceKind::Steam) {
        std::string lib = p.path; // ".../steamapps/common": the library's own folder
        for (int i = 0; i < 2; ++i) {
            const std::string leaf = Lower(PathName(lib));
            if (leaf == "common" || leaf == "steamapps") lib = PathParent(lib);
        }
        return lib.size() > 26 ? "\xE2\x80\xA6" + lib.substr(lib.size() - 24) : lib;
    }
    if (p.free >= 0) return Fill(text.free, FsSizeText(p.free));
    if (p.kind == PlaceKind::Removable) return text.removable;
    return "";
}

const char *PlaceIcon(PlaceKind k) {
    switch (k) {
    case PlaceKind::Home: return "home";
    case PlaceKind::Downloads: return "download";
    case PlaceKind::Desktop: return "monitor";
    case PlaceKind::Documents: return "file";
    case PlaceKind::Steam: return "library";
    case PlaceKind::Removable: return "card";
    case PlaceKind::Network: return "globe";
    case PlaceKind::Computer: return "computer";
    default: return "drive";
    }
}

const char *FileIcon(const FsEntry &e, bool drive) {
    if (drive) return "drive";
    if (e.folder) return "folder";
    const size_t dot = e.name.rfind('.');
    const std::string ext = dot == std::string::npos ? "" : Lower(e.name.substr(dot + 1));
    if (ext == "zip" || ext == "rar" || ext == "7z" || ext == "nup" || ext == "nx" || ext == "nsp" || ext == "xci") return "package";
    if (ext == "exe" || ext == "dll" || ext == "so" || ext == "dylib" || ext == "appimage" || ext == "sh") return "program";
    return "file";
}

ButtonSpec Small(const std::string &id, const std::string &label, ButtonKind kind, float height, float pad, float em) {
    ButtonSpec b;
    b.id = id, b.label = label, b.kind = kind;
    b.height = height, b.pad = pad, b.em = em, b.min_width = 0;
    return b;
}

struct Explorer {
    Ui &ui;
    ExplorerState &st;
    FileSource &src;
    const ExplorerText &text;
    ExplorerOut out;

    bool Browse() const { return st.req.mode == ExplorerMode::Browse; }
    bool ShowPlaces() const { return !Browse(); }
    bool CanUp() const {
        if (st.path.empty()) return false;
        if (Browse()) return !PathUnder(st.req.root, st.path);
        return true;
    }

    void Note(const std::string &t, int tone) { st.note = t, st.note_tone = tone; }

    // What the list shows of the listing: hidden entries and files the request does not take only with show_all
    // (dimmed when they cannot be picked), folders first, each group by name.
    void Lines() {
        st.lines.clear();
        st.hidden = 0;
        std::vector<FsEntry> folders, files;
        const bool drives = st.path.empty();
        for (FsEntry e : st.listing.entries) {
            e.match = !e.folder && st.req.mode == ExplorerMode::PickFile && HasExt(e.name, st.req.exts);
            const bool wanted = e.folder || st.req.mode == ExplorerMode::Browse || e.match;
            if ((e.hidden || !wanted) && !st.show_all && !drives) {
                st.hidden++;
                continue;
            }
            e.dimmed = !e.folder && !e.match && st.req.mode != ExplorerMode::Browse;
            (e.folder ? folders : files).push_back(std::move(e));
        }
        auto by_name = [](const FsEntry &a, const FsEntry &b) { return NaturalLess(a.name, b.name); };
        if (!drives) std::sort(folders.begin(), folders.end(), by_name);
        std::sort(files.begin(), files.end(), by_name);
        st.lines = std::move(folders);
        st.lines.insert(st.lines.end(), files.begin(), files.end());
    }

    // "": every drive, card and mount, as lines
    FsListing Drives() {
        FsListing l;
        for (const FsPlace &p : st.places) {
            if (p.kind != PlaceKind::Drive && p.kind != PlaceKind::Removable && p.kind != PlaceKind::Network && p.kind != PlaceKind::Mount && p.kind != PlaceKind::Root) continue;
            FsEntry e;
            e.name = PlaceLabel(p, text), e.path = p.path, e.folder = true;
            e.detail = p.free >= 0 ? Fill(text.free, FsSizeText(p.free)) : "";
            l.entries.push_back(std::move(e));
        }
        return l;
    }

    // Lists a folder and shows it. A folder that is gone: at the start or on the way back, the nearest one still there
    // is shown; opened or typed, the explorer stays where it is and says so.
    void Show(std::string path, Why why, const std::string &focus = "") {
        path = path.empty() ? path : Trim(path);
        if (Browse() && !PathUnder(path, st.req.root)) {
            if (why == Why::Enter || why == Why::Typed) return Note(Fill(text.not_found, path), 2);
            path = st.req.root;
        }
        if (why == Why::Open || why == Why::Refresh) st.places = src.Places();
        FsListing l = path.empty() ? Drives() : src.List(path);
        if (l.problem == FsListing::Missing && why != Why::Enter && why != Why::Typed) {
            while (l.problem == FsListing::Missing && !path.empty() && !(Browse() && PathUnder(st.req.root, path))) {
                path = PathParent(path);
                l = path.empty() ? Drives() : src.List(path);
            }
        }
        if (l.problem == FsListing::Missing && st.listed) return Note(Fill(text.not_found, path), 2);
        if ((why == Why::Enter || why == Why::Typed) && st.listed && Lower(path) != Lower(st.path)) st.back.push_back(st.path);
        l.path = path;
        st.path = path;
        st.listing = std::move(l);
        st.listed = true;
        Lines();
        if (st.listing.truncated) Note(Fill(text.truncated, std::to_string(st.lines.size())), 0);
        else Note(st.req.caption, 0);
        st.focus_path = focus;
        st.focus_pending = true;
    }

    void Pick(const std::string &path, bool folder) {
        const std::string where = folder ? path : PathParent(path);
        bool found = false;
        for (auto &l : st.last)
            if (l.first == st.req.purpose) l.second = where, found = true;
        if (!found && !st.req.purpose.empty()) st.last.emplace_back(st.req.purpose, where);
        out.picked = true, out.closed = true, out.path = path;
        st.open = false;
    }

    void Close() {
        out.closed = true;
        st.open = false;
    }

    void Activate(const FsEntry &e) {
        if (e.folder) return Show(e.path, Why::Enter);
        if (st.req.mode == ExplorerMode::PickFolder) return Note(text.folder_only, 2);
        if (st.req.mode == ExplorerMode::PickFile && e.match) Pick(e.path, false);
    }

    void Up() {
        if (!CanUp()) return;
        Show(PathParent(st.path), Why::Enter, st.path);
    }

    void Back() {
        out.back_used = true;
        if (st.back.empty()) return Close();
        const std::string before = st.back.back(), from = st.path;
        st.back.pop_back();
        Show(before, Why::Back, from);
    }

    // What the player typed: quotes and file:// taken off, "~" the home folder, "D:" its root, a name alone looked
    // for in the open folder.
    void Go(std::string typed) {
        while (!typed.empty() && (typed.front() == ' ' || typed.front() == '"' || typed.front() == '\'')) typed.erase(typed.begin());
        while (!typed.empty() && (typed.back() == ' ' || typed.back() == '"' || typed.back() == '\'')) typed.pop_back();
        if (typed.empty()) return;
        if (typed.rfind("file://", 0) == 0) typed = typed.substr(7);
        if (typed == "~" || typed.rfind("~/", 0) == 0) {
            for (const FsPlace &p : st.places)
                if (p.kind == PlaceKind::Home) {
                    typed = typed.size() > 2 ? PathJoin(p.path, typed.substr(2)) : p.path;
                    break;
                }
        }
        const bool absolute = IsSep(typed[0]) || HasDrive(typed);
        if (!absolute) {
            if (st.path.empty()) return Note(Fill(text.not_found, typed), 2);
            typed = PathJoin(st.path, typed);
        }
        typed = Trim(typed);
        const int kind = src.Kind(typed);
        if (kind < 0) return Note(Fill(text.not_found, typed), 2);
        if (kind == 1) return Show(typed, Why::Typed);
        Show(PathParent(typed), Why::Typed, typed);
        if (st.req.mode == ExplorerMode::PickFolder) return Note(text.folder_only, 2);
        if (st.req.mode == ExplorerMode::PickFile && HasExt(typed, st.req.exts)) Pick(typed, false);
    }

    // ---- drawing
    void Header(const Rect &body) {
        const Palette &p = ui.theme.pal;
        const float header = ui.theme.m.header;
        ui.Icon(st.req.icon, body.x0 + 52, (header - 48) / 2 + 5, 48, p.text, 1.8f);
        ui.TextFit(Weight::Regular, ui.theme.type.title, body.x0 + 52 + 48 + 18, (header - ui.theme.type.title * kLine) / 2 + 5, p.text, st.req.title,
                   body.W() - 52 - 48 - 18 - 140);
        const Rect x{body.x1 - 44 - 62, (header - 62) / 2 + 5, body.x1 - 44, (header + 62) / 2 + 5};
        ui.HoverFill("ex.close", x.x0, x.y0, x.x1, x.y1, 31);
        if (ui.Focused("ex.close")) ui.FocusRing(x.x0, x.y0, x.x1, x.y1, 31, p.focus_fill, ui.theme.m.ring);
        ui.Icon("close", x.x0 + 14, x.y0 + 14, 34, p.text_muted, 2.0f);
        if (ui.Stop("ex.close", x).activated) Close();
        ui.RectFill(body.x0 + 44, header - ui.theme.m.rule, body.x1 - 44, header, p.rule);
    }

    // Up, the path's box (A types one), Go; under them the path's steps. Its bottom.
    float PathRow(const Rect &body) {
        const Palette &p = ui.theme.pal;
        const float y = ui.theme.m.header + 22, h = 68, x0 = body.x0 + 56, x1 = body.x1 - 56;
        ui.BeginGroup("ex.path");
        ButtonSpec up = Small("ex.up", text.up, ButtonKind::Secondary, h, 24, 25);
        up.icon = "arrowUp";
        up.enabled = CanUp();
        const Reply u = ui.Button(up, x0, y);
        if (u.activated) Up();
        ButtonSpec go = Small("ex.go", text.go, ButtonKind::Secondary, h, 24, 25);
        const float gw = ui.ButtonWidth(go);
        const Reply g = ui.Button(go, x1 - gw, y);
        const Rect box{x0 + u.w + 14, y, x1 - gw - 14, y + h};
        const KeyboardResult typed = ui.PollKeyboard("ex.path");
        ui.RectFill(box.x0, box.y0, box.x1, box.y1, p.surface, ui.theme.m.radius_control);
        ui.HoverFill("ex.path.box", box.x0, box.y0, box.x1, box.y1, ui.theme.m.radius_control);
        ui.RectLine(box.x0, box.y0, box.x1, box.y1, typed.state == KeyboardResult::Open ? p.accent : p.outline, ui.theme.m.radius_control, ui.theme.m.outline);
        if (ui.Focused("ex.path.box")) ui.FocusRing(box.x0, box.y0, box.x1, box.y1, ui.theme.m.radius_control, 0, ui.theme.m.ring);
        const std::string shown = st.path.empty() ? text.computer : st.path;
        ui.TextFit(Weight::Regular, 25, box.x0 + 22, y + (h - 25 * kLine) / 2, st.path.empty() ? p.text_muted : p.text, shown, box.W() - 44);
        if (ui.Stop("ex.path.box", box).activated) {
            KeyboardSpec k;
            k.owner = "ex.path", k.title = text.path_title, k.text = st.path, k.max_length = 1000;
            ui.OpenKeyboard(k);
        }
        if (typed.state == KeyboardResult::Accepted) Go(typed.text);
        else if (g.activated) Go(st.path);
        ui.EndGroup();
        return Crumbs(x0, y + h + 12, x1);
    }

    // The steps of the path from a place the player knows (home, a card, the root; in browse mode the folder shown),
    // the last four of them; a tap on one goes there.
    float Crumbs(float x0, float y, float x1) {
        const Palette &p = ui.theme.pal;
        struct Step {
            std::string label, path;
        };
        std::vector<Step> steps;
        if (st.path.empty()) {
            steps.push_back({text.computer, ""});
        } else {
            std::string anchor;
            std::string label;
            if (Browse()) {
                anchor = Trim(st.req.root), label = PathName(anchor);
            } else {
                for (const FsPlace &pl : st.places) {
                    const bool kind = pl.kind == PlaceKind::Home || pl.kind == PlaceKind::Removable || pl.kind == PlaceKind::Mount || pl.kind == PlaceKind::Root;
                    if (kind && PathUnder(st.path, pl.path) && pl.path.size() > anchor.size()) anchor = Trim(pl.path), label = PlaceLabel(pl, text);
                }
                if (anchor.empty()) { // the drive, or the root of the path
                    std::string at = st.path;
                    while (!PathParent(at).empty()) at = PathParent(at);
                    anchor = at, label = PathName(at);
                }
            }
            steps.push_back({label, anchor});
            std::string rest = st.path.size() > anchor.size() ? st.path.substr(anchor.size()) : "";
            std::string at = anchor;
            size_t i = 0;
            while (i < rest.size()) {
                while (i < rest.size() && IsSep(rest[i])) i++;
                size_t j = i;
                while (j < rest.size() && !IsSep(rest[j])) j++;
                if (j > i) {
                    at = PathJoin(at, rest.substr(i, j - i));
                    steps.push_back({rest.substr(i, j - i), at});
                }
                i = j;
            }
        }
        const size_t from = steps.size() > 4 ? steps.size() - 4 : 0;
        const float h = 46, em = 23;
        float x = x0;
        ui.BeginGroup("ex.crumbs");
        for (size_t i = from > 0 ? from - 1 : 0; i < steps.size(); ++i) {
            const bool last = i + 1 == steps.size(), more = from > 0 && i == from - 1;
            const std::string label = more ? "\xE2\x80\xA6" : steps[i].label;
            const float w = std::min(250.0f, ui.TextWidth(last ? Weight::SemiBold : Weight::Regular, em, label)) + 24;
            if (x + w > x1) break;
            const std::string id = "ex.crumb:" + std::to_string(i);
            const Rect r{x, y, x + w, y + h};
            ui.HoverFill(id, r.x0, r.y0, r.x1, r.y1, 10);
            if (ui.Focused(id)) ui.FocusRing(r.x0, r.y0, r.x1, r.y1, 10, 0, 4);
            ui.TextFit(last ? Weight::SemiBold : Weight::Regular, em, x + 12, y + (h - em * kLine) / 2, last ? p.text : p.text_muted, label, 250);
            if (ui.Stop(id, r).activated && !last) Show(steps[i].path, Why::Enter, steps[i + 1].path);
            x += w;
            if (!last) {
                ui.Icon("chevronRight", x + 2, y + (h - 20) / 2 + 1, 20, p.text_faint, 2.2f);
                x += 24;
            }
        }
        ui.EndGroup();
        return y + h;
    }

    // The place the open folder is in: the longest that holds it; "This computer" for "".
    int CurrentPlace(const std::vector<FsPlace> &shown) const {
        int best = -1;
        size_t len = 0;
        for (size_t i = 0; i < shown.size(); ++i) {
            const FsPlace &pl = shown[i];
            if (pl.kind == PlaceKind::Computer) {
                if (st.path.empty()) return static_cast<int>(i);
                continue;
            }
            if (!st.path.empty() && PathUnder(st.path, pl.path) && (best < 0 || pl.path.size() > len)) best = static_cast<int>(i), len = pl.path.size();
        }
        return best;
    }

    void Places(float x0, float top, float x1, float bottom) {
        const Palette &p = ui.theme.pal;
        ui.Text(Weight::SemiBold, 21, x0 + 18, top + 6, p.text_muted, text.places);
        std::vector<FsPlace> shown = st.places;
        FsPlace computer;
        computer.kind = PlaceKind::Computer;
        shown.push_back(computer);
        const int current = CurrentPlace(shown);
        ScrollSpec scroll;
        scroll.bar = false, scroll.edge = 80, scroll.rail = true;
        const float vy0 = top + 44, off = ui.BeginScroll("ex.places", Rect{x0, vy0, x1, bottom}, scroll);
        float y = vy0 + 2 - off;
        ui.BeginGroup("ex.places");
        for (size_t i = 0; i < shown.size(); ++i) {
            const FsPlace &pl = shown[i];
            const std::string id = "ex.place:" + std::to_string(i);
            const bool here = static_cast<int>(i) == current;
            const Rect r{x0, y, x1, y + kPlaceRow};
            ui.HoverFill(id, r.x0, r.y0, r.x1, r.y1, 12);
            if (ui.Focused(id)) ui.FocusRing(r.x0, r.y0, r.x1, r.y1, 12, p.focus_fill, ui.theme.m.ring);
            if (here) ui.RectFill(x0 + 4, y + (kPlaceRow - 38) / 2, x0 + 9, y + (kPlaceRow + 38) / 2, p.accent, 1.5f);
            const uint32_t ink = here ? p.accent : p.text_muted;
            ui.Icon(PlaceIcon(pl.kind), x0 + 22, y + (kPlaceRow - 32) / 2, 32, ink, 1.9f);
            const std::string label = PlaceLabel(pl, text), detail = PlaceDetail(pl, text);
            const float tx = x0 + 22 + 32 + 16, tw = x1 - tx - 8;
            if (detail.empty()) {
                ui.TextFit(here ? Weight::SemiBold : Weight::Regular, 24, tx, y + (kPlaceRow - 24 * kLine) / 2, here ? p.accent : p.text, label, tw);
            } else {
                ui.TextFit(here ? Weight::SemiBold : Weight::Regular, 24, tx, y + 4, here ? p.accent : p.text, label, tw);
                ui.TextFit(Weight::Regular, 19, tx, y + 4 + 24 * kLine - 4, p.text_muted, detail, tw);
            }
            if (ui.Stop(id, r).activated) Show(pl.path, Why::Enter);
            if (st.focus_zone == "places" && here) ui.SetFocus(id);
            y += kPlaceRow + 4;
        }
        ui.EndGroup();
        if (st.focus_zone == "places" && current < 0) ui.SetFocus("ex.place:0");
        ui.EndScroll(y + off - vy0 + 12);
    }

    void List(float x0, float top, float x1, float bottom) {
        const Palette &p = ui.theme.pal;
        const float rx0 = x0 + 12, rx1 = x1 - 12;
        const float size_r = rx1 - 20, mod_r = size_r - kSizeCol;
        const bool drives = st.path.empty();
        ui.Text(Weight::SemiBold, 21, rx0 + 18 + 34 + 18, top + 6, p.text_muted, text.name);
        if (!drives) {
            ui.Text(Weight::SemiBold, 21, mod_r - ui.TextWidth(Weight::SemiBold, 21, text.modified), top + 6, p.text_muted, text.modified);
            ui.Text(Weight::SemiBold, 21, size_r - ui.TextWidth(Weight::SemiBold, 21, text.size), top + 6, p.text_muted, text.size);
        }
        ScrollSpec scroll;
        scroll.edge = 2 * (kRow + kRowGap);
        const float vy0 = top + 44, off = ui.BeginScroll("ex.list:" + st.path, Rect{x0, vy0, x1, bottom}, scroll);
        const float y0 = vy0 + 2 - off;
        // which line has the focus: always a stop, whatever is shown, so the scroll viewer follows it
        int focused = -1;
        const std::string &f = ui.Focus();
        if (f.rfind("ex.e:", 0) == 0) focused = atoi(f.c_str() + 5);
        int want = -1;
        if (st.focus_pending) {
            want = 0;
            for (size_t i = 0; i < st.lines.size(); ++i)
                if (!st.focus_path.empty() && Lower(st.lines[i].path) == Lower(st.focus_path)) want = static_cast<int>(i);
        }
        ui.BeginGroup("ex.list");
        const float step = kRow + kRowGap;
        for (size_t i = 0; i < st.lines.size(); ++i) {
            const float y = y0 + static_cast<float>(i) * step;
            const bool near = y + step > vy0 - 3 * step && y < bottom + 3 * step;
            const int index = static_cast<int>(i);
            if (!near && index != focused && index != want) continue;
            const FsEntry &e = st.lines[i];
            const std::string id = "ex.e:" + std::to_string(i);
            const Rect r{rx0, y, rx1, y + kRow};
            if (near) {
                ui.HoverFill(id, r.x0, r.y0, r.x1, r.y1, 12);
                if (ui.Focused(id)) ui.FocusRing(r.x0, r.y0, r.x1, r.y1, 12, p.focus_fill, ui.theme.m.ring);
                const float a = e.dimmed ? 0.42f : 1.0f;
                const bool accent = e.folder || e.match;
                ui.Icon(FileIcon(e, drives), rx0 + 18, y + (kRow - 34) / 2, 34, accent ? p.accent : p.text_muted, 1.9f, a);
                const float nx = rx0 + 18 + 34 + 18;
                const float name_r = drives ? size_r - 200 : e.detail.empty() ? mod_r - kModCol + 12 : size_r - 200;
                ui.TextFit(Weight::Regular, 26, nx, y + (kRow - 26 * kLine) / 2, p.text, e.name, std::max(40.0f, name_r - nx), a);
                const float ty = y + (kRow - 21 * kLine) / 2;
                if (!e.detail.empty()) {
                    ui.Text(Weight::Regular, 21, size_r - ui.TextWidth(Weight::Regular, 21, e.detail), ty, p.text_muted, e.detail, a);
                } else {
                    const std::string date = FsDateText(e.mtime), size = e.folder ? "" : FsSizeText(e.size);
                    if (!date.empty()) ui.Text(Weight::Regular, 21, mod_r - ui.TextWidth(Weight::Regular, 21, date), ty, p.text_muted, date, a);
                    if (!size.empty()) ui.Text(Weight::Regular, 21, size_r - ui.TextWidth(Weight::Regular, 21, size), ty, p.text_muted, size, a);
                }
            }
            if (ui.Stop(id, r, i == 0 ? kStopDefault : 0u).activated) {
                const FsEntry copy = e; // Activate may list another folder in the lines' place: the rest waits a frame
                Activate(copy);
                break;
            }
        }
        ui.EndGroup();
        const float content = static_cast<float>(st.lines.size()) * step;
        if (st.lines.empty()) { // an empty folder, nothing that is taken here, a folder that cannot be opened
            std::string why = Browse() ? text.empty_folder : text.empty;
            const char *icon = "folder";
            if (st.listing.problem == FsListing::Denied) why = text.denied, icon = "lock";
            else if (st.listing.problem == FsListing::Missing) why = text.missing, icon = "warning";
            else if (st.listing.problem == FsListing::Unreadable) why = text.unreadable, icon = "warning";
            else if (st.hidden > 0) why = Fill(text.empty_hidden, std::to_string(st.hidden));
            const float cy = (vy0 + bottom) / 2 - 40, cx = (x0 + x1) / 2;
            ui.Icon(icon, cx - 42, cy - 70, 84, p.text_faint, 1.4f);
            const float w = std::min(x1 - x0 - 120, ui.TextWidth(Weight::Regular, ui.theme.type.caption, why));
            ui.TextWrap(Weight::Regular, ui.theme.type.caption, cx - w / 2, cy + 30, p.text_muted, why, w + 2, ui.theme.type.caption_line);
        }
        if (want >= 0 && !st.lines.empty()) {
            ui.SetFocus("ex.e:" + std::to_string(std::min<size_t>(static_cast<size_t>(want), st.lines.size() - 1)));
            st.focus_pending = false;
        } else if (st.focus_pending) {
            st.focus_pending = false;
        }
        if (st.focus_zone == "list" && !st.lines.empty()) {
            ui.SetFocus("ex.e:" + std::to_string(focused >= 0 && focused < static_cast<int>(st.lines.size()) ? focused : 0));
        }
        ui.EndScroll(content + 14);
    }

    void Footer(const Rect &body, float top) {
        const Palette &p = ui.theme.pal;
        const float x0 = body.x0 + 56, x1 = body.x1 - 56, h = 76, by = top + (kFooter - h) / 2;
        ui.RectFill(x0, top, x1, top + ui.theme.m.rule, p.rule);
        ui.BeginGroup("ex.footer");
        float right = x1;
        if (st.req.mode == ExplorerMode::PickFolder) {
            ButtonSpec use = Small("ex.use", text.use_folder, ButtonKind::Primary, h, 34, 27);
            use.icon = "check";
            use.enabled = !st.path.empty() && st.listing.problem != FsListing::Missing;
            const float w = ui.ButtonWidth(use);
            if (ui.Button(use, right - w, by).activated) Pick(st.path, true);
            if (st.focus_zone == "use" && use.enabled) ui.SetFocus("ex.use");
            right -= w + 16;
        }
        if (src.CanOpenExternally() && !st.path.empty()) {
            ButtonSpec ext = Small("ex.system", text.open_system, ButtonKind::Secondary, h, 30, 25);
            ext.icon = "folder";
            const float w = ui.ButtonWidth(ext);
            if (ui.Button(ext, right - w, by).activated) src.OpenExternally(st.path);
            right -= w + 16;
        }
        ui.EndGroup();
        const uint32_t ink = st.note_tone == 2 ? p.bad : st.note_tone == 1 ? p.good : p.text_muted;
        const float tw = right - 8 - (x0 + 4);
        std::vector<std::string> lines = ui.Lines(Weight::Regular, 22, st.note, tw);
        if (lines.size() > 3) lines.resize(3);
        float y = top + (kFooter - static_cast<float>(lines.size()) * 30) / 2;
        for (const std::string &l : lines) {
            ui.Text(Weight::Regular, 22, x0 + 4, y + (30 - 22 * kLine) / 2, ink, l);
            y += 30;
        }
    }

    void Draw(float bottom) {
        const Palette &p = ui.theme.pal;
        const float w = std::min(kWidth, ui.W() - 120);
        const Rect body{ui.W() - w, 0, ui.W(), bottom};
        ui.RectFill(0, 0, ui.W(), bottom, p.dim);
        ui.BeginLayer(kLayer, body, true);
        ui.RectFill(body.x0, body.y0, body.x1, body.y1, p.background, ui.theme.m.radius_sheet, 1, ImDrawFlags_RoundCornersLeft);
        Header(body);
        if (!st.open) return ui.EndLayer();
        const float top = PathRow(body) + 8, foot = bottom - kFooter;
        float lx0 = body.x0 + 32;
        if (ShowPlaces()) {
            Places(body.x0 + 44, top, body.x0 + kPlaces - 18, foot);
            ui.RectFill(body.x0 + kPlaces - 1.5f, top + 10, body.x0 + kPlaces, foot - 10, p.rule);
            lx0 = body.x0 + kPlaces + 6;
        }
        if (st.open) List(lx0, top, body.x1 - 32, foot);
        if (st.open) Footer(body, foot);
        st.focus_zone.clear();
        ui.EndLayer();
    }
};

} // namespace

void ExplorerOpen(ExplorerState &st, const ExplorerRequest &req) {
    std::vector<std::pair<std::string, std::string>> last = std::move(st.last);
    st = ExplorerState();
    st.last = std::move(last);
    st.req = req;
    st.open = true;
}

ExplorerOut explorer_view(Ui &ui, ExplorerState &st, FileSource &src, const ExplorerText &text, float bottom) {
    Explorer ex{ui, st, src, text, {}};
    if (!st.open) {
        ex.out.closed = true;
        return ex.out;
    }
    if (!st.listed) { // the first listing: the start, the purpose's last folder, else Downloads, else home
        std::string start = st.req.mode == ExplorerMode::Browse ? st.req.root : st.req.start;
        if (!start.empty() && src.Kind(start) == 0) {
            const std::string file = start;
            start = PathParent(file);
            st.focus_path = file;
        }
        if (start.empty())
            for (const auto &l : st.last)
                if (l.first == st.req.purpose) start = l.second;
        if (start.empty()) {
            st.places = src.Places();
            for (const PlaceKind k : {PlaceKind::Downloads, PlaceKind::Home})
                for (const FsPlace &p : st.places)
                    if (start.empty() && p.kind == k) start = p.path;
        }
        const std::string focus = st.focus_path;
        ex.Show(start, Why::Open, focus);
    }
    // the buttons the explorer takes for itself while it is up
    if (ui.LayerDismissed(kLayer)) ex.Close();
    else if (ui.Pressed(Pad::Back)) ex.Back();
    else if (ui.Pressed(Pad::X) && st.req.mode == ExplorerMode::PickFolder && !st.path.empty()) ex.Pick(st.path, true);
    else if (ui.Pressed(Pad::Y)) {
        st.show_all = !st.show_all;
        std::string focus;
        const std::string &f = ui.Focus();
        if (f.rfind("ex.e:", 0) == 0) {
            const size_t i = static_cast<size_t>(atoi(f.c_str() + 5));
            if (i < st.lines.size()) focus = st.lines[i].path;
        }
        ex.Lines();
        st.focus_path = focus, st.focus_pending = true;
    } else if (ui.Pressed(Pad::LB) && ex.ShowPlaces()) st.focus_zone = "places";
    else if (ui.Pressed(Pad::RB)) st.focus_zone = "list";
    else if (ui.Pressed(Pad::Start) && src.CanOpenExternally() && !st.path.empty()) src.OpenExternally(st.path);

    if (st.open) ex.Draw(bottom);
    if (st.open) {
        std::vector<Hint> &h = ex.out.hints;
        if (ex.ShowPlaces()) h.push_back({Pad::LB, text.hint_places});
        h.push_back({Pad::RB, text.hint_list});
        h.push_back({Pad::Y, st.show_all ? text.hint_fewer : text.hint_all});
        if (st.req.mode == ExplorerMode::PickFolder) h.push_back({Pad::X, text.hint_use});
        if (src.CanOpenExternally() && !st.path.empty()) h.push_back({Pad::Start, text.hint_system});
    }
    return ex.out;
}

} // namespace pages
