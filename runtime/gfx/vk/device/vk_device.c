// Vulkan instance, physical device choice, logical device, VMA, timeline semaphore and the validation messenger.
// Ported from LAS Recomp, runtime/nvn/vulkan/device.c:33-330
// (https://github.com/peiikai/LASRecomp @ da35b83a9611d046a9a681aae668d7085954d37f, MIT, Copyright (c) 2026 Peiikai),
// without SDL. The VMA implementation is runtime/vk_vma.cpp (VMA is C++ only).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <pthread.h>
#endif

#include "cfg.h"
#include "host.h"
#include "vk_reflex_frame.h"
#include "vk_temporal.h"
#include "vk.h"
#include "vk_defaults.h"
#include "vk_gpu_check.h"
#include "platform/platform.h"

static VkCtx g_vk;
static int g_ready;
static PlatMutex g_lock = PLAT_MUTEX_INIT;

// VMA's vkAllocateMemory, timed: a new VkDeviceMemory costs the calling thread 8-19 ms or more (the kernel clears its
// pages; vk_headroom.c), and the title's sparse arrays ask for ~1 GB in one frame. A slow one (5 ms or more) is logged
// with its thread, the first 8 and then every power of two.
static VKAPI_ATTR VkResult VKAPI_CALL timed_alloc(VkDevice d, const VkMemoryAllocateInfo *info,
                                                  const VkAllocationCallbacks *cb, VkDeviceMemory *mem) {
    static int64_t n_slow, ns_all, bytes_all;
    // With VK_EXT_memory_priority on, VMA chains the priority its create info holds to every dedicated allocation and
    // every block of a pool, and one that asks for none holds 0.0: the first memory the driver would move out of VRAM.
    // Back to Vulkan's default 0.5, which every block had before (vk_mem_prio.c: never 0.0). The chain is VMA's own,
    // built on its stack for this call, so writing through the const is safe.
    if (g_vk.has_memory_priority)
        for (const VkBaseInStructure *p = info->pNext; p; p = p->pNext)
            if (p->sType == VK_STRUCTURE_TYPE_MEMORY_PRIORITY_ALLOCATE_INFO_EXT &&
                ((const VkMemoryPriorityAllocateInfoEXT *)p)->priority <= 0.0f)
                ((VkMemoryPriorityAllocateInfoEXT *)(uintptr_t)p)->priority = 0.5f;
    uint64_t t0 = plat_now_ns();
    VkResult r = vkAllocateMemory(d, info, cb, mem);
    int64_t dt = (int64_t)(plat_now_ns() - t0);
    int64_t all = plat_add64(&ns_all, dt), bytes = plat_add64(&bytes_all, (int64_t)info->allocationSize);
    if (dt >= 5000000) {
        int64_t k = plat_inc64(&n_slow);
        char name[32] = "";
#ifndef _WIN32
        pthread_getname_np(pthread_self(), name, sizeof name);
#endif
        if (k <= 8 || !(k & (k - 1)))
            rt_log("vk: vkAllocateMemory of %.1f MiB (type %u) took %.1f ms on thread %u %s (%lld slow; %.0f ms for "
                   "%.0f MiB in all so far)", info->allocationSize / 1048576.0, info->memoryTypeIndex, dt / 1e6,
                   plat_thread_id(), name, (long long)k, all / 1e6, bytes / 1048576.0);
    }
    return r;
}

static VKAPI_ATTR VkBool32 VKAPI_CALL debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT type,
                                               const VkDebugUtilsMessengerCallbackDataEXT *d, void *user) {
    (void)type, (void)user;
    int err = (sev & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0;
    if (err) plat_inc32(&g_vk.validation_errors);
    // The first 3 messages of each VUID, however many VUIDs: a plain cap (500) was used up during loading and hid what
    // went wrong later in the race (run-race17).
    static PlatMutex vl = PLAT_MUTEX_INIT;
    static struct { char id[96]; int n; } seen[512];
    static int nseen;
    // Per VUID and named object (set_name: the program key of a pipeline), so each program of a VUID shows up.
    char id[96], names[160] = "";
    size_t nl = 0;
    for (uint32_t i = 0; i < d->objectCount && nl + 1 < sizeof names; i++)
        if (d->pObjects[i].pObjectName)
            nl += (size_t)snprintf(names + nl, sizeof names - nl, " [%s]", d->pObjects[i].pObjectName);
    snprintf(id, sizeof id, "%s%s", d->pMessageIdName ? d->pMessageIdName : "?", names);
    plat_mutex_lock(&vl);
    int k = 0;
    while (k < nseen && strcmp(seen[k].id, id)) k++;
    if (k == nseen && nseen < 512) snprintf(seen[nseen++].id, sizeof seen[0].id, "%s", id);
    int show = k < 512 && ++seen[k].n <= 3;
    plat_mutex_unlock(&vl);
    if (show) rt_log("vk validation %s:%s %s", err ? "error" : "warning", names, d->pMessage);
    return VK_FALSE;
}

static int has_ext(const VkExtensionProperties *e, uint32_t n, const char *name) {
    for (uint32_t i = 0; i < n; i++) if (!strcmp(e[i].extensionName, name)) return 1;
    return 0;
}

static int layer_present(const char *name) {
    uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, NULL);
    VkLayerProperties *l = calloc(n ? n : 1, sizeof *l);
    vkEnumerateInstanceLayerProperties(&n, l);
    int found = 0;
    for (uint32_t i = 0; i < n; i++) if (!strcmp(l[i].layerName, name)) found = 1;
    free(l);
    return found;
}

static int create_instance(void) {
    const char *ext[24];
    uint32_t n_ext = (uint32_t)gfx_window_vk_extensions(ext, 7);
    uint32_t ni = 0;   // HDR10 swapchains (gfx_hdr.c) need the colour spaces of VK_EXT_swapchain_colorspace
    vkEnumerateInstanceExtensionProperties(NULL, &ni, NULL);
    VkExtensionProperties *ie = calloc(ni ? ni : 1, sizeof *ie);
    vkEnumerateInstanceExtensionProperties(NULL, &ni, ie);
    if (has_ext(ie, ni, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME))
        g_vk.has_colorspace = 1, ext[n_ext++] = VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME;
    free(ie);
    const char *layers[] = {"VK_LAYER_KHRONOS_validation"};
    int validate = cfg_bool("MKW_VK_VALIDATION");
    if (validate && !layer_present(layers[0])) {
        rt_log("vk: MKW_VK_VALIDATION set but %s is not installed; continuing without", layers[0]);
        validate = 0;
    }
    if (validate) ext[n_ext++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    vk_tmp_instance_exts(ext, &n_ext, 24);   // NGX's (vk_temporal.c)
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "MKW Recomp",
                             .pEngineName = "MKW Recomp", .apiVersion = VK_API_VERSION_1_3};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
                               .enabledExtensionCount = n_ext, .ppEnabledExtensionNames = ext,
                               .enabledLayerCount = validate ? 1 : 0, .ppEnabledLayerNames = layers};
    rdoc_init();
    VkResult r = vkCreateInstance(&ci, NULL, &g_vk.instance);
    if (r != VK_SUCCESS) { rt_log("vk: vkCreateInstance failed (%d); is a Vulkan 1.3 driver installed?", (int)r); return 0; }
    g_vk.validation = validate;
    if (validate) {
        PFN_vkCreateDebugUtilsMessengerEXT f =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g_vk.instance, "vkCreateDebugUtilsMessengerEXT");
        VkDebugUtilsMessengerCreateInfoEXT mi = {
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            .pfnUserCallback = debug_cb};
        if (f) f(g_vk.instance, &mi, NULL, &g_vk.messenger);
        g_vk.set_name = (PFN_vkSetDebugUtilsObjectNameEXT)vkGetInstanceProcAddr(g_vk.instance, "vkSetDebugUtilsObjectNameEXT");
    }
    return 1;
}

