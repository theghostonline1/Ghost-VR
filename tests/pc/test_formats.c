/* Every colour format OpenComposite's DX11 compositor can ask xrCreateSwapchain for must reach one of PS5XR's
 * swapchain formats through wineopenxr's DXGI table, or the game gets XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED (-26):
 * Thumper 385 `Cannot create DX texture swap chain: err -26` on `Texture desc format: 88`.
 *
 * OpenComposite (DX11Compositor::GetFormatInfo + CheckCreateSwapChain, OpenOVR/Compositor/dx11compositor.cpp)
 * turns the game's texture format into its family's linear or sRGB member and asks for that. The families it
 * knows that PS5XR can show are listed below; a family whose members PS5XR can't take at all is reported, not
 * failed, so the test says what else would need PS5XR work.
 *
 *   cc -DCOM_NO_WINDOWS_H -I<mingw include> -I<Vulkan-Headers> test_formats.c   (tests/run.sh) */
#include <dxgiformat.h>
#include <stdio.h>
#include <vulkan/vulkan_core.h>

#include "../../pc/wineopenxr/pe/formats.h"
#include "../../pc/ps5xr/runtime/src/xr_formats.h"

#define N(a) (sizeof(a) / sizeof *(a))

static int ps5xr_takes(VkFormat vk, int depth)
{
    const int64_t *list = depth ? kDepthFormats : kColorFormats;
    size_t n = depth ? N(kDepthFormats) : N(kColorFormats);
    for (size_t i = 0; i < n; i++)
        if (list[i] == vk)
            return 1;
    return 0;
}

static int mapped(DXGI_FORMAT d, VkFormat *vk, int *depth)
{
    for (size_t f = 0; f < N(formats); f++)
        if (formats[f].dxgi == d) {
            *vk = formats[f].vk;
            *depth = formats[f].depth;
            return 1;
        }
    return 0;
}

int main(void)
{
    /* What OpenComposite asks for: each family's linear and sRGB member (DXGI_FORMAT_UNKNOWN: it has none) */
    static const struct { const char *family; DXGI_FORMAT linear, srgb; int required; } oc[] = {
        {"R8G8B8A8", DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 1},
        {"B8G8R8A8", DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, 1},
        {"B8G8R8X8", DXGI_FORMAT_B8G8R8X8_UNORM, DXGI_FORMAT_B8G8R8X8_UNORM_SRGB, 1},
        {"R10G10B10A2", DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_UNKNOWN, 1},
        /* PS5XR has no swapchain format for these yet: listed so the gap stays visible */
        {"R16G16B16A16 (unorm)", DXGI_FORMAT_R16G16B16A16_UNORM, DXGI_FORMAT_UNKNOWN, 0},
        {"B5G6R5", DXGI_FORMAT_B5G6R5_UNORM, DXGI_FORMAT_UNKNOWN, 0},
        {"B5G5R5A1", DXGI_FORMAT_B5G5R5A1_UNORM, DXGI_FORMAT_UNKNOWN, 0},
        {"R10G10B10_XR_BIAS_A2", DXGI_FORMAT_R10G10B10_XR_BIAS_A2_UNORM, DXGI_FORMAT_UNKNOWN, 0},
        {"B4G4R4A4", DXGI_FORMAT_B4G4R4A4_UNORM, DXGI_FORMAT_UNKNOWN, 0},
        {"BC1", DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC1_UNORM_SRGB, 0},
    };
    int fail = 0, checked = 0;
    for (size_t i = 0; i < N(oc); i++)
        for (int s = 0; s < 2; s++) {
            DXGI_FORMAT d = s ? oc[i].srgb : oc[i].linear;
            VkFormat vk;
            int depth, ok;
            if (d == DXGI_FORMAT_UNKNOWN)
                continue;
            ok = mapped(d, &vk, &depth) && !depth && ps5xr_takes(vk, 0);
            if (oc[i].required) {
                checked++;
                if (!ok) {
                    printf("FAIL %s %s (DXGI %d): no PS5XR swapchain format through wineopenxr\n", oc[i].family,
                           s ? "srgb" : "linear", (int)d);
                    fail = 1;
                }
            } else if (ok) {
                printf("FAIL %s is listed as not shown by PS5XR but it maps: move it to the required list\n",
                       oc[i].family);
                fail = 1;
            }
        }
    /* every entry of wineopenxr's table is something PS5XR can make, or the game gets -26 from PS5XR instead.
     * Known gap: R32G32B32A32_FLOAT (no game report asks for it; OpenComposite never does) */
    for (size_t f = 0; f < N(formats); f++)
        if (!ps5xr_takes(formats[f].vk, formats[f].depth) && formats[f].dxgi != DXGI_FORMAT_R32G32B32A32_FLOAT) {
            printf("FAIL wineopenxr maps DXGI %d to Vulkan %d, which PS5XR doesn't make\n", (int)formats[f].dxgi,
                   (int)formats[f].vk);
            fail = 1;
        }
    if (!fail)
        printf("formats: %d OpenComposite colour formats reach PS5XR (B8G8R8X8 included); 6 families need PS5XR work\n",
               checked);
    return fail;
}
