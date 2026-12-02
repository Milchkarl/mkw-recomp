# runtime/ui/kit/pads

The controllers' pictures and their buttons' glyphs.

| File | What it is |
|---|---|
| `kit_pads.h`, `kit_pads.cpp` | Controllers: `PadFamily` (generic, Xbox, Xbox 360, PS3, PS4, PS5, Switch Pro, Joy-Con left / right / pair, keyboard), its picture (`DrawPadPicture`: a line drawing or solid, with optional connected dot, player badge and battery) and the glyphs of its buttons (`DrawButtonGlyph`: `Glyph` names a button by its place, each family labels it its own way); `GlyphFor` gives the button of a role for a `FaceLayout` (the game's `pad_layout`), `PadFamilyFromSdlType` the family of an SDL3 gamepad type given as its number. Our own drawings: generic shapes, no maker's logo |