// VK_EXT_external_memory_host is optional (has_emh): pools are shadowed by default and imported only when a shadow
// does not fit (vk_mem_back.c import_pool). Turnip (Adreno, Mesa 25-27) does not offer it.
// VK_EXT_depth_clip_control is optional too (has_depth_clip_control): without it the vertex and mesh shaders convert
// NVN's -1..1 depth themselves (vk_spirv_depth.c). Honeykrisp (Mesa 26.3.1, Apple M2) does not offer it, and with it
// required the M2 was skipped for llvmpipe (26/11/2026).
static const char *const k_required_ext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};

// Appends name to the comma-separated list in buf
static void list_add(char *buf, size_t size, const char *name) {
    size_t l = strlen(buf);
    snprintf(buf + l, size - l, "%s%s", l ? ", " : "", name);
}

// Every missing required extension in miss ("a, b"; empty: none), so that one run names all a driver lacks
static int missing_required(VkPhysicalDevice pd, char *miss, size_t size) {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(pd, NULL, &n, NULL);
    VkExtensionProperties *e = calloc(n ? n : 1, sizeof *e);
    vkEnumerateDeviceExtensionProperties(pd, NULL, &n, e);
    miss[0] = 0;
    for (size_t i = 0; i < sizeof k_required_ext / sizeof *k_required_ext; i++)
        if (!has_ext(e, n, k_required_ext[i])) list_add(miss, size, k_required_ext[i]);
    free(e);
    return miss[0] != 0;
}

// Graphics+compute family that can present to the window.
static uint32_t find_gfx_family(VkPhysicalDevice pd, const VkQueueFamilyProperties *qp, uint32_t nq) {
    for (uint32_t i = 0; i < nq; i++)
        if ((qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) &&
            gfx_window_vk_presentable(g_vk.instance, pd, i))
            return i;
    return UINT32_MAX;
}

static int name_has(const char *s, const char *sub) {
    for (size_t n = strlen(sub); *s; s++)
        if (!strncasecmp(s, sub, n)) return 1;
    return 0;
}

// pick_device's rules for device i, but the queue family (which needs the window to ask about presenting); shared with
// the start screen's check (vk_gpu_report) so both say the same. want, name: MKW_GPU_INDEX and MKW_GPU_NAME.
static VkGpuWhy gpu_why(VkPhysicalDevice pd, const VkPhysicalDeviceProperties *p, uint32_t i, int want, const char *name,
                        char *ext, size_t ext_size) {
    ext[0] = 0;
    if (want >= 0 && (int)i != want) return VK_GPU_SKIPPED;
    if (name && *name && !name_has(p->deviceName, name)) return VK_GPU_SKIPPED;
    if (p->apiVersion < VK_API_VERSION_1_3) return VK_GPU_OLD;
    if (missing_required(pd, ext, ext_size)) return VK_GPU_EXT;
    return VK_GPU_OK;
}

// The device a usable one beats: the one MKW_GPU_INDEX names, then discrete, integrated, the rest (CPU renderers too).
static int gpu_score(const VkPhysicalDeviceProperties *p, uint32_t i, int want) {
    return (int)i == want ? 100 : p->deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
           : p->deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
}

static int gpu_want(const char **name) {
    const char *e = cfg_get("MKW_GPU_INDEX");   // no fixed default: the best device when unset
    *name = cfg_get("MKW_GPU_NAME");
    return e && *e ? atoi(e) : -1;
}

void vk_gpu_report(VkInstance inst, VkGpuReport *r) {
    memset(r, 0, sizeof *r);
    r->best = -1;
    VkPhysicalDevice pd[VK_GPU_REPORT_MAX];
    uint32_t n = VK_GPU_REPORT_MAX;
    if (vkEnumeratePhysicalDevices(inst, &n, pd) < 0) n = 0;   // VK_INCOMPLETE keeps the first VK_GPU_REPORT_MAX
    const char *name;
    int want = gpu_want(&name), best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkGpuInfo *g = &r->gpu[i];
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd[i], &p);
        snprintf(g->name, sizeof g->name, "%s", p.deviceName);
        g->api = p.apiVersion, g->type = p.deviceType;
        g->vendor = p.vendorID, g->device = p.deviceID;
        memcpy(g->cache_uuid, p.pipelineCacheUUID, VK_UUID_SIZE);
        if (p.apiVersion >= VK_API_VERSION_1_2) {   // the driver's name and version (Mesa's release, NVIDIA's)
            VkPhysicalDeviceDriverProperties dp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
            VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &dp};
            vkGetPhysicalDeviceProperties2(pd[i], &p2);
            snprintf(g->driver, sizeof g->driver, "%s %s", dp.driverName, dp.driverInfo);
        }
        g->why = gpu_why(pd[i], &p, i, want, name, g->ext, sizeof g->ext);
        if (g->why == VK_GPU_OK) {
            uint32_t nq = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(pd[i], &nq, NULL);
            VkQueueFamilyProperties qp[16];
            if (nq > 16) nq = 16;
            vkGetPhysicalDeviceQueueFamilyProperties(pd[i], &nq, qp);
            int gc = 0;
            for (uint32_t q = 0; q < nq; q++)
                gc |= (qp[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && (qp[q].queueFlags & VK_QUEUE_COMPUTE_BIT);
            if (!gc) g->why = VK_GPU_QUEUE;
        }
        if (g->why == VK_GPU_OK && gpu_score(&p, i, want) > best_score) best_score = gpu_score(&p, i, want), r->best = (int)i;
    }
    r->n = (int)n;
}

// A setting in whole MiB: digits only, below 2^40. Why: atoll read "abc" as 0, which lifts MKW_GPU_MEM_LIMIT's cap
// (on an integrated GPU, the one that keeps the global OOM killer off other programs) and leaves no MKW_VRAM_MARGIN,
// and read "-300" as a margin that wrapped past every budget, so no heap was capped. Invalid: warns, 0 returned;
// mib may be NULL to check only.
static int mib_setting(const char *name, const char *v, uint64_t *mib) {
    uint64_t n = 0;
    const char *p = v;
    for (; *p >= '0' && *p <= '9' && n < (1ull << 40); p++) n = n * 10 + (uint64_t)(*p - '0');
    if (p == v || *p) {
        rt_log("vk: %s=%s is not a whole number of MiB: ignored", name, v);
        return 0;
    }
    if (mib) *mib = n;
    return 1;
}

