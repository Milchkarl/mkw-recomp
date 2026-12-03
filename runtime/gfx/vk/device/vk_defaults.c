// Default memory caps from the player's GPU and RAM (vk_defaults.h). A figure measured on the Radeon 660M is a floor or
// the integrated case, never everyone's cap: 768 MiB of tile slots on every GPU left an RTX 4070 SUPER's ground flat
// (#31).
#include "vk_defaults.h"

// Tile slots of the sparse textures (vk_sparse.c). AMD integrated: 768, the 660M's (1024 hung it with MKW_ASTC_BC1,
// run-race41, cause unknown: projects of gpu/cuelgues). Other integrated GPUs: a quarter of the memory cap (cap_mib, what
// VMA may allocate), 768 to 3072: a fixed 768 left an Intel Arc 140V's and an MSI Claw's races patchy, 32768 tiles
// (2 GiB) and more non-resident with a 12544 MiB cap, so they need 2.8 GiB and more (#925; that cap now gives 3072).
// Discrete: a quarter of the VRAM up to 6 GB (nothing was measured there, and the 4 GB GTX 1050 Ti already
// runs out of VRAM late in a race), five fourteenths from the 8 GB class up (a largest heap of 7,000 MiB and over: the
// RX 580's 7,168/7,885-heap logs get 2,560/2,816, the 8 GB RTX 2070's 7,989 gets 2,816), 768 to 3072. The title binds
// 1 472 MiB uncapped (run-sp3), and the race's six 8192x8192x68 arrays bind ~2.16 GiB (four bound 1 570 MiB on the 8 GB
// RX 580, where the old quarter, 1 792 MiB, left the last two without slots); the textures, mirrors and pools need
// ~2.8 GiB beside it. Below 3 GB the 768 floor took most of the budget (a 2 GB GTX 750 Ti, budget 1399 MiB: 9961 slots
// live when a block of 16 MiB failed and the device was lost, #215): there a quarter of the VRAM, 256 at least; flatter
// ground in the distance, not a lost device.
uint64_t vk_default_sparse_mib(int discrete, int amd, uint64_t vram_mib, uint64_t cap_mib) {
    if (!discrete) {
        uint64_t mib = amd ? 0 : cap_mib / 4 / 256 * 256;
        return mib < 768 ? 768 : mib > 3072 ? 3072 : mib;
    }
    uint64_t mib = (vram_mib >= 7000 ? vram_mib * 5 / 14 : vram_mib / 4) / 256 * 256;
    uint64_t floor = vram_mib < 3072 ? 256 : 768;
    return mib < floor ? floor : mib > 3072 ? 3072 : mib;
}

// What VMA may allocate on an integrated GPU (vk_device.c), system RAM outside the process's cgroup: 4096 at least
// (3072 makes the race black, sp-v0), else 40% of the RAM in 256 MiB steps (a quarter left a 16 GB Iris Xe at 4096,
// which ran out at a time trial's three ~8K textures; 6144 went through, #174), plus the GPU's carve-out,
// memory the firmware gives it that is not the system's RAM. Without it a ROG Ally X with 8 GB carved out got 2 730 MiB
// of its 10 923 MiB device-local heap, filled it, and hung right after (issue #50).
uint64_t vk_default_mem_limit_mib(uint64_t ram_mib, uint64_t carveout_mib) {
    uint64_t mib = ram_mib * 2 / 5 / 256 * 256;
    return (mib > 4096 ? mib : 4096) + carveout_mib;
}

// Texture pool blocks made at start (vk_tex_image.c, MKW_VK_TEX_POOL_MIN). Discrete only. Half the VRAM, in 256 MiB
// blocks, up to 8 (2 GiB): 8 blocks took the two long frames after «VALE» on the GTX 1050 Ti from 2 642 + 2 471 to
// 1 661 + 1 476 ms (wtp8 / wtp0), and the pool grows past them on demand, so the cap costs only the reserve. Half a
// 16 GB card (31 blocks, 7 750 MiB) was 92% of the runtime's own budget there (8 386 MiB, "heap 1 limited" in a
// 9070 XT's log): the title screen reached 8 224 of 8 667 MiB and lost 19 sparse tile slots (issue #43, 10/11/2026),
// the memory pressure behind a device loss. Integrated GPUs keep no pool (the path was only ever measured on discrete
// ones).
uint32_t vk_default_tex_pool_blocks(int discrete, uint64_t vram_mib) {
    if (!discrete || !vram_mib) return 0;
    uint64_t blocks = (vram_mib + 511) / 512;   // half the VRAM, rounded up to a block
    return (uint32_t)(blocks > 8 ? 8 : blocks);
}

// The render target reserve (vk_tex_image.c, MKW_VK_RT_RESERVE), from the device-local heap the runtime may use (its
// budget under MKW_GPU_MEM_LIMIT): a sixteenth, rounded up to the reserve's 32 MiB blocks, up to 512. The 660M's 2 730
// MiB give 192, over the 166-168 MiB of GPU-pool targets its race holds in own memory (replay of build/cap/race at
// MKW_GPU_MEM_LIMIT=2048 and 1536, 29/11/2026); a larger card renders larger targets at higher resolutions. No floor,
// and none under 512 MiB: AMD APUs on Windows have a device-local heap of 145-209 MiB under the cap (#201, #786), of
// which a floor of 128 took 61-88%; their render targets go to the shared heap, the same RAM. At 1536 on the 660M the
// 128 MiB reserve pushed textures into heap0 and a staging buffer found no room (r1536, 29/11/2026).
uint64_t vk_default_rt_reserve_mib(uint64_t heap_mib) {
    if (heap_mib < 512) return 0;
    uint64_t mib = (heap_mib / 16 + 31) / 32 * 32;
    return mib > 512 ? 512 : mib;
}
