// A document in the kit's type (kit_doc.h): the reading of its marks, the wrap of spans in two weights, the drawing.
#include "kit_doc.h"

#include <algorithm>
#include <climits>
#include <cstring>

#include "kit.h"

namespace kit {

namespace {

const float kIndent = 40; // a list item's text from its block's left, and each level deeper

std::string Trimmed(const std::string &s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// "---", "***", "___" (spaces between allowed): a rule.
bool IsRule(const std::string &t) {
    if (t.size() < 3 || (t[0] != '-' && t[0] != '*' && t[0] != '_')) return false;
    int n = 0;
    for (char c : t) {
        if (c == t[0]) ++n;
        else if (c != ' ') return false;
    }
    return n >= 3;
}

// A list item's marker at the start of t: the text after it, and its number ("1.") for a numbered one.
bool ItemMarker(const std::string &t, std::string *rest, std::string *number) {
    if (t.size() > 2 && (t[0] == '-' || t[0] == '*' || t[0] == '+') && t[1] == ' ') {
        *rest = t.substr(2);
        return true;
    }
    if (t.compare(0, 4, "\xE2\x80\xA2 ") == 0) { // "• "
        *rest = t.substr(4);
        return true;
    }
    size_t d = 0;
    while (d < t.size() && d < 3 && t[d] >= '0' && t[d] <= '9') ++d;
    if (d > 0 && d + 1 < t.size() && (t[d] == '.' || t[d] == ')') && t[d + 1] == ' ') {
        *number = t.substr(0, d) + ".";
        *rest = t.substr(d + 2);
        return true;
    }
    return false;
}

size_t Utf8Len(const std::string &s, size_t at) {
    const unsigned char c = static_cast<unsigned char>(s[at]);
    const size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    return std::min(n, s.size() - at);
}

struct Piece {
    std::string text;
    Weight weight;
    bool space = false; // a space before it: a place to break
    float w = 0;
};

// The spans' words on lines of `width`: pieces glued without a space stay together (a bold word and its colon), a
// word wider than a line is cut between characters.
std::vector<std::vector<DocRun>> WrapSpans(const Ui &ui, const std::vector<DocSpan> &spans, float em, Weight normal, Weight strong, float width) {
    std::vector<Piece> pieces;
    bool space = false;
    for (const DocSpan &s : spans) {
        const Weight w = s.bold ? strong : normal;
        for (size_t i = 0; i < s.text.size();) {
            if (s.text[i] == ' ' || s.text[i] == '\t') {
                space = !pieces.empty();
                ++i;
                continue;
            }
            if (pieces.empty() || space || pieces.back().weight != w) pieces.push_back({std::string(), w, space});
            space = false;
            const size_t n = Utf8Len(s.text, i);
            pieces.back().text.append(s.text, i, n);
            i += n;
        }
    }
    for (Piece &p : pieces) p.w = ui.TextWidth(p.weight, em, p.text);

    std::vector<std::vector<DocRun>> lines(1);
    float x = 0;
    const auto put = [&](const std::string &text, Weight w, float tw, bool gap) {
        std::vector<DocRun> &line = lines.back();
        const float sp = gap && !line.empty() ? ui.TextWidth(w, em, " ") : 0;
        if (!line.empty() && line.back().weight == w) line.back().text += (sp > 0 ? " " : "") + text;
        else line.push_back({text, w, x + sp});
        x += sp + tw;
    };
    for (size_t i = 0; i < pieces.size();) {
        size_t j = i + 1; // the word: pieces i..j-1
        float ww = pieces[i].w;
        while (j < pieces.size() && !pieces[j].space) ww += pieces[j++].w;
        const float sp = lines.back().empty() ? 0 : ui.TextWidth(pieces[i].weight, em, " ");
        if (!lines.back().empty() && x + sp + ww > width) lines.emplace_back(), x = 0;
        if (lines.back().empty() && ww > width) { // too wide for any line: cut between characters
            for (size_t k = i; k < j; ++k) {
                const Piece &p = pieces[k];
                std::string part;
                for (size_t c = 0; c < p.text.size();) {
                    const size_t n = Utf8Len(p.text, c);
                    const std::string next = part + p.text.substr(c, n);
                    if (!part.empty() && x + ui.TextWidth(p.weight, em, next) > width) {
                        put(part, p.weight, ui.TextWidth(p.weight, em, part), false);
                        lines.emplace_back(), x = 0;
                        part = p.text.substr(c, n);
                    } else {
                        part = next;
                    }
                    c += n;
                }
                if (!part.empty()) put(part, p.weight, ui.TextWidth(p.weight, em, part), false);
            }
        } else {
            for (size_t k = i; k < j; ++k) put(pieces[k].text, pieces[k].weight, pieces[k].w, k == i);
        }
        i = j;
    }
    if (lines.back().empty() && lines.size() > 1) lines.pop_back();
    return lines;
}

} // namespace

std::vector<DocSpan> ParseSpans(const std::string &in) {
    std::vector<DocSpan> out;
    std::string cur;
    bool bold = false, code = false;
    const auto push = [&] {
        if (cur.empty()) return;
        if (!out.empty() && out.back().bold == bold) out.back().text += cur;
        else out.push_back({cur, bold});
        cur.clear();
    };
    for (size_t i = 0; i < in.size();) {
        const char c = in[i];
        if (c == '`') {
            code = !code;
            ++i;
            continue;
        }
        if (!code && c == '\\' && i + 1 < in.size() && strchr("\\`*_[]()#+-.!", in[i + 1])) {
            cur += in[i + 1];
            i += 2;
            continue;
        }
        if (!code && (c == '*' || c == '_') && i + 1 < in.size() && in[i + 1] == c) {
            push();
            bold = !bold;
            i += 2;
            continue;
        }
        if (!code && c == '[') {
            const size_t close = in.find("](", i + 1), end = close == std::string::npos ? close : in.find(')', close + 2);
            if (end != std::string::npos && in.find('[', i + 1) > close) {
                // the text keeps its marks and the ones around it (a bold link); the address is plain
                const bool outer = bold;
                for (const DocSpan &s : ParseSpans(in.substr(i + 1, close - i - 1))) {
                    if ((outer != s.bold) != bold) push(), bold = outer != s.bold;
                    cur += s.text;
                }
                push();
                bold = false;
                cur += " (" + in.substr(close + 2, end - close - 2) + ")";
                push();
                bold = outer;
                i = end + 1;
                continue;
            }
        }
        cur += c;
        ++i;
    }
    push();
    return out;
}

std::vector<DocBlock> ParseDoc(const std::string &text) {
    std::vector<DocBlock> out;
    std::vector<int> levels; // a heading's hashes, by block
    DocBlock cur;
    std::string raw;
    int level = 0;
    const auto flush = [&] {
        if (!raw.empty()) {
            cur.spans = ParseSpans(raw);
            if (!cur.spans.empty()) out.push_back(cur), levels.push_back(level);
        }
        cur = DocBlock(), raw.clear(), level = 0;
    };
    bool fence = false;
    for (size_t at = 0; at <= text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        size_t indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) indent += 1;
        const std::string t = Trimmed(line);
        if (t.compare(0, 3, "```") == 0) { // a fence: its lines one paragraph each, as written
            flush();
            fence = !fence;
            continue;
        }
        if (fence) {
            flush();
            cur.spans.push_back({t, false});
            if (!t.empty()) out.push_back(cur), levels.push_back(0);
            cur = DocBlock();
            continue;
        }
        size_t hashes = 0;
        while (hashes < t.size() && t[hashes] == '#') ++hashes;
        std::string rest, number;
        if (t.empty()) {
            flush();
        } else if (hashes > 0 && hashes <= 6 && hashes < t.size() && t[hashes] == ' ') {
            flush();
            std::string h = Trimmed(t.substr(hashes + 1));
            while (!h.empty() && h.back() == '#') h.pop_back(); // "## Title ##"
            cur.kind = DocBlock::Heading, level = static_cast<int>(hashes), raw = Trimmed(h);
            flush();
        } else if (IsRule(t)) {
            flush();
        } else if (ItemMarker(t, &rest, &number)) {
            flush();
            cur.kind = DocBlock::Item, cur.depth = static_cast<int>(std::min<size_t>(indent / 2, 3)), cur.number = number;
            raw = Trimmed(rest);
        } else {
            raw += (raw.empty() ? "" : " ") + t; // a paragraph's (or a list item's) next line
        }
    }
    flush();
    int fewest = INT_MAX;
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i].kind == DocBlock::Heading) fewest = std::min(fewest, levels[i]);
    for (size_t i = 0; i < out.size(); ++i)
        if (out[i].kind == DocBlock::Heading && levels[i] > fewest) out[i].kind = DocBlock::Subheading;
    return out;
}