// First discrete GPU with Vulkan 1.3, the required extensions and a graphics+present queue; MKW_GPU_INDEX (index) or
// MKW_GPU_NAME (case-insensitive part of the name) overrides.
static int pick_device(void) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(g_vk.instance, &n, NULL);
    if (!n) { rt_log("vk: no Vulkan device"); return 0; }
    VkPhysicalDevice *pd = calloc(n, sizeof *pd);
    vkEnumeratePhysicalDevices(g_vk.instance, &n, pd);
    const char *name;
    int want = gpu_want(&name);
    int best = -1, best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd[i], &p);
        rt_log("vk: gpu %u: %s (type %d, api %u.%u.%u)", i, p.deviceName, (int)p.deviceType, VK_API_VERSION_MAJOR(p.apiVersion),
               VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));
        char miss[VK_GPU_EXT_MAX];
        VkGpuWhy why = gpu_why(pd[i], &p, i, want, name, miss, sizeof miss);
        if (why == VK_GPU_SKIPPED) continue;
        if (why == VK_GPU_OLD) { rt_log("vk: gpu %u skipped: Vulkan below 1.3", i); continue; }
        if (why == VK_GPU_EXT) { rt_log("vk: gpu %u skipped: missing extensions %s", i, miss); continue; }
        uint32_t nq = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd[i], &nq, NULL);
        VkQueueFamilyProperties *qp = calloc(nq ? nq : 1, sizeof *qp);
        vkGetPhysicalDeviceQueueFamilyProperties(pd[i], &nq, qp);
        uint32_t fam = find_gfx_family(pd[i], qp, nq);
        free(qp);
        if (fam == UINT32_MAX) { rt_log("vk: gpu %u skipped: no graphics+compute+present queue family", i); continue; }
        int score = gpu_score(&p, i, want);
        if (score > best_score) { best_score = score; best = (int)i; }
    }
    if (best < 0) {
        if (want >= 0) rt_log("vk: MKW_GPU_INDEX=%d is not usable (see above)", want);
        else if (name && *name) rt_log("vk: no usable gpu matches MKW_GPU_NAME=%s (see above)", name);
        else rt_log("vk: no device with Vulkan 1.3 and the required extensions (see above)");
        free(pd);
        return 0;
    }
    g_vk.phys = pd[best];
    g_vk.device_index = best;
    free(pd);
    vkGetPhysicalDeviceProperties(g_vk.phys, &g_vk.props);
    vkGetPhysicalDeviceMemoryProperties(g_vk.phys, &g_vk.mem_props);
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_vk.phys, &nq, NULL);
    VkQueueFamilyProperties *qp = calloc(nq ? nq : 1, sizeof *qp);
    vkGetPhysicalDeviceQueueFamilyProperties(g_vk.phys, &nq, qp);
    g_vk.gfx_family = find_gfx_family(g_vk.phys, qp, nq);
    g_vk.xfer_family = g_vk.gfx_family;
    for (uint32_t i = 0; i < nq; i++)   // a family that does transfer only (async DMA engine)
        if ((qp[i].queueFlags & VK_QUEUE_TRANSFER_BIT) && !(qp[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))) {
            g_vk.xfer_family = i;
            break;
        }
    free(qp);
    rt_log("vk: using gpu %d: %s", best, g_vk.props.deviceName);
    // the driver before the memory mode (vk_mem_log.c: shadow storage by driver); vk_caps_init reads it again
    VkPhysicalDeviceDriverProperties drv = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &drv};
    vkGetPhysicalDeviceProperties2(g_vk.phys, &p2);
    vk_caps.driver_id = drv.driverID;
    vk_mem_class_log(&g_vk.props, &g_vk.mem_props);
    return 1;
}

typedef struct {
    VkPhysicalDeviceFeatures2 f2;
    VkPhysicalDeviceVulkan11Features f11;
    VkPhysicalDeviceVulkan12Features f12;
    VkPhysicalDeviceVulkan13Features f13;
    VkPhysicalDeviceDepthClipControlFeaturesEXT clip;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT cbc;
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT eds;
    VkPhysicalDeviceExtendedDynamicState2FeaturesEXT eds2;
    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT eds3;
    VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vids;
    VkPhysicalDeviceConditionalRenderingFeaturesEXT cond;
    VkPhysicalDeviceTransformFeedbackFeaturesEXT xfb;
    VkPhysicalDeviceProvokingVertexFeaturesEXT pv;
    VkPhysicalDeviceRobustness2FeaturesEXT rob2;
    VkPhysicalDeviceFaultFeaturesEXT fault;
    VkPhysicalDeviceMeshShaderFeaturesEXT mesh;
    VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT unused;
    VkPhysicalDeviceFragmentShaderInterlockFeaturesEXT fsi;
    VkPhysicalDeviceGraphicsPipelineLibraryFeaturesEXT gpl;
    VkPhysicalDeviceAttachmentFeedbackLoopLayoutFeaturesEXT fbl;
    VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR lr;
    VkPhysicalDeviceMapMemoryPlacedFeaturesEXT placed;
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pexe;
    VkPhysicalDevicePresentIdFeaturesKHR presentid;
    VkPhysicalDeviceOpticalFlowFeaturesNV oflow;
    VkPhysicalDeviceComputeShaderDerivativesFeaturesKHR compute_derivatives;
    VkPhysicalDeviceComputeOccupancyPriorityFeaturesNV occ;
    VkPhysicalDevicePresentWaitFeaturesKHR pwait;
    VkPhysicalDeviceMemoryPriorityFeaturesEXT prio;
    VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT pageable;
} FeatureChain;

