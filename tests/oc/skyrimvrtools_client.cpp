// Skyrim VR Tools' own skyrimvrtools.dll in a stand-in of Skyrim VR with SKSEVR (a player's report: it crashed the game at
// the start, so the mods that need it couldn't be used). The mod puts itself between the game and openvr_api.dll by
// changing the game's import of VR_GetGenericInterface, then reads both controllers inside every WaitGetPoses, from the
// first one on, when no controller is there yet: GetTrackedDeviceIndexForControllerRole says -1, GetControllerState(-1)
// has to say no, or it reads its table at -1.
//
// Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n). Run by run_skyrimvrtools.sh; nothing of the mod is in this repo.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	if (!ok)
		g_fail++;
}

// What SKSEVR hands a plugin (skse64/PluginAPI.h)
struct PluginInfo { UINT32 infoVersion; const char* name; UINT32 version; };
struct Registers { UINT32 version; bool (*Register)(void*); };
struct Scaleform { UINT32 version; bool (*Register)(const char*, void*); };
struct Messaging { UINT32 version; bool (*RegisterListener)(UINT32, const char*, void*); bool (*Dispatch)(UINT32, UINT32, void*, UINT32, const char*); };
struct Skse { UINT32 skseVersion, runtimeVersion, editorVersion, isEditor; void* (*QueryInterface)(UINT32); UINT32 (*GetPluginHandle)(); UINT32 (*GetReleaseIndex)(); const PluginInfo* (*GetPluginInfo)(const char*); };
static Registers g_papyrus = { 1, [](void*) { return true; } };
static Scaleform g_scaleform = { 2, [](const char*, void*) { return true; } };
static Messaging g_messaging = { 1, [](UINT32, const char*, void*) { return true; }, [](UINT32, UINT32, void*, UINT32, const char*) { return true; } };
static void* query(UINT32 id) { return id == 1 ? (void*)&g_scaleform : id == 2 ? (void*)&g_papyrus : id == 5 ? (void*)&g_messaging : nullptr; }

// What the mod gives the mods that need it (src/api/VRHookAPI.h)
typedef bool (*ControllerCB)(vr::TrackedDeviceIndex_t, const vr::VRControllerState_t*, uint32_t, vr::VRControllerState_t*);
typedef vr::EVRCompositorError (*PosesCB)(vr::TrackedDevicePose_t*, uint32_t, vr::TrackedDevicePose_t*, uint32_t);
struct HookManager {
	virtual bool IsInitialized() = 0;
	virtual void RegisterControllerStateCB(ControllerCB) = 0;
	virtual void RegisterGetPosesCB(PosesCB) = 0;
	virtual void UnregisterControllerStateCB(ControllerCB) = 0;
	virtual void UnregisterGetPosesCB(PosesCB) = 0;
	virtual vr::IVRSystem* GetVRSystem() const = 0;
	virtual vr::IVRCompositor* GetVRCompositor() const = 0;
};
static int g_states[2], g_poses, g_pressed;
static bool g_block;
static bool on_state(vr::TrackedDeviceIndex_t device, const vr::VRControllerState_t* state, uint32_t, vr::VRControllerState_t* out)
{
	if (device == 1 || device == 2)
		g_states[device - 1]++;
	if (state->ulButtonPressed)
		g_pressed++;
	if (g_block)
		out->ulButtonPressed = 0;
	return true;
}
static vr::EVRCompositorError on_poses(vr::TrackedDevicePose_t*, uint32_t, vr::TrackedDevicePose_t*, uint32_t)
{
	g_poses++;
	return vr::VRCompositorError_None;
}

// SkyrimVR.exe's own code and data, which the mod calls while it loads: at the game's addresses (image base 0x140000000,
// run_skyrimvrtools.sh), every function answers 0 and all data is empty.
static char g_image[64 << 20];
static void put_game()
{
	char *from = g_image, *code_end = (char*)GetModuleHandleA(nullptr) + 0x1600000;
	DWORD old;
	VirtualProtect(g_image, code_end - g_image, PAGE_EXECUTE_READWRITE, &old);
	for (from += -(intptr_t)from & 3; from + 4 <= code_end; from += 4)
		memcpy(from, "\x31\xc0\xc3\x90", 4); // xor eax, eax; ret
}

