// A game that starts VR and then waits in its own window for the player to choose VR (The Villain Simulator, /gvr 679):
// Unity starts OpenVR before its first scene, and the headset gets no frame until a button of the window's menu is
// clicked. On the PS5 that window is on no screen. One mode each (run_pictures.sh):
//   menu          the game asks for no controllers before VR
//   menu-legacy   it reads the controllers the old way (GetControllerState) all along, its window has several samples
//   menu-actions  its action manifest comes while the window is in the headset
// The device is single-threaded, as a game may make it: nobody else may touch it. The stand-in runtime aims the right
// hand at the button (GVR_STUB_AIM) and pulls its trigger twice (GVR_STUB_PRESS): the first is the click, the second is
// the game's own, in VR. Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n).
#include <windows.h>
#include <d3d11_1.h>
#include <stdio.h>
#include <string>
#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	if (!ok)
		g_fail++;
}
static DWORD WINAPI watchdog(LPVOID)
{
	Sleep(60000);
	printf("CHECK FAIL watchdog: the client hung\nCLIENT FAIL (hang)\n");
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

static const char kManifest[] = R"({
 "default_bindings": [ { "controller_type": "oculus_touch", "binding_url": "menu-touch.json" } ],
 "actions": [ { "name": "/actions/main/in/Fire", "type": "boolean" } ],
 "action_sets": [ { "name": "/actions/main", "usage": "leftright" } ], "localization": [] })";
static const char kTouch[] = R"({ "controller_type": "oculus_touch", "name": "test", "bindings": { "/actions/main": { "sources": [
  { "mode": "button", "path": "/user/hand/right/input/trigger", "inputs": { "click": { "output": "/actions/main/in/Fire" } } } ] } } })";
static std::string write(const char* name, const char* text)
{
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, sizeof(path));
	const std::string at = std::string(path).substr(0, std::string(path).rfind('\\') + 1) + name;
	if (FILE* f = fopen(at.c_str(), "wb")) {
		fputs(text, f);
		fclose(f);
	}
	return at;
}

static const int W = 640, H = 360;
static int g_moves, g_downs, g_ups;
static POINT g_at, g_up;
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
	const POINT at = { (short)LOWORD(lp), (short)HIWORD(lp) };
	if (m == WM_MOUSEMOVE)
		g_moves++;
	else if (m == WM_LBUTTONDOWN)
		g_downs++, g_at = at;
	else if (m == WM_LBUTTONUP)
		g_ups++, g_up = at;
	return DefWindowProcA(w, m, wp, lp);
}