void Doc::Set(const std::string &text) {
    if (parsed_ && text == text_) return;
    text_ = text;
    blocks_ = ParseDoc(text_);
    parsed_ = true;
    width_ = -1, height_ = 0;
}

float Doc::Em(const Ui &ui, const DocBlock &b) { return b.kind == DocBlock::Heading ? ui.theme.type.heading : ui.theme.type.body; }

float Doc::LineHeight(const Ui &ui, const DocBlock &b) { return b.kind == DocBlock::Heading ? 50.0f : ui.theme.type.body_line; }

float Doc::Layout(const Ui &ui, float width) {
    if (!parsed_) Set(text_);
    if (width == width_ && ui.Scale() == scale_ && ui.Fonts() == fonts_) return height_;
    width_ = width, scale_ = ui.Scale(), fonts_ = ui.Fonts();
    float y = 0;
    for (DocBlock &b : blocks_) {
        const bool head = b.kind == DocBlock::Heading || b.kind == DocBlock::Subheading;
        const float indent = b.kind == DocBlock::Item ? kIndent * static_cast<float>(b.depth + 1) : 0;
        const float above = b.kind == DocBlock::Heading ? 28.0f : b.kind == DocBlock::Subheading ? 20.0f : b.kind == DocBlock::Item ? 4.0f : 12.0f;
        const float below = b.kind == DocBlock::Item ? 4.0f : 10.0f;
        b.lines = WrapSpans(ui, b.spans, Em(ui, b), head ? Weight::SemiBold : Weight::Regular, Weight::Bold, std::max(1.0f, width - indent));
        y += above;
        b.top = y;
        b.h = static_cast<float>(b.lines.size()) * LineHeight(ui, b);
        y += b.h + below;
    }
    height_ = y;
    return height_;
}

