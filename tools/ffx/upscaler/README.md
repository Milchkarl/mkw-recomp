# tools/ffx/upscaler

| File | What it does |
|---|---|
| `fsr3_upscaler_shaders.py` | Compiles the FSR 3.1 upscaler's GLSL passes of the vendored FidelityFX SDK with glslangValidator into `third_party/FidelityFX/spirv/ffx_fsr3upscaler_vk.h`, with their resource bindings; `--check` fails when the committed header differs ([how and which glslang](../../../third_party/FidelityFX/README.md#rebuilding-spirvffx_fsr3upscaler_vkh)) |