static const char* g_where = "the start";
static LONG WINAPI crashed(EXCEPTION_POINTERS* e)
{
	char* at = (char*)e->ExceptionRecord->ExceptionAddress;
	HMODULE module = nullptr;
	char name[MAX_PATH] = "?";
	if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, at, &module))
		GetModuleFileNameA(module, name, MAX_PATH);
	const char* base = strrchr(name, '\\');
	printf("CHECK FAIL crash 0x%lx in %s+0x%llX during %s, reading %p\nCLIENT FAIL (crash)\n", e->ExceptionRecord->ExceptionCode,
	    base ? base + 1 : name, (unsigned long long)(at - (char*)module), g_where,
	    e->ExceptionRecord->NumberParameters > 1 ? (void*)e->ExceptionRecord->ExceptionInformation[1] : nullptr);
	TerminateProcess(GetCurrentProcess(), 4);
	return 0;
}
static DWORD WINAPI watchdog(LPVOID)
{
	Sleep(60000);
	printf("CHECK FAIL the client hung in %s\nCLIENT FAIL (hang)\n", g_where);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

int main(int argc, char** argv)
{
	char text[256];
	setvbuf(stdout, nullptr, _IONBF, 0);
	SetUnhandledExceptionFilter(crashed);
	CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);
	printf("SDK header: %s, %s (Skyrim VR, legacy input)\n", vr::IVRSystem_Version, vr::IVRCompositor_Version);

	put_game();
	HMODULE mod = LoadLibraryA("skyrimvrtools.dll");
	snprintf(text, sizeof(text), "error %lu", mod ? 0 : GetLastError());
	check(mod != nullptr, "skyrimvrtools.dll loads", text);
	if (!mod)
		return printf("CLIENT FAIL (%d)\n", g_fail), 1;
	// SKSEVR 2.0.4 and up put a 1 at the end of the version; a mod built before that looks for 0
	Skse skse = { 0x02000120, 0x010400F1, 0, 0, query, [] { return (UINT32)1; }, [] { return (UINT32)60; }, [](const char*) { return (const PluginInfo*)nullptr; } };
	auto ask = (bool (*)(const Skse*, PluginInfo*))GetProcAddress(mod, "SKSEPlugin_Query");
	auto load = (bool (*)(const Skse*))GetProcAddress(mod, "SKSEPlugin_Load");
	PluginInfo info{};
	bool wants = ask(&skse, &info);
	if (!wants) {
		skse.runtimeVersion = 0x010400F0;
		wants = ask(&skse, &info);
	}
	snprintf(text, sizeof(text), "%s version 0x%x", info.name ? info.name : "?", info.version);
	check(wants, "SKSEPlugin_Query", text);
	check(load(&skse), "SKSEPlugin_Load: hooked into the game's OpenVR import");
	auto managers = (HookManager * (*)()) GetProcAddress(mod, "GetVRHookManager");
	HookManager* hooks = managers ? managers() : nullptr;
	check(hooks != nullptr, "GetVRHookManager, what the other mods ask it for");
	if (!hooks)
		return printf("CLIENT FAIL (%d)\n", g_fail), 1;
	hooks->RegisterControllerStateCB(on_state);
	hooks->RegisterGetPosesCB(on_poses);

	g_where = "VR_Init";
	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	vr::IVRCompositor* comp = sys ? vr::VRCompositor() : nullptr;
	check(sys && comp, "VR_Init");
	if (!comp)
		return printf("CLIENT FAIL (%d)\n", g_fail), 1;
	check(hooks->IsInitialized() && (void*)hooks->GetVRSystem() != (void*)sys, "the mod sits between the game and OpenVR");

	vr::VRControllerState_t none{};
	const bool missing = hooks->GetVRSystem()->GetControllerState(vr::k_unTrackedDeviceIndexInvalid, &none, sizeof(none));
	const bool headset = hooks->GetVRSystem()->GetControllerState(vr::k_unTrackedDeviceIndex_Hmd, &none, sizeof(none));
	check(!missing && !headset, "before the first frame, no controller state for a missing hand or the headset");

	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);
	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx)))
		return printf("CHECK FAIL D3D11CreateDevice\nCLIENT FAIL (%d)\n", g_fail + 1), 1;
	ID3D11Texture2D* eyes[2];
	ID3D11RenderTargetView* views[2];
	for (int i = 0; i < 2; i++) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.SampleDesc.Count = 1;
		d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		dev->CreateTexture2D(&d, nullptr, &eyes[i]);
		dev->CreateRenderTargetView(eyes[i], nullptr, &views[i]);
	}

	// As the game runs: the poses first, then the frame, then its own look at both controllers
	const float colours[2][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 } };
	int seen = 0, seen_blocked = 0;
	const DWORD start = GetTickCount();
	for (int frame = 0; frame < 400 && GetTickCount() - start < 40000; frame++) {
		g_block = frame >= 300;
		vr::TrackedDevicePose_t render[vr::k_unMaxTrackedDeviceCount], game[vr::k_unMaxTrackedDeviceCount];
		g_where = frame ? "WaitGetPoses" : "the first WaitGetPoses";
		comp->WaitGetPoses(render, vr::k_unMaxTrackedDeviceCount, game, vr::k_unMaxTrackedDeviceCount);
		g_where = "Submit";
		for (int i = 0; i < 2; i++) {
			ctx->ClearRenderTargetView(views[i], colours[i]);
			vr::Texture_t tex = { eyes[i], vr::TextureType_DirectX, vr::ColorSpace_Gamma };
			comp->Submit(i ? vr::Eye_Right : vr::Eye_Left, &tex);
		}
		comp->PostPresentHandoff();
		g_where = "the game's own GetControllerState";
		vr::VREvent_t event;
		while (sys->PollNextEvent(&event, sizeof(event))) {}
		for (auto role : { vr::TrackedControllerRole_LeftHand, vr::TrackedControllerRole_RightHand }) {
			vr::VRControllerState_t state{};
			const vr::TrackedDeviceIndex_t device = sys->GetTrackedDeviceIndexForControllerRole(role);
			if (device == vr::k_unTrackedDeviceIndexInvalid)
				continue;
			if (sys->GetControllerState(device, &state, sizeof(state)) && state.ulButtonPressed)
				(g_block ? seen_blocked : seen)++;
		}
	}
	snprintf(text, sizeof(text), "%d times", g_poses);
	check(g_poses == 400, "a mod's pose call ran every frame", text);
	snprintf(text, sizeof(text), "left %d, right %d", g_states[0], g_states[1]);
	check(g_states[0] > 200 && g_states[1] > 200, "a mod's controller call ran for both hands", text);
	snprintf(text, sizeof(text), "the mod %d, the game %d, the game with the mod holding it back %d", g_pressed, seen, seen_blocked);
	check(g_pressed > 0 && seen > 0 && seen_blocked == 0, "a press reaches the mod and the game, and a mod can hold it back", text);
	g_where = "VR_Shutdown";
	vr::VR_Shutdown();
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	return g_fail ? 1 : 0;
}
