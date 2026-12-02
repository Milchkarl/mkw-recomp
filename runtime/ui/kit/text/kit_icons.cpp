// The UI kit's icons (kit_icons.h): path data on a 24 x 24 grid (M L H V C A Z), flattened once and stroked or filled.
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/kit.cpp for the parser and the drawing,
// launcher/src/Mkwmp.App/Themes/Icons.xaml for the paths, commit 77bbef6), released under MIT in this repo by its
// author. The drawings are MKWMP's own (no icon font, no third-party glyphs).
#include "kit_icons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace kit {

namespace {

using SubPath = IconFigure;

std::vector<SubPath> ParsePath(const char *d) {
    std::vector<SubPath> paths;
    ImVec2 at(0, 0), start(0, 0);
    char command = 0;
    auto number = [&d]() {
        while (*d == ' ' || *d == ',') ++d;
        char *stop = nullptr;
        const float v = strtof(d, &stop);
        d = stop;
        return v;
    };
    auto add = [&paths](ImVec2 p, bool corner) {
        if (paths.empty()) paths.push_back({});
        paths.back().points.push_back(p);
        paths.back().corner.push_back(corner);
    };
    while (*d) {
        while (*d == ' ' || *d == ',') ++d;
        if (!*d) break;
        if (*d >= 'A' && *d <= 'Z') command = *d++;
        switch (command) {
        case 'M': {
            const float x = number(), y = number();
            at = start = ImVec2(x, y);
            paths.push_back({});
            add(at, true);
            command = 'L';
            break;
        }
        case 'L': { const float x = number(), y = number(); at = ImVec2(x, y); add(at, true); break; }
        case 'H': at.x = number(); add(at, true); break;
        case 'V': at.y = number(); add(at, true); break;
        case 'C': {
            const float x1 = number(), y1 = number(), x2 = number(), y2 = number(), x = number(), y = number();
            const ImVec2 p0 = at;
            for (int i = 1; i <= 16; ++i) {
                const float t = static_cast<float>(i) / 16.0f, u = 1 - t;
                add(ImVec2(u * u * u * p0.x + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x,
                           u * u * u * p0.y + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y), i == 16);
            }
            at = ImVec2(x, y);
            break;
        }
        case 'A': { // SVG's endpoint arc (circular here: rx == ry, no rotation)
            float r = number();
            number(); // ry (== rx in these icons)
            number(); // the rotation (0)
            const bool large = number() != 0, sweep = number() != 0;
            const float x2 = number(), y2 = number();
            const float x1 = at.x, y1 = at.y;
            const float hx = (x1 - x2) / 2, hy = (y1 - y2) / 2;
            const float lambda = (hx * hx + hy * hy) / (r * r);
            if (lambda > 1) r *= std::sqrt(lambda);
            const float num = r * r * r * r - r * r * hy * hy - r * r * hx * hx, den = r * r * hy * hy + r * r * hx * hx;
            const float coef = (large != sweep ? 1.0f : -1.0f) * std::sqrt(std::max(0.0f, den > 0 ? num / den : 0.0f));
            const float cxp = coef * hy, cyp = -coef * hx;
            const float cx = cxp + (x1 + x2) / 2, cy = cyp + (y1 + y2) / 2;
            const float a1 = std::atan2((hy - cyp) / r, (hx - cxp) / r);
            float da = std::atan2((-hy - cyp) / r, (-hx - cxp) / r) - a1;
            const float pi = 3.14159265f;
            if (!sweep && da > 0) da -= 2 * pi;
            if (sweep && da < 0) da += 2 * pi;
            const int steps = std::max(8, static_cast<int>(std::fabs(da) / (pi / 24)));
            for (int i = 1; i <= steps; ++i) {
                const float a = a1 + da * static_cast<float>(i) / static_cast<float>(steps);
                add(ImVec2(cx + r * std::cos(a), cy + r * std::sin(a)), i == steps);
            }
            at = ImVec2(x2, y2);
            break;
        }
        case 'Z':
            if (!paths.empty()) {
                paths.back().closed = true;
                auto &p = paths.back().points;
                if (p.size() > 1 && std::fabs(p.back().x - start.x) < 1e-3f && std::fabs(p.back().y - start.y) < 1e-3f) {
                    p.pop_back();
                    paths.back().corner.pop_back();
                }
            }
            at = start;
            command = 0;
            break;
        default: ++d; break; // not in these icons
        }
    }
    return paths;
}

struct Source {
    const char *name;
    const char *path;
};

const Source kSources[] = {
    {"home", "M3,11 L12,3 L21,11 M5.5,9.5 V20 H18.5 V9.5 M10,20 V14 H14 V20"},
    {"play", "M8,5 L19,12 L8,19 Z"},
    {"user", "M8,8 A4,4 0 1 0 16,8 A4,4 0 1 0 8,8 Z M4,21 C4,16.5 7.5,14.5 12,14.5 C16.5,14.5 20,16.5 20,21"},
    {"friends", "M5.5,7.5 A3.5,3.5 0 1 0 12.5,7.5 A3.5,3.5 0 1 0 5.5,7.5 Z M2.5,20 C2.5,16 5.5,14 9,14 C12.5,14 15.5,16 15.5,20 "
                "M15.5,4.3 A3.5,3.5 0 0 1 15.5,10.7 M17.5,14.3 C19.8,15 21.5,17 21.5,20"},
    {"userPlus", "M5.5,8 A3.5,3.5 0 1 0 12.5,8 A3.5,3.5 0 1 0 5.5,8 Z M2.5,20 C2.5,16 5.5,14.5 9,14.5 C12.5,14.5 15.5,16 15.5,20 M19,8 V14 M16,11 H22"},
    {"mic", "M12,3 A3,3 0 0 1 15,6 V11 A3,3 0 0 1 9,11 V6 A3,3 0 0 1 12,3 Z M5.5,11 A6.5,6.5 0 0 0 18.5,11 M12,17.5 V21 M8.5,21 H15.5"},
    {"micOff", "M12,3 A3,3 0 0 1 15,6 V11 A3,3 0 0 1 9,11 V6 A3,3 0 0 1 12,3 Z M5.5,11 A6.5,6.5 0 0 0 18.5,11 M12,17.5 V21 M8.5,21 H15.5 M4,3.5 L20,20.5"},
    {"camera", "M3.5,6.5 H14 A1.5,1.5 0 0 1 15.5,8 V16 A1.5,1.5 0 0 1 14,17.5 H3.5 A1.5,1.5 0 0 1 2,16 V8 A1.5,1.5 0 0 1 3.5,6.5 Z M15.5,10.5 L22,7 V17 L15.5,13.5"},
    {"cameraOff", "M3.5,6.5 H14 A1.5,1.5 0 0 1 15.5,8 V16 A1.5,1.5 0 0 1 14,17.5 H3.5 A1.5,1.5 0 0 1 2,16 V8 A1.5,1.5 0 0 1 3.5,6.5 Z M15.5,10.5 L22,7 V17 L15.5,13.5 "
                  "M3.5,3 L20.5,21"},
    {"volume", "M3,9.5 H7 L12,5 V19 L7,14.5 H3 Z M15.5,9 A4.5,4.5 0 0 1 15.5,15 M18,6 A8.5,8.5 0 0 1 18,18"},
    {"volumeOff", "M3,9.5 H7 L12,5 V19 L7,14.5 H3 Z M16,9.5 L21,14.5 M21,9.5 L16,14.5"},
    {"gamepad", "M7,7 H17 A5,5 0 0 1 22,12 V15 A3,3 0 0 1 16.6,16.8 L15.4,15 H8.6 L7.4,16.8 A3,3 0 0 1 2,15 V12 A5,5 0 0 1 7,7 Z M7.5,10 V13 M6,11.5 H9 "
                "M15.5,10.6 L15.5,10.7 M17.8,12.6 L17.8,12.7"},
    {"headset", "M4.5,14 V12 A7.5,7.5 0 0 1 19.5,12 V14 M4.5,13.5 H7 V19 H5.5 A1,1 0 0 1 4.5,18 Z M19.5,13.5 H17 V19 H18.5 A1,1 0 0 0 19.5,18 Z"},
    {"settings", "M10.66,2.49 L13.34,2.49 L13.86,5.05 L15.6,5.76 L17.78,4.33 L19.67,6.22 L18.24,8.4 L18.95,10.14 L21.51,10.66 L21.51,13.34 L18.95,13.86 "
                 "L18.24,15.6 L19.67,17.78 L17.78,19.67 L15.6,18.24 L13.86,18.95 L13.34,21.51 L10.66,21.51 L10.14,18.95 L8.4,18.24 L6.22,19.67 L4.33,17.78 "
                 "L5.76,15.6 L5.05,13.86 L2.49,13.34 L2.49,10.66 L5.05,10.14 L5.76,8.4 L4.33,6.22 L6.22,4.33 L8.4,5.76 L10.14,5.05 Z M8.8,12 A3.2,3.2 0 1 0 15.2,12 "
                 "A3.2,3.2 0 1 0 8.8,12 Z"},
    {"power", "M12,3 V12 M7,5.8 A8,8 0 1 0 17,5.8"},
    {"download", "M12,3.5 V15 M7,10.5 L12,15.5 L17,10.5 M4,20 H20"},
    {"refresh", "M20,12 A8,8 0 1 1 17.6,6.3 M18.5,2.8 V7 H14.3"},
    {"fullscreen", "M4,9 V4 H9 M15,4 H20 V9 M20,15 V20 H15 M9,20 H4 V15"},
    {"window", "M9,4 V9 H4 M20,9 H15 V4 M15,20 V15 H20 M4,15 H9 V20"},
    {"globe", "M3,12 A9,9 0 1 0 21,12 A9,9 0 1 0 3,12 Z M3,12 H21 M12,3 C8.5,6 8.5,18 12,21 M12,3 C15.5,6 15.5,18 12,21"},
    {"signal", "M2.5,9.5 A13.5,13.5 0 0 1 21.5,9.5 M5.8,13 A8.8,8.8 0 0 1 18.2,13 M9,16.5 A4.3,4.3 0 0 1 15,16.5 M12,20 L12,20.1"},
    {"signalOff", "M2.5,9.5 A13.5,13.5 0 0 1 21.5,9.5 M5.8,13 A8.8,8.8 0 0 1 18.2,13 M9,16.5 A4.3,4.3 0 0 1 15,16.5 M12,20 L12,20.1 M4,3.5 L20,21.5"},
    {"chevronRight", "M9,5 L16,12 L9,19"},
    {"chevronLeft", "M15,5 L8,12 L15,19"},
    {"chevronDown", "M5,9 L12,16 L19,9"},
    {"check", "M4.5,12.5 L10,18 L19.5,6.5"},
    {"close", "M5,5 L19,19 M19,5 L5,19"},
    {"plus", "M12,5 V19 M5,12 H19"},
    {"minus", "M5,12 H19"},
    {"menu", "M4,7 H20 M4,12 H20 M4,17 H20"},
    {"info", "M3,12 A9,9 0 1 0 21,12 A9,9 0 1 0 3,12 Z M12,11 V17 M12,7.4 L12,7.5"},
    {"warning", "M12,3.5 L22,20.5 H2 Z M12,10 V15 M12,17.7 L12,17.8"},
    {"error", "M3,12 A9,9 0 1 0 21,12 A9,9 0 1 0 3,12 Z M9,9 L15,15 M15,9 L9,15"},
    {"bell", "M6,17 V11 A6,6 0 0 1 18,11 V17 L20,19 H4 Z M10,21.5 H14"},
    {"flag", "M5,21.5 V3.5 M5,4.5 H19 L16,9 L19,13.5 H5"},
    {"folder", "M2.5,6.5 A1.5,1.5 0 0 1 4,5 H9 L11.5,7.5 H20 A1.5,1.5 0 0 1 21.5,9 V18 A1.5,1.5 0 0 1 20,19.5 H4 A1.5,1.5 0 0 1 2.5,18 Z"},
    {"moon", "M20,14.5 A8.5,8.5 0 1 1 9.5,4 A7,7 0 0 0 20,14.5 Z"},
    {"sun", "M7.5,12 A4.5,4.5 0 1 0 16.5,12 A4.5,4.5 0 1 0 7.5,12 Z M12,2.5 V4.5 M12,19.5 V21.5 M2.5,12 H4.5 M19.5,12 H21.5 M5.3,5.3 L6.7,6.7 M17.3,17.3 L18.7,18.7 "
            "M5.3,18.7 L6.7,17.3 M17.3,6.7 L18.7,5.3"},
    {"trash", "M4,6.5 H20 M9,6.5 V4 H15 V6.5 M6,6.5 L7,20.5 H17 L18,6.5 M10,10.5 V16.5 M14,10.5 V16.5"},
    {"exit", "M14,4 H19.5 V20 H14 M4,12 H15 M8,8 L4,12 L8,16"},
    {"star", "M12,2.5 L14.47,8.6 L21.04,9.06 L15.99,13.3 L17.58,19.69 L12,16.2 L6.42,19.69 L8.01,13.3 L2.96,9.06 L9.53,8.6 Z"},
    {"lock", "M6,10.5 H18 A1.5,1.5 0 0 1 19.5,12 V19.5 A1.5,1.5 0 0 1 18,21 H6 A1.5,1.5 0 0 1 4.5,19.5 V12 A1.5,1.5 0 0 1 6,10.5 Z M8,10.5 V7.5 A4,4 0 0 1 16,7.5 V10.5"},
    {"eye", "M2,12 C5,6.5 8.5,5 12,5 C15.5,5 19,6.5 22,12 C19,17.5 15.5,19 12,19 C8.5,19 5,17.5 2,12 Z M9,12 A3,3 0 1 0 15,12 A3,3 0 1 0 9,12 Z"},
    {"eyeOff", "M9.6,5.3 C10.4,5.1 11.2,5 12,5 C15.5,5 19,6.5 22,12 C21.1,13.6 20.2,14.9 19.2,15.9 M16.3,17.9 C14.9,18.7 13.5,19 12,19 C8.5,19 5,17.5 2,12 "
               "C3.3,9.6 4.8,8 6.3,6.9 M9.9,9.9 A3,3 0 0 0 14.1,14.1 M4,4 L20,20"},
    {"search", "M4,10.5 A6.5,6.5 0 1 0 17,10.5 A6.5,6.5 0 1 0 4,10.5 Z M15.5,15.5 L21,21"},
    {"shield", "M12,3 L20,6 V11.5 C20,16.5 16.5,19.8 12,21.5 C7.5,19.8 4,16.5 4,11.5 V6 Z"},
    {"clock", "M3,12 A9,9 0 1 0 21,12 A9,9 0 1 0 3,12 Z M12,7 V12 L15.5,14"},
    {"block", "M3,12 A9,9 0 1 0 21,12 A9,9 0 1 0 3,12 Z M5.6,5.6 L18.4,18.4"},
    {"keyboard", "M3.5,6 H20.5 A1.5,1.5 0 0 1 22,7.5 V16.5 A1.5,1.5 0 0 1 20.5,18 H3.5 A1.5,1.5 0 0 1 2,16.5 V7.5 A1.5,1.5 0 0 1 3.5,6 Z M6,10 H6.1 "
                 "M9.9,10 H10 M13.9,10 H14 M17.9,10 H18 M7.5,14 H16.5"},
    {"kart", "M3,15.5 L5,10.5 H12.5 L15.5,13.5 H19.5 A1.5,1.5 0 0 1 21,15 V16 M9.5,16.5 H14.5 M4.5,17 A2.5,2.5 0 1 0 9.5,17 A2.5,2.5 0 1 0 4.5,17 Z "
             "M14.5,17 A2.5,2.5 0 1 0 19.5,17 A2.5,2.5 0 1 0 14.5,17 Z M9,10.5 V7.5 H11.5"},
    {"trophy", "M7.5,4 H16.5 V10 A4.5,4.5 0 0 1 7.5,10 Z M7.5,5.5 H4.5 V7 A3,3 0 0 0 7.5,10 M16.5,5.5 H19.5 V7 A3,3 0 0 1 16.5,10 M12,14.5 V18 M8,20.5 H16 M9.5,18 H14.5"},
    {"backspace", "M8.5,5 H20 A1.5,1.5 0 0 1 21.5,6.5 V17.5 A1.5,1.5 0 0 1 20,19 H8.5 L2.5,12 Z M11,9.5 L16,14.5 M16,9.5 L11,14.5"},
    {"shift", "M12,3.5 L20.5,12.5 H16 V20 H8 V12.5 H3.5 Z"},
    {"stop", "M7,5.5 H17 A1.5,1.5 0 0 1 18.5,7 V17 A1.5,1.5 0 0 1 17,18.5 H7 A1.5,1.5 0 0 1 5.5,17 V7 A1.5,1.5 0 0 1 7,5.5 Z"},
    {"tray", "M4,13 V18.5 A1.5,1.5 0 0 0 5.5,20 H18.5 A1.5,1.5 0 0 0 20,18.5 V13 M12,3.5 V14 M8,10 L12,14 L16,10"},
    {"file", "M6.5,3 H14 L19,8 V19.5 A1.5,1.5 0 0 1 17.5,21 H6.5 A1.5,1.5 0 0 1 5,19.5 V4.5 A1.5,1.5 0 0 1 6.5,3 Z M14,3 V8 H19"},
    {"package", "M12,2.5 L20.5,7 V17 L12,21.5 L3.5,17 V7 Z M3.5,7 L12,11.5 L20.5,7 M12,11.5 V21.5 M7.7,4.8 L16.3,9.3"},
    {"program", "M4,4.5 H20 A1.5,1.5 0 0 1 21.5,6 V18 A1.5,1.5 0 0 1 20,19.5 H4 A1.5,1.5 0 0 1 2.5,18 V6 A1.5,1.5 0 0 1 4,4.5 Z M2.5,8.5 H21.5 "
                "M7,12 L10,14.25 L7,16.5 M12.5,16.5 H16.5"},
    {"drive", "M4,13 H20 A1.5,1.5 0 0 1 21.5,14.5 V18.5 A1.5,1.5 0 0 1 20,20 H4 A1.5,1.5 0 0 1 2.5,18.5 V14.5 A1.5,1.5 0 0 1 4,13 Z "
              "M2.8,13.8 L5.6,5.1 A1.5,1.5 0 0 1 7,4 H17 A1.5,1.5 0 0 1 18.4,5.1 L21.2,13.8 M17.5,16.5 L17.5,16.6 M6,16.5 H11"},
    {"card", "M7,3 H14.5 L18.5,7 V19.5 A1.5,1.5 0 0 1 17,21 H7 A1.5,1.5 0 0 1 5.5,19.5 V4.5 A1.5,1.5 0 0 1 7,3 Z M9,6.5 V10 M12,6.5 V10 M15,8 V10"},
    {"arrowUp", "M12,20 V4.5 M5.5,11 L12,4.5 L18.5,11"},
    {"monitor", "M4,4.5 H20 A1.5,1.5 0 0 1 21.5,6 V15 A1.5,1.5 0 0 1 20,16.5 H4 A1.5,1.5 0 0 1 2.5,15 V6 A1.5,1.5 0 0 1 4,4.5 Z M12,16.5 V20 M8,20 H16"},
    {"computer", "M5.5,5 H18.5 A1.5,1.5 0 0 1 20,6.5 V15.5 H4 V6.5 A1.5,1.5 0 0 1 5.5,5 Z M2,19 H22 M4,15.5 L2,19 M20,15.5 L22,19"},
    {"library", "M4.5,4 H8 V20 H4.5 Z M8,6.5 H11.5 V20 H8 Z M13.6,7.2 L16.9,6.2 L20.6,19 L17.3,20 Z"},
    {"copy", "M9,8.5 H19.5 V20.5 H9 Z M5.5,15.5 H4.5 V3.5 H15 V5"},
    // solid ones: the first figure is the shape, the others are its holes
    {"fill.gamepad", "M7,5.5 H17 C20,5.5 21.6,8 22.1,11.5 L22.9,16.8 C23.2,19.4 20.4,20.6 18.9,18.7 L16.7,16 H7.3 L5.1,18.7 C3.6,20.6 0.8,19.4 1.1,16.8 "
                     "L1.9,11.5 C2.4,8 4,5.5 7,5.5 Z M6.6,8.4 H8.4 V9.8 H9.8 V11.6 H8.4 V13 H6.6 V11.6 H5.2 V9.8 H6.6 Z M15.6,9.2 A0.95,0.95 0 1 0 17.5,9.2 "
                     "A0.95,0.95 0 1 0 15.6,9.2 Z M17.5,10.7 A0.95,0.95 0 1 0 19.4,10.7 A0.95,0.95 0 1 0 17.5,10.7 Z M13.7,10.7 A0.95,0.95 0 1 0 15.6,10.7 "
                     "A0.95,0.95 0 1 0 13.7,10.7 Z M15.6,12.2 A0.95,0.95 0 1 0 17.5,12.2 A0.95,0.95 0 1 0 15.6,12.2 Z"},
    {"fill.play", "M8,4.5 L20,12 L8,19.5 Z"},
    {"fill.star", "M12,2.5 L14.47,8.6 L21.04,9.06 L15.99,13.3 L17.58,19.69 L12,16.2 L6.42,19.69 L8.01,13.3 L2.96,9.06 L9.53,8.6 Z"},
    {"fill.user", "M8,8 A4,4 0 1 0 16,8 A4,4 0 1 0 8,8 Z M4,21 C4,16.5 7.5,14.5 12,14.5 C16.5,14.5 20,16.5 20,21 Z"},
};

struct Icon {
    const char *name;
    std::vector<SubPath> parsed;
};

// Flattened once, on first use (a function-local static: safe from two threads), never changed afterwards.
const std::vector<Icon> &Icons() {
    static const std::vector<Icon> icons = [] {
        std::vector<Icon> all;
        all.reserve(sizeof kSources / sizeof kSources[0]);
        for (const Source &s : kSources) all.push_back({s.name, ParsePath(s.path)});
        return all;
    }();
    return icons;
}

const Icon *FindIcon(const char *name) {
    if (!name) return nullptr;
    for (const Icon &i : Icons())
        if (!strcmp(name, i.name)) return &i;
    return nullptr;
}

} // namespace

