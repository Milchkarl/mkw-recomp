// Nunito (SIL Open Font License 1.1, ui/fonts/LICENSE-Nunito.txt) in the four weights the UI kit draws with, embedded
// so the UI looks the same on every system. #embed as ui/menu/menu_look.cpp does: the paths are relative to this file
// (#embed does not search the -I directories).
// Ported from MKWMP (github.com/anarqz/mkwmp, native/probe/src/ingame/fonts.c, commit 77bbef6), released under MIT in
// this repo by its author.
#include "kit_text.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions" // #embed in C++
static const unsigned char nunito_regular[] = {
#embed "../../fonts/Nunito-Regular.ttf"
};
static const unsigned char nunito_semibold[] = {
#embed "../../fonts/Nunito-SemiBold.ttf"
};
static const unsigned char nunito_bold[] = {
#embed "../../fonts/Nunito-Bold.ttf"
};
static const unsigned char nunito_extrabold[] = {
#embed "../../fonts/Nunito-ExtraBold.ttf"
};
#pragma clang diagnostic pop
static_assert(sizeof nunito_regular > 100000, "Nunito-Regular.ttf not embedded");
static_assert(sizeof nunito_semibold > 100000, "Nunito-SemiBold.ttf not embedded");
static_assert(sizeof nunito_bold > 100000, "Nunito-Bold.ttf not embedded");
static_assert(sizeof nunito_extrabold > 100000, "Nunito-ExtraBold.ttf not embedded");

namespace kit {

FontData EmbeddedNunito(Weight weight) {
    switch (weight) {
    case Weight::Regular: return {nunito_regular, sizeof nunito_regular};
    case Weight::SemiBold: return {nunito_semibold, sizeof nunito_semibold};
    case Weight::Bold: return {nunito_bold, sizeof nunito_bold};
    default: return {nunito_extrabold, sizeof nunito_extrabold};
    }
}

} // namespace kit
