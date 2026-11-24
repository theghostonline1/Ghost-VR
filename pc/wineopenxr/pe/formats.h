/* SPDX-License-Identifier: GPL-3.0-or-later */
/* DXGI swapchain formats a D3D11/D3D12 game may ask for, and the Vulkan format PS5XR makes the images in.
 * Several DXGI formats may share one Vulkan format: the D3D texture over the image keeps the DXGI format
 * the game asked for (CreateTexture2DFromVkImage takes the game's desc), so the game sees its own format.
 * tests/pc/test_formats.c checks every colour format OpenComposite's DX11 compositor can ask for lands on
 * one of PS5XR's swapchain formats (xr_formats.h). */
#ifndef WINEOPENXR_FORMATS_H
#define WINEOPENXR_FORMATS_H

static const struct { DXGI_FORMAT dxgi; VkFormat vk; int depth; } formats[] = {
    {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, VK_FORMAT_R8G8B8A8_SRGB, 0},
    {DXGI_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, 0},
    {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, VK_FORMAT_B8G8R8A8_SRGB, 0},
    /* B8G8R8X8: a D3D11 back buffer's usual format (Thumper 385: OpenComposite `Texture desc format: 88`,
     * then the game's `Cannot create DX texture swap chain: err -26`, -26 being
     * XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED). DXVK makes 88/93 images as B8G8R8A8 with alpha read as one;
     * PS5XR's projection layers ignore alpha unless a blend flag asks for it. */
    {DXGI_FORMAT_B8G8R8X8_UNORM_SRGB, VK_FORMAT_B8G8R8A8_SRGB, 0},
    {DXGI_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, 0},
    {DXGI_FORMAT_B8G8R8X8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, 0},
    {DXGI_FORMAT_R16G16B16A16_FLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, 0},
    {DXGI_FORMAT_R10G10B10A2_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32, 0},
    {DXGI_FORMAT_R32G32B32A32_FLOAT, VK_FORMAT_R32G32B32A32_SFLOAT, 0},
    {DXGI_FORMAT_D32_FLOAT, VK_FORMAT_D32_SFLOAT, 1},
    {DXGI_FORMAT_D16_UNORM, VK_FORMAT_D16_UNORM, 1},
    {DXGI_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT, 1},
    {DXGI_FORMAT_D32_FLOAT_S8X24_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, 1},
};

#endif