int main(int argc, char** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);
	const std::string mode = argc > 1 ? argv[1] : "menu";
	const bool legacy = mode == "menu-legacy", actions = mode == "menu-actions";

	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	check(sys && err == vr::VRInitError_None, "VR_Init");
	if (!sys)
		return 1;
	const ULONGLONG start = GetTickCount64();
	const auto since = [&] { return (long)(GetTickCount64() - start); };

	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	ID3D11DeviceContext1* ctx1 = nullptr;
	D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_SINGLETHREADED, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	if (dev)
		ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&ctx1);
	check(ctx1 != nullptr, "the game's device");
	if (!ctx1)
		return 1;

	// On the test machine's screen, but as good as invisible and never active
	WNDCLASSA cls{};
	cls.lpfnWndProc = proc, cls.hInstance = GetModuleHandleA(nullptr), cls.lpszClassName = "gvr menu", cls.hCursor = LoadCursorA(nullptr, (LPCSTR)IDC_ARROW);
	RegisterClassA(&cls);
	HWND hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, "gvr menu", "game", WS_POPUP, 60, 80, W, H, nullptr, nullptr,
	    cls.hInstance, nullptr);
	SetLayeredWindowAttributes(hwnd, 0, 1, LWA_ALPHA);
	ShowWindow(hwnd, SW_SHOWNOACTIVATE);
	IDXGIDevice* dxgi = nullptr;
	IDXGIAdapter* adapter = nullptr;
	IDXGIFactory* factory = nullptr;
	IDXGISwapChain* chain = nullptr;
	DXGI_SWAP_CHAIN_DESC desc{};
	desc.BufferDesc.Width = W, desc.BufferDesc.Height = H;
	desc.BufferDesc.Format = legacy ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = legacy ? 4 : 1;
	desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	desc.BufferCount = 1;
	desc.OutputWindow = hwnd;
	desc.Windowed = TRUE;
	dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
	dxgi->GetAdapter(&adapter);
	adapter->GetParent(__uuidof(IDXGIFactory), (void**)&factory);
	check(SUCCEEDED(factory->CreateSwapChain(dev, &desc, &chain)), "the game's window has a swap chain");
	if (!chain)
		return 1;
	ID3D11Texture2D* back = nullptr;
	ID3D11RenderTargetView* view = nullptr;
	chain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
	dev->CreateRenderTargetView(back, nullptr, &view);

	const auto pump = [&] {
		MSG msg;
		while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE))
			TranslateMessage(&msg), DispatchMessageA(&msg);
		vr::VREvent_t e;
		while (sys->PollNextEvent(&e, sizeof(e))) { }
	};
	const auto menu = [&] { // a quarter each: red, green, blue, grey
		static const float colours[4][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { .5f, .5f, .5f, 1 } };
		for (int q = 0; q < 4; q++) {
			const D3D11_RECT r = { q & 1 ? W / 2 : 0, q & 2 ? H / 2 : 0, q & 1 ? W : W / 2, q & 2 ? H : H / 2 };
			ctx1->ClearView(view, colours[q], &r, 1);
		}
		chain->Present(0, 0);
	};
	vr::VRActionSetHandle_t set = 0;
	vr::VRActionHandle_t fire = 0;
	const auto fired = [&]() -> bool {
		if (actions && fire) {
			vr::VRActiveActionSet_t active{};
			active.ulActionSet = set;
			vr::VRInput()->UpdateActionState(&active, sizeof(active), 1);
			vr::InputDigitalActionData_t data{};
			vr::VRInput()->GetDigitalActionData(fire, &data, sizeof(data), vr::k_ulInvalidInputValueHandle);
			return data.bActive && data.bState;
		}
		const vr::TrackedDeviceIndex_t right = sys->GetTrackedDeviceIndexForControllerRole(vr::TrackedControllerRole_RightHand);
		vr::VRControllerState_t st{};
		return right != vr::k_unTrackedDeviceIndexInvalid && sys->GetControllerState(right, &st, sizeof(st)) && st.rAxis[1].x > .5f;
	};
	char buf[128];

	// The menu: a second of loading with a still window, then it draws and waits for the click
	int drawn = 0;
	bool sees = false;
	while (!g_downs && since() < 20000) {
		pump();
		if (since() > 1000)
			menu(), drawn++;
		if (legacy)
			fired();
		if (actions && !fire && since() > 8000) {
			write("menu-touch.json", kTouch);
			const int set_err = vr::VRInput()->SetActionManifestPath(write("menu-actions.json", kManifest).c_str());
			snprintf(buf, sizeof(buf), "answered %d at %ld ms", set_err, since());
			check(set_err == vr::VRInputError_None, "the game's action manifest, while its window is in the headset", buf);
			vr::VRInput()->GetActionSetHandle("/actions/main", &set);
			vr::VRInput()->GetActionHandle("/actions/main/in/Fire", &fire);
		}
		if (actions && fire)
			sees |= fired();
		Sleep(16);
	}
	snprintf(buf, sizeof(buf), "%d at %ld,%ld after %ld ms, %d moves, %d pictures", g_downs, g_at.x, g_at.y, since(), g_moves, drawn);
	check(g_downs == 1 && abs(g_at.x - W * 7 / 10) <= 4 && abs(g_at.y - H * 3 / 10) <= 4, "the click on the menu's button arrives", buf);
	printf("CHOSEN %ld\n", since());

	// VR: the game's frames, its window goes on as a monitor picture
	ID3D11Texture2D* eye[2];
	ID3D11RenderTargetView* rtv[2];
	for (int i = 0; i < 2; i++) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = d.Height = 512;
		d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = 1;
		d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		dev->CreateTexture2D(&d, nullptr, &eye[i]);
		dev->CreateRenderTargetView(eye[i], nullptr, &rtv[i]);
	}
	int n = 0, pulls = 0, errors = 0;
	bool was = true;
	const long vr_from = since();
	while (since() - vr_from < 7000 && (n < 150 || (g_downs && !pulls))) {
		static const float red[4] = { 1, 0, 0, 1 }, green[4] = { 0, 1, 0, 1 };
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		pump();
		const bool now = fired();
		if (n > 45) // the click's own pull may still be on in the first of them
			pulls += now && !was;
		was = now;
		for (int i = 0; i < 2; i++) {
			ctx->ClearRenderTargetView(rtv[i], i ? green : red);
			vr::Texture_t tex = { eye[i], vr::TextureType_DirectX, vr::ColorSpace_Auto };
			errors += vr::VRCompositor()->Submit(i ? vr::Eye_Right : vr::Eye_Left, &tex) != vr::VRCompositorError_None;
		}
		menu();
		n++;
	}
	snprintf(buf, sizeof(buf), "%d frames, %d refused", n, errors);
	check(n >= 150 && !errors, "VR frames after it", buf);
	snprintf(buf, sizeof(buf), "%d", pulls);
	check(pulls == 1, "the game's own read of the trigger works in VR", buf);
	if (actions) // a legacy read is blank until the first frame, by design (BaseSystem::GetControllerState)
		check(sees, "and did while its window was in the headset");
	snprintf(buf, sizeof(buf), "%d down, %d up at %ld,%ld", g_downs, g_ups, g_up.x, g_up.y);
	check(g_downs == 1 && g_ups == 1, "the button was let go, and VR's triggers click nothing in the window", buf);
	vr::VR_Shutdown();
	view->Release(), back->Release(), chain->Release(), factory->Release(), adapter->Release(), dxgi->Release();
	DestroyWindow(hwnd);
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	return g_fail ? 1 : 0;
}
