# runtime/sdk/swkbd

Software keyboard.

| File | What it is |
|---|---|
| `swkbd.c`, `swkbd.h`, `swkbd_sdl.c` | Software keyboard: the SDK's logic and its front end; a request for a number or a code opens the overlay's number pad (`ui/menu/text_entry.h`: the UI kit's in the native overlay, the menu's own with `MKW_UI=classic`), any other the kit's keyboard in the native overlay; with the classic UI it takes its starting text |
