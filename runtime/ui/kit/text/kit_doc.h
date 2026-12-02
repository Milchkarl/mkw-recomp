// A document in the kit's type: Markdown-ish text (what a mod's document_set gives, a release's notes) read into blocks,
// wrapped once for a width with its bold spans in their own weight, and drawn a block at a time so a long text only
// draws what is on screen. What it reads:
//   # / ## / ### ...   headings: the fewest hashes of the text are the large heading, more are the small one
//   - x, * x, + x, • x  list items (two spaces of indent each a level deeper); "1. x" a numbered one
//   ---, ***, ___       a rule: it only ends the block before it
//   blank line          the end of a paragraph; other lines join the paragraph or item above
//   **x** / __x__       bold; `x` shown without its quotes; [text](address) as "text (address)"; \* a plain *
// Moved here from the shell's mod page (ui/shell/view/shell_modpage.cpp), which drew "**" away and the text in one weight.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "kit_text.h"

namespace kit {

class Ui;

struct DocSpan {
    std::string text;
    bool bold = false;
};

// A piece of a laid-out line: its text in one weight, x from the block's text column.
struct DocRun {
    std::string text;
    Weight weight = Weight::Regular;
    float x = 0;
};

struct DocBlock {
    enum Kind : uint8_t { Para, Heading, Subheading, Item };
    Kind kind = Para;
    int depth = 0;           // a list item's level
    std::string number;      // a numbered item's "1.", else ""
    std::vector<DocSpan> spans;
    // Layout's: the lines, the block's top from the document's (its room above included) and its text's height
    std::vector<std::vector<DocRun>> lines;
    float top = 0, h = 0;
};

// The blocks of a text, without any layout (no Ui needed: the tests read them).
std::vector<DocBlock> ParseDoc(const std::string &text);
// A paragraph's inline marks as spans: bold runs, code quotes dropped, links as "text (address)".
std::vector<DocSpan> ParseSpans(const std::string &text);

class Doc {
  public:
    // The text; a text equal to the last one keeps its layout.
    void Set(const std::string &text);
    const std::string &Text() const { return text_; }
    bool Empty() const { return blocks_.empty(); }
    // Wrapped for this width (stage units); done again only when the width, the scale or the fonts changed. Its height.
    float Layout(const Ui &ui, float width);
    float Height() const { return height_; }
    const std::vector<DocBlock> &Blocks() const { return blocks_; }
    // Block i with the document's top at y: its lines from x, a list item's bullet (or number) in `mark`.
    void DrawBlock(Ui &ui, size_t i, float x, float y, uint32_t text, uint32_t mark) const;
    // The blocks that reach between view_y0 and view_y1 (what a scroll viewer shows), with the document's top at y.
    void Draw(Ui &ui, float x, float y, float view_y0, float view_y1, uint32_t text, uint32_t mark) const;
    // The line height and the font size of a block's kind (the theme's).
    static float LineHeight(const Ui &ui, const DocBlock &b);
    static float Em(const Ui &ui, const DocBlock &b);

  private:
    std::string text_;
    bool parsed_ = false;
    std::vector<DocBlock> blocks_;
    float width_ = -1, scale_ = 0, height_ = 0;
    const void *fonts_ = nullptr;
};

} // namespace kit
