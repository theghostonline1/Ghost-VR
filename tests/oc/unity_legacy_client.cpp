// A Unity OpenVR game with legacy input, as the console reports show them (Takagi-san 352/353/377/378, VRacer
// 340/365, Space Channel 5 366, Apollo 11 406, Katana X 356): the render thread runs WaitGetPoses / Submit /
// PostPresentHandoff, the main thread polls IVRSystem::GetControllerState every Update. OpenComposite's first
// GetControllerState after a frame loads its empty manifest and restarts the OpenXR session (MaybeRestartForInputs)
// from the main thread while the render thread is inside Submit. On the console opencomposite.log ends at
// `Restarting session for inputs...` (no `Session restart successful!`) and 1.0.8's probe says `Submit 8 calls,
// inside one for 15.6 s`: frames stop for good.
//
// Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n). A watchdog ends a hung run so the test reports it.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <stdlib.h>
#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	if (!ok)
		g_fail++;
}

struct Render {
	vr::IVRCompositor* comp;
	ID3D11DeviceContext* ctx;
	ID3D11RenderTargetView* rtv[2];
	ID3D11Texture2D* eyes[2];
	volatile LONG frames, stop;
};

static DWORD WINAPI render_thread(LPVOID p)
{
	auto* r = (Render*)p;
	const float colours[2][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 } };
	while (!r->stop) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		r->comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		for (int i = 0; i < 2; i++) {
			r->ctx->ClearRenderTargetView(r->rtv[i], colours[i]);
			vr::Texture_t tex = { r->eyes[i], vr::TextureType_DirectX, vr::ColorSpace_Gamma };
			r->comp->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, &tex);
		}
		r->comp->PostPresentHandoff();
		InterlockedIncrement(&r->frames);
	}
	return 0;
}

static DWORD WINAPI watchdog(LPVOID p)
{
	Sleep((DWORD)(uintptr_t)p);
	printf("CHECK FAIL watchdog: the client hung (frames stopped)\nCLIENT FAIL (hang)\n");
	fflush(stdout);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

int main()
{
	char buf[256];
	setvbuf(stdout, nullptr, _IONBF, 0);
	CreateThread(nullptr, 0, watchdog, (LPVOID)(uintptr_t)60000, 0, nullptr);

	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	printf("SDK header: %s, %s (Unity, legacy input, two threads)\n", vr::IVRSystem_Version, vr::IVRCompositor_Version);
	check(sys && err == vr::VRInitError_None, "VR_Init");
	if (!sys) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);

	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	check(SUCCEEDED(hr), "D3D11CreateDevice");
	if (FAILED(hr)) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	Render r{};
	r.comp = vr::VRCompositor();
	r.ctx = ctx;
	for (int i = 0; i < 2; i++) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = w;
		d.Height = h;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		dev->CreateTexture2D(&d, nullptr, &r.eyes[i]);
		dev->CreateRenderTargetView(r.eyes[i], nullptr, &r.rtv[i]);
	}
	HANDLE th = CreateThread(nullptr, 0, render_thread, &r, 0, nullptr);

	// Unity's main thread: Update polls the controllers each frame, from the first frame on. Wait for a few frames
	// first (OpenComposite only loads the empty manifest once a frame has been submitted).
	while (r.frames < 4)
		Sleep(1);
	const LONG before = r.frames;
	int polls = 0;
	const DWORD start = GetTickCount();
	while (GetTickCount() - start < 4000) {
		for (vr::TrackedDeviceIndex_t d = 1; d < 3; d++) {
			vr::VRControllerState_t st{};
			sys->GetControllerState(d, &st, sizeof(st));
			polls++;
		}
		Sleep(polls % 7 == 0 ? 0 : 1); // Unity's Update runs as fast as frames come; vary the phase against Submit
	}
	// Frames must keep coming after the restart: the render thread was never left stuck in Submit
	const LONG mid = r.frames;
	Sleep(1500);
	const LONG after = r.frames;
	snprintf(buf, sizeof(buf), "%d polls; frames %ld before the polls, %ld after 4 s of polls, %ld 1.5 s later", polls,
	    (long)before, (long)mid, (long)after);
	check(after > mid && mid > before + 10, "frames keep coming while the main thread polls controllers (input restart)", buf);

	r.stop = 1;
	WaitForSingleObject(th, 10000);
	CloseHandle(th);
	vr::VR_Shutdown();
	check(true, "VR_Shutdown returned");
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	return g_fail ? 1 : 0;
}
