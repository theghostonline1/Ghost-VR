/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Lets the OpenXR loader load PS5XR as a runtime library on the Mac. PS5XR
 * normally links straight into a title (no loader), so it exports the xr*
 * functions but not the loader negotiation entry point; this adds it.
 *
 * It also wraps xrCreateVulkanInstanceKHR: on macOS the Vulkan loader only
 * offers MoltenVK to instances that enable VK_KHR_portability_enumeration with
 * VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR, which an app written for
 * Linux/Android (the WiVRn client) doesn't ask for. Mac stand-in only; PS5XR
 * itself is unchanged.
 */
#define XR_USE_GRAPHICS_API_VULKAN
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <stdlib.h>
#include <string.h>

XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char * name, PFN_xrVoidFunction * fn);

static PFN_xrCreateVulkanInstanceKHR real_create_vulkan_instance;

static XRAPI_ATTR XrResult XRAPI_CALL create_vulkan_instance(XrInstance instance, const XrVulkanInstanceCreateInfoKHR * info,
                                                             VkInstance * vk_instance, VkResult * vk_result)
{
	XrVulkanInstanceCreateInfoKHR xi = *info;
	VkInstanceCreateInfo ci = *info->vulkanCreateInfo;
	const char ** names = calloc(ci.enabledExtensionCount + 1, sizeof *names);
	if (!names)
		return XR_ERROR_OUT_OF_MEMORY;
	int have = 0;
	for (uint32_t i = 0; i < ci.enabledExtensionCount; i++)
	{
		names[i] = ci.ppEnabledExtensionNames[i];
		have |= !strcmp(names[i], VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
	}
	if (!have)
		names[ci.enabledExtensionCount++] = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
	ci.ppEnabledExtensionNames = names;
	ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
	xi.vulkanCreateInfo = &ci;
	XrResult r = real_create_vulkan_instance(instance, &xi, vk_instance, vk_result);
	free(names);
	return r;
}

static XRAPI_ATTR XrResult XRAPI_CALL get_instance_proc_addr(XrInstance instance, const char * name, PFN_xrVoidFunction * fn)
{
	XrResult r = xrGetInstanceProcAddr(instance, name, fn);
	if (r == XR_SUCCESS && name && !strcmp(name, "xrCreateVulkanInstanceKHR") && *fn)
	{
		real_create_vulkan_instance = (PFN_xrCreateVulkanInstanceKHR)*fn;
		*fn = (PFN_xrVoidFunction)create_vulkan_instance;
	}
	return r;
}

__attribute__((visibility("default"))) XRAPI_ATTR XrResult XRAPI_CALL
xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo * loader, XrNegotiateRuntimeRequest * runtime)
{
	if (!loader || !runtime || loader->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
	    loader->structVersion != XR_LOADER_INFO_STRUCT_VERSION || loader->structSize != sizeof(XrNegotiateLoaderInfo) ||
	    runtime->structType != XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST ||
	    runtime->structVersion != XR_RUNTIME_INFO_STRUCT_VERSION || runtime->structSize != sizeof(XrNegotiateRuntimeRequest))
		return XR_ERROR_INITIALIZATION_FAILED;
	if (loader->minInterfaceVersion > XR_CURRENT_LOADER_RUNTIME_VERSION ||
	    loader->maxInterfaceVersion < XR_CURRENT_LOADER_RUNTIME_VERSION)
		return XR_ERROR_INITIALIZATION_FAILED;
	runtime->runtimeInterfaceVersion = XR_CURRENT_LOADER_RUNTIME_VERSION;
	runtime->runtimeApiVersion = XR_MAKE_VERSION(1, 1, 0);
	runtime->getInstanceProcAddr = get_instance_proc_addr;
	return XR_SUCCESS;
}
