// The reading of a mod's .gamebanana/info.json (mods_meta.h): a flat JSON object of strings, numbers, booleans and
// nulls; a nested object or array is stepped over. No file is read here.
#include "mods_meta.h"

#include <cstdlib>

namespace pages {
namespace {

struct Reader {
    const std::string &s;
    size_t i = 0;
    bool ok = true;

    void Space() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    }
    bool Eat(char c) {
        Space();
        if (i < s.size() && s[i] == c) return ++i, true;
        return false;
    }
    static void Utf8(std::string &out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    unsigned Hex4() {
        if (i + 4 > s.size()) return ok = false, 0;
        unsigned v = 0;
        for (int k = 0; k < 4; k++) {
            const char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return ok = false, 0;
        }
        return v;
    }
    // A string (the opening quote is next); its text with the escapes undone.
    std::string String() {
        std::string out;
        if (!Eat('"')) return ok = false, out;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') {
                out += c;
                continue;
            }
            if (i >= s.size()) break;
            c = s[i++];
            switch (c) {
            case 'n': out += '\n'; break;
            case 't': out += '\t'; break;
            case 'r': break;
            case 'b': case 'f': break;
            case 'u': {
                unsigned cp = Hex4();
                if (cp >= 0xD800 && cp < 0xDC00 && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    const unsigned lo = Hex4();
                    cp = lo >= 0xDC00 && lo < 0xE000 ? 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00) : 0xFFFD;
                } else if (cp >= 0xD800 && cp < 0xE000) {
                    cp = 0xFFFD;
                }
                Utf8(out, cp);
                break;
            }
            default: out += c; break; // \" \\ \/
            }
        }
        if (i >= s.size()) ok = false;
        else i++;
        return out;
    }
    // Any value: a string's text, a number's or a literal's spelling; "" for what is stepped over.
    std::string Value(bool *is_string) {
        Space();
        *is_string = false;
        if (i >= s.size()) return ok = false, "";
        if (s[i] == '"') return *is_string = true, String();
        if (s[i] == '{' || s[i] == '[') { // nested: stepped over, strings and all
            int depth = 0;
            while (i < s.size()) {
                const char c = s[i];
                if (c == '"') {
                    String();
                    continue;
                }
                i++;
                if (c == '{' || c == '[') depth++;
                else if ((c == '}' || c == ']') && --depth == 0) return "";
            }
            return ok = false, "";
        }
        const size_t from = i;
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ' ' && s[i] != '\n' && s[i] != '\r' && s[i] != '\t') i++;
        return s.substr(from, i - from);
    }
};

long long Number(const std::string &v) { return v.empty() || v == "null" ? -1 : atoll(v.c_str()); }

} // namespace

bool ModMetaParse(const std::string &json, ModMeta *out) {
    *out = ModMeta();
    Reader r{json};
    if (!r.Eat('{')) return false;
    ModMeta m;
    std::string source;
    if (!r.Eat('}')) {
        do {
            const std::string key = r.String();
            if (!r.ok || !r.Eat(':')) return false;
            bool str = false;
            const std::string v = r.Value(&str);
            if (!r.ok) return false;
            if (key == "source") source = v;
            else if (key == "id") m.id = Number(v);
            else if (key == "name") m.name = v;
            else if (key == "author") m.author = v;
            else if (key == "version") m.version = v;
            else if (key == "category") m.category = v;
            else if (key == "license") m.license = v;
            else if (key == "url") m.url = v;
            else if (key == "text") m.text = v;
            else if (key == "file_name") m.file_name = v;
            else if (key == "thumb") m.thumb = v;
            else if (key == "file_size") m.file_size = Number(v);
            else if (key == "likes") m.likes = Number(v);
            else if (key == "downloads") m.downloads = Number(v);
            else if (key == "views") m.views = Number(v);
            else if (key == "installed") m.installed = Number(v);
            else if (key == "date_updated") m.date_updated = Number(v);
        } while (r.Eat(','));
        if (!r.Eat('}')) return false;
    }
    if (source != "gamebanana") return false;
    // only a file of its own folder: never a path that leaves it
    if (m.thumb.find('/') != std::string::npos || m.thumb.find('\\') != std::string::npos || m.thumb.find("..") != std::string::npos) m.thumb.clear();
    m.present = true;
    *out = std::move(m);
    return true;
}

} // namespace pages
