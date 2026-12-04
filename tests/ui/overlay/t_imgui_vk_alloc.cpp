// ImGui's Vulkan back end with a failed vertex buffer allocation (issues #950, #1103): the frame is skipped, no
// vkMapMemory gets a freed or empty memory handle, and the next frame allocates again and draws.
// Fake Vulkan through ImGui_ImplVulkan_LoadFunctions: handles are counters, memory is malloc'd, every call succeeds
// except the vkAllocateMemory this driver arms. Built and run by test_imgui_vk_alloc.py.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"

static uint64_t g_next = 0x1000;
static std::set<uint64_t> g_live_memory;
static std::map<uint64_t, VkDeviceSize> g_buffer_size;
static int g_fail_allocs;   // vkAllocateMemory calls to refuse from now on
static int g_bad_maps, g_maps, g_draws, g_failures;

template <class T> static T new_handle() { return (T)(uintptr_t)(g_next += 0x10); }

static VkResult VKAPI_CALL f_create_generic(VkDevice, const void *, const VkAllocationCallbacks *, uint64_t *out) {
    *out = (uint64_t)(uintptr_t)new_handle<void *>();
    return VK_SUCCESS;
}
static void VKAPI_CALL f_destroy_generic(VkDevice, uint64_t, const VkAllocationCallbacks *) {}
static VkResult VKAPI_CALL f_create_buffer(VkDevice, const VkBufferCreateInfo *info, const VkAllocationCallbacks *,
                                           VkBuffer *out) {
    *out = new_handle<VkBuffer>();
    g_buffer_size[(uint64_t)(uintptr_t)*out] = info->size;
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL f_alloc(VkDevice, const VkMemoryAllocateInfo *info, const VkAllocationCallbacks *,
                                   VkDeviceMemory *out) {
    if (g_fail_allocs > 0) {
        g_fail_allocs--;
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    }
    void *p = calloc(1, (size_t)info->allocationSize);
    g_live_memory.insert((uint64_t)(uintptr_t)p);
    *out = (VkDeviceMemory)(uintptr_t)p;
    return VK_SUCCESS;
}
static void VKAPI_CALL f_free(VkDevice, VkDeviceMemory m, const VkAllocationCallbacks *) {
    if (!m) return;
    g_live_memory.erase((uint64_t)(uintptr_t)m);
    free((void *)(uintptr_t)m);
}
static VkResult VKAPI_CALL f_map(VkDevice, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize, VkMemoryMapFlags, void **out) {
    g_maps++;
    if (!g_live_memory.count((uint64_t)(uintptr_t)m)) {   // the driver would crash here
        g_bad_maps++;
        static char scratch[1 << 22];
        *out = scratch;
        return VK_SUCCESS;
    }
    *out = (char *)(uintptr_t)m + off;
    return VK_SUCCESS;
}
static void VKAPI_CALL f_unmap(VkDevice, VkDeviceMemory) {}
static VkResult VKAPI_CALL f_bind(VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize) { return VK_SUCCESS; }
static VkResult VKAPI_CALL f_bind_image(VkDevice, VkImage, VkDeviceMemory, VkDeviceSize) { return VK_SUCCESS; }
static void VKAPI_CALL f_buffer_req(VkDevice, VkBuffer b, VkMemoryRequirements *r) {
    *r = {g_buffer_size[(uint64_t)(uintptr_t)b], 256, 1};
}
static void VKAPI_CALL f_image_req(VkDevice, VkImage, VkMemoryRequirements *r) { *r = {1 << 24, 256, 1}; }
static void VKAPI_CALL f_mem_props(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *p) {
    memset(p, 0, sizeof *p);
    p->memoryTypeCount = 1;
    p->memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    p->memoryHeapCount = 1;
    p->memoryHeaps[0].size = 1ull << 30;
}
static void VKAPI_CALL f_props(VkPhysicalDevice, VkPhysicalDeviceProperties *p) {
    memset(p, 0, sizeof *p);
    p->apiVersion = VK_API_VERSION_1_3;
    p->limits.nonCoherentAtomSize = 64;
}
static VkResult VKAPI_CALL f_pipelines(VkDevice, VkPipelineCache, uint32_t n, const VkGraphicsPipelineCreateInfo *,
                                       const VkAllocationCallbacks *, VkPipeline *out) {
    for (uint32_t i = 0; i < n; i++) out[i] = new_handle<VkPipeline>();
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL f_sets(VkDevice, const VkDescriptorSetAllocateInfo *info, VkDescriptorSet *out) {
    for (uint32_t i = 0; i < info->descriptorSetCount; i++) out[i] = new_handle<VkDescriptorSet>();
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL f_cmdbufs(VkDevice, const VkCommandBufferAllocateInfo *info, VkCommandBuffer *out) {
    for (uint32_t i = 0; i < info->commandBufferCount; i++) out[i] = new_handle<VkCommandBuffer>();
    return VK_SUCCESS;
}
static void VKAPI_CALL f_draw(VkCommandBuffer, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) { g_draws++; }
static VkResult VKAPI_CALL f_ok(void) { return VK_SUCCESS; }   // the rest: commands, waits, updates
static void VKAPI_CALL f_nothing(void) {}

static PFN_vkVoidFunction loader(const char *name, void *) {
    struct { const char *name; PFN_vkVoidFunction fn; } table[] = {
        {"vkCreateBuffer", (PFN_vkVoidFunction)f_create_buffer},
        {"vkAllocateMemory", (PFN_vkVoidFunction)f_alloc},
        {"vkFreeMemory", (PFN_vkVoidFunction)f_free},
        {"vkMapMemory", (PFN_vkVoidFunction)f_map},
        {"vkUnmapMemory", (PFN_vkVoidFunction)f_unmap},
        {"vkBindBufferMemory", (PFN_vkVoidFunction)f_bind},
        {"vkBindImageMemory", (PFN_vkVoidFunction)f_bind_image},
        {"vkGetBufferMemoryRequirements", (PFN_vkVoidFunction)f_buffer_req},
        {"vkGetImageMemoryRequirements", (PFN_vkVoidFunction)f_image_req},
        {"vkGetPhysicalDeviceMemoryProperties", (PFN_vkVoidFunction)f_mem_props},
        {"vkGetPhysicalDeviceProperties", (PFN_vkVoidFunction)f_props},
        {"vkCreateGraphicsPipelines", (PFN_vkVoidFunction)f_pipelines},
        {"vkAllocateDescriptorSets", (PFN_vkVoidFunction)f_sets},
        {"vkAllocateCommandBuffers", (PFN_vkVoidFunction)f_cmdbufs},
        {"vkCmdDrawIndexed", (PFN_vkVoidFunction)f_draw},
    };
    for (auto &e : table)
        if (!strcmp(name, e.name)) return e.fn;
    if (!strncmp(name, "vkCreate", 8)) return (PFN_vkVoidFunction)f_create_generic;
    if (!strncmp(name, "vkDestroy", 9)) return (PFN_vkVoidFunction)f_destroy_generic;
    if (!strncmp(name, "vkCmd", 5) || !strncmp(name, "vkUpdate", 8) || !strncmp(name, "vkGetPhysicalDeviceQueue", 24))
        return (PFN_vkVoidFunction)f_nothing;
    return (PFN_vkVoidFunction)f_ok;
}

static void check(VkResult err) {
    if (err != VK_SUCCESS) g_failures++;
}

// One frame of n text lines; returns the draws recorded.
static int frame(int lines) {
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1280, 720);
    io.DeltaTime = 1 / 60.0f;
    ImGui_ImplVulkan_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowSize(ImVec2(1200, 700));
    ImGui::Begin("menu");
    for (int i = 0; i < lines; i++) ImGui::Text("A settings row with its value %d and its note", i);
    ImGui::End();
    ImGui::Render();
    int before = g_draws;
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), new_handle<VkCommandBuffer>());
    return g_draws - before;
}

