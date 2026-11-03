/*
 * The calls between wineopenxr.dll (PE) and wineopenxr.prx (Unix). Both
 * sides are x86-64 with 8-byte pointers, so these structures have one
 * layout on both. Bump WXR_ABI with any change.
 */
#ifndef WINEOPENXR_BRIDGE_ABI_H
#define WINEOPENXR_BRIDGE_ABI_H
#include <stdint.h>

#define WXR_ABI 1u

enum wxr_call_id {
    WXR_INIT, WXR_GET_PROC, WXR_CALL, WXR_UNWRAP, WXR_VK_LOADER, WXR_NOW, WXR_LOG, WXR_SHUTDOWN, WXR_CALL_HF,
    WXR_CALL_COUNT
};

struct wxr_init { uint32_t abi, ok; };
struct wxr_get_proc { const char *name; uint64_t fn; };
struct wxr_call { uint64_t fn; uint64_t a[8]; uint64_t ret; };
/* (handle, float): the float travels in xmm0, which WXR_CALL cannot fill. */
struct wxr_call_hf { uint64_t fn, handle; float f; uint32_t pad; uint64_t ret; };
enum { WXR_UNWRAP_MAX = 4 };
struct wxr_unwrap { uint32_t count, pad; uint64_t handle[WXR_UNWRAP_MAX], native[WXR_UNWRAP_MAX]; };
struct wxr_vk_loader { uint64_t instance; uint32_t ok, pad; };
struct wxr_now { int64_t time; };
struct wxr_log { const char *text; };

#endif
