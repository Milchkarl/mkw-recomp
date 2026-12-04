// The device and driver key of the game's pipeline caches (vk_gpu_check.h vk_gpu_cache_key), for `mkw --gpu-key` (the
// setup's warm step keys on it, tools/prepare/prepare.py) and the start screen (ui/launcher/launcher_setup.cpp
// setup_gpu_changed). Until 0.1.21 the warm step ran once per version: a driver update after it made the next start
// compile every pipeline before its window opened, with nothing on screen (133 s on an RTX 5060, #1034, #1051).
#include <stdio.h>
#include <string.h>

#include "vk_gpu_check.h"

static void key_of(uint32_t vendor, uint32_t device, const uint8_t *uuid, char *out, size_t cap) {
    if (cap < VK_GPU_CACHE_KEY_MAX) {
        if (cap) out[0] = 0;
        return;
    }
    int n = snprintf(out, cap, "%04x:%04x:", vendor, device);
    for (int i = 0; i < VK_UUID_SIZE && n > 0 && (size_t)n + 3 <= cap; i++) n += snprintf(out + n, cap - (size_t)n, "%02x", uuid[i]);
}

void vk_gpu_key_of(const VkPhysicalDeviceProperties *p, char *out, size_t cap) {
    key_of(p->vendorID, p->deviceID, p->pipelineCacheUUID, out, cap);
}

int vk_gpu_cache_key(char *out, size_t cap) {
    if (cap) out[0] = 0;
    VkApplicationInfo ai = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3};
    VkInstanceCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &ai};
    VkInstance inst;
    if (vkCreateInstance(&ci, NULL, &inst) != VK_SUCCESS) return 0;
    VkGpuReport r;
    vk_gpu_report(inst, &r);
    vkDestroyInstance(inst, NULL);
    if (r.best < 0 || cap < VK_GPU_CACHE_KEY_MAX) return 0;
    const VkGpuInfo *g = &r.gpu[r.best];
    key_of(g->vendor, g->device, g->cache_uuid, out, cap);
    return 1;
}

// mkw --gpu-key: the key on stdout, for prepare.py; exit 1 without one (the warm step then keys on the version only)
int vk_gpu_key_main(void) {
    char key[VK_GPU_CACHE_KEY_MAX];
    if (!vk_gpu_cache_key(key, sizeof key)) return 1;
    printf("%s\n", key);
    return 0;
}
