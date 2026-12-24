/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * A game's Vulkan device the GPU refuses (Gorilla Tag, /gvr 704): Venture made Unity's device through
 * xrCreateVulkanDeviceKHR with the extensions in 704's venture.log, the console's driver said VK_ERROR_EXTENSION_NOT_PRESENT,
 * and wineopenxr only logged "38 extensions -> -7". Here a stand-in GPU offers all of them but one, and refuses as RADV
 * does; wineopenxr.c (built in, its Unix side a stand-in that prints the log lines) has to name the one. Then a device it
 * takes, which logs nothing more, and a refused feature, which lists the structures asked with.
 *
 *   built and run by test/run_devext.sh
 */
#define XR32_TEST
#include "../pe/wineopenxr.c"

/* 704's venture.log, "[vulkan] Requested device extension:", in its order: 36 (wineopenxr counted 38, the log doesn't
 * show the other two) */
static const char *const unity_704[] = {
    "VK_EXT_4444_formats", "VK_EXT_conservative_rasterization", "VK_EXT_load_store_op_none", "VK_EXT_memory_budget",
    "VK_EXT_memory_priority", "VK_EXT_queue_family_foreign", "VK_EXT_scalar_block_layout",
    "VK_EXT_shader_viewport_index_layer", "VK_EXT_vertex_input_dynamic_state", "VK_KHR_16bit_storage",
    "VK_KHR_bind_memory2", "VK_KHR_create_renderpass2", "VK_KHR_dedicated_allocation", "VK_KHR_depth_stencil_resolve",
    "VK_KHR_descriptor_update_template", "VK_KHR_driver_properties", "VK_KHR_external_fence", "VK_KHR_external_memory",
    "VK_KHR_external_memory_win32", "VK_KHR_external_semaphore", "VK_KHR_get_memory_requirements2",
    "VK_KHR_image_format_list", "VK_KHR_maintenance1", "VK_KHR_maintenance2", "VK_KHR_multiview",
    "VK_KHR_sampler_mirror_clamp_to_edge", "VK_KHR_sampler_ycbcr_conversion", "VK_KHR_shader_atomic_int64",
    "VK_KHR_shader_float16_int8", "VK_KHR_shader_non_semantic_info", "VK_KHR_storage_buffer_storage_class",
    "VK_KHR_timeline_semaphore", "VK_EXT_pipeline_creation_feedback", "VK_EXT_robustness2", "VK_EXT_image_robustness",
    "VK_EXT_device_fault",
};

static const char *gpu_lacks;        /* the stand-in GPU's missing extension */
static VkResult refuse_with;
static char logged[8192];
static int failed;

#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); failed++; } printf(__VA_ARGS__); printf("\n"); } while (0)

NTSTATUS WINAPI xr32_test_dispatcher(unixlib_handle_t lib, unsigned int code, void *params)
{
    (void)lib;
    if (code == WXR_LOG) {
        const struct wxr_log *p = params;
        printf("log: %s\n", p->text);
        if (strlen(logged) + strlen(p->text) + 2 < sizeof logged) { strcat(logged, p->text); strcat(logged, "\n"); }
    }
    return 0;
}

static VkResult VKAPI_CALL gpu_extensions(VkPhysicalDevice dev, const char *layer, uint32_t *count, VkExtensionProperties *out)
{
    uint32_t n = 0, i;
    (void)dev; (void)layer;
    for (i = 0; i < ARRAYSIZE(unity_704); i++) {
        if (gpu_lacks && !strcmp(unity_704[i], gpu_lacks)) continue;
        if (out && n < *count) { memset(&out[n], 0, sizeof *out); strcpy(out[n].extensionName, unity_704[i]); }
        n++;
    }
    if (out && *count < n) return VK_INCOMPLETE;
    *count = n;
    return VK_SUCCESS;
}

static VkResult VKAPI_CALL gpu_create(VkPhysicalDevice dev, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a,
                                      VkDevice *out)
{
    uint32_t i;
    (void)dev; (void)a;
    for (i = 0; gpu_lacks && i < ci->enabledExtensionCount; i++)
        if (!strcmp(ci->ppEnabledExtensionNames[i], gpu_lacks)) return VK_ERROR_EXTENSION_NOT_PRESENT;
    if (refuse_with) return refuse_with;
    *out = (VkDevice)0x1234;
    return VK_SUCCESS;
}

