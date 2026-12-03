// AMD FidelityFX SDK 1.1.4's Vulkan backend (third_party/FidelityFX, MIT), compiled as it is for vk_tmp_fsr3_sdk.cpp
// on Linux (vk_ffxsdk_upscaler.cpp says why). Nothing on Windows.
#if defined(__linux__)
#pragma clang diagnostic push   // AMD's headers: MSVC pragmas, unbraced initializers (no new warnings, as the build asks)
#pragma clang diagnostic ignored "-Weverything"
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#pragma clang diagnostic ignored "-Wmissing-braces"
#include "../../../../third_party/FidelityFX/ffx_compat.h"
#include "../../../../third_party/FidelityFX/sdk/src/backends/vk/ffx_vk.cpp"
#pragma clang diagnostic pop
#endif