static int create_device(void) {
    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(g_vk.phys, NULL, &ne, NULL);
    VkExtensionProperties *ep = calloc(ne ? ne : 1, sizeof *ep);
    vkEnumerateDeviceExtensionProperties(g_vk.phys, NULL, &ne, ep);
    const char *ext[48];   // every optional extension at once nears 32
    uint32_t n_ext = 0;
    int has_compute_derivatives = 0;
    for (size_t i = 0; i < sizeof k_required_ext / sizeof *k_required_ext; i++) ext[n_ext++] = k_required_ext[i];

    FeatureChain *c = calloc(1, sizeof *c);
    void **tail = &c->f2.pNext;
#define CHAIN(member, stype) do { c->member.sType = stype; *tail = &c->member; tail = &c->member.pNext; } while (0)
    c->f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    CHAIN(f11, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
    CHAIN(f12, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
    CHAIN(f13, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
#define OPTIONAL_EXT(flag, name, member, stype) do { \
        if (has_ext(ep, ne, name)) { g_vk.flag = 1; ext[n_ext++] = name; CHAIN(member, stype); } } while (0)
    // NVN's -1..1 depth: negativeOneToOne where the driver has it, else converted in the shaders (vk_spirv_depth.c).
    // MKW_DEPTH_CLIP_CONTROL=0 takes the conversion where the extension is there too (to compare the two).
    {
        const char *e = cfg_get("MKW_DEPTH_CLIP_CONTROL");
        int use = 1;
        if (e && *e && strcmp(e, "0") && strcmp(e, "1"))
            rt_log("vk: MKW_DEPTH_CLIP_CONTROL=%s is not 0 or 1: ignored, the extension is used where offered", e);
        else if (e && !strcmp(e, "0")) use = 0;
        if (use)
            OPTIONAL_EXT(has_depth_clip_control, VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME, clip,
                         VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT);
    }
    // Recent DXC gives the SDK's SPD QuadReadAcross operations explicit linear compute-quad semantics. Keep the
    // optional capability confined to source-provider experiments; ordinary shipped provider/device defaults stay.
    const char *ffx_library = cfg_get("MKW_FFX_FG_LIBRARY");
    if (!ffx_library || !*ffx_library) ffx_library = cfg_get("MKW_FFX_LIBRARY");
    const char *compute_derivatives = cfg_get("MKW_FFX_COMPUTE_DERIV");
    if (ffx_library && *ffx_library && !(compute_derivatives && !strcmp(compute_derivatives,"0")) &&
        has_ext(ep, ne, VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME)) {
        has_compute_derivatives = 1;
        ext[n_ext++] = VK_KHR_COMPUTE_SHADER_DERIVATIVES_EXTENSION_NAME;
        CHAIN(compute_derivatives, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_SHADER_DERIVATIVES_FEATURES_KHR);
    }
    OPTIONAL_EXT(has_custom_border_color, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME, cbc, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT);
    OPTIONAL_EXT(has_eds, VK_EXT_EXTENDED_DYNAMIC_STATE_EXTENSION_NAME, eds, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT);
    OPTIONAL_EXT(has_eds2, VK_EXT_EXTENDED_DYNAMIC_STATE_2_EXTENSION_NAME, eds2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_2_FEATURES_EXT);
    OPTIONAL_EXT(has_eds3, VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME, eds3, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT);
    OPTIONAL_EXT(has_vertex_input_dynamic_state, VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME, vids, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT);
    OPTIONAL_EXT(has_conditional_rendering, VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME, cond, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT);
    OPTIONAL_EXT(has_transform_feedback, VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME, xfb, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_FEATURES_EXT);
    OPTIONAL_EXT(has_provoking_vertex, VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME, pv, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT);
    OPTIONAL_EXT(has_robustness2, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME, rob2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT);
    OPTIONAL_EXT(has_device_fault, VK_EXT_DEVICE_FAULT_EXTENSION_NAME, fault, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT);
    // Frame generation's optional device pieces (optical flow, occupancy priority, a second queue) only when it is
    // asked for at start: a device every player creates keeps main's extensions (PR 462 review). Turned on later in
    // the menu, frame generation works without them (the flow engine's own optical flow, one queue).
    const int fg_start = vk_fg_wanted();
    const char *nvof = cfg_get("MKW_FG_NVOF");   // =1 asks for it without frame generation (--probe-oflow)
    if ((fg_start || (nvof && !strcmp(nvof, "1"))) && rt_knob("FG_NVOF", "1")) {
        OPTIONAL_EXT(has_oflow, VK_NV_OPTICAL_FLOW_EXTENSION_NAME, oflow, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPTICAL_FLOW_FEATURES_NV);
    }
    // Task and mesh programs; without it their draws are skipped.
    OPTIONAL_EXT(has_mesh, VK_EXT_MESH_SHADER_EXTENSION_NAME, mesh, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT);
    // A pipeline built for fewer colour targets than its pass has (depth-only draws in MKW's 6-target G-buffer pass:
    // run99 validation, VUID-vkCmdDraw-dynamicRenderingUnusedAttachments-08910).
    OPTIONAL_EXT(has_unused_attachments, VK_EXT_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_EXTENSION_NAME, unused,
                 VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT);
    // Ryujinx's SPIR-V declares fragment shader interlock whenever the host reports it (vk_pipeline.c spirv_fixup).
    OPTIONAL_EXT(has_fragment_shader_interlock, VK_EXT_FRAGMENT_SHADER_INTERLOCK_EXTENSION_NAME, fsi,
                 VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_SHADER_INTERLOCK_FEATURES_EXT);
    // Feedback loops (vk.h VkCtx.feedback): the layout, and barriers inside dynamic rendering
    int has_fbl = 0, has_lr = 0;
    if (has_ext(ep, ne, VK_EXT_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_EXTENSION_NAME) &&
        has_ext(ep, ne, VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME)) {
        has_fbl = has_lr = 1;
        ext[n_ext++] = VK_EXT_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_EXTENSION_NAME;
        ext[n_ext++] = VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME;
        CHAIN(fbl, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ATTACHMENT_FEEDBACK_LOOP_LAYOUT_FEATURES_EXT);
        CHAIN(lr, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR);
    }
    // Placed maps (vk_memory.c placed_pool): MKW_VK_PLACED=1 only, an experiment. The write watch (userfaultfd,
    // PAGEMAP_SCAN) does not see writes into the driver's mapping, so every page there counts as written and its
    // textures would be uploaded again at every check. Not with host pages larger than 4 KiB: a pool's map replaces its
    // 4 KiB pages, and a host page shared with a neighbour would take the neighbour's bytes along (plat_page_size).
    int has_placed = 0, want_placed = cfg_get("MKW_VK_PLACED") && atoi(cfg_get("MKW_VK_PLACED"));
    if (want_placed && plat_page_size() != 0x1000) {
        rt_log("vk: MKW_VK_PLACED off: host pages of %llu KiB (placed maps need 4)",
               (unsigned long long)(plat_page_size() >> 10));
        want_placed = 0;
    }
    if (has_ext(ep, ne, VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME) && has_ext(ep, ne, VK_KHR_MAP_MEMORY_2_EXTENSION_NAME) &&
        want_placed) {
        has_placed = 1;
        ext[n_ext++] = VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME;
        ext[n_ext++] = VK_KHR_MAP_MEMORY_2_EXTENSION_NAME;
        CHAIN(placed, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_FEATURES_EXT);
    }
#ifndef _WIN32
    if (has_ext(ep, ne, VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME) &&   // zero-copy pools (vk_mem_zc.c)
        has_ext(ep, ne, VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME)) {
        g_vk.has_dma_buf = 1;
        ext[n_ext++] = VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME;
        ext[n_ext++] = VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME;
    }
#endif
    if (has_ext(ep, ne, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)) {
        g_vk.has_emh = 1;
        ext[n_ext++] = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
    } else {
        rt_log("vk: no VK_EXT_external_memory_host: a pool whose shadow does not fit cannot be imported");
    }
    if (has_ext(ep, ne, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) { g_vk.has_memory_budget = 1; ext[n_ext++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME; }
    // Memory priorities (vk_mem_prio.c), unless MKW_VK_MEM_PRIORITY=0: which blocks stay in VRAM when it is full, and
    // with pageable memory (which needs the first) a block's priority can change later.
    const char *mp = cfg_get("MKW_VK_MEM_PRIORITY");
    if (!(mp && !strcmp(mp, "0")) && has_ext(ep, ne, VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME)) {
        g_vk.has_memory_priority = 1;
        ext[n_ext++] = VK_EXT_MEMORY_PRIORITY_EXTENSION_NAME;
        CHAIN(prio, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PRIORITY_FEATURES_EXT);
        if (has_ext(ep, ne, VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME)) {
            g_vk.has_pageable = 1;
            ext[n_ext++] = VK_EXT_PAGEABLE_DEVICE_LOCAL_MEMORY_EXTENSION_NAME;
            CHAIN(pageable, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PAGEABLE_DEVICE_LOCAL_MEMORY_FEATURES_EXT);
        }
    }
    if (g_vk.has_colorspace && has_ext(ep, ne, VK_EXT_HDR_METADATA_EXTENSION_NAME)) {
        g_vk.has_hdr_metadata = 1;
        ext[n_ext++] = VK_EXT_HDR_METADATA_EXTENSION_NAME;
    }
    if (has_ext(ep, ne, VK_AMD_BUFFER_MARKER_EXTENSION_NAME)) { g_vk.has_buffer_marker = 1; ext[n_ext++] = VK_AMD_BUFFER_MARKER_EXTENSION_NAME; }
    // The breadcrumbs' fallback where the buffer marker is missing (NVIDIA's drivers have both: GTX 1050 Ti on Windows,
    // RTX 5070 Ti 620.70 on Linux, 09/11/2026); only with the breadcrumbs on: enabling it may cost even unused.
    if (!g_vk.has_buffer_marker && has_ext(ep, ne, VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME) &&
        rt_knob("GPU_CRUMBS", "1")) {
        g_vk.has_nv_checkpoints = 1;
        ext[n_ext++] = VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME;
    }
    if (has_ext(ep, ne, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) && vk_tl_on()) {   // vk_timeline.c
        g_vk.has_calibrated = 1;
        ext[n_ext++] = VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
    }
    // MKW_SPEC_STATS=1 (vk_pipeline.c): the driver's statistics of each optimised graphics pipeline. A measurement only.
    if (has_ext(ep, ne, VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME) && cfg_get("MKW_SPEC_STATS") &&
        atoi(cfg_get("MKW_SPEC_STATS"))) {
        g_vk.has_exec_stats = 1;
        ext[n_ext++] = VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME;
        CHAIN(pexe, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR);
    }
    // Graphics pipeline library: chained last so it can be dropped again when vk_caps_gpl declines it.
    void **gpl_link = NULL;
    if (has_ext(ep, ne, VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME) && has_ext(ep, ne, VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME)) {
        ext[n_ext++] = VK_KHR_PIPELINE_LIBRARY_EXTENSION_NAME;
        ext[n_ext++] = VK_EXT_GRAPHICS_PIPELINE_LIBRARY_EXTENSION_NAME;
        gpl_link = tail;
        CHAIN(gpl, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_FEATURES_EXT);
    }
    vk_tmp_device_exts(g_vk.instance, g_vk.phys, ep, ne, ext, &n_ext, 48);   // NGX's (vk_temporal.c)
    // NVIDIA Reflex (vk_reflex_frame.c): VK_NV_low_latency2, and VK_KHR_present_id so its markers name the presents.
    // Only when MKW_REFLEX is not off at start: with it the swapchain is made with latencyModeEnable, which changes
    // the driver's present path for every NVIDIA player (PR 462 review). Turned on later in the menu: after a restart.
    const int rfx_start = strcmp(cfg_value("MKW_REFLEX"), "off") != 0;
    for (uint32_t i = 0; i < ne; i++)
        if (!strcmp(ep[i].extensionName, VK_NV_LOW_LATENCY_2_EXTENSION_NAME)) {
            g_vk.low_latency2_have = 1;
            if (rfx_start && n_ext < 46)
                g_vk.low_latency2_spec = ep[i].specVersion, ext[n_ext++] = VK_NV_LOW_LATENCY_2_EXTENSION_NAME;
        }
    // VK_KHR_present_id and present_wait as in main: only for what reads them (Reflex's markers, the vblank clock of
    // frame generation in gfx_present.c, MKW_LATENCY), never for every player; RADV hung on present waits (#43, #50).
    const char *pl = cfg_get("MKW_PHASE_LOCK");
    const int pl_forced = pl && *pl && strcmp(pl, "0");
    const int want_wait = vk_lat_on() || pl_forced || (fg_start && !(pl && !strcmp(pl, "0")));
    if (want_wait || g_vk.low_latency2_spec)
        OPTIONAL_EXT(has_present_id, VK_KHR_PRESENT_ID_EXTENSION_NAME, presentid, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR);
    if (g_vk.has_present_id && want_wait)   // when each present reached the display: the vblank phase (gfx_present.c)
        OPTIONAL_EXT(has_present_wait, VK_KHR_PRESENT_WAIT_EXTENSION_NAME, pwait,
                     VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR);
    // frame generation's compute at a lower SM occupancy beside the game's work (vk_framegen.c, MKW_FG_OCCUPANCY)
    if (fg_start)
        OPTIONAL_EXT(has_occupancy, VK_NV_COMPUTE_OCCUPANCY_PRIORITY_EXTENSION_NAME, occ,
                     VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COMPUTE_OCCUPANCY_PRIORITY_FEATURES_NV);
    free(ep);

    // The driver fills the chain with what it supports; the same chain then enables all of it (robustBufferAccess
    // stays on: guest shaders index constant buffers freely and out-of-range reads must stay harmless).
    vkGetPhysicalDeviceFeatures2(g_vk.phys, &c->f2);
    if (ffx_library && *ffx_library)
        rt_log("vk: source FSR provider compute-quad derivatives: extension %d, linear %d, quads %d",
               has_compute_derivatives, c->compute_derivatives.computeDerivativeGroupLinear,
               c->compute_derivatives.computeDerivativeGroupQuads);
    vk_caps_features(&c->f2.features);
    if (gpl_link) {
        VkPhysicalDeviceGraphicsPipelineLibraryPropertiesEXT gp = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_GRAPHICS_PIPELINE_LIBRARY_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &gp};
        vkGetPhysicalDeviceProperties2(g_vk.phys, &p2);
        if (!vk_caps_gpl(&c->gpl, &gp)) { *gpl_link = NULL; n_ext -= 2; }
    }
    if (g_vk.has_mesh) {
        // Only the two stages: the other mesh features need multiview or fragment shading rate enabled with them.
        c->mesh.multiviewMeshShader = c->mesh.primitiveFragmentShadingRateMeshShader = c->mesh.meshShaderQueries = VK_FALSE;
        g_vk.has_mesh = c->mesh.taskShader && c->mesh.meshShader;
        rt_log("vk: mesh shaders: %s", g_vk.has_mesh ? "task and mesh" : "not supported, task/mesh draws are skipped");
    }
    const VkPhysicalDeviceFeatures *h = &c->f2.features;
    // Every missing one at once, so that one run names all a driver lacks
    char miss[512] = "";
    if (!c->f12.timelineSemaphore) list_add(miss, sizeof miss, "timelineSemaphore");
    if (!c->f12.drawIndirectCount) list_add(miss, sizeof miss, "drawIndirectCount");   // MultiDrawElementsIndirectCount
    if (!c->f13.dynamicRendering) list_add(miss, sizeof miss, "dynamicRendering");
    if (!c->f13.synchronization2) list_add(miss, sizeof miss, "synchronization2");
    if (!c->f13.shaderDemoteToHelperInvocation) list_add(miss, sizeof miss, "shaderDemoteToHelperInvocation");   // KILL (sm86 core.py)
    if (!h->shaderStorageImageWriteWithoutFormat) list_add(miss, sizeof miss, "shaderStorageImageWriteWithoutFormat");
    if (!h->shaderInt64) list_add(miss, sizeof miss, "shaderInt64");
    if (!h->samplerAnisotropy) list_add(miss, sizeof miss, "samplerAnisotropy");
    if (!h->independentBlend) list_add(miss, sizeof miss, "independentBlend");
    if (!h->geometryShader) list_add(miss, sizeof miss, "geometryShader");
    if (!h->textureCompressionBC) list_add(miss, sizeof miss, "textureCompressionBC");
    if (miss[0]) { rt_log("vk: required features missing on %s: %s", g_vk.props.deviceName, miss); free(c); return 0; }
    if (g_vk.has_depth_clip_control && !c->clip.depthClipControl) g_vk.has_depth_clip_control = 0;
    rt_log("vk: depth -1..1 (NVN NEAR_IS_MINUS_W): %s", g_vk.has_depth_clip_control
               ? "by VK_EXT_depth_clip_control (negativeOneToOne)"
               : "converted in the vertex and mesh shaders, z = (z + w) / 2 (no VK_EXT_depth_clip_control, or "
                 "MKW_DEPTH_CLIP_CONTROL=0)");
    if (g_vk.has_present_id && !c->presentid.presentId) g_vk.has_present_id = 0;
    if (g_vk.has_memory_priority && !c->prio.memoryPriority) g_vk.has_memory_priority = 0;
    if (g_vk.has_pageable && (!g_vk.has_memory_priority || !c->pageable.pageableDeviceLocalMemory)) g_vk.has_pageable = 0;
    if (g_vk.has_occupancy && !c->occ.computeOccupancyPriority) g_vk.has_occupancy = 0;
    if (g_vk.has_present_wait && (!c->pwait.presentWait || !g_vk.has_present_id)) g_vk.has_present_wait = 0;
    g_vk.has_buffer_device_address = c->f12.bufferDeviceAddress;
    g_vk.has_8bit_storage = c->f12.storageBuffer8BitAccess;
    g_vk.has_ssbo_nonuniform = c->f12.shaderStorageBufferArrayNonUniformIndexing && c->f12.descriptorBindingPartiallyBound;
    g_vk.has_placed = has_placed && c->placed.memoryMapPlaced && c->placed.memoryUnmapReserve;
    c->placed.memoryMapRangePlaced = VK_FALSE;   // whole allocations only
    g_vk.has_astc_ldr = h->textureCompressionASTC_LDR;
    {
        const char *e = cfg_get("MKW_FEEDBACK");
        int layout_ok = has_fbl && has_lr && c->fbl.attachmentFeedbackLoopLayout && c->lr.dynamicRenderingLocalRead;
        g_vk.feedback = e && !strcmp(e, "0") ? VK_FEEDBACK_OFF
                      : layout_ok && !(e && !strcmp(e, "restart")) ? VK_FEEDBACK_LAYOUT : VK_FEEDBACK_RESTART;
        rt_log("vk: feedback loops: %s (attachmentFeedbackLoopLayout %d, dynamicRenderingLocalRead %d)",
               g_vk.feedback == VK_FEEDBACK_LAYOUT ? "feedback layout + by-region barrier"
               : g_vk.feedback == VK_FEEDBACK_RESTART ? "pass restart + full barrier" : "off (MKW_FEEDBACK=0)",
               has_fbl && c->fbl.attachmentFeedbackLoopLayout, has_lr && c->lr.dynamicRenderingLocalRead);
    }

    float prio = 1.0f, prios[2] = {1.0f, 1.0f}, clk_prio = 0.0f;
    // Frame generation's work (its copies aside), its blits and its presents go to a second queue of the graphics
    // family (vk_framegen.c): on the game's queue each game submission waited behind the last frame's generation
    // (1.8-2.4 ms of GPU at 4K), and the game's fence waits pushed 4 % of its frames past 20 ms (ab-flip0, 15/11/2026).
    // NX2navi makes queues of its own for its frame generation the same way. Only with frame generation asked for at
    // start (MKW_FG_QUEUE=1 forces it, =0 never): without it the device keeps main's one queue.
    uint32_t gq = 1;
    g_vk.of_family = VK_QUEUE_FAMILY_IGNORED;
    g_vk.clk_family = VK_QUEUE_FAMILY_IGNORED;
    {
        uint32_t nf = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(g_vk.phys, &nf, NULL);
        VkQueueFamilyProperties qp[16];
        if (nf > 16) nf = 16;
        vkGetPhysicalDeviceQueueFamilyProperties(g_vk.phys, &nf, qp);
        const char *e = cfg_get("MKW_FG_QUEUE");
        int split = e && *e ? strcmp(e, "0") != 0 : fg_start;
        if (g_vk.gfx_family < nf && qp[g_vk.gfx_family].queueCount >= 2 && split) gq = 2;
        if (g_vk.has_oflow && c->oflow.opticalFlow) {
            for (uint32_t i = 0; i < nf; i++)
                if (qp[i].queueCount && (qp[i].queueFlags & VK_QUEUE_OPTICAL_FLOW_BIT_NV)) { g_vk.of_family = i; break; }
        }
        if (g_vk.of_family == VK_QUEUE_FAMILY_IGNORED) g_vk.has_oflow = 0;
#ifdef _WIN32
        for (uint32_t i = 0; i < nf; i++)
            if (qp[i].queueCount && (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) &&
                !(qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && i != g_vk.gfx_family && i != g_vk.xfer_family &&
                i != g_vk.of_family) {
                g_vk.clk_family = i;
                break;
            }
#endif
        // MKW_FG_QUEUE_PRIO (0..1, default 0): the game's queue goes first where both have work. The game waits for
        // its GPU work inside its frame, so generation running beside it lengthened its frames; a made frame has
        // half a game frame to be ready
        const char *pe = cfg_get("MKW_FG_QUEUE_PRIO");
        prios[1] = pe ? (float)atof(pe) : 0.0f;
        if (prios[1] < 0.0f) prios[1] = 0.0f;
        if (prios[1] > 1.0f) prios[1] = 1.0f;
    }
    VkDeviceQueueCreateInfo qi[4] = {
        {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = g_vk.gfx_family, .queueCount = gq,
         .pQueuePriorities = prios}};
    uint32_t nqi = 1;
    if (g_vk.xfer_family != g_vk.gfx_family) {
        qi[1] = (VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                          .queueFamilyIndex = g_vk.xfer_family, .queueCount = 1, .pQueuePriorities = &prio};
        nqi = 2;
    }
    if (g_vk.has_oflow && g_vk.of_family != g_vk.gfx_family && g_vk.of_family != g_vk.xfer_family)
        qi[nqi++] = (VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = g_vk.of_family, .queueCount = 1, .pQueuePriorities = &prio};
    if (g_vk.clk_family != VK_QUEUE_FAMILY_IGNORED)
        qi[nqi++] = (VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = g_vk.clk_family, .queueCount = 1, .pQueuePriorities = &clk_prio};
    VkDeviceCreateInfo di = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &c->f2, .queueCreateInfoCount = nqi,
                             .pQueueCreateInfos = qi, .enabledExtensionCount = n_ext, .ppEnabledExtensionNames = ext};
    vk_guard_gpu_ok();
    VkResult r = vkCreateDevice(g_vk.phys, &di, NULL, &g_vk.device);
    free(c);
    if (r != VK_SUCCESS) { rt_log("vk: vkCreateDevice failed (%d)", (int)r); return 0; }
    if (g_vk.has_pageable)
        g_vk.set_memory_priority =
            (PFN_vkSetDeviceMemoryPriorityEXT)vkGetDeviceProcAddr(g_vk.device, "vkSetDeviceMemoryPriorityEXT");
    if (!g_vk.set_memory_priority) g_vk.has_pageable = 0;
    rt_log("vk: memory priority %s, pageable %s (MKW_VK_MEM_PRIORITY%s%s)", g_vk.has_memory_priority ? "on" : "off",
           g_vk.has_pageable ? "on" : "off", mp && *mp ? "=" : "", mp && *mp ? mp : "");
    vk_lat_device(g_vk.device, g_vk.has_present_wait);   // MKW_LATENCY's waiter (vk_latency.c)
    vkGetDeviceQueue(g_vk.device, g_vk.gfx_family, 0, &g_vk.gfx_queue);
    g_vk.fg_queue = g_vk.gfx_queue;
    if (gq == 2) vkGetDeviceQueue(g_vk.device, g_vk.gfx_family, 1, &g_vk.fg_queue);
    rt_log("vk: frame generation's queue: %s", gq == 2 ? "the graphics family's second" : "the game's (one queue)");
    if (g_vk.xfer_family != g_vk.gfx_family) vkGetDeviceQueue(g_vk.device, g_vk.xfer_family, 0, &g_vk.xfer_queue);
    else { g_vk.xfer_queue = g_vk.gfx_queue; g_vk.xfer_shared = 1; }
    if (g_vk.has_oflow) {
        vkGetDeviceQueue(g_vk.device, g_vk.of_family, 0, &g_vk.of_queue);
        rt_log("vk: hardware optical-flow queue family %u (MKW_FG_NVOF)", g_vk.of_family);
    }
    if (g_vk.clk_family != VK_QUEUE_FAMILY_IGNORED)
        vkGetDeviceQueue(g_vk.device, g_vk.clk_family, 0, &g_vk.clk_queue);

    VkPhysicalDeviceExternalMemoryHostPropertiesEXT emh = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &emh};
    if (g_vk.has_emh) {
        vkGetPhysicalDeviceProperties2(g_vk.phys, &p2);
        g_vk.min_imported_host_alignment = (uint32_t)emh.minImportedHostPointerAlignment;
    }
    vk_caps_init(&g_vk);

    VmaAllocatorCreateInfo ai = {.physicalDevice = g_vk.phys, .device = g_vk.device, .instance = g_vk.instance,
                                 .vulkanApiVersion = VK_API_VERSION_1_3,
                                 .flags = (g_vk.has_buffer_device_address ? VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT : 0) |
                                          (g_vk.has_memory_budget ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT : 0) |
                                          (g_vk.has_memory_priority ? VMA_ALLOCATOR_CREATE_EXT_MEMORY_PRIORITY_BIT : 0),
                                 .pDeviceMemoryCallbacks = vk_headroom_callbacks()};
    static const VmaVulkanFunctions vf = {.vkAllocateMemory = timed_alloc};   // the rest from VMA's static imports
    ai.pVulkanFunctions = &vf;
    // MKW_GPU_MEM_LIMIT=<MiB>: a cap on what VMA allocates, split over the heaps by size. On an integrated GPU this
    // memory is system RAM outside the process's cgroup (run47: the global OOM killer took other applications), so
    // unset there it is 4096, what every scripted run sets (3072 makes the race black), or more with more RAM, plus the
    // GPU's firmware carve-out (vk_default_mem_limit_mib); a player
    // starting the game from its folder has no script to set it. 0 lifts it. On a discrete GPU it caps the VRAM heaps
    // alone: split with the host heap too, a player's 6400 left an RTX 2070 SUPER 1 040 MiB of its 8 GB (#28).
    VkDeviceSize limits[VK_MAX_MEMORY_HEAPS];
    VkPhysicalDeviceProperties dp;
    vkGetPhysicalDeviceProperties(g_vk.phys, &dp);
    const char *lim = cfg_get("MKW_GPU_MEM_LIMIT");
    if (lim && !mib_setting("MKW_GPU_MEM_LIMIT", lim, NULL)) lim = NULL;   // as unset: the default cap
    char lim_ram[24];
    VkPhysicalDeviceIDProperties id = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 pid = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &id};
    vkGetPhysicalDeviceProperties2(g_vk.phys, &pid);
    // Always asked, also on a discrete GPU: it tells the platform layer which adapter plat_gpu_process_vram_mib reads.
    uint64_t carve = plat_gpu_vram_mib(dp.vendorID, dp.deviceID, id.deviceLUIDValid ? id.deviceLUID : NULL);
    if (!lim && dp.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
        float used, total = 0, proc;
        plat_mem_info(&used, &total, &proc);
        snprintf(lim_ram, sizeof lim_ram, "%llu",
                 (unsigned long long)vk_default_mem_limit_mib(total > 0 ? (uint64_t)total : 0, carve));
        rt_log("vk: integrated GPU, %llu MiB carved out of RAM by the firmware: memory cap %s MiB", (unsigned long long)carve,
               lim_ram);
        lim = lim_ram;
    }
    if (lim && atoll(lim) > 0) {
        g_vk.mem_cap_mib = (uint64_t)atoll(lim);   // the integrated GPU's tile slots follow it (vk_default_sparse_mib)
        VkDeviceSize total = 0, cap = (VkDeviceSize)atoll(lim) << 20;
        int discrete = dp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        uint32_t counted = 0;   // the heaps the cap is split over
        for (uint32_t h = 0; h < g_vk.mem_props.memoryHeapCount; h++) {
            const VkMemoryHeap *mh = &g_vk.mem_props.memoryHeaps[h];
            if (!discrete || (mh->flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT && mh->size >= (1ull << 30)))
                counted |= 1u << h, total += mh->size;
        }
        for (uint32_t h = 0; h < g_vk.mem_props.memoryHeapCount; h++) {
            VkDeviceSize size = g_vk.mem_props.memoryHeaps[h].size;
            limits[h] = (counted >> h & 1) && total > cap ? (VkDeviceSize)((double)cap * (double)size / (double)total) : size;
            // MKW_GPU_MEM_LIMIT_HEAP<n>=<MiB> (diagnosis): one heap's cap alone. The split keeps the heaps' ratio, so a
            // low limit fills them all at once; cap-race1 and cap-race6 died with heap0 at its cap and heap1 with room.
            char name[32];
            snprintf(name, sizeof name, "MKW_GPU_MEM_LIMIT_HEAP%u", h);
            const char *hl = cfg_get(name);
            if (hl && atoll(hl) > 0) limits[h] = (VkDeviceSize)atoll(hl) << 20;
            rt_log("vk: heap %u limited to %llu MiB (MKW_GPU_MEM_LIMIT)", h, (unsigned long long)(limits[h] >> 20));
        }
        ai.pHeapSizeLimit = limits;
    } else if (!lim && dp.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && g_vk.has_memory_budget) {
        // A discrete GPU with MKW_GPU_MEM_LIMIT unset: each VRAM heap stops MKW_VRAM_MARGIN (MiB) below the driver's
        // budget at start. Past the budget the GTX 1050 Ti's driver moved some of it to system memory and the race's
        // GPU went 29-32 -> 42-49 ms in 6 of 15 runs; heap 0 capped below it, 0 of 4 (wtop1-4).
        VkPhysicalDeviceMemoryBudgetPropertiesEXT b = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
        VkPhysicalDeviceMemoryProperties2 p2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &b};
        vkGetPhysicalDeviceMemoryProperties2(g_vk.phys, &p2);
        const char *mg = cfg_get("MKW_VRAM_MARGIN");
        uint64_t margin_mib = 300;
        if (mg) mib_setting("MKW_VRAM_MARGIN", mg, &margin_mib);   // invalid: kept at 300
        VkDeviceSize margin = (VkDeviceSize)margin_mib << 20;
        int any = 0;
        for (uint32_t h = 0; h < g_vk.mem_props.memoryHeapCount; h++) {
            VkDeviceSize size = g_vk.mem_props.memoryHeaps[h].size;
            limits[h] = size;
            // The small device-local heap of a resizable BAR window (214 MiB on the 1050 Ti) keeps its size
            if (!(g_vk.mem_props.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) || size < (1ull << 30)) continue;
            if (b.heapBudget[h] > margin && b.heapBudget[h] - margin < size) limits[h] = b.heapBudget[h] - margin, any = 1;
            rt_log("vk: heap %u limited to %llu MiB: budget %llu MiB less MKW_VRAM_MARGIN (MKW_GPU_MEM_LIMIT=0 lifts it)", h,
                   (unsigned long long)(limits[h] >> 20), (unsigned long long)(b.heapBudget[h] >> 20));
        }
        if (any) ai.pHeapSizeLimit = limits;
    }
    if ((r = vmaCreateAllocator(&ai, &g_vk.vma)) != VK_SUCCESS) { rt_log("vk: vmaCreateAllocator failed (%d)", (int)r); return 0; }

    VkSemaphoreTypeCreateInfo st = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                    .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE, .initialValue = 0};
    VkSemaphoreCreateInfo si = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &st};
    if ((r = vkCreateSemaphore(g_vk.device, &si, NULL, &g_vk.timeline)) != VK_SUCCESS) {
        rt_log("vk: timeline semaphore creation failed (%d)", (int)r);
        return 0;
    }
    return 1;
}

