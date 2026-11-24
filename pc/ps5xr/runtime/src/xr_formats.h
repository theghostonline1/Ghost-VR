/* The Vulkan formats PS5XR makes swapchain images in (xrEnumerateSwapchainFormats lists the ones the device
 * can render to). Its own header so tests/pc/test_formats.c can check wineopenxr's DXGI table lands on them. */
#ifndef PS5XR_XR_FORMATS_H
#define PS5XR_XR_FORMATS_H

#include <stdint.h>

static const int64_t kColorFormats[] = {
    VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM,
    /* D3D11 games' own back-buffer formats, which UEVR and REFramework copy
     * into the swapchain; they reach Hmd2 through the scratch blit. */
    VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R16G16B16A16_SFLOAT,
};
static const int64_t kDepthFormats[] = {
    VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_X8_D24_UNORM_PACK32,
    VK_FORMAT_D16_UNORM,
};

#endif
