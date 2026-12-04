// Whether this machine has a GPU the game can run on, by the rules of vk_device.c pick_device, asked before the game:
// the start screen (ui/launcher/launcher.cpp) says it before the setup and Play, instead of the game's window closing
// at its first frame ("no usable Vulkan device"). C and C++.
#pragma once
#include <stdint.h>
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { VK_GPU_REPORT_MAX = 8, VK_GPU_EXT_MAX = 160 };

typedef enum {
    VK_GPU_OK,         // the game can run on it
    VK_GPU_OLD,        // its driver offers Vulkan below 1.3
    VK_GPU_EXT,        // its driver lacks required extensions (ext)
    VK_GPU_QUEUE,      // no queue family does graphics and compute
    VK_GPU_SKIPPED,    // MKW_GPU_INDEX or MKW_GPU_NAME names another
} VkGpuWhy;

typedef struct {
    char name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    char driver[VK_MAX_DRIVER_NAME_SIZE + VK_MAX_DRIVER_INFO_SIZE + 2];   // "radv Mesa 20.3.5"; empty below Vulkan 1.2
    uint32_t api;                                                          // VK_MAKE_API_VERSION
    VkPhysicalDeviceType type;
    VkGpuWhy why;
    char ext[VK_GPU_EXT_MAX];                                              // VK_GPU_EXT: every one missing ("a, b")
    // what a VkPipelineCache's header names (vk_pipeline.c cache_load): data from another driver is dropped
    uint32_t vendor, device;
    uint8_t cache_uuid[VK_UUID_SIZE];
} VkGpuInfo;

typedef struct {
    int n;      // devices listed (the first VK_GPU_REPORT_MAX); 0: no Vulkan driver at all
    int best;   // the one the game would use, or -1
    VkGpuInfo gpu[VK_GPU_REPORT_MAX];
} VkGpuReport;

// The devices of inst and the one pick_device would take, with MKW_GPU_INDEX and MKW_GPU_NAME as it reads them. The
// window's present support is not asked (no window yet): a device that does graphics and compute and cannot present
// is not known to exist.
void vk_gpu_report(VkInstance inst, VkGpuReport *r);

enum { VK_GPU_CACHE_KEY_MAX = 64 };   // "vendor:device:" (up to 8 hex digits each) and the 32 of the UUID
// The device and driver the game's pipeline caches belong to, "vendor:device:pipelineCacheUUID" in hex, of the device
// pick_device would take (vk_gpu_check.c): a new driver gives another UUID, and the caches the setup's warm step filled
// are then dropped. 0 (out empty) without a usable device or Vulkan driver.
int vk_gpu_cache_key(char *out, size_t cap);
// The same key of a device's properties (the pairs prewarm's stuck list, vk_pipe_stuck.c); cap >= VK_GPU_CACHE_KEY_MAX.
void vk_gpu_key_of(const VkPhysicalDeviceProperties *p, char *out, size_t cap);

#ifdef __cplusplus
}
#endif
