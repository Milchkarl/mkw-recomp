// The memory caps a player gets with nothing set, from their machine. Pure functions (no Vulkan), so
// tests/runtime/test_defaults.py builds them alone and checks them on the GPUs players have reported.
#ifndef VK_DEFAULTS_H
#define VK_DEFAULTS_H

#include <stdint.h>

uint64_t vk_default_sparse_mib(int discrete, int amd, uint64_t vram_mib, uint64_t cap_mib);   // MKW_SPARSE_MIB unset
uint64_t vk_default_mem_limit_mib(uint64_t ram_mib, uint64_t carveout_mib);   // MKW_GPU_MEM_LIMIT unset, integrated
uint32_t vk_default_tex_pool_blocks(int discrete, uint64_t vram_mib);  // MKW_VK_TEX_POOL_MIN unset
uint32_t vk_tex_pool_fit_blocks(uint32_t want, uint64_t budget_mib, uint64_t usage_mib);   // ... that the budget holds
uint64_t vk_default_rt_reserve_mib(uint64_t heap_mib);                 // MKW_VK_RT_RESERVE unset
uint64_t vk_default_rt_block_mib(int discrete);                        // ... its blocks
// ... a discrete GPU's part of it taken at start: from the targets' lines (0: none) and aspect (0: 16:9)
uint64_t vk_default_rt_early_mib(uint32_t lines, uint32_t aspect_w, uint32_t aspect_h, uint64_t heap_mib);

#endif