void Doc::DrawBlock(Ui &ui, size_t i, float x, float y, uint32_t text, uint32_t mark) const {
    if (i >= blocks_.size()) return;
    const DocBlock &b = blocks_[i];
    const float em = Em(ui, b), lh = LineHeight(ui, b), top = y + b.top, dy = (lh - em * kLine) / 2;
    float tx = x;
    if (b.kind == DocBlock::Item) {
        const float lx = x + kIndent * static_cast<float>(b.depth);
        if (b.number.empty()) ui.Disc(lx + 16, top + lh / 2, 5, mark);
        else ui.Text(Weight::SemiBold, em, lx, top + dy, mark, b.number);
        tx = lx + kIndent;
    }
    for (size_t k = 0; k < b.lines.size(); ++k)
        for (const DocRun &r : b.lines[k]) ui.Text(r.weight, em, tx + r.x, top + static_cast<float>(k) * lh + dy, text, r.text);
}

void Doc::Draw(Ui &ui, float x, float y, float view_y0, float view_y1, uint32_t text, uint32_t mark) const {
    // the blocks are in order: the first that reaches the view is found by its bottom, the walk stops past it
    const auto first = std::lower_bound(blocks_.begin(), blocks_.end(), view_y0 - y, [](const DocBlock &b, float v) { return b.top + b.h < v; });
    for (auto it = first; it != blocks_.end() && y + it->top <= view_y1; ++it) DrawBlock(ui, static_cast<size_t>(it - blocks_.begin()), x, y, text, mark);
}

} // namespace kit