int main() {
    ImGui::CreateContext();
    if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_3, loader)) return puts("load failed"), 1;
    ImGui_ImplVulkan_InitInfo ii = {};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = new_handle<VkInstance>();
    ii.PhysicalDevice = new_handle<VkPhysicalDevice>();
    ii.Device = new_handle<VkDevice>();
    ii.Queue = new_handle<VkQueue>();
    ii.DescriptorPoolSize = 16;
    ii.MinImageCount = 2;
    ii.ImageCount = 2;
    ii.UseDynamicRendering = true;
    VkFormat fmt = VK_FORMAT_B8G8R8A8_UNORM;
    ii.PipelineRenderingCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ii.PipelineRenderingCreateInfo.colorAttachmentCount = 1;
    ii.PipelineRenderingCreateInfo.pColorAttachmentFormats = &fmt;
    ii.CheckVkResultFn = check;
    if (!ImGui_ImplVulkan_Init(&ii)) return puts("init failed"), 1;
    if (!ImGui_ImplVulkan_CreateFontsTexture()) return puts("fonts failed"), 1;

    int ok = 1;
    // the overlay alone: both ring slots get small buffers
    for (int i = 0; i < 2; i++) ok &= frame(2) > 0;
    // the menu opens: the next slot's vertex buffer grows and its allocation fails
    g_fail_allocs = 1;
    int failures = g_failures;
    int skipped = frame(400);
    // the following frames allocate again and draw
    int drawn = frame(400) + frame(400);
    printf("skipped %d, drawn %d, maps %d, bad maps %d, failures %d\n", skipped, drawn, g_maps, g_bad_maps,
           g_failures - failures);
    ok &= skipped == 0 && drawn > 0 && g_bad_maps == 0 && g_failures > failures;
    ImGui_ImplVulkan_Shutdown();
    ImGui::DestroyContext();
    puts(ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