std::vector<IconFigure> ParseIconPath(const char *d) { return ParsePath(d ? d : ""); }

bool HasIcon(const char *name) { return FindIcon(name) != nullptr; }
int IconCount() { return static_cast<int>(Icons().size()); }
const char *IconName(int index) { return index >= 0 && index < IconCount() ? Icons()[static_cast<size_t>(index)].name : ""; }

void DrawIcon(ImDrawList *dl, const char *name, ImVec2 origin, float size, ImU32 color, float thickness) {
    const Icon *icon = FindIcon(name);
    if (!icon) icon = FindIcon("info");
    if (!icon || !dl) return;
    const float k = size / 24.0f, w = thickness * k;
    for (const SubPath &p : icon->parsed) {
        if (p.points.empty()) continue;
        for (const ImVec2 &q : p.points) dl->PathLineTo(ImVec2(origin.x + q.x * k, origin.y + q.y * k));
        dl->PathStroke(color, p.closed ? ImDrawFlags_Closed : ImDrawFlags_None, w);
        for (size_t i = 0; i < p.points.size(); ++i) {
            const bool end = !p.closed && (i == 0 || i + 1 == p.points.size());
            if (end || p.corner[i]) dl->AddCircleFilled(ImVec2(origin.x + p.points[i].x * k, origin.y + p.points[i].y * k), w / 2, color, 12);
        }
    }
}

void FillIcon(ImDrawList *dl, const char *name, ImVec2 origin, float size, ImU32 color, ImU32 hole) {
    const Icon *icon = FindIcon(name);
    if (!icon || !dl) return;
    const float k = size / 24.0f;
    bool first = true;
    ImVec2 lo(0, 0), hi(0, 0); // the first figure's box: a later figure inside it is a hole, one beside it is solid too
    std::vector<ImVec2> points;
    for (const SubPath &p : icon->parsed) {
        if (p.points.size() < 3) continue;
        points.clear();
        points.reserve(p.points.size());
        ImVec2 plo = p.points[0], phi = p.points[0];
        for (const ImVec2 &q : p.points) {
            points.emplace_back(origin.x + q.x * k, origin.y + q.y * k);
            plo.x = std::min(plo.x, q.x), plo.y = std::min(plo.y, q.y);
            phi.x = std::max(phi.x, q.x), phi.y = std::max(phi.y, q.y);
        }
        if (first) lo = plo, hi = phi;
        const bool inside = !first && plo.x >= lo.x && plo.y >= lo.y && phi.x <= hi.x && phi.y <= hi.y;
        dl->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()), inside ? hole : color);
        first = false;
    }
}

} // namespace kit
