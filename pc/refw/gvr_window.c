/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gvr_window.dll: a REFramework plugin (reframework/plugins, every REFramework game Ghost VR installs) that brings
 * REFramework's menu into the headset (core/winview.h, chat w27: RE2 Remake had no way to open it there).
 *
 * Under OpenXR REFramework has no menu in the headset: its overlay on the left palm is OpenVR's alone
 * (OverlayComponent::update_input/update_overlay return unless the runtime is OpenVR), its frames carry the eyes only
 * (OpenXR::end_frame: one projection layer), and its menu is drawn into the game's window after the eyes were copied
 * from it (REFramework::on_frame_d3d12: m_mods->on_present, then ImGui). Here that window is on no screen
 * (MESA_VK_WSI_HEADLESS_SWAPCHAIN). So, once a frame (REFramework's on_present, on the render thread):
 *  - it offers the window to PS5XR through wineopenxr.dll's gvrWindow (wv_io), which gives Ghost VR's menu in the
 *    headset the line "REFramework's menu" (page More);
 *  - as the panel opens it presses REFramework's menu key in the game's window unless REFramework's menu is already
 *    open (is_drawing_ui), and as it closes again unless it is closed already (REFramework::on_message toggles on
 *    WM_KEYDOWN of REFrameworkConfig_MenuKey_V2, INSERT by default);
 *  - while it is shown it copies the frame presented last (everything drawn in it, the menu too) on the swap chain's
 *    queue into a readback buffer, the part winview_io.h's wv_crop says, and hands it as RGBA8 a frame later;
 *  - it turns the pointer, trigger and stick PS5XR answers into the mouse (SendInput, as OpenComposite's window view).
 * Its lines go to REFramework's log. Plugin API 1.2 (2022-04-30, is_drawing_ui) or later; D3D12 games only.
 * The structures below are REFramework's include/reframework/API.h (MIT), as far as this plugin reads them. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "winview_io.h"

/* -- REFramework's plugin API (API.h) ---------------------------------------------------------------------------- */
typedef struct { int major, minor, patch; const char *game_name; } REFrameworkPluginVersion;
typedef void (*REFOnPresentCb)(void);
typedef struct {
    void *on_lua_state_created, *on_lua_state_destroyed;
    bool (*on_present)(REFOnPresentCb);
    void *on_pre_application_entry, *on_post_application_entry, *lock_lua, *unlock_lua, *on_device_reset, *on_message;
    void (*log_error)(const char *format, ...);
    void (*log_warn)(const char *format, ...);
    void (*log_info)(const char *format, ...);
    bool (*is_drawing_ui)(void); /* 1.2 */
} REFrameworkPluginFunctions;
typedef struct { int renderer_type; void *device, *swapchain, *command_queue; } REFrameworkRendererData;
typedef struct {
    void *reframework_module;
    const REFrameworkPluginVersion *version;
    const REFrameworkPluginFunctions *functions;
    const REFrameworkRendererData *renderer_data;
} REFrameworkPluginInitializeParam;
#define REFRAMEWORK_RENDERER_D3D12 1

/* -- state -------------------------------------------------------------------------------------------------------- */
typedef INT32(WINAPI *gvr_window_fn)(void *);
static const REFrameworkPluginFunctions *ref;
static const REFrameworkRendererData *rd;
static gvr_window_fn gvr_window;
static int off;          /* nothing more to do: an older PS5XR, or not D3D12 */
static UINT menu_key = VK_INSERT;
static int shown;
/* the copy */
static ID3D12CommandQueue *queue;
static ID3D12Device *dev;
static ID3D12CommandAllocator *alloc;
static ID3D12GraphicsCommandList *list;
static ID3D12Resource *rb;
static ID3D12Fence *fence;
static UINT64 fence_at, rb_size;
static BOOL pending, fresh, said_format, broken;
static D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot;
static UINT bw, bh;
static DXGI_FORMAT dxgi;
static int fmt;
static wv_box crop;
static HWND hwnd;
static uint8_t px[WV_MAX_W * WV_MAX_H * 4];
static int pw, ph;
/* the mouse */
static BOOL button;
static LONG mx = -1, my = -1;

#define LOG(...) do { if (ref && ref->log_info) ref->log_info("[gvr_window] " __VA_ARGS__); } while (0)

static int format_of(DXGI_FORMAT f)
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return WV_FMT_RGBA8;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM:
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return WV_FMT_BGRA8;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return WV_FMT_RGB10A2;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return WV_FMT_RGBA16F;
    default: return WV_FMT_NONE;
    }
}

