// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// The Quest 1's Vulkan driver as the Mac stand-in client meets it: a Vulkan layer that refuses
// timeline semaphores the way the Quest 1 did in adam's log (11-14): the Adreno driver's
// IOCTL_KGSL_TIMELINE_CREATE failed (errno 25) and vkCreateSemaphore answered VK_INCOMPLETE, which
// the client's network thread threw as "vkCreateSemaphore: Incomplete". Binary semaphores pass.
// Every refusal is counted on stderr, so a run shows whether anything still asks for one.
//
//   cc -dynamiclib -I/opt/homebrew/include -o libVkLayer_gv_quest1.dylib vk_quest1_layer.c
//   VK_ADD_LAYER_PATH=<dir with VkLayer_gv_quest1.json> VK_INSTANCE_LAYERS=VK_LAYER_GV_quest1 ...
// (remote/tests/run_client_mac.sh does both with GV_CLIENT_QUEST1=1.)
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))

// one instance and a few devices are all a client makes
#define MAX_DEV 8
static struct
{
	VkInstance inst;
	PFN_vkGetInstanceProcAddr next_gipa;
	PFN_vkDestroyInstance next_destroy_instance;
	struct
	{
		VkDevice dev;
		PFN_vkGetDeviceProcAddr next_gdpa;
		PFN_vkCreateSemaphore next_create_semaphore;
		PFN_vkDestroyDevice next_destroy_device;
	} d[MAX_DEV];
	int refused;
	pthread_mutex_t m;
} L = {.m = PTHREAD_MUTEX_INITIALIZER};

static int dev_slot(VkDevice dev)
{
	for (int i = 0; i < MAX_DEV; i++)
		if (L.d[i].dev == dev)
			return i;
	return -1;
}

static VKAPI_ATTR VkResult VKAPI_CALL q1_CreateSemaphore(VkDevice dev, const VkSemaphoreCreateInfo * ci,
                                                         const VkAllocationCallbacks * a, VkSemaphore * out)
{
	for (const VkBaseInStructure * p = ci ? ci->pNext : NULL; p; p = p->pNext)
		if (p->sType == VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO &&
		    ((const VkSemaphoreTypeCreateInfo *)p)->semaphoreType == VK_SEMAPHORE_TYPE_TIMELINE)
		{
			pthread_mutex_lock(&L.m);
			int n = ++L.refused;
			pthread_mutex_unlock(&L.m);
			fprintf(stderr, "quest1-layer: timeline semaphore refused (%d so far): IOCTL_KGSL_TIMELINE_CREATE failed: errno 25\n", n);
			return VK_INCOMPLETE;
		}
	pthread_mutex_lock(&L.m);
	int s = dev_slot(dev);
	PFN_vkCreateSemaphore next = s >= 0 ? L.d[s].next_create_semaphore : NULL;
	pthread_mutex_unlock(&L.m);
	return next ? next(dev, ci, a, out) : VK_ERROR_INITIALIZATION_FAILED;
}