volatile uint64_t vk_destroy_gen;   // vk_destroy_count.h

static long g_errors_total;     // outlives the device so the probe can print it after vk_shutdown

static void destroy_all(void) {
    gfx_window_release_vk();
    vk_rfx_shutdown();
    vk_pstate_shutdown();
    if (g_vk.device) vkDeviceWaitIdle(g_vk.device);
    if (g_vk.device) vk_astc_release(), vk_crumbs_release(), vk_tmp_shutdown();
    if (g_vk.timeline) vkDestroySemaphore(g_vk.device, g_vk.timeline, NULL);
    vk_headroom_stop();
    vk_tex_pool_stop();
    vk_sparse_shutdown();
    if (g_vk.vma) vmaDestroyAllocator(g_vk.vma);
    if (g_vk.device) vkDestroyDevice(g_vk.device, NULL);
    if (g_vk.messenger) {
        PFN_vkDestroyDebugUtilsMessengerEXT f =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g_vk.instance, "vkDestroyDebugUtilsMessengerEXT");
        if (f) f(g_vk.instance, g_vk.messenger, NULL);
    }
    if (g_vk.instance) vkDestroyInstance(g_vk.instance, NULL);
    g_errors_total += g_vk.validation_errors;
    memset(&g_vk, 0, sizeof g_vk);
}

