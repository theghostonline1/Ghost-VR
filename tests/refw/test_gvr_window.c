/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Our REFramework plugin (pc/refw/gvr_window.c) under Wine with a real D3D12 swap chain, played the way REFramework
 * plays it (chat w27): its Present callback once a frame before the Present, is_drawing_ui, the renderer data. A
 * stand-in wineopenxr.dll answers gvrWindow as PS5XR would. Checks: the offer every frame and nothing else while the
 * panel is closed; as it opens, REFramework's menu key in the game's window (INSERT, or the one re2_fw_config.txt
 * names) unless REFramework's menu is open already; the picture handed while it is shown is the frame presented last,
 * its top left at 1:1 (wv_crop), in the right colours; closing presses the key only while the menu is open.
 *   test_gvr_window.exe <gvr_window.dll>   (with stub_wineopenxr.dll beside it as wineopenxr.dll) */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "winview_io.h"

static int failed;
#define CHECK(ok, ...) do { if (ok) break; failed++; printf("FAIL " __VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

typedef struct { int major, minor, patch; const char *game_name; } Version;
typedef void (*PresentCb)(void);
typedef struct {
    void *a, *b;
    bool (*on_present)(PresentCb);
    void *c, *d, *e, *f, *g, *h;
    void (*log_error)(const char *, ...);
    void (*log_warn)(const char *, ...);
    void (*log_info)(const char *, ...);
    bool (*is_drawing_ui)(void);
} Functions;
typedef struct { int renderer_type; void *device, *swapchain, *command_queue; } Renderer;
typedef struct { void *module; const Version *version; const Functions *functions; const Renderer *renderer; } Param;

static PresentCb present_cb;
static bool menu_open;
static int keys_down, keys_up;
static wv_io last;
static int calls, pictures, pic_w, pic_h;
static uint8_t picture[WV_MAX_W * WV_MAX_H * 4];
static uint32_t answer_shown;

static bool on_present(PresentCb cb) { present_cb = cb; return true; }
static void log_line(const char *format, ...)
{
    va_list a;
    va_start(a, format);
    vprintf(format, a);
    va_end(a);
    printf("\n");
}
static bool is_drawing_ui(void) { return menu_open; }

static INT32 WINAPI answer(void *arg)
{
    wv_io *io = arg;
    calls++;
    last = *io;
    if (io->px) {
        pictures++, pic_w = io->w, pic_h = io->h;
        for (int y = 0; y < io->h; y++)
            memcpy(picture + (size_t)y * WV_MAX_W * 4, io->px + (size_t)y * io->pitch, (size_t)io->w * 4);
    }
    io->shown = answer_shown, io->button = 0, io->u = io->v = -1, io->wheel = 0; /* no mouse: SendInput would move the Mac's */
    return 0;
}

static LRESULT CALLBACK wnd(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_KEYDOWN && w == VK_INSERT && (l >> 24 & 1))
        keys_down++;
    if (m == WM_KEYUP && w == VK_INSERT)
        keys_up++;
    return DefWindowProcW(h, m, w, l);
}

