#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cfg.h"
#include "gfx.h"
#include "host.h"
#include "nvn_api.h"
#include "nvn_hmap.h"
#include "nvn_tex.h"
#include "tex.h"
#include "vk.h"
#include "vk_defaults.h"
#include "vk_exec.h"
#include "vk_tex_gfx9.h"
#include "vk_tex_internal.h"
#include "platform/platform.h"

// ---------------------------------------------------------------- images
// MKW_TEX_MAX=<texels> (default 1024 on Adreno, 0 = off elsewhere): 2D images of 8192 texels or more lose their top
// levels until they fit. Turnip has no sparseResidencyImage2D, so the game's sparse terrain arrays (8192x8192x68) and
// their 8192x8192 ASTC sources get all their memory: 5.5 GiB of textures at the first race (Odin 2, 10/11/2026) against
// 1.7 GiB on a GPU with sparse images, and the render targets failed after them (black race). The game copies only
// levels 3-11 into the arrays; their top levels were zero without sparse binding anyway. The image's level 0 is NVN level
// drop (VkTexImage.drop); sampling picks its levels from the smaller size as on a smaller texture.
static uint32_t tex_drop(VkImageType type, uint32_t w, uint32_t h, uint32_t levels, uint32_t samples) {
    static int64_t limit = -1;
    if (limit < 0) {
        const char *e = cfg_get("MKW_TEX_MAX");
        VkCtx *c = vk_ctx();
        limit = e && *e ? atoll(e) : c && c->props.vendorID == 0x5143 ? 1024 : 0;
        if (limit > 0) rt_log("vk: textures of 8192 texels or more cut to %lld (MKW_TEX_MAX)", (long long)limit);
    }
    uint32_t side = w > h ? w : h, drop = 0;
    if (limit <= 0 || type != VK_IMAGE_TYPE_2D || samples > 1 || side < 8192) return 0;
    while ((side >> drop) > (uint64_t)limit && drop + 1 < levels && drop < 15) drop++;
    return drop;
}

static VkFormatFeatureFlags features_of(VkFormat f) {
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(vk_ctx()->phys, f, &p);
    return p.optimalTilingFeatures;
}

static VkImageAspectFlags aspect_of(const TexVkFormat *f) {
    VkImageAspectFlags a = 0;
    if (f->depth) a |= VK_IMAGE_ASPECT_DEPTH_BIT;
    if (f->stencil) a |= VK_IMAGE_ASPECT_STENCIL_BIT;
    return a ? a : VK_IMAGE_ASPECT_COLOR_BIT;
}

// Binds img into the pool memory behind its GPU address (physical pools, virtual pools through the page table) when
// the memory type, alignment and contiguous size allow; 0 otherwise.
static int format_compressed(VkFormat f) {   // vkCmdClearColorImage takes no block-compressed format
    return (f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK) ||
           (f >= VK_FORMAT_ASTC_4x4_SFLOAT_BLOCK && f <= VK_FORMAT_ASTC_12x12_SFLOAT_BLOCK);
}

static int bind_pool_memory(VkCtx *c, Tex *e, VkImage img) {
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(c->device, img, &req);
    // A Vulkan image larger than its NVN storage overwrites the pool memory after it. AMD lays out a 676x676 D32S8 in
    // 0x2e0170 bytes for NVN's 0x204000, and the minimap's depth wrote into its colour target at +0x204200 (#365,
    // diagnosed by elenotrindade). A depth or stencil image is not read through other formats in that memory, so it
    // gets its own; a colour one stays bound, as the game may alias it. MKW_POOL_SPILL=1 binds them all as before.
    static int spill_env = -1;
    static volatile int32_t n_spill;
    if (spill_env < 0) spill_env = cfg_get("MKW_POOL_SPILL") && atoi(cfg_get("MKW_POOL_SPILL"));
    if ((e->f.depth || e->f.stencil) && req.size > e->t.L.size && !spill_env) {
        log_limited(&n_spill, "vk_tex: depth %#llx %ux%u fmt %#x takes %#llx bytes for NVN's %#llx: own memory "
                    "(MKW_POOL_SPILL)", (unsigned long long)e->pub.addr, e->key.d.width, e->key.d.height,
                    e->key.d.format, (unsigned long long)req.size, (unsigned long long)e->t.L.size);
        return 0;
    }
    VkMemSpan sp;
    if (!vk_mem_resolve(e->pub.addr, req.size, &sp) || !sp.alloc || sp.alloc_offset % req.alignment) return 0;
    VmaAllocationInfo info;
    vmaGetAllocationInfo(c->vma, sp.alloc, &info);
    if (!(req.memoryTypeBits >> info.memoryType & 1)) return 0;
    if (vmaBindImageMemory2(c->vma, sp.alloc, sp.alloc_offset, img, NULL) != VK_SUCCESS) return 0;
    e->bound_to = sp.alloc;
    return 1;
}

// MKW_CTL "tex ADDR" (ctl.c): every live texture whose storage covers addr, with the size NVN gives its storage and the
// size of its Vulkan image, which is what a pool-bound image really occupies from its address on; addr 0: every
// pool-bound image whose Vulkan image is larger than its NVN storage (it spills into the memory after it).
void vk_texture_report(uint64_t addr) {
    plat_once(&tex_once, tex_init, NULL);
    plat_rmutex_lock(&tex_lock);
    VkCtx *c = vk_ctx();
    int n = 0, spill = 0;
    for (uint32_t i = 0; i < by_key.cap; i++) {
        const Tex *e = by_key.vals ? by_key.vals[i] : NULL;
        if (!e || !e->pub.image) continue;
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(c->device, e->pub.image, &req);
        uint64_t nsz = e->t.L.size, vsz = e->bound_to ? req.size : nsz, end = e->pub.addr + (vsz > nsz ? vsz : nsz);
        int over = e->bound_to && req.size > nsz;
        spill += over;
        if (addr ? !(addr >= e->pub.addr && addr < end) : !over) continue;
        if (++n > 64) continue;
        uint64_t pa = 0, pa_end = 0;   // a virtual pool's pages: the physical address of the first and last byte
        int virt = vk_mem_virt_phys(e->pub.addr, &pa) && vk_mem_virt_phys(e->pub.addr + nsz - 1, &pa_end);
        VkMemSpan sp;
        int contig = vk_mem_resolve(e->pub.addr, nsz, &sp);
        rt_log("ctl: tex %#llx fmt %#x %ux%ux%u levels %u: nvn %#llx bytes, vulkan %#llx (%s)%s%s%s%s phys %#llx..%#llx%s",
               (unsigned long long)e->pub.addr, e->key.d.format, e->key.d.width, e->key.d.height,
               e->key.d.depth, e->key.d.levels, (unsigned long long)nsz,
               (unsigned long long)req.size, e->bound_to ? "in pool memory" : "own memory", e->pub.gpu_owned ? ", gpu" : "",
               e->pub.mirrored ? ", mirrored" : "", e->released ? ", released" : "", e->sparse ? ", sparse" : "",
               virt ? (unsigned long long)pa : 0ull, virt ? (unsigned long long)pa_end : 0ull,
               contig ? ", one contiguous span" : ", not one span");
    }
    rt_log("ctl: tex %#llx: %d textures listed; %d pool-bound images larger than their storage", (unsigned long long)addr,
           n, spill);
    plat_rmutex_unlock(&tex_lock);
}