static PFN_vkVoidFunction VKAPI_CALL gpu_gipa(VkInstance inst, const char *name)
{
    (void)inst;
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)gpu_create;
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return (PFN_vkVoidFunction)gpu_extensions;
    return NULL;
}

static VkResult make(const VkDeviceCreateInfo *ci)
{
    XrVulkanDeviceCreateInfoKHR info = {XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    VkDevice dev = VK_NULL_HANDLE;
    VkResult r = VK_SUCCESS;
    info.pfnGetInstanceProcAddr = gpu_gipa;
    info.vulkanPhysicalDevice = (VkPhysicalDevice)0x12;
    info.vulkanCreateInfo = ci;
    logged[0] = 0;
    CHECK(w_CreateVulkanDeviceKHR(XR_NULL_HANDLE, &info, &dev, &r) == XR_SUCCESS, "xrCreateVulkanDeviceKHR answers");
    return r;
}

int main(void)
{
    VkDeviceCreateInfo ci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceFaultFeaturesEXT fault = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT};
    VkPhysicalDeviceRobustness2FeaturesEXT robust = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, &fault};
    VkResult r;

    app_vk_instance = (VkInstance)0x11;
    ci.enabledExtensionCount = ARRAYSIZE(unity_704);
    ci.ppEnabledExtensionNames = unity_704;

    /* 704: one extension the GPU doesn't have */
    gpu_lacks = "VK_EXT_device_fault";
    r = make(&ci);
    CHECK(r == VK_ERROR_EXTENSION_NOT_PRESENT, "the stand-in GPU refuses 704's device (%d)", (int)r);
    CHECK(strstr(logged, "xrCreateVulkanDeviceKHR: 36 extensions -> -7") != NULL, "the count line as before");
    CHECK(strstr(logged, "the GPU doesn't offer VK_EXT_device_fault (1 of the 36 asked for; it offers 35)") != NULL,
          "the refused device names the extension the GPU lacks");

    /* several missing: all named, none that is there */
    gpu_lacks = "VK_KHR_external_memory_win32";
    {
        static const char *more[ARRAYSIZE(unity_704) + 2];
        memcpy(more, unity_704, sizeof unity_704);
        more[ARRAYSIZE(unity_704)] = "VK_EXT_not_on_this_gpu";
        more[ARRAYSIZE(unity_704) + 1] = "VK_KHR_not_either";
        ci.enabledExtensionCount = ARRAYSIZE(more);
        ci.ppEnabledExtensionNames = more;
        make(&ci);
        CHECK(strstr(logged, "doesn't offer VK_KHR_external_memory_win32, VK_EXT_not_on_this_gpu, VK_KHR_not_either (3 of the 38")
              != NULL, "three missing, in the order asked");
        CHECK(!strstr(logged, "VK_KHR_multiview"), "nothing the GPU has is named");
        ci.enabledExtensionCount = ARRAYSIZE(unity_704);
        ci.ppEnabledExtensionNames = unity_704;
    }

    /* a device it takes: only the count line */
    gpu_lacks = NULL;
    r = make(&ci);
    CHECK(r == VK_SUCCESS && !strstr(logged, "doesn't offer") && !strstr(logged, "offers all"),
          "a device the GPU takes logs only its count (%d)", (int)r);

    /* -7 though every extension is there: says so */
    refuse_with = VK_ERROR_EXTENSION_NOT_PRESENT;
    make(&ci);
    CHECK(strstr(logged, "the GPU offers all 36 extensions asked for (of its 36)") != NULL,
          "refused with every extension there: said so");

    /* a missing feature: the structures asked with */
    refuse_with = VK_ERROR_FEATURE_NOT_PRESENT;
    ci.pNext = &robust;
    make(&ci);
    CHECK(strstr(logged, "a feature is missing; asked with 1000286000 1000341000") != NULL,
          "a missing feature lists the feature structures");

    printf("devext: %d failed\n", failed);
    return failed ? 1 : 0;
}