/* REFrameworkConfig_MenuKey_V2 in re2_fw_config.txt (REFramework's own name for its settings, in every game) */
static void read_menu_key(void)
{
    WCHAR path[MAX_PATH], *cut;
    FILE *f;
    if (!GetModuleFileNameW(NULL, path, MAX_PATH) || !(cut = wcsrchr(path, L'\\')) || cut - path + 20 >= MAX_PATH)
        return;
    wcscpy(cut + 1, L"re2_fw_config.txt");
    if (!(f = _wfopen(path, L"rb")))
        return;
    char line[256];
    static const char key[] = "REFrameworkConfig_MenuKey_V2=";
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, sizeof key - 1)) {
            const int k = atoi(line + sizeof key - 1);
            if (k > 0 && k < 255)
                menu_key = (UINT)k;
        }
    fclose(f);
}

static void copy_free(void)
{
    if (pending && fence) {
        HANDLE done = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (done && SUCCEEDED(ID3D12Fence_SetEventOnCompletion(fence, fence_at, done)))
            WaitForSingleObject(done, 1000);
        if (done)
            CloseHandle(done);
    }
    if (list) ID3D12GraphicsCommandList_Release(list);
    if (alloc) ID3D12CommandAllocator_Release(alloc);
    if (rb) ID3D12Resource_Release(rb);
    if (fence) ID3D12Fence_Release(fence);
    if (dev) ID3D12Device_Release(dev);
    list = NULL, alloc = NULL, rb = NULL, fence = NULL, dev = NULL;
    pending = FALSE, fence_at = 0, broken = FALSE;
}

/* The copy's objects for this queue, size and format. */
static BOOL copy_ready(ID3D12CommandQueue *q, const DXGI_SWAP_CHAIN_DESC *d)
{
    const UINT w = d->BufferDesc.Width, h = d->BufferDesc.Height;
    const int f = format_of(d->BufferDesc.Format);
    if (!f) {
        if (!said_format)
            LOG("the game presents in DXGI format %d, which isn't read here: no picture of its window", d->BufferDesc.Format);
        said_format = TRUE;
        return FALSE;
    }
    if (queue == q && bw == w && bh == h && dxgi == d->BufferDesc.Format)
        return list && !broken;
    copy_free();
    queue = q, bw = w, bh = h, dxgi = d->BufferDesc.Format, fmt = f;
    crop = wv_crop(WV_REFRAMEWORK, (int)w, (int)h);
    wv_out_size(crop, &pw, &ph);
    D3D12_RESOURCE_DESC part = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, (UINT64)crop.w, (UINT)crop.h, 1, 1,
                                d->BufferDesc.Format, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
    D3D12_HEAP_PROPERTIES heap = {D3D12_HEAP_TYPE_READBACK, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 1, 1};
    if (FAILED(ID3D12CommandQueue_GetDevice(q, &IID_ID3D12Device, (void **)&dev)))
        goto fail;
    ID3D12Device_GetCopyableFootprints(dev, &part, 0, 1, 0, &foot, NULL, NULL, &rb_size);
    D3D12_RESOURCE_DESC buf = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, rb_size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0},
                               D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    if (!rb_size ||
        FAILED(ID3D12Device_CreateCommittedResource(dev, &heap, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_COPY_DEST, NULL,
                                                    &IID_ID3D12Resource, (void **)&rb)) ||
        FAILED(ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                                   (void **)&alloc)) ||
        FAILED(ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL, &IID_ID3D12GraphicsCommandList,
                                              (void **)&list)) ||
        FAILED(ID3D12GraphicsCommandList_Close(list)) ||
        FAILED(ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence)))
        goto fail;
    LOG("the window %ux%u, DXGI format %d; shown: %d,%d %dx%d as %dx%d", w, h, d->BufferDesc.Format, crop.x, crop.y, crop.w,
        crop.h, pw, ph);
    return TRUE;
fail:
    LOG("no copy of the window's picture (%ux%u, DXGI format %d)", w, h, d->BufferDesc.Format);
    copy_free();
    broken = TRUE; /* not tried again for this queue and size */
    return FALSE;
}