// agl's BC4 encoder draws a BC texture's blocks through an RGBA16UI view, one texel per 8-byte block (refs/nxnative
// docs/agents/04-graphics.md, Breath of the Wild and Tears of the Kingdom sections). Vulkan does it with an uncompressed
// view of a BLOCK_TEXEL_VIEW_COMPATIBLE image; EXTENDED_USAGE lets the BC image carry the COLOR_ATTACHMENT usage that
// only such views support. Whether the device takes that combination for this format and shape:
// DCC (colour compression) on Mesa's AMD driver before RDNA3 stays on for a MUTABLE_FORMAT image only when it lists
// its view formats; without a list every render target was uncompressed. smo-recomp perf/dcc-format-list (Radeon 660M,
// RADV): GPU ms per frame median 14.92 -> 13.97. A colour render target lists its own format and its sRGB / UNORM twin,
// and without a twin is not mutable; a target view of another format then uses the image's own (vk_texture_view_format).
// MKW_VK_FORMAT_LIST=0 / 1: off / on; by default on with an integrated GPU.
VkFormat vk_srgb_twin(VkFormat f) {
    static const VkFormat pairs[][2] = {
        {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB}, {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB},
        {VK_FORMAT_A8B8G8R8_UNORM_PACK32, VK_FORMAT_A8B8G8R8_SRGB_PACK32}, {VK_FORMAT_R8_UNORM, VK_FORMAT_R8_SRGB},
        {VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8_SRGB}};
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++)
        if (pairs[i][0] == f || pairs[i][1] == f) return pairs[i][pairs[i][0] == f];
    return VK_FORMAT_UNDEFINED;
}

int vk_format_numeric(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8_UINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R16_UINT:
    case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R32_UINT: case VK_FORMAT_R32G32_UINT:
    case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_A2B10G10R10_UINT_PACK32:
        return GFX_TYPE_UINT;
    case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_SINT: case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_R16_SINT:
    case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_R32_SINT: case VK_FORMAT_R32G32_SINT:
    case VK_FORMAT_R32G32B32A32_SINT:
        return GFX_TYPE_SINT;
    default: return GFX_TYPE_FLOAT;
    }
}

static int list_storage(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = cfg_get("MKW_VK_FORMAT_LIST_STORAGE");
        on = !e || !*e || atoi(e) != 0;
        if (!on) rt_log("vk: render targets with storage usage do not list their view formats (MKW_VK_FORMAT_LIST_STORAGE=0)");
    }
    return on;
}

static int format_list_on(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = cfg_get("MKW_VK_FORMAT_LIST");
        on = e && *e ? atoi(e) != 0 : vk_ctx()->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        rt_log("vk: render targets list their view formats (DCC): %s", on ? "on" : "off");
    }
    return on;
}

VkFormat vk_texture_view_format(const VkTexImage *img, VkFormat want) {
    if (!img->listed || want == img->format || want == img->twin) return want;
    static uint8_t said;
    if (!said) said = 1, rt_log("vk: a target view of format %d over an image listing %d and %d: the image's own format",
                                (int)want, (int)img->format, (int)img->twin);
    return img->format;
}

// Whether the driver takes an image of this format, type, usage, flags and view format list, and the limits its shape
// must fit: the usages each format allows one by one can still be refused together (#174: R8G8_UNORM with STORAGE and
// its sRGB twin, which has no storage, in the list, on Intel's ANV: VK_ERROR_FORMAT_NOT_SUPPORTED and the image made
// anyway), and past the query's maxExtent / maxMipLevels / maxArrayLayers / sampleCounts vkCreateImage fails — with
// the optional usages the image carries, so they are dropped below before it can (VK_IMAGE_USAGE_STORAGE_BIT on a
// format that allows it, the feedback loop).
// Asked once per kind of image, 64 kinds kept: the answer's limits belong to the query's inputs (format, type, tiling,
// usage, flags, whether a view format list rides in pNext — its formats follow the image's own), never to a shape, so
// every shape is compared against the same entry instead of asking again for each new extent, mip count or layer count
// the game's textures have (a 3D texture 256x256x256 does not send the next 32x32x8 back to the driver).
static int usage_ok(const VkImageCreateInfo *ci) {
    struct limits {
        VkFormat f;                   // the query's inputs
        VkImageType t;
        VkImageTiling til;
        VkImageUsageFlags u;
        VkImageCreateFlags fl;
        int list;                     // a VkImageFormatListCreateInfo in pNext
        int ok;                       // VkResult == VK_SUCCESS
        VkExtent3D max_extent;        // what a shape must fit when ok
        uint32_t max_mips, max_layers;
        VkSampleCountFlags samples;
    };
    static struct limits seen[64];
    static int nseen;
    static PlatMutex lk = PLAT_MUTEX_INIT;
    struct limits got = {0};
    int found = 0;
    plat_mutex_lock(&lk);
    for (int i = 0; i < nseen && !found; i++)
        if (seen[i].f == ci->format && seen[i].t == ci->imageType && seen[i].til == ci->tiling &&
            seen[i].u == ci->usage && seen[i].fl == ci->flags && seen[i].list == (ci->pNext != NULL))
            got = seen[i], found = 1;
    plat_mutex_unlock(&lk);
    if (!found) {
        VkPhysicalDeviceImageFormatInfo2 fi = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
                                               .pNext = ci->pNext, .format = ci->format, .type = ci->imageType,
                                               .tiling = ci->tiling, .usage = ci->usage, .flags = ci->flags};
        VkImageFormatProperties2 p = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2};
        got = (struct limits){.f = ci->format, .t = ci->imageType, .til = ci->tiling, .u = ci->usage,
                              .fl = ci->flags, .list = ci->pNext != NULL};
        got.ok = vkGetPhysicalDeviceImageFormatProperties2(vk_ctx()->phys, &fi, &p) == VK_SUCCESS;
        if (got.ok) {
            const VkImageFormatProperties *q = &p.imageFormatProperties;
            got.max_extent = q->maxExtent, got.max_mips = q->maxMipLevels, got.max_layers = q->maxArrayLayers;
            got.samples = q->sampleCounts;
        }
        plat_mutex_lock(&lk);
        if (nseen < 64) seen[nseen++] = got;
        plat_mutex_unlock(&lk);
    }
    return got.ok && ci->extent.width <= got.max_extent.width && ci->extent.height <= got.max_extent.height &&
           ci->extent.depth <= got.max_extent.depth && ci->mipLevels <= got.max_mips &&
           ci->arrayLayers <= got.max_layers &&
           ((VkSampleCountFlags)ci->samples & got.samples) == (VkSampleCountFlags)ci->samples;
}