static void pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE))
        TranslateMessage(&msg), DispatchMessageW(&msg);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_gvr_window.exe gvr_window.dll\n");
        return 2;
    }
    HMODULE stub = LoadLibraryA("wineopenxr.dll");
    void (WINAPI *stub_set)(INT32(WINAPI *)(void *)) = stub ? (void *)GetProcAddress(stub, "stub_set") : NULL;
    HMODULE plugin = LoadLibraryA(argv[1]);
    void (*required)(Version *) = plugin ? (void *)GetProcAddress(plugin, "reframework_plugin_required_version") : NULL;
    bool (*init)(const Param *) = plugin ? (void *)GetProcAddress(plugin, "reframework_plugin_initialize") : NULL;
    if (!stub_set || !required || !init) {
        printf("FAIL loading: stub %p plugin %p\n", (void *)stub, (void *)plugin);
        return 1;
    }
    stub_set(answer);
    Version need = {0};
    required(&need);
    CHECK(need.major == 1 && need.minor == 2 && !need.game_name, "asks plugin API %d.%d", need.major, need.minor);

    /* the game: a window, a D3D12 device, its queue and a flip swap chain of 1920 x 1080 */
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wnd, wc.hInstance = GetModuleHandleW(NULL), wc.lpszClassName = L"game";
    RegisterClassW(&wc);
    HWND window = CreateWindowExW(0, L"game", L"game", WS_POPUP, 0, 0, 1920, 1080, NULL, NULL, wc.hInstance, NULL);
    ID3D12Device *dev = NULL;
    ID3D12CommandQueue *queue = NULL;
    IDXGIFactory2 *factory = NULL;
    IDXGISwapChain1 *chain = NULL;
    D3D12_COMMAND_QUEUE_DESC qd = {D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    DXGI_SWAP_CHAIN_DESC1 sd = {1920, 1080, DXGI_FORMAT_R8G8B8A8_UNORM, FALSE, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, 2,
                                DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_ALPHA_MODE_UNSPECIFIED, 0};
    HRESULT hr = D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&dev);
    if (SUCCEEDED(hr))
        hr = ID3D12Device_CreateCommandQueue(dev, &qd, &IID_ID3D12CommandQueue, (void **)&queue);
    if (SUCCEEDED(hr))
        hr = CreateDXGIFactory1(&IID_IDXGIFactory2, (void **)&factory);
    if (SUCCEEDED(hr))
        hr = IDXGIFactory2_CreateSwapChainForHwnd(factory, (IUnknown *)queue, window, &sd, NULL, NULL, &chain);
    if (FAILED(hr)) {
        printf("SKIP no D3D12 swap chain here (%#lx)\n", (unsigned long)hr);
        return 77;
    }
    IDXGISwapChain3 *c3 = NULL;
    IDXGISwapChain1_QueryInterface(chain, &IID_IDXGISwapChain3, (void **)&c3);
    ID3D12DescriptorHeap *heap = NULL;
    D3D12_DESCRIPTOR_HEAP_DESC hd = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    ID3D12Device_CreateDescriptorHeap(dev, &hd, &IID_ID3D12DescriptorHeap, (void **)&heap);
    const UINT step = ID3D12Device_GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE base;
    base = ID3D12DescriptorHeap_GetCPUDescriptorHandleForHeapStart(heap);
    ID3D12Resource *back[2];
    for (UINT i = 0; i < 2; i++) {
        D3D12_CPU_DESCRIPTOR_HANDLE at = {base.ptr + i * step};
        IDXGISwapChain1_GetBuffer(chain, i, &IID_ID3D12Resource, (void **)&back[i]);
        ID3D12Device_CreateRenderTargetView(dev, back[i], NULL, at);
    }
    ID3D12CommandAllocator *alloc = NULL;
    ID3D12GraphicsCommandList *list = NULL;
    ID3D12Fence *fence = NULL;
    UINT64 fenced = 0;
    HANDLE done = CreateEventW(NULL, FALSE, FALSE, NULL);
    ID3D12Device_CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator, (void **)&alloc);
    ID3D12Device_CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL, &IID_ID3D12GraphicsCommandList, (void **)&list);
    ID3D12GraphicsCommandList_Close(list);
    ID3D12Device_CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&fence);

    /* REFramework: the plugin initialised with its functions and renderer data */
    const Functions fns = {.on_present = on_present, .log_error = log_line, .log_warn = log_line, .log_info = log_line,
                           .is_drawing_ui = is_drawing_ui};
    const Renderer rd = {1, dev, chain, queue};
    const Version ver = {1, 15, 0, "re2"};
    const Param param = {plugin, &ver, &fns, &rd};
    CHECK(init(&param) && present_cb, "initialised, its Present callback given");
    if (!present_cb)
        return 1;

    /* a frame: the back buffer cleared (frame n's colour on the left, its top left 100 x 100 white at 50,50 where
     * REFramework's menu would be), REFramework's callback, the Present */
    for (int frame = 0; frame < 40; frame++) {
        const UINT i = IDXGISwapChain3_GetCurrentBackBufferIndex(c3);
        D3D12_CPU_DESCRIPTOR_HANDLE at = {base.ptr + i * step};
        D3D12_RESOURCE_BARRIER bar = {D3D12_RESOURCE_BARRIER_TYPE_TRANSITION, 0};
        bar.Transition.pResource = back[i], bar.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
        bar.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        const float bg[4] = {(float)(frame % 2) * 0.5f, 0.25f, 0.75f, 1}, white[4] = {1, 1, 1, 1};
        const D3D12_RECT menu = {50, 50, 150, 150};
        ID3D12CommandAllocator_Reset(alloc);
        ID3D12GraphicsCommandList_Reset(list, alloc, NULL);
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &bar);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, at, bg, 0, NULL);
        ID3D12GraphicsCommandList_ClearRenderTargetView(list, at, white, 1, &menu);
        bar.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET, bar.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        ID3D12GraphicsCommandList_ResourceBarrier(list, 1, &bar);
        ID3D12GraphicsCommandList_Close(list);
        ID3D12CommandQueue_ExecuteCommandLists(queue, 1, (ID3D12CommandList *const *)&list);
        if (frame == 5)
            answer_shown = 1; /* the player chose the line */
        if (frame == 25)
            menu_open = true; /* REFramework's menu came up from the key */
        if (frame == 30)
            answer_shown = 0;
        const int keys_before = keys_down;
        present_cb();
        IDXGISwapChain1_Present(chain, 0, 0);
        ID3D12CommandQueue_Signal(queue, fence, ++fenced);
        ID3D12Fence_SetEventOnCompletion(fence, fenced, done);
        WaitForSingleObject(done, 5000);
        pump();
        if (frame < 5)
            CHECK(last.offer == WV_REFRAMEWORK && !last.px && keys_down == 0, "frame %d: offered, nothing else", frame);
        if (frame == 6)
            CHECK(keys_down == 1 && keys_up == 1, "opened with REFramework's menu closed: its key (%d down, %d up)", keys_down, keys_up);
        if (frame == 30)
            CHECK(keys_down == keys_before + 1 && keys_down == 2, "closed with its menu open: its key again (%d)", keys_down);
    }
    CHECK(calls == 40, "gvrWindow once a frame (%d)", calls);
    CHECK(pictures >= 10, "pictures while shown (%d)", pictures);
    CHECK(pic_w == WV_MAX_W && pic_h == WV_MAX_H, "the top left at 1:1: %dx%d", pic_w, pic_h);
    CHECK(!last.px, "closed: no picture handed");
    const uint8_t *in_menu = picture + ((size_t)100 * WV_MAX_W + 100) * 4, *beside = picture + ((size_t)400 * WV_MAX_W + 400) * 4;
    CHECK(in_menu[0] == 255 && in_menu[1] == 255 && in_menu[2] == 255 && in_menu[3] == 255, "the menu's place: %d %d %d %d",
          in_menu[0], in_menu[1], in_menu[2], in_menu[3]);
    CHECK(beside[1] >= 63 && beside[1] <= 65 && beside[2] >= 190 && beside[2] <= 192, "beside it, the game: %d %d %d", beside[0],
          beside[1], beside[2]);
    /* opened again while REFramework's menu is still open: no key; closed again after it was closed: no key */
    keys_down = 0;
    answer_shown = 1, present_cb(), IDXGISwapChain1_Present(chain, 0, 0), pump();
    CHECK(keys_down == 0, "opened with its menu open already: no key (%d)", keys_down);
    menu_open = false;
    answer_shown = 0, present_cb(), IDXGISwapChain1_Present(chain, 0, 0), pump();
    CHECK(keys_down == 0, "closed with its menu closed already: no key (%d)", keys_down);
    printf(failed ? "gvr_window: %d failed\n" : "gvr_window: all passed\n", failed);
    fflush(stdout);
    return failed != 0;
}