/* The copy done: its picture for the next gvrWindow. */
static void copy_take(void)
{
    D3D12_RANGE all = {0, (SIZE_T)rb_size}, none = {0, 0};
    uint8_t *p = NULL;
    if (FAILED(ID3D12Resource_Map(rb, 0, &all, (void **)&p)) || !p)
        return;
    const wv_box at = {0, 0, crop.w, crop.h};
    fresh = wv_convert(p + foot.Offset, (int)foot.Footprint.RowPitch, fmt, at, px, pw, ph);
    ID3D12Resource_Unmap(rb, 0, &none);
}

/* Before this frame's Present: the frame presented last (its back buffer stays as it was until the game draws in it
 * again, after this copy on the same queue) into the readback buffer. */
static void copy_last(IDXGISwapChain *chain)
{
    DXGI_SWAP_CHAIN_DESC d;
    IDXGISwapChain3 *c3 = NULL;
    ID3D12Resource *back = NULL;
    ID3D12CommandQueue *q = rd->command_queue;
    if (FAILED(IDXGISwapChain_GetDesc(chain, &d)) || !q || d.BufferCount < 1)
        return;
    hwnd = d.OutputWindow;
    if (!copy_ready(q, &d))
        return;
    if (pending && ID3D12Fence_GetCompletedValue(fence) >= fence_at)
        copy_take(), pending = FALSE;
    if (pending || FAILED(IDXGISwapChain_QueryInterface(chain, &IID_IDXGISwapChain3, (void **)&c3)))
        return;
    const UINT last = (IDXGISwapChain3_GetCurrentBackBufferIndex(c3) + d.BufferCount - 1) % d.BufferCount;
    IDXGISwapChain3_Release(c3);
    if (FAILED(IDXGISwapChain_GetBuffer(chain, last, &IID_ID3D12Resource, (void **)&back)))
        return;
    D3D12_RESOURCE_BARRIER bar;
    memset(&bar, 0, sizeof bar);
    bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    bar.Transition.pResource = back;
    bar.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    D3D12_TEXTURE_COPY_LOCATION dst, src;
    memset(&dst, 0, sizeof dst), memset(&src, 0, sizeof src);
    dst.pResource = rb, dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, dst.PlacedFootprint = foot;
    src.pResource = back, src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, src.SubresourceIndex = 0;
    const D3D12_BOX box = {(UINT)crop.x, (UINT)crop.y, 0, (UINT)(crop.x + crop.w), (UINT)(crop.y + crop.h), 1};
    if (SUCCEEDED(ID3D12CommandAllocator_Reset(alloc)) && SUCCEEDED(ID3D12GraphicsCommandList_Reset(list, alloc, NULL))) {
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &bar);
        ID3D12GraphicsCommandList_CopyTextureRegion(list, &dst, 0, 0, 0, &src, &box);
        bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
        bar.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &bar);
        if (SUCCEEDED(ID3D12GraphicsCommandList_Close(list))) {
            ID3D12CommandQueue_ExecuteCommandLists(q, 1, (ID3D12CommandList *const *)&list);
            if (SUCCEEDED(ID3D12CommandQueue_Signal(q, fence, fence_at + 1)))
                fence_at++, pending = TRUE;
        }
    }
    ID3D12Resource_Release(back);
}

/* REFramework's menu key, pressed and let go in the game's window */
static void press_menu_key(void)
{
    const UINT scan = MapVirtualKeyW(menu_key, MAPVK_VK_TO_VSC);
    const LPARAM ext = menu_key == VK_INSERT || menu_key == VK_DELETE || (menu_key >= VK_PRIOR && menu_key <= VK_DOWN) ? 1 << 24 : 0;
    const LPARAM down = 1 | (LPARAM)scan << 16 | ext, up = down | (LPARAM)1 << 30 | (LPARAM)1 << 31;
    if (!hwnd) {
        LOG("no window for REFramework's menu key");
        return;
    }
    PostMessageW(hwnd, WM_KEYDOWN, menu_key, down);
    PostMessageW(hwnd, WM_KEYUP, menu_key, up);
}

static void mouse_send(DWORD flags, LONG x, LONG y, DWORD data)
{
    INPUT in;
    memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dx = x, in.mi.dy = y, in.mi.mouseData = data, in.mi.dwFlags = flags;
    SendInput(1, &in, sizeof in);
}