long vk_validation_errors_total(void) { return g_errors_total + (g_ready ? g_vk.validation_errors : 0); }

int vk_init(void) {
    plat_mutex_lock(&g_lock);
    if (!g_ready) {
        memset(&g_vk, 0, sizeof g_vk);
        if (create_instance() && pick_device() && create_device())
            g_ready = 1, vk_crumbs_init(), vk_headroom_start(), vk_tex_pool_start(), vk_mem_prio_start(), vk_tmp_device_init(),
            vk_rfx_init(g_vk.low_latency2_spec), vk_pstate_init(g_vk.phys);
        else destroy_all();
    }
    int ok = g_ready;
    plat_mutex_unlock(&g_lock);
    return ok;
}

void vk_shutdown(void) {
    plat_mutex_lock(&g_lock);
    if (g_ready) { destroy_all(); g_ready = 0; }
    plat_mutex_unlock(&g_lock);
}

VkCtx *vk_ctx(void) { return g_ready ? &g_vk : NULL; }

int vk_selftest(void) {
    if (!vk_init()) return 1;
    VkCtx *c = &g_vk;
    VkBufferCreateInfo bi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 64 << 10,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    VmaAllocationCreateInfo aci = {.usage = VMA_MEMORY_USAGE_AUTO, .flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT};
    VkBuffer buf;
    VmaAllocation alloc;
    VkResult r = vmaCreateBuffer(c->vma, &bi, &aci, &buf, &alloc, NULL);
    if (r != VK_SUCCESS) { rt_log("vk selftest: vmaCreateBuffer failed (%d)", (int)r); return 2; }
    vmaDestroyBuffer(c->vma, buf, alloc);

    VkSemaphoreSignalInfo sig = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, .semaphore = c->timeline, .value = 1};
    if ((r = vkSignalSemaphore(c->device, &sig)) != VK_SUCCESS) { rt_log("vk selftest: vkSignalSemaphore failed (%d)", (int)r); return 3; }
    uint64_t value = 1;
    VkSemaphoreWaitInfo wi = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &c->timeline,
                              .pValues = &value};
    if ((r = vkWaitSemaphores(c->device, &wi, 1000000000ull)) != VK_SUCCESS) { rt_log("vk selftest: vkWaitSemaphores failed (%d)", (int)r); return 4; }
    uint64_t now = 0;
    vkGetSemaphoreCounterValue(c->device, c->timeline, &now);
    if (now != 1) { rt_log("vk selftest: timeline value %llu, expected 1", (unsigned long long)now); return 5; }
    return 0;
}