static VKAPI_ATTR void VKAPI_CALL q1_DestroyDevice(VkDevice dev, const VkAllocationCallbacks * a)
{
	pthread_mutex_lock(&L.m);
	int s = dev_slot(dev);
	PFN_vkDestroyDevice next = s >= 0 ? L.d[s].next_destroy_device : NULL;
	if (s >= 0)
		memset(&L.d[s], 0, sizeof L.d[s]);
	pthread_mutex_unlock(&L.m);
	if (next)
		next(dev, a);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL q1_GetDeviceProcAddr(VkDevice dev, const char * name);

static VKAPI_ATTR VkResult VKAPI_CALL q1_CreateDevice(VkPhysicalDevice phys, const VkDeviceCreateInfo * ci,
                                                      const VkAllocationCallbacks * a, VkDevice * out)
{
	VkLayerDeviceCreateInfo * link = (VkLayerDeviceCreateInfo *)ci->pNext;
	while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
		link = (VkLayerDeviceCreateInfo *)link->pNext;
	if (!link)
		return VK_ERROR_INITIALIZATION_FAILED;
	PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
	PFN_vkGetDeviceProcAddr gdpa = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
	link->u.pLayerInfo = link->u.pLayerInfo->pNext;
	PFN_vkCreateDevice create = (PFN_vkCreateDevice)gipa(VK_NULL_HANDLE, "vkCreateDevice");
	VkResult r = create(phys, ci, a, out);
	if (r != VK_SUCCESS)
		return r;
	pthread_mutex_lock(&L.m);
	int s = dev_slot(VK_NULL_HANDLE);
	if (s >= 0)
	{
		L.d[s].dev = *out;
		L.d[s].next_gdpa = gdpa;
		L.d[s].next_create_semaphore = (PFN_vkCreateSemaphore)gdpa(*out, "vkCreateSemaphore");
		L.d[s].next_destroy_device = (PFN_vkDestroyDevice)gdpa(*out, "vkDestroyDevice");
	}
	pthread_mutex_unlock(&L.m);
	fprintf(stderr, "quest1-layer: device %p made: timeline semaphores refuse to be created on it\n", (void *)*out);
	return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL q1_DestroyInstance(VkInstance inst, const VkAllocationCallbacks * a)
{
	PFN_vkDestroyInstance next = L.next_destroy_instance;
	fprintf(stderr, "quest1-layer: instance gone, %d timeline semaphore(s) refused\n", L.refused);
	if (next)
		next(inst, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL q1_CreateInstance(const VkInstanceCreateInfo * ci, const VkAllocationCallbacks * a,
                                                        VkInstance * out)
{
	VkLayerInstanceCreateInfo * link = (VkLayerInstanceCreateInfo *)ci->pNext;
	while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
		link = (VkLayerInstanceCreateInfo *)link->pNext;
	if (!link)
		return VK_ERROR_INITIALIZATION_FAILED;
	PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
	link->u.pLayerInfo = link->u.pLayerInfo->pNext;
	PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
	VkResult r = create(ci, a, out);
	if (r != VK_SUCCESS)
		return r;
	L.inst = *out;
	L.next_gipa = gipa;
	L.next_destroy_instance = (PFN_vkDestroyInstance)gipa(*out, "vkDestroyInstance");
	return VK_SUCCESS;
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL q1_GetDeviceProcAddr(VkDevice dev, const char * name)
{
	if (!strcmp(name, "vkGetDeviceProcAddr"))
		return (PFN_vkVoidFunction)q1_GetDeviceProcAddr;
	if (!strcmp(name, "vkCreateSemaphore"))
		return (PFN_vkVoidFunction)q1_CreateSemaphore;
	if (!strcmp(name, "vkDestroyDevice"))
		return (PFN_vkVoidFunction)q1_DestroyDevice;
	pthread_mutex_lock(&L.m);
	int s = dev_slot(dev);
	PFN_vkGetDeviceProcAddr next = s >= 0 ? L.d[s].next_gdpa : NULL;
	pthread_mutex_unlock(&L.m);
	return next ? next(dev, name) : NULL;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL q1_GetInstanceProcAddr(VkInstance inst, const char * name)
{
	if (!strcmp(name, "vkGetInstanceProcAddr"))
		return (PFN_vkVoidFunction)q1_GetInstanceProcAddr;
	if (!strcmp(name, "vkCreateInstance"))
		return (PFN_vkVoidFunction)q1_CreateInstance;
	if (!strcmp(name, "vkDestroyInstance"))
		return (PFN_vkVoidFunction)q1_DestroyInstance;
	if (!strcmp(name, "vkCreateDevice"))
		return (PFN_vkVoidFunction)q1_CreateDevice;
	if (!strcmp(name, "vkGetDeviceProcAddr"))
		return (PFN_vkVoidFunction)q1_GetDeviceProcAddr;
	if (!strcmp(name, "vkCreateSemaphore"))
		return (PFN_vkVoidFunction)q1_CreateSemaphore;
	if (!strcmp(name, "vkDestroyDevice"))
		return (PFN_vkVoidFunction)q1_DestroyDevice;
	return L.next_gipa ? L.next_gipa(inst, name) : NULL;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL q1_NegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface * v)
{
	if (v->loaderLayerInterfaceVersion > 2)
		v->loaderLayerInterfaceVersion = 2;
	v->pfnGetInstanceProcAddr = q1_GetInstanceProcAddr;
	v->pfnGetDeviceProcAddr = q1_GetDeviceProcAddr;
	v->pfnGetPhysicalDeviceProcAddr = NULL;
	return VK_SUCCESS;
}
