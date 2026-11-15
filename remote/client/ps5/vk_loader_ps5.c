/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Stream from PC title: the Vulkan loader's entry points over RADV linked into
 * the title (no loader on the PS5). RADV is the only driver: vkGetInstanceProcAddr
 * is its ICD entry point, the one loader-level call an ICD doesn't answer
 * (instance layers) reports none, and vkCreateInstance records the instance the
 * loader-style exports (vk_exports_ps5.c, gen_vk_exports.py) look commands up on.
 * Built into the title only (build_ps5.sh), never into the Mac stand-in.
 */
#include <string.h>
#include <vulkan/vulkan.h>

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

static VKAPI_ATTR VkResult VKAPI_CALL no_layers(uint32_t *count, VkLayerProperties *props)
{
    (void)props;
    *count = 0;
    return VK_SUCCESS;
}

VkInstance gv_vk_instance;

VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *info, const VkAllocationCallbacks *alloc,
                                                VkInstance *out)
{
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)vk_icdGetInstanceProcAddr(NULL, "vkCreateInstance");
    VkResult r = create(info, alloc, out);
    if (r == VK_SUCCESS && !gv_vk_instance)
        gv_vk_instance = *out;
    return r;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (name && strcmp(name, "vkCreateInstance") == 0)
        return (PFN_vkVoidFunction)vkCreateInstance;
    if (name && strcmp(name, "vkEnumerateInstanceLayerProperties") == 0)
        return (PFN_vkVoidFunction)no_layers;
    if (name && strcmp(name, "vkGetInstanceProcAddr") == 0)
        return (PFN_vkVoidFunction)vkGetInstanceProcAddr;
    return vk_icdGetInstanceProcAddr(instance, name);
}