// --probe-vkdevice (host.h)
int probe_vkdevice(void) {
    int rc = vk_selftest();
    VkCtx *c = vk_ctx();
    if (rc || !c) { printf("probe-vkdevice: FAILED (selftest %d)\n", rc ? rc : 1); vk_shutdown(); return 1; }
    uint32_t v = c->props.apiVersion;
    printf("probe-vkdevice: device %d \"%s\" api %u.%u.%u, gfx queue family %u, transfer family %u%s, host import alignment %#x\n",
           c->device_index, c->props.deviceName, VK_API_VERSION_MAJOR(v), VK_API_VERSION_MINOR(v), VK_API_VERSION_PATCH(v),
           c->gfx_family, c->xfer_family, c->xfer_shared ? " (shared queue)" : "", c->min_imported_host_alignment);
    printf("probe-vkdevice: optional: custom_border=%d eds=%d eds2=%d eds3=%d vertex_input=%d cond_render=%d xfb=%d provoking=%d "
           "robustness2=%d fault=%d budget=%d bda=%d interlock=%d validation=%d\n",
           c->has_custom_border_color, c->has_eds, c->has_eds2, c->has_eds3, c->has_vertex_input_dynamic_state,
           c->has_conditional_rendering, c->has_transform_feedback, c->has_provoking_vertex, c->has_robustness2,
           c->has_device_fault, c->has_memory_budget, c->has_buffer_device_address, c->has_fragment_shader_interlock,
           c->validation);
    vk_shutdown();
    printf("probe-vkdevice: %s (validation errors %ld)\n", g_errors_total ? "FAILED" : "passed", g_errors_total);
    return g_errors_total ? 1 : 0;
}
