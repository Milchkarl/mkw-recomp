// The UI kit's gallery: every widget in a few states, one page at a time, for the golden-image tests (tests/ui/) and
// for looking at the kit in a window. It only draws through a kit::Ui: no window, no files, no settings.
// After MKWMP's launcher/src/Mkwmp.App/Views/Dev/GalleryPage.xaml (github.com/anarqz/mkwmp, commit 77bbef6), released
// under MIT in this repo by its author.
#pragma once

#include <string>

#include "kit.h"

using KitUi = kit::Ui;

// The gallery's own state, kept by the caller between frames (one per Ui).
struct KitGallery {
    int page = 0;          // 0 .. kit_gallery_pages() - 1
    std::string focus;     // the stop to put the focus on when the page opens; empty: the page's own choice
    // what its rows edit
    bool toggle_on = true, toggle_off = false;
    int choice = 1;
    float volume = 60, speed = 1.5f;
    std::string name = "Player One", empty;
    int sidebar = 1;
    // internal: the page whose modal, keyboard or toasts were opened
    int opened = -1;
};

int kit_gallery_pages();
const char *kit_gallery_page_name(int page); // "controls", "rows", "home", "sidebar", "modal", "choice", "keyboard", "keypad", "toasts", "icons", "pads", "glyphs"

// Draws the gallery's page; call between ui->BeginFrame and ui->EndFrame.
void kit_gallery_draw(KitUi *ui, KitGallery *gallery);
// One whole frame of it on `dl`: BeginFrame, the page, EndFrame.
void kit_gallery_frame(KitUi *ui, KitGallery *gallery, ImDrawList *dl, float pixel_w, float pixel_h, const kit::Input &input);
