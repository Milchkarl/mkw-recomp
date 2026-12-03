# third_party

Sources built into the runtime that are too large for `runtime/third_party/`, where every folder with headers is on the
include path (`tools/build/build.py`). Each folder keeps its license beside it.

| Folder | What it is |
|---|---|
| [FidelityFX/](FidelityFX/README.md) | AMD FidelityFX SDK 1.1.4, a subset: the FSR 3 upscaler on Linux. From <https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/v1.1.4>, MIT (`LICENSE.txt`), as vendored and patched for clang and Linux by Savage Wind Recomp (<https://github.com/Revivedx/SavageWindRecomp>, MIT, `third_party/FidelityFX`): `ffx_compat.h`, the 64-byte alignment and descriptor pool fixes in `sdk/src/backends/vk/ffx_vk.cpp`, the doubled context size outside Windows in `ffx_types.h`, and `spirv/ffx_fsr3upscaler_vk.h` (the upscaler's passes compiled to SPIR-V by `tools/ffx/upscaler/fsr3_upscaler_shaders.py`). Its README: what is vendored and how the SPIR-V header is rebuilt |
