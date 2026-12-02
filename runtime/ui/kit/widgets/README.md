# runtime/ui/kit/widgets

The kit's interface (`kit.h`) and its core: frame, focus, widgets, layers, input, animation, toasts and the gallery.

| File | What it is |
|---|---|
| `kit.h` | The public interface: `kit::Ui` (frame, focus, layers and groups, painting, scroll viewer, widgets, modal stack, keyboard, toasts) and the specs and replies of its widgets |
| `kit_ui.cpp` | The core: frame begin / end, input (buttons with repeat, pointer tap-on-release and drag, sticks), stops, layers, groups, spatial navigation, painting in stage units, focus ring, scroll viewer with its spring |
| `kit_widgets.cpp` | Button, rows (plain, value, toggle, choice, range, text, binding), section and page header, tile, dock, sidebar list, hint bar (a hint may carry a count or a dot, and one without a button answers `HintPressed` by its id), a drawer from the right (`BeginDrawer`: the dim, its layer, the sheet and its header with an icon, a title and a muted text at the right); a controller's picture and a button's glyph in stage units |
| `kit_layers.cpp` | What `EndFrame` draws over the page: the modal stack, the on-screen keyboard (for `Charset::Digits` the number pad: 1 to 9, then Backspace, 0 and OK, under the same title, field and hint bar; `KeyboardSpec.password` shows dots), the toasts (one that can be pressed names its button and answers through `TakeToastPress`: a click on its card, or Select) |
| `kit_anim.h` | Easings, a timed tween and the scroll spring; the clock is the host's (`Input.now_ms`) |
| `kit_input.h` | `kit::Input`: buttons by role, sticks, one pointer (mouse or touch), typed keys |
| `kit_toast.h` | The toast stack's timing (in 240 ms, out 220 ms), no drawing; a toast's picture or person in its disc's place, and whether it can be pressed |
| `kit_gallery.h`, `kit_gallery.cpp` | `kit_gallery_draw`: every widget in a few states, a page at a time (`keypad`: the number pad; `pads`: every controller's picture; `glyphs`: every family's buttons); the golden-image test and a test window draw it |