// UNDEFINED -> GENERAL; new depth / stencil images start cleared (LAS textures.c: the game copies depth
// without stencil, and the stencil of those images must not be whatever the memory held).
void init_image(Tex *e, VkCommandBuffer cb) {
    VkImageMemoryBarrier2 ib = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                                .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
                                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                .image = e->pub.image, .subresourceRange = {e->pub.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    VkDependencyInfo di = {.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &ib};
    vkCmdPipelineBarrier2(cb, &di);
    if (e->sparse) {
        // Mapped tiles get zeroed memory separately and may alias another image. Only the private small mips are ours
        // to initialize here: VMA can reuse memory holding another texture's data, even before this image was written.
        if (e->sparse_tail.zero_bytes) {
            VkBuffer zeros;
            void *map = vk_staging(e->sparse_tail.zero_bytes, &zeros, NULL);
            memset(map, 0, (size_t)e->sparse_tail.zero_bytes);
            uint32_t n = (e->pub.levels - e->sparse_tail.first) * e->pub.layers;
            VkBufferImageCopy *regions = calloc(n, sizeof *regions);
            if (!regions) rt_fatal("vk: out of memory for sparse tail initialization");
            uint32_t k = 0;
            for (uint32_t l = e->sparse_tail.first; l < e->pub.levels; l++) {
                uint32_t w = e->pub.width >> l, h = e->pub.height >> l;
                for (uint32_t layer = 0; layer < e->pub.layers; layer++)
                    regions[k++] = (VkBufferImageCopy){.imageSubresource = {e->sparse_tail.aspect, l, layer, 1},
                                                      .imageExtent = {w ? w : 1, h ? h : 1, 1}};
            }
            vkCmdCopyBufferToImage(cb, zeros, e->pub.image, VK_IMAGE_LAYOUT_GENERAL, n, regions);
            barrier(cb, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL_RW);
            free(regions);
        }
    } else if (e->f.depth || e->f.stencil) {
        VkClearDepthStencilValue zero = {0.0f, 0};
        VkImageSubresourceRange rg = {e->pub.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        vkCmdClearDepthStencilImage(cb, e->pub.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &rg);
        barrier(cb, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL_RW);
    } else if (vk_fix_zero() && !e->bound_to && !e->pub.mirrored && !format_compressed(e->f.vk)) {
        // GPU-only storage that got memory of its own starts at zero, as the pool it stands for (vk_memory.c
        // alloc_physical). Images aliasing pool memory are not cleared: that would erase what other textures rendered
        // there; mirrored images are uploaded from their storage on first use.
        VkClearColorValue zero = {0};
        VkImageSubresourceRange rg = {e->pub.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        vkCmdClearColorImage(cb, e->pub.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &rg);
        barrier(cb, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, ALL_RW);
    }
}

// 1 when no ASTC block of the storage can produce alpha below 1: every block is a void-extent block with alpha
// 0xffff or uses one partition (or several of one class, CEM selector 0) with a colour endpoint mode without alpha
// (CEM 0-3, 6-9, 11). Anything else (alpha modes 4, 5, 10, 12-15, mixed classes, reserved blocks) counts as alpha;
// blocks of zeros are layout padding, and storage of only zeros (not loaded yet) is not taken as opaque. Khronos Data Format Specification 1.3, ASTC section (block mode, CEM).
#define ASTC_ALPHA_CEM (1u << 4 | 1u << 5 | 1u << 10 | 1u << 12 | 1u << 13 | 1u << 14 | 1u << 15)
static int astc_opaque(const uint8_t *p, uint64_t size) {
    int any = 0;
    static const uint16_t alpha_cem = ASTC_ALPHA_CEM;
    for (uint64_t at = 0; at + 16 <= size; at += 16) {
        uint64_t lo, hi;
        memcpy(&lo, p + at, 8), memcpy(&hi, p + at + 8, 8);
        if ((lo & 0x1ff) == 0x1fc) {   // void extent: RGBA as four u16 in the top 64 bits
            if ((hi >> 48) != 0xffff) return 0;
            continue;
        }
        if (!lo && !hi) continue;   // layout padding between rows and levels
        if (!(lo & 0x7ff)) return 0;   // reserved block mode: the error colour
        unsigned parts = (unsigned)((lo >> 11) & 3) + 1, cem;
        if (parts == 1) cem = (unsigned)((lo >> 13) & 15);
        else if (((lo >> 23) & 3) == 0) cem = (unsigned)((lo >> 25) & 15);
        else return 0;
        if (alpha_cem >> cem & 1) return 0;
        any = 1;
    }
    return any;
}

// 1 when every block of the storage decodes to alpha 255 (tex_astc.c, from each block's endpoints): the blocks
// astc_opaque takes as alpha because of their colour endpoint mode may still hold alpha 1 everywhere (728 of 768 ASTC
// images of the race stayed BC7 for their modes, bc1r; 552 of them decode to alpha 1, bca1). Decoding every texel took
// 5.4 s of the load on the replay thread (bca2). Storage is block-linear, but every 16 bytes is still one block.
// That test for blocks [at, end) of the storage: -1 when one has alpha below 255 (or *stop is set: another range found one), else 1
// when any block was not padding, 0 otherwise.
static int alpha_one_range(const uint8_t *p, uint64_t at, uint64_t end, int bw, int bh, volatile int32_t *stop) {
    int any = 0;
    for (uint32_t i = 0; at + 16 <= end; at += 16, i++) {
        if (!(i & 255) && __atomic_load_n(stop, __ATOMIC_RELAXED)) return -1;
        uint64_t lo, hi;
        memcpy(&lo, p + at, 8), memcpy(&hi, p + at + 8, 8);
        if (!lo && !hi) continue;   // layout padding; only zeros: not loaded yet, not opaque
        any = 1;
        // a single partition (or one class) without an alpha mode needs no decode (astc_opaque's test)
        if ((lo & 0x1ff) != 0x1fc && (lo & 0x7ff)) {
            unsigned parts = (unsigned)((lo >> 11) & 3) + 1, cem = 16;
            if (parts == 1) cem = (unsigned)((lo >> 13) & 15);
            else if (((lo >> 23) & 3) == 0) cem = (unsigned)((lo >> 25) & 15);
            if (cem < 16 && !(ASTC_ALPHA_CEM >> cem & 1)) continue;
        }
        if (!astc_block_alpha_one(p + at, (uint32_t)bw, (uint32_t)bh)) return -1;
    }
    return any;
}

// The storage in ALPHA_CHUNK pieces over the texture workers (tex_par.c): the scan was ~66 ms of the course load's 1.5
// s peak on the replay thread (tl-fp1, 16/11/2026). The answer is the serial one: alpha 1 when no piece finds a block
// below it, any block not padding counted over all of them. Replays of four captures (MKW_TEX_PAR=0 against 1,
// 17/11/2026, the same BC1 count and images): 21 -> 8-9 ms (gp397), 19 -> 9 (tt8), 16 -> 8 (title), 11 -> 6 (photo).
// Pieces of 64 KiB and at least 4 of them left most images on the caller (gp397 21 -> 9-11 ms): at 8x8 blocks a
// 1024x1024 image is 256 KiB.
#define ALPHA_CHUNK (16u << 10)
typedef struct {
    const uint8_t *p;
    uint64_t size;
    int bw, bh;
    volatile int32_t stop, any;
} AlphaJob;

static void alpha_one_item(void *ctx, uint32_t i) {
    AlphaJob *J = ctx;
    uint64_t at = (uint64_t)i * ALPHA_CHUNK, end = at + ALPHA_CHUNK < J->size ? at + ALPHA_CHUNK : J->size;
    int r = alpha_one_range(J->p, at, end, J->bw, J->bh, &J->stop);
    if (r < 0) __atomic_store_n(&J->stop, 1, __ATOMIC_RELAXED);
    else if (r) __atomic_store_n(&J->any, 1, __ATOMIC_RELAXED);
}

static int astc_alpha_one(const uint8_t *p, uint64_t size, int bw, int bh) {
    AlphaJob J = {p, size & ~15ull, bw, bh, 0, 0};
    uint64_t n = (J.size + ALPHA_CHUNK - 1) / ALPHA_CHUNK;
    if (n < 2 || n > UINT32_MAX) {
        int r = alpha_one_range(p, 0, J.size, bw, bh, &J.stop);
        return r > 0;
    }
    tex_par_for((uint32_t)n, alpha_one_item, &J);
    return !J.stop && J.any;
}

// Texture memory made before play (MKW_VK_TEX_POOL_MIN=<blocks>, default half the VRAM up to 8, 0 off; by default on
// discrete GPUs only, a value set makes it on any): a pool of fixed 256 MiB blocks, that many of them allocated at
// start on a thread of their own, takes the textures of its memory type.
// On a GTX 1050 Ti the race load spent 79-93 % of a 2.2 s frame on the replay thread in vkAllocateMemory: VMA's
// default pools, over the driver's budget (which counts the imported host memory), give every texture its own
// allocation (VmaBlockVector::AllocatePage), and a pool whose blocks are made on demand only moved that time into
// CreateBlock (wslow3, wslow4, 06/11/2026). A pool with an explicit block size never falls back to dedicated memory;
// with its blocks made ahead the load only suballocates. An image the pool cannot hold takes the default path.
// 8 blocks: the two long frames after «VALE» 2 642 + 2 471 ms → 1 661 + 1 476 (wtp8 / wtp0); race the same (wtp8r 49
// ms, wres1 48).
#define TEX_POOL_BLOCK (256ull << 20)
static VmaPool tex_pool;              // set once its blocks exist (tex_pool_main)
static uint32_t tex_pool_type;
static PlatThread *tex_pool_thread;
static void rt_reserve_start(VkCtx *c);   // below vma_image's reserve
static void rt_reserve_stop(void);

static void tex_pool_main(void *arg) {
    plat_thread_background();   // off the frame's fast cores (MKW_FAST_CORES)
    int blocks = (int)(intptr_t)arg;
    VkCtx *c = vk_ctx();
    if (c->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) rt_reserve_start(c);   // the targets first
    if (blocks <= 0) return;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {1024, 1024, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    uint32_t type;
    VmaPool pool = NULL;
    uint64_t t0 = plat_now_ns();
    int made = 0;
    if (vmaFindMemoryTypeIndexForImageInfo(c->vma, &ci, &ai, &type) == VK_SUCCESS) {
        // As many as the heap's budget still holds (vk_tex_pool_fit_blocks), one fewer each time another thread's
        // allocation took the room meanwhile.
        VmaBudget vb[VK_MAX_MEMORY_HEAPS];
        vmaGetHeapBudgets(c->vma, vb);
        const VmaBudget *hb = &vb[c->mem_props.memoryTypes[type].heapIndex];
        VmaPoolCreateInfo pi = {.memoryTypeIndex = type, .blockSize = TEX_POOL_BLOCK,
                                .priority = 0.5f};   // vk_mem_prio.c: 0.2 once none of a block's textures is used
        for (made = (int)vk_tex_pool_fit_blocks((uint32_t)blocks, hb->budget >> 20, hb->usage >> 20); made > 0; made--) {
            pi.minBlockCount = (size_t)made;
            if (vmaCreatePool(c->vma, &pi, &pool) == VK_SUCCESS) break;
            pool = NULL;
        }
    }
    rt_log("vk: texture pool: %s (%d of %d blocks of %llu MiB, memory type %u, %.0f ms; MKW_VK_TEX_POOL_MIN)",
           pool ? "made" : "no room", made, blocks, (unsigned long long)(TEX_POOL_BLOCK >> 20), type,
           (plat_now_ns() - t0) / 1e6);
    if (!pool) return;
    __atomic_store_n(&tex_pool_type, type, __ATOMIC_RELAXED);
    __atomic_store_n(&tex_pool, pool, __ATOMIC_RELEASE);
}

// The texture pool's blocks and what is allocated in them (0 0 without a pool): its blocks are never given back, so
// the difference is VRAM only textures of its memory type can use (the "mem: vram" line's slack, vr1 21/11/2026).
void vk_tex_pool_stats(uint64_t *block_bytes, uint64_t *alloc_bytes) {
    VkCtx *c = vk_ctx();
    VmaPool pool = __atomic_load_n(&tex_pool, __ATOMIC_ACQUIRE);
    VmaStatistics s = {0};
    if (c && pool) vmaGetPoolStatistics(c->vma, pool, &s);
    *block_bytes = s.blockBytes, *alloc_bytes = s.allocationBytes;
}

// The texture pool, NULL until its blocks exist, and its memory type: a mirror takes free space in its blocks
// (vk_mem_mirror.c mirror_in_free_space, MKW_MIRROR_FREE).
VmaPool vk_tex_pool_handle(uint32_t *type) {
    VmaPool pool = __atomic_load_n(&tex_pool, __ATOMIC_ACQUIRE);
    *type = __atomic_load_n(&tex_pool_type, __ATOMIC_RELAXED);   // stored before the pool
    return pool;
}

void vk_tex_pool_start(void) {
    VkCtx *c = vk_ctx();
    const char *e = cfg_get("MKW_VK_TEX_POOL_MIN");
    if (!c) return;
    int discrete = c->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    // A value set by hand makes the pool on any GPU: the discrete GPUs' memory paths tried on an integrated one (the
    // AMD discrete device losses of issues #4 and #5 happened with it, on a path no integrated GPU runs).
    if (!discrete && !(e && *e)) return;
    VkDeviceSize vram = 0;
    for (uint32_t h = 0; h < c->mem_props.memoryHeapCount; h++)
        if (c->mem_props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT && c->mem_props.memoryHeaps[h].size > vram)
            vram = c->mem_props.memoryHeaps[h].size;
    int blocks = e && *e ? atoi(e) : (int)vk_default_tex_pool_blocks(discrete, vram >> 20);
    if (blocks <= 0 && !discrete) return;   // a discrete GPU's thread takes the render target reserve even without a pool
    tex_pool_thread = plat_thread_new(tex_pool_main, (void *)(intptr_t)blocks, "vk tex pool");
    if (!tex_pool_thread) rt_log("vk: texture pool: no thread");
}

// All images are gone and the device is idle. A pool must be destroyed before VMA's allocator; its creator may
// still be allocating the minimum blocks when a short probe shuts down, so join it before taking the pool away.
void vk_tex_pool_stop(void) {
    vk_tex_dup_log();   // MKW_TEX_DUP once more at the end: a replay presents too few frames for the vram line
    if (tex_pool_thread) {
        plat_thread_join(tex_pool_thread);
        tex_pool_thread = NULL;
    }
    VmaPool pool = __atomic_exchange_n(&tex_pool, NULL, __ATOMIC_ACQ_REL);
    if (pool) vmaDestroyPool(vk_ctx()->vma, pool);
    rt_reserve_stop();
}

// Render targets of GPU-only pools that take their own memory (they cannot alias their pool's) go first to a reserve
// of their own: a VMA pool per memory type with fixed blocks, its minimum never given back, so what one target frees is
// there for the next and the textures can neither take it nor cut it up. mem7 (29/11/2026, Radeon 660M with
// MKW_GPU_MEM_LIMIT=4096): at the 2nd race's load the device-local type held 10-170 MiB free in 426-913 ranges, none
// over 5.7 MiB, and 9 targets of 0.9-3.5 MB found no room: the scene black under the HUD. The idea is a PS5 port's of
// this code (discussion #944: large buffers from pieces of one reserved range). A target larger than a block, or with
// the reserve full, takes the default path. MKW_VK_RT_RESERVE=<MiB> (0: off); the default is vk_default_rt_reserve_mib
// of the heap's budget.
// A discrete GPU's reserve has no cap unless MKW_VK_RT_RESERVE sets one (vk_rt_reserve_max_blocks), and a target larger
// than a block takes memory of its own: every target stays out of VMA's shared blocks, where on a full card it went to
// system memory with the cold textures beside it. Render targets are what a small card cannot leave in system memory:
// on this PC's 12 GB card with memory priorities on (the driver then keeps each allocation where VMA put it), 185 MiB
// of a race's targets put out of VRAM took its 1920x1080 passes from 1.5 to 41 ms and the race to 0.47x, while all its
// textures out of VRAM cost 2.5 ms a frame and all its terrain tile slots 1 ms (p2-12g-rt, -tex, -sparse,
// 03/12/2026). On a 12 GB card the default (at most 512) already held 1440p's 391-403 MiB; the cap mattered past that.
// A discrete GPU takes the part its resolution's targets need at start (vk_default_rt_early_mib), on the texture
// pool's thread before the pool's blocks: a reserve made only as targets ask found a 3.5 GB card full at 1080 lines
// (0.65x), and one taken at the first target found no room left for 448 MiB (h-sim-allrt-a, 03/12/2026). Its blocks
// are 64 MiB, which hold the race's 54 MiB shadow map (vk_default_rt_block_mib); an integrated GPU's stay 32.
static uint64_t rt_block = 32ull << 20;     // set with rt_blocks, before any pool (vk_default_rt_block_mib)
static VmaPool rt_pools[VK_MAX_MEMORY_TYPES];
static int rt_blocks = -1;                  // rt_lock
static size_t rt_max_blocks;                // rt_lock: VMA's maxBlockCount of a discrete GPU's reserve (0: no cap)
static size_t rt_min_blocks;                // rt_lock: VMA's minBlockCount (a discrete GPU's: of its first pool only)

// The targets' lines and aspect for the part taken at start: MKW_RESOLUTION's lines, original the
// console's 1440 (1.8.0 draws its last passes at the 2560x1440 screen size, patches.c output_size; 346-350 MiB of
// targets at the title on this PC's 1440-line window, big-base 01/12/2026), and MKW_ASPECT's a:b, or with window the
// window's shape (16:9 while it is unknown). A replay sizes it from these settings too: set them to the capture's.
static uint32_t rt_lines(uint32_t *aw, uint32_t *ah) {
    const char *res = cfg_value("MKW_RESOLUTION");
    int w = 0, h = 0;
    if (sscanf(cfg_value("MKW_ASPECT"), "%u:%u", aw, ah) != 2) *aw = *ah = 0;
    if (!*ah && gfx_window_shape(&w, &h) && w > 0) *aw = (uint32_t)w, *ah = (uint32_t)h;
    return strcmp(res, "original") ? (uint32_t)cfg_int_in("MKW_RESOLUTION", 0, 4320) : 1440;
}
static PlatMutex rt_lock = PLAT_MUTEX_INIT;
static _Thread_local int tl_rt;             // create_tex_: the image being made is a GPU-only pool's render target
static _Thread_local int tl_place;          // vma_image: TEX_PLACE_* of the image it just made

static VkDeviceSize image_bytes(VkCtx *c, const VkImageCreateInfo *ci);   // below vma_image

// The memory priority of the reserve's blocks and of a target's own memory (vk_mem_prio.c): 0.9 with
// MKW_VK_MEM_PRIORITY on or ab (with ab, vk_mem_prio.c's thread takes them to 0.5 on side A).
static float rt_priority(void) { return vk_mem_prio_mode() != VK_MEM_PRIO_OFF ? 0.9f : 0.5f; }

static VmaPool rt_pool(VkCtx *c, uint32_t type) {
    plat_mutex_lock(&rt_lock);
    if (rt_blocks < 0) {
        VmaBudget vb[VK_MAX_MEMORY_HEAPS];
        vmaGetHeapBudgets(c->vma, vb);
        uint64_t heap_mib = vb[c->mem_props.memoryTypes[type].heapIndex].budget >> 20;   // under MKW_GPU_MEM_LIMIT
        const char *e = cfg_get("MKW_VK_RT_RESERVE");
        uint64_t mib = e && *e ? strtoull(e, NULL, 10) : vk_default_rt_reserve_mib(heap_mib);
        int discrete = c->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        uint64_t block_mib = vk_default_rt_block_mib(discrete);
        rt_block = block_mib << 20;
        rt_blocks = (int)((mib + block_mib - 1) / block_mib);
        uint32_t aw = 0, ah = 0, lines = rt_lines(&aw, &ah);
        uint64_t early = discrete ? vk_default_rt_early_mib(lines, aw, ah, heap_mib) : 0;
        rt_max_blocks = vk_rt_reserve_max_blocks(discrete, e && *e, rt_blocks);
        rt_min_blocks = vk_rt_reserve_min_blocks(discrete, e && *e, rt_blocks, (int)(early / block_mib));
        rt_log("vk: render target reserve: %zu blocks of %llu MiB first (%u lines %u:%u), %s (heap budget %llu MiB; "
               "MKW_VK_RT_RESERVE, default %d blocks)",
               rt_min_blocks, (unsigned long long)block_mib, lines, aw, ah,
               !discrete ? "no more" : rt_max_blocks ? "more as targets ask, to the cap" : "more as targets ask, no cap",
               (unsigned long long)heap_mib, rt_blocks);
    }
    VmaPool p = rt_pools[type];
    if (!p && rt_blocks > 0) {
        // A discrete GPU's VRAM is not cut up under MKW_GPU_MEM_LIMIT the way an integrated GPU's capped heap is:
        // past the part its resolution's targets need, its reserve grows block by block as targets ask instead of
        // being taken at start. Taken whole, a GTX 1050 Ti's 224 MiB sat mostly idle and its tile slots stopped at
        // 9193 instead of 12265 when the 4 GB filled: the ground of a race replay black (build/cap/race 0.308 against
        // the game's image; 0.094 with MKW_VK_RT_RESERVE=0, fs986 and rt0, 02/12/2026).
        int discrete = c->props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        VmaPoolCreateInfo pi = {.memoryTypeIndex = type, .blockSize = rt_block, .minBlockCount = rt_min_blocks,
                                .maxBlockCount = discrete ? rt_max_blocks : 0, .priority = rt_priority()};
        VkResult r = vmaCreatePool(c->vma, &pi, &p);
        if (r != VK_SUCCESS && discrete && pi.minBlockCount) {
            // no room for the first part already: the reserve is still made, its blocks as targets ask
            rt_log("vk: render target reserve: no room for %zu blocks in memory type %u: made as targets ask",
                   pi.minBlockCount, type);
            pi.minBlockCount = 0;
            r = vmaCreatePool(c->vma, &pi, &p);
        }
        if (r != VK_SUCCESS) {
            rt_log("vk: render target reserve: no pool in memory type %u", type);
            p = NULL, rt_blocks = 0;
        }
        // A discrete GPU's first part is taken once: a target of another memory type gets a pool made as it asks.
        if (p && discrete) rt_min_blocks = 0;
        rt_pools[type] = p;
    }
    plat_mutex_unlock(&rt_lock);
    return p;
}

// A discrete GPU's reserve at start (tex_pool_main, before the texture pool's blocks), in the memory type of a color
// target the size of the screen: every image of the game takes the same device-local type on the GPUs seen so far.
// A target that comes first takes it itself (rt_pool); either way it is there before the textures' blocks.
static void rt_reserve_start(VkCtx *c) {
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
                            .format = VK_FORMAT_R16G16B16A16_SFLOAT, .extent = {1920, 1080, 1}, .mipLevels = 1,
                            .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
    uint32_t type;
    uint64_t t0 = plat_now_ns();
    if (vmaFindMemoryTypeIndexForImageInfo(c->vma, &ci, &ai, &type) != VK_SUCCESS) return;
    VmaPool p = rt_pool(c, type);
    VmaStatistics s = {0};
    if (p) vmaGetPoolStatistics(c->vma, p, &s);
    rt_log("vk: render target reserve: %u blocks (%.0f MiB) in memory type %u at start, before the texture pool "
           "(%.0f ms)", s.blockCount, s.blockBytes / 1048576.0, type, (plat_now_ns() - t0) / 1e6);
}

// vk_tex_pool_stop: all images are gone.
static void rt_reserve_stop(void) {
    plat_mutex_lock(&rt_lock);
    for (uint32_t i = 0; i < VK_MAX_MEMORY_TYPES; i++)
        if (rt_pools[i]) vmaDestroyPool(vk_ctx()->vma, rt_pools[i]), rt_pools[i] = NULL;
    rt_blocks = -1;
    plat_mutex_unlock(&rt_lock);
}

VkResult vma_image(VkCtx *c, const VkImageCreateInfo *ci, const VmaAllocationCreateInfo *ai, VkImage *img,
                   VmaAllocation *alloc) {
    VmaPool pool = __atomic_load_n(&tex_pool, __ATOMIC_ACQUIRE);
    uint32_t type;
    tl_place = TEX_PLACE_RT;
    if (tl_rt && !ai->pool && vmaFindMemoryTypeIndexForImageInfo(c->vma, ci, ai, &type) == VK_SUCCESS) {
        VmaPool rp = rt_pool(c, type);
        VmaAllocationCreateInfo pa = *ai;
        pa.pool = rp;
        if (rp && vmaCreateImage(c->vma, ci, &pa, img, alloc, NULL) == VK_SUCCESS) return VK_SUCCESS;
        // Larger than a block of the reserve (on an integrated GPU the title's 3072x3072 shadow depth, 36 MiB): memory of
        // its own, not a piece of a shared block. If that fails it takes the default path, as before.
        if (rp && image_bytes(c, ci) > rt_block) {
            VmaAllocationCreateInfo pd = *ai;
            pd.flags |= VMA_ALLOCATION_CREATE_DEDICATED_MEMORY_BIT;
            pd.priority = rt_priority();
            if (vmaCreateImage(c->vma, ci, &pd, img, alloc, NULL) == VK_SUCCESS) return VK_SUCCESS;
        }
    }
    tl_place = TEX_PLACE_POOL;
    if (pool && !ai->pool && vmaFindMemoryTypeIndexForImageInfo(c->vma, ci, ai, &type) == VK_SUCCESS &&
        type == __atomic_load_n(&tex_pool_type, __ATOMIC_RELAXED)) {
        VmaAllocationCreateInfo pa = *ai;
        pa.pool = pool;
        if (vmaCreateImage(c->vma, ci, &pa, img, alloc, NULL) == VK_SUCCESS) return VK_SUCCESS;
    }
    tl_place = TEX_PLACE_DEFAULT;
    return vmaCreateImage(c->vma, ci, ai, img, alloc, NULL);
}

// defer_init: the caller records the image's first transition (init_image or alias_copy).

// The memory an image of ci takes (0 if it cannot be made).
static VkDeviceSize image_bytes(VkCtx *c, const VkImageCreateInfo *ci) {
    VkImage probe;
    if (vkCreateImage(c->device, ci, NULL, &probe) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(c->device, probe, &mr);
    vkDestroyImage(c->device, probe, NULL);
    return mr.size;
}

// RADV's GFX9 addrlib (Vega/Renoir and the rest of the pre-RDNA chips) raises SIGTRAP inside vkCreateImage when this
// image carries COLOR_ATTACHMENT: the decision, free of Vulkan, is vk_tex_gfx9.c's.
static int gfx9_no_block_ca(const VkImageCreateInfo *bc, uint32_t bw, uint32_t bh) {
    return vk_tex_gfx9_skip_block_ca(vk_radv_gfx9, bc->imageType == VK_IMAGE_TYPE_3D, bc->mipLevels, bc->extent.depth,
                                     bc->extent.width, bc->extent.height, bw, bh);
}

static Tex *create_tex_(const tex_t *t, const TexKey *k, int defer_init);
Tex *create_tex(const tex_t *t, const TexKey *k, int defer_init) {
    uint64_t t0 = tt_begin();
    Tex *e = create_tex_(t, k, defer_init);
    tt_end(TT_CREATE, t0);
    return e;
}

static volatile int32_t n_failed, n_failed_rt;   // images not made: all, render targets of GPU-only pools

void vk_tex_failed_counts(int64_t *all, int64_t *gpu_targets) {
    *all = __atomic_load_n(&n_failed, __ATOMIC_RELAXED);
    *gpu_targets = __atomic_load_n(&n_failed_rt, __ATOMIC_RELAXED);
}

static Tex *create_tex_(const tex_t *t, const TexKey *k, int defer_init) {
    static volatile int32_t n_unmapped, n_unsupported, n_unbound;
    VkCtx *c = vk_ctx();
    const nvn_texdesc *d = &t->d;
    if (!c || d->target == NVN_TEXTURE_TARGET_BUFFER) return NULL;
    TexVkFormat f;
    if (!tex_vk_format(d->format, &f)) {
        log_limited(&n_unmapped, "texture format %#x has no Vulkan format: %s", d->format, f.reason);
        return NULL;
    }
    // Small ASTC textures stay RGBA8: they are mostly data (noise, distortion, lookup tables) that a lossy BC7 mode 6
    // turns into visible noise (run116: two 32x32 repeat-wrapped inputs of the world map background), and they hold
    // little memory. Over 256x256 at level 0 they are re-encoded (vk_astc_bc7).
    if (f.astc_bc7 && (uint64_t)d->width * d->height < 256u * 256u) {
        f.astc_bc7 = 0;
        f.vk = f.astc_srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    }
    // ASTC without alpha in any block becomes BC1 (half of BC7): run-race11 held 1 136 MiB of BC7 in a 3 GB heap and
    // the race's targets did not fit. Only storage the CPU can read (the scan), under 4096 texels a side (the 8192x8192
    // ASTC textures are copy sources of the sparse arrays, which must stay BC7 to match them: vk_exec_xfer.c).
    // MKW_ASTC_BC1 (default 1; 0 keeps BC7). On by default since 08/11/2026: the GPU the same on the 660M with 230-285
    // MiB less of textures (lb0a-lb1b), the 1920x1080 scene 17.6-18.3 -> 15.7 ms on a GTX 1050 Ti (wbc*, wms*), the
    // image 0.0039 -> 0.0063 from the game's (bca5), no GPU fault at the default 768 MiB of tiles. run-race41 hung
    // the GPU with it and MKW_SPARSE_MIB=1024 (31/10/2026).
    static int bc1_on = -1;
    if (bc1_on < 0) bc1_on = !cfg_get("MKW_ASTC_BC1") || !*cfg_get("MKW_ASTC_BC1") || atoi(cfg_get("MKW_ASTC_BC1"));
    if (f.astc_bc7 && bc1_on) {
        // why an image stays BC7, counted (bc1-t, 08/11/2026: texture memory as without BC1)
        static volatile int32_t why[6], alpha_one;   // BC1, 4096 or more, no CPU storage, GPU-only, sparse, alpha
        static volatile int64_t alpha_ns;            // the decodes' time (the replay thread's, at image creation)
        uint64_t ta = tt_begin();
        int w = d->width >= 4096 || d->height >= 4096 ? 1 : !t->mem ? 2 : nvn_gpu_only(k->addr) ? 3
              : d->flags & NVN_TEXTURE_FLAGS_SPARSE ? 4 : !astc_opaque(t->mem, t->L.size) ? 5 : 0;
        int bw = 0, bh = 0;
        uint64_t t0 = plat_now_ns();
        if (w == 5 && nvn_fmt_bpb(d->format, &bw, &bh) && astc_alpha_one(t->mem, t->L.size, bw, bh))
            plat_inc32(&alpha_one), w = 0;   // alpha modes, alpha 1 decoded: BC1 too (bca1: 553 of the 728)
        tt_end(TT_ALPHA, ta);
        __atomic_add_fetch(&alpha_ns, (int64_t)(plat_now_ns() - t0), __ATOMIC_RELAXED);
        if (!w) {
            f.astc_bc7 = 2;
            f.vk = f.astc_srgb ? VK_FORMAT_BC1_RGB_SRGB_BLOCK : VK_FORMAT_BC1_RGB_UNORM_BLOCK;
        }
        plat_inc32(&why[w]);
        int32_t all = 0;
        for (int i = 0; i < 6; i++) all += why[i];
        if (all % 4096 == 0)
            rt_log("vk: ASTC BC1 (MKW_ASTC_BC1): %d of %d images; BC7 for 4096+ %d, no CPU storage %d, GPU-only %d, "
                   "sparse %d, alpha %d (BC1 for alpha 1 decoded in every texel %d, %.0f ms decoding)", why[0], all,
                   why[1], why[2], why[3], why[4], why[5], alpha_one, alpha_ns / 1e6);
    }
    if (!tex_vk_format_supported(&f)) {
        log_limited(&n_unsupported, "texture format %#x: VkFormat %d lacks features %#x", d->format, (int)f.vk, (unsigned)f.need);
        return NULL;
    }
    nvn_texlayout L;
    nvn_tex_layout(d, &L);
    uint32_t w = umax(d->width, 1), h = umax(d->height, 1), depth = 1, layers = 1;
    VkImageType type = VK_IMAGE_TYPE_2D;
    switch (d->target) {
    case NVN_TEXTURE_TARGET_1D: type = VK_IMAGE_TYPE_1D; h = 1; break;
    case NVN_TEXTURE_TARGET_1D_ARRAY: type = VK_IMAGE_TYPE_1D; h = 1; layers = L.layers; break;
    case NVN_TEXTURE_TARGET_3D: type = VK_IMAGE_TYPE_3D; depth = umax(d->depth, 1); break;
    case NVN_TEXTURE_TARGET_2D_ARRAY: case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TEXTURE_TARGET_CUBEMAP: case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY: layers = L.layers; break;
    default: break;
    }
    uint32_t levels = umax(d->levels, 1), most = 1;
    for (uint32_t s = umax(umax(w, h), depth); s > 1; s >>= 1) most++;
    if (levels > most) levels = most;
    uint32_t samples = d->samples > 1 ? (uint32_t)d->samples : 1;
    if (samples > 1) levels = 1;
    uint32_t drop = tex_drop(type, w, h, levels, samples);
    if (drop) w = umax(w >> drop, 1), h = umax(h >> drop, 1), levels -= drop;
    VkFormatFeatureFlags ff = features_of(f.vk);
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    int ds = f.depth || f.stencil;
    if (ds && (ff & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if (!ds && (ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)) usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    // Storage usage whenever the format allows it, not only for IMAGE descriptors: one image serves every descriptor
    // of its storage (KEY_FREE_FLAGS), and the first one created may be a sampled view. Possible cost: RADV may keep
    // such images without DCC (not measured yet).
    if (!ds && (ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && samples == 1)
        usage |= VK_IMAGE_USAGE_STORAGE_BIT;
    VkImageCreateFlags flags = ds ? 0 : VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;   // format-reinterpreting views
    // Array shape alone does not imply cube views. RX 570 samples non-base mips incorrectly when ordinary BC arrays
    // carry this flag too (transfer readbacks still match); only the NVN cube targets need it.
    if ((d->target == NVN_TEXTURE_TARGET_CUBEMAP || d->target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY) &&
        type == VK_IMAGE_TYPE_2D && layers >= 6 && w == h && samples == 1)
        flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    // NVN renders into a 3D texture slice by slice (a view's min layer is the depth plane, nvn_mtl.m), e.g. the
    // grading LUT of the menu background blur. Vulkan needs a 2D view of the slice for that.
    if (type == VK_IMAGE_TYPE_3D && (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = flags, .imageType = type, .format = f.vk,
                            .extent = {w, h, depth}, .mipLevels = levels, .arrayLayers = layers,
                            .samples = (VkSampleCountFlagBits)samples, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    int bw, bh, block_views = 0, block_ca_skipped = 0;
    // Not for a sparse texture of a virtual pool (vk_sparse.c): RADV has no sparse blocks for a BC image with
    // COLOR_ATTACHMENT usage (run-sp2: BC6H), and the game fills those with copies.
    int sparse_cand = (d->flags & NVN_TEXTURE_FLAGS_SPARSE) && nvn_gpu_only(k->addr);
    if (!ds && samples == 1 && f.vk == f.ideal && !sparse_cand && nvn_fmt_bpb(d->format, &bw, &bh) && bw == 4 && bh == 4) {
        VkImageCreateInfo bc = ci;   // BC formats: renderable through views of their blocks (usage_ok)
        bc.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        bc.flags |= VK_IMAGE_CREATE_BLOCK_TEXEL_VIEW_COMPATIBLE_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        if (type == VK_IMAGE_TYPE_3D) bc.flags |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
        if (gfx9_no_block_ca(&bc, (uint32_t)bw, (uint32_t)bh)) {   // the shape addrlib SIGTRAPs on (vk_tex_gfx9.c)
            static volatile int32_t n_gfx9;
            log_limited(&n_gfx9, "texture %#x: 3D %ux%ux%u levels %u made without block-view COLOR_ATTACHMENT (RADV "
                                 "GFX9 addrlib); a draw into it is left out and logged (vk_exec_rt.c)",
                        d->format, w, h, depth, levels);
            block_ca_skipped = 1;
        } else if (usage_ok(&bc)) ci = bc, usage = bc.usage, flags = bc.flags, block_views = 1;
    }
    // Feedback loops (vk.h VkCtx.feedback): every attachable image may be sampled by a draw of a pass that renders it,
    // so it gets the usage now; adding it when a loop shows up would mean recreating the image (that lost the
    // grass tile maps once).
    int fb_usage = c->feedback == VK_FEEDBACK_LAYOUT && !block_views &&
                   (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
    if (fb_usage) ci.usage = usage |= VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT;
    VkFormat listed[2] = {f.vk, vk_srgb_twin(f.vk)};
    VkImageFormatListCreateInfo fl = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .pNext = ci.pNext,
                                      .viewFormatCount = listed[1] ? 2u : 1u, .pViewFormats = listed};
    // Storage images list too (MKW_VK_FORMAT_LIST_STORAGE, default 1): without a list RADV keeps them without DCC. Race,
    // runs alternated: GPU 19.71 / 20.25 -> 19.13 / 18.96 ms (dc-a*, dc-b*). They lose the R32_UINT view of 32-bit
    // texels for image atomics (vk_exec_view.c get_view warns once; none in those runs).
    int list = (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && (!(usage & VK_IMAGE_USAGE_STORAGE_BIT) || list_storage()) &&
               !block_views && (ci.flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) && format_list_on();
    if (list && listed[1]) ci.pNext = &fl;
    else if (list) ci.flags &= ~(VkImageCreateFlags)VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    // Storage refused only because a format of the view list lacks it (R8G8's sRGB twin on ANV, #174): EXTENDED_USAGE
    // (core 1.1) allows a usage some view formats lack, and every view in another format already names its own usages
    // (vk_exec_view.c), so storage stays. Left out, a compute pass's imageStore into it went nowhere: the 3D scene came
    // out tinted red, with red trails behind what moves (#174, Iris Xe, 13/11/2026).
    static volatile int32_t n_extended;
    if ((ci.usage & VK_IMAGE_USAGE_STORAGE_BIT) && (ci.flags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) && !usage_ok(&ci)) {
        VkImageCreateInfo ext = ci;
        ext.flags |= VK_IMAGE_CREATE_EXTENDED_USAGE_BIT;
        if (usage_ok(&ext)) {
            ci.flags = ext.flags;
            log_limited(&n_extended, "texture format %#x (VkFormat %d): storage kept with EXTENDED_USAGE", d->format,
                        (int)ci.format);
        }
    }
    // the optional usages (storage on any format that allows it, the feedback loop) go first when refused together
    static const VkImageUsageFlags optional[] = {VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT};
    static volatile int32_t n_dropped;
    for (int i = 0; i < 2 && !usage_ok(&ci); i++) {
        if (!(ci.usage & optional[i])) continue;
        log_limited(&n_dropped, "texture format %#x (VkFormat %d): usage %#x refused with usage %#x; left out", d->format,
                    (int)ci.format, (unsigned)ci.usage, (unsigned)optional[i]);
        ci.usage = usage &= ~optional[i];
        if (optional[i] == VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT) fb_usage = 0;
    }
    Tex *e = calloc(1, sizeof *e);
    if (!e) rt_fatal("vk: out of memory for a texture");
    e->key = *k;
    e->checked = e->seen = submit_epoch;   // new: not idle (evict_idle)
    e->t = *t;
    e->f = f;
    e->pub.addr = k->addr;
    VkImage img = VK_NULL_HANDLE;
    uint64_t ti = tt_begin();
    uint32_t image_levels = levels, image_layers = layers;
    int sr = vk_sparse_create(&ci, d, k->addr, L.size, &img, &e->sparse_tail, &image_levels, &image_layers);
    if (sr > 0) e->sparse = 1;
    else if (sr == 0 && nvn_gpu_only(k->addr)) {   // storage in a physical or virtual pool: alias the pool memory (section 3.2)
        if (vkCreateImage(c->device, &ci, NULL, &img) == VK_SUCCESS && !bind_pool_memory(c, e, img)) {
            vkDestroyImage(c->device, img, NULL);
            img = VK_NULL_HANDLE;
            log_limited(&n_unbound, "texture %#llx (%ux%u fmt %#x, %u levels, %u layers) cannot alias its pool memory; "
                        "own memory instead", (unsigned long long)k->addr, w, h, d->format, ci.mipLevels, ci.arrayLayers);
        }
    }
    if (sr < 0) {
        // A large sparse image whose address space does not fit: a non-sparse one of the same shape cannot fit either,
        // and vk_mem_relieve would trim textures and wait for the GPU only to fail again. The slot resolves to the
        // zero stand-in, as it did when the create failed; vk_sparse_create remembered the shape so retries are free.
        plat_inc32(&n_failed);
        free(e);
        return NULL;
    }
    if (!img) {
        VmaAllocationCreateInfo ai = {.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE};
        tl_rt = nvn_gpu_only(k->addr) &&
                (ci.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
        VkResult r = vma_image(c, &ci, &ai, &img, &e->alloc);
        // Out of memory: released entries kept for a re-use go first, oldest first, then the retry (run115: 1 230
        // released entries held 596 MiB while new textures failed). Their images go to the deferred list; what the
        // GPU finished with is freed by vk_mem_collect.
        for (int round = 0; r == VK_ERROR_OUT_OF_DEVICE_MEMORY && !tex_pf_thread && rel_head && round < 8; round++) {
            VkDeviceSize need = image_bytes(c, &ci), freed = 0;
            while (rel_head && freed < 2 * need + (16ull << 20)) {
                VmaAllocationInfo vi = {0};
                if (rel_head->alloc) vmaGetAllocationInfo(c->vma, rel_head->alloc, &vi);
                freed += vi.size;
                destroy_idle(rel_head);
            }
            vk_mem_collect();
            r = vma_image(c, &ci, &ai, &img, &e->alloc);
        }
        if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY && tex_pf_thread) {   // the replay thread makes it at its first use
            tl_rt = 0;
            free(e);
            return NULL;
        }
        if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY) r = evict_idle(c, &ci, &ai, &img, &e->alloc);
        // Last: what the releases and evictions above left waiting for the open upload batch or the GPU (tt6a,
        // 09/11/2026: 23 images not made at the time trial's load right after 256 evictions).
        if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
            vk_mem_relieve(2 * image_bytes(c, &ci) + (16ull << 20), "an image");
            r = vma_image(c, &ci, &ai, &img, &e->alloc);
        }
        if (r != VK_SUCCESS) {
            // Once per shape, up to 64: one texture retried every frame used up the shared limit (run107: a 8192x8192x68
            // array 16 times) and hid the render targets that failed after it.
            static struct { int32_t fmt; uint32_t w, h, layers; } seen[64];
            static int nseen;
            int k = 0;
            while (k < nseen && !(seen[k].fmt == d->format && seen[k].w == w && seen[k].h == h && seen[k].layers == layers)) k++;
            if (k == nseen && nseen < 64) {
                seen[nseen++] = (typeof(seen[0])){d->format, w, h, layers};
                rt_log("vk: image creation failed (%d): nvn fmt %#x %ux%ux%u target %d levels %u layers %u", (int)r,
                       d->format, w, h, depth, d->target, levels, layers);
                if (nseen <= 4) vram_log_now();
            }
            tl_rt = 0;
            plat_inc32(&n_failed);
            if (nvn_gpu_only(e->pub.addr) &&
                (ci.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)))
                plat_inc32(&n_failed_rt);
            free(e);
            return NULL;
        }
    }
    tl_rt = 0;
    e->place = e->alloc ? (uint8_t)tl_place : TEX_PLACE_DEFAULT;   // the last vma_image of this thread made e->alloc
    tt_end(TT_IMAGE, ti);
    if (e->alloc) {
        VmaAllocationInfo vi;
        vmaGetAllocationInfo(c->vma, e->alloc, &vi);
        if (vi.size >= (64ull << 20))   // what fills the heap (run110: 1 571 MiB in images over 64 MiB)
            rt_log("vk: large image %.0f MiB: addr %#llx nvn fmt %#x %ux%ux%u target %d levels %u layers %u flags %#x%s",
                   vi.size / 1048576.0, (unsigned long long)k->addr, d->format, w, h, depth, d->target, levels, layers,
                   d->flags, nvn_gpu_only(k->addr) ? " (GPU pool, not aliased)" : "");
    }
    VkTexImage *p = &e->pub;
    p->image = img;
    p->format = f.vk;
    p->type = type;
    p->usage = usage;
    p->aspect = aspect_of(&f);
    p->width = w, p->height = h, p->depth = depth, p->levels = image_levels, p->layers = image_layers, p->samples = samples;
    p->drop = (uint8_t)drop;
    p->view_type = type == VK_IMAGE_TYPE_1D ? (d->target == NVN_TEXTURE_TARGET_1D_ARRAY ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D)
                 : type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D
                 : d->target == NVN_TEXTURE_TARGET_CUBEMAP && (flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) ? VK_IMAGE_VIEW_TYPE_CUBE
                 : d->target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY && (flags & VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT) ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY
                 : layers > 1 || d->target == NVN_TEXTURE_TARGET_2D_ARRAY || d->target == NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY
                     ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    p->alpha_one = f.alpha_one;
    memcpy(p->chan, f.chan, sizeof p->chan);
    p->swz[0] = (uint8_t)d->swizzle_r, p->swz[1] = (uint8_t)d->swizzle_g;
    p->swz[2] = (uint8_t)d->swizzle_b, p->swz[3] = (uint8_t)d->swizzle_a;
    if (!(p->swz[0] | p->swz[1] | p->swz[2] | p->swz[3]))   // descriptors built without nvnTextureBuilderSetDefaults
        p->swz[0] = NVN_TEXTURE_SWIZZLE_R, p->swz[1] = NVN_TEXTURE_SWIZZLE_G, p->swz[2] = NVN_TEXTURE_SWIZZLE_B,
        p->swz[3] = NVN_TEXTURE_SWIZZLE_A;
    p->mirrored = (uint8_t)tex_mirrored(t);
    p->bound = e->bound_to != NULL;
    p->block_views = (uint8_t)block_views, p->block_ca_skipped = (uint8_t)block_ca_skipped;
    p->listed = (uint8_t)list, p->twin = listed[1];
    p->fb_usage = (uint8_t)fb_usage;

    if (!defer_init) {
        init_image(e, vk_upload_begin());
        vk_upload_end();
    }
    return e;
}