/* PS5XR's pointer (on the picture), button and wheel as the mouse in the game's window */
static void mouse(const wv_io *io)
{
    RECT client;
    if (!hwnd || !GetClientRect(hwnd, &client) || client.right <= 0 || client.bottom <= 0 || !bw || !bh)
        return;
    DWORD flags = 0;
    LONG dx = 0, dy = 0;
    if (io->u >= 0 && io->v >= 0) {
        const float x = (float)crop.x + io->u * (float)crop.w, y = (float)crop.y + io->v * (float)crop.h;
        POINT at = {(LONG)(x * (float)client.right / (float)bw), (LONG)(y * (float)client.bottom / (float)bh)};
        if (at.x >= client.right) at.x = client.right - 1;
        if (at.y >= client.bottom) at.y = client.bottom - 1;
        ClientToScreen(hwnd, &at);
        if (at.x != mx || at.y != my) {
            const LONG left = GetSystemMetrics(SM_XVIRTUALSCREEN), top = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const LONG wide = max(GetSystemMetrics(SM_CXVIRTUALSCREEN), 1), high = max(GetSystemMetrics(SM_CYVIRTUALSCREEN), 1);
            /* 65536 is the whole desktop; rounded up, for Windows cuts the pixel off */
            dx = (LONG)(((LONGLONG)(at.x - left) * 65536 + wide - 1) / wide);
            dy = (LONG)(((LONGLONG)(at.y - top) * 65536 + high - 1) / high);
            flags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
            mx = at.x, my = at.y;
        }
    }
    if (!io->button != !button && (!io->button || mx >= 0)) /* a press only once the pointer was on the window */
        flags |= io->button ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP, button = io->button != 0;
    if (flags)
        mouse_send(flags, dx, dy, 0);
    if (io->wheel)
        mouse_send(MOUSEEVENTF_WHEEL, 0, 0, (DWORD)(io->wheel * WHEEL_DELTA));
}

static void on_present(void)
{
    wv_io io;
    if (off || !rd || !rd->swapchain)
        return;
    if (!gvr_window) { /* wineopenxr.dll comes with VR */
        HMODULE m = GetModuleHandleW(L"wineopenxr.dll");
        if (!m)
            return;
        if (!(gvr_window = (gvr_window_fn)(void *)GetProcAddress(m, "gvrWindow"))) {
            LOG("this wineopenxr.dll has no gvrWindow: REFramework's menu stays in the window");
            off = 1;
            return;
        }
        read_menu_key();
        LOG("REFramework's menu can be shown in the headset (Ghost VR's menu, page More), menu key %u", menu_key);
    }
    memset(&io, 0, sizeof io);
    io.size = sizeof io, io.offer = WV_REFRAMEWORK;
    if (fresh)
        io.px = px, io.w = pw, io.h = ph, io.pitch = pw * 4, fresh = FALSE;
    if (gvr_window(&io) < 0) {
        LOG("this PS5XR has no gvrWindow: REFramework's menu stays in the window");
        off = 1;
        return;
    }
    if (!hwnd) {
        DXGI_SWAP_CHAIN_DESC d;
        if (SUCCEEDED(IDXGISwapChain_GetDesc((IDXGISwapChain *)rd->swapchain, &d)))
            hwnd = d.OutputWindow;
    }
    if ((io.shown != 0) != shown) {
        shown = io.shown != 0;
        const bool open = ref->is_drawing_ui();
        if (open != shown) /* REFramework's menu with the panel: open as it opens, closed as it closes */
            press_menu_key();
        if (!shown && button)
            mouse_send(MOUSEEVENTF_LEFTUP, 0, 0, 0), button = FALSE;
        mx = my = -1;
        LOG("%s (its menu was %s)", shown ? "shown in the headset" : "back to the game", open ? "open" : "closed");
    }
    if (shown) {
        copy_last((IDXGISwapChain *)rd->swapchain);
        mouse(&io);
    }
}

__declspec(dllexport) void reframework_plugin_required_version(REFrameworkPluginVersion *version)
{
    version->major = 1, version->minor = 2, version->patch = 0, version->game_name = NULL;
}

__declspec(dllexport) bool reframework_plugin_initialize(const REFrameworkPluginInitializeParam *param)
{
    ref = param->functions, rd = param->renderer_data;
    if (!rd || rd->renderer_type != REFRAMEWORK_RENDERER_D3D12) {
        LOG("not a D3D12 game: REFramework's menu stays in the window");
        return true;
    }
    ref->on_present(on_present);
    return true;
}
