# runtime/ui/kit/text

Text and pictures: the embedded fonts, text layout, line icons and the document renderer.

| File | What it is |
|---|---|
| `kit_text.h`, `kit_text.cpp` | Fonts (`BuildFonts`: Nunito in four weights baked per size, into an atlas of its own or the host's; `FontSpec.fallbacks` merges other fonts) and measure / wrap / trim |
| `kit_fonts_data.cpp` | Nunito embedded with `#embed` from `../../fonts/` (SIL OFL 1.1, `../../fonts/LICENSE-Nunito.txt`) |
| `kit_doc.h`, `kit_doc.cpp` | `kit::Doc`: Markdown-ish text (headings, paragraphs, list items with levels and numbers, bold, code, links) read into blocks, wrapped once for a width with its bold spans in their own weight, drawn a block at a time (a mod's document, the What's new page's release notes) |
| `kit_icons.h`, `kit_icons.cpp` | The icons: 24 x 24 path data, stroked with round caps or filled; `ParseIconPath` flattens such path data for other drawings |
