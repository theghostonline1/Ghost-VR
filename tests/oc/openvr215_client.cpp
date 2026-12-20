// An OpenVR 2.15.6 app, as far as OpenComposite can tell: built against the 2.15.6 openvr.h and started with that
// header's own VR_Init (so it asks IVRSystem_026, IVRCompositor_029, IVROverlay_028, IVRApplications_008,
// IVRInput_011 and calls SetSDKVersion like Steam's Half-Life: Alyx build does), then a D3D11 frame loop.
//
// HL:A is built with MSVC. Methods that return a struct take the result pointer after `this` there and before it
// under GCC, so this client calls those vtable slots through MSVC-shaped function pointers (slot numbers taken from
// the header, not written by hand). Everything else has the same ABI in both compilers.
//
// Prints CHECK lines and, at the end, CLIENT PASS or CLIENT FAIL (n). Left eye is cleared red, right eye green.
//
// Built once per SDK (run.sh): GVR_SDK_215 for 2.15.6 (the new methods, an eyetracking action), GVR_HAS_INPUT
// for SDKs with IVRInput (1.0.13+). Without them it is an older game, checking those interfaces still work.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	fflush(stdout);
	if (!ok)
		g_fail++;
}

// vtable slot of a virtual member function (Itanium ABI member pointer: 1 + byte offset)
template <typename T>
static int slot_of(T mfp)
{
	uintptr_t v;
	memcpy(&v, &mfp, sizeof(v));
	return (int)((v - 1) / sizeof(void*));
}
static void* vslot(void* obj, int slot) { return (*(void***)obj)[slot]; }

// MSVC member call shapes for the struct-returning methods
// MSVC's member call: x64 is one convention (the struct pointer after `this`); i386 is thiscall, `this` in ecx and the
// struct pointer first on the stack (32-bit games, openvr_api32.dll)
#ifdef __i386__
#define MSVC_MEMBER __thiscall
#else
#define MSVC_MEMBER __cdecl
#endif
typedef vr::HmdMatrix44_t*(MSVC_MEMBER* MsvcProj)(void* self, vr::HmdMatrix44_t* ret, vr::EVREye, float, float);
typedef vr::HmdMatrix34_t*(MSVC_MEMBER* MsvcEyeToHead)(void* self, vr::HmdMatrix34_t* ret, vr::EVREye);
typedef vr::HmdMatrix34_t*(MSVC_MEMBER* MsvcMat34)(void* self, vr::HmdMatrix34_t* ret);

static bool finite_mat(const float* m, int n)
{
	for (int i = 0; i < n; i++)
		if (!std::isfinite(m[i]))
			return false;
	return true;
}

// (a raw string ignores #ifdef, hence the two openings)
#ifdef GVR_SDK_215
#define GVR_ACTIONS R"({ "actions": [ { "name": "/actions/main/in/fire", "type": "boolean" }, { "name": "/actions/main/in/gaze", "type": "eyetracking" },)"
#else
#define GVR_ACTIONS R"({ "actions": [ { "name": "/actions/main/in/fire", "type": "boolean" },)"
#endif
static const char* kManifest = GVR_ACTIONS R"(
    { "name": "/actions/main/in/hand_left", "type": "pose" }
  ],
  "action_sets": [ { "name": "/actions/main", "usage": "leftright" } ],
  "default_bindings": [ { "controller_type": "knuckles", "binding_url": "gvr_bindings_knuckles.json" } ],
  "localization": []
})";

static const char* kBindings = R"({
  "controller_type": "knuckles",
  "bindings": {
    "/actions/main": {
      "sources": [ { "path": "/user/hand/right/input/trigger", "mode": "button", "inputs": { "click": { "output": "/actions/main/in/fire" } } } ],
      "poses": [ { "path": "/user/hand/left/pose/raw", "output": "/actions/main/in/hand_left" } ],
      "haptics": []
    }
  }
})";

int main()
{
	char buf[256];
	setvbuf(stdout, nullptr, _IONBF, 0);

	// Asked before VR_Init: upstream OpenComposite aborted in VR_RuntimePath (a dialog, then the game ended) and had no
	// VR_GetRuntimePath, which Valve's DLL exports since SDK 1.8 (a game importing it didn't load)
	{
		typedef const char*(__cdecl * RuntimePathFn)();
		typedef bool(__cdecl * GetRuntimePathFn)(char*, uint32_t, uint32_t*);
		HMODULE api = GetModuleHandleA("openvr_api.dll");
		RuntimePathFn runtime_path = api ? (RuntimePathFn)GetProcAddress(api, "VR_RuntimePath") : nullptr;
		GetRuntimePathFn get_runtime_path = api ? (GetRuntimePathFn)GetProcAddress(api, "VR_GetRuntimePath") : nullptr;
		const char* old_way = runtime_path ? runtime_path() : nullptr;
		char path[MAX_PATH] = "";
		uint32_t need = 0;
		const bool got = get_runtime_path && get_runtime_path(path, sizeof(path), &need);
		printf("RUNTIME PATH %s\n", got ? path : "(none)");
		snprintf(buf, sizeof(buf), "'%s' / '%s' (%u bytes)", old_way ? old_way : "(none)", got ? path : "(none)", need);
		check(old_way && *old_way && got && need == strlen(path) + 1 && !strcmp(old_way, path),
		    "VR_RuntimePath and VR_GetRuntimePath answer before VR_Init", buf);
	}

	vr::EVRInitError err = vr::VRInitError_None;

	// A game that draws its VR through OpenXR and asks OpenVR only for what SteamVR knows (Boxing Underdog, /gvr 670):
	// no SteamVR runs, so it gets an error and goes on. OpenComposite aborted, with a box nobody could press.
	{
		vr::IVRSystem* none = vr::VR_Init(&err, vr::VRApplication_Background);
		snprintf(buf, sizeof(buf), "error %d", (int)err);
		check(!none && err == vr::VRInitError_Init_NoServerForBackgroundApp, "VR_Init as a background app: no SteamVR, the game goes on", buf);
		none = vr::VR_Init(&err, vr::VRApplication_Overlay);
		check(!none && err != vr::VRInitError_None, "VR_Init as an overlay: an error, no abort");
		none = vr::VR_Init(&err, vr::VRApplication_Bootstrapper);
		check(!none && err != vr::VRInitError_None, "VR_Init as a bootstrapper: an error, no abort");
	}

	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	printf("SDK header: %s, %s\n", vr::IVRSystem_Version, vr::IVRCompositor_Version);
	snprintf(buf, sizeof(buf), "%s -> error %d", vr::IVRSystem_Version, (int)err);
	check(sys && err == vr::VRInitError_None, "VR_Init (the header's own: its interface versions, 2.15 also calls SetSDKVersion)", buf);
	if (!sys) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}

	// Asked again by another part of the game
	{
		vr::EVRInitError again = vr::VRInitError_Unknown;
		check(vr::VR_Init(&again, vr::VRApplication_Scene) == sys && again == vr::VRInitError_None, "VR_Init a second time: the same session");
		again = vr::VRInitError_Unknown;
		check(vr::VR_Init(&again, vr::VRApplication_Background) == sys && again == vr::VRInitError_None, "VR_Init as a background app while VR runs: the same session");
	}

	// What a game shows when VR_Init fails (upstream OpenComposite aborted here)
	const char* sym = vr::VR_GetVRInitErrorAsSymbol(vr::VRInitError_Init_HmdNotFound);
	check(sym && *sym, "VR_GetVRInitErrorAsSymbol answers", sym ? sym : "(null)");

	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);
	snprintf(buf, sizeof(buf), "%ux%u", w, h);
	check(w >= 1000 && h >= 1000, "IVRSystem_026::GetRecommendedRenderTargetSize", buf);

	// Struct returns, MSVC style. A wrong thunk shows as garbage or a crash, and the vtable gets overwritten
	vr::HmdMatrix44_t proj{};
	auto* pr = ((MsvcProj)vslot(sys, slot_of(&vr::IVRSystem::GetProjectionMatrix)))(sys, &proj, vr::Eye_Left, 0.1f, 100.0f);
	snprintf(buf, sizeof(buf), "slot %d, m[0][0]=%.3f m[2][2]=%.3f m[3][2]=%.3f", slot_of(&vr::IVRSystem::GetProjectionMatrix), proj.m[0][0], proj.m[2][2], proj.m[3][2]);
	check(pr == &proj && finite_mat(&proj.m[0][0], 16) && proj.m[0][0] > 0.5f && proj.m[3][2] < -0.5f, "GetProjectionMatrix (MSVC call)", buf);

	vr::HmdMatrix34_t e2h{};
	auto* er = ((MsvcEyeToHead)vslot(sys, slot_of(&vr::IVRSystem::GetEyeToHeadTransform)))(sys, &e2h, vr::Eye_Right);
	snprintf(buf, sizeof(buf), "slot %d, x=%.4f", slot_of(&vr::IVRSystem::GetEyeToHeadTransform), e2h.m[0][3]);
	check(er == &e2h && finite_mat(&e2h.m[0][0], 12) && e2h.m[0][3] > 0.0f && e2h.m[0][3] < 0.1f, "GetEyeToHeadTransform right eye (MSVC call)", buf);

	vr::HmdMatrix34_t seated{};
	((MsvcMat34)vslot(sys, slot_of(&vr::IVRSystem::GetSeatedZeroPoseToStandingAbsoluteTrackingPose)))(sys, &seated);
	check(finite_mat(&seated.m[0][0], 12), "GetSeatedZeroPoseToStandingAbsoluteTrackingPose (MSVC call)");

	// HiddenAreaMesh_t is 8 bytes in a 32-bit game: MSVC still passes a result pointer and has the method pop it. Unity 5.4
	// asks both eyes in OpenVR::Initialize, and a method that pops less gives it back the wrong registers (Fruit Ninja VR,
	// /gvr 573 605 657: write to 0x89). `left` is what the method forgot on the stack.
	for (int eye = 0; eye < 2; eye++) {
		vr::HiddenAreaMesh_t mesh;
		memset(&mesh, 0xcc, sizeof(mesh));
		int left = 0;
		void* fn = vslot(sys, slot_of(&vr::IVRSystem::GetHiddenAreaMesh));
#ifdef __i386__
		void* ret = nullptr;
		void *in = sys, *out = &mesh;
		asm volatile("movl %%esp, %%esi\n\tpushl $0\n\tpushl %[eye]\n\tpushl %%edx\n\tcall *%[fn]\n\t"
		             "movl %%esi, %%edi\n\tsubl %%esp, %%edi\n\tmovl %%esi, %%esp"
		             : "=a"(ret), "=D"(left), "+c"(in), "+d"(out) : [eye] "b"(eye), [fn] "0"(fn) : "esi", "memory", "cc");
#else
		typedef vr::HiddenAreaMesh_t*(*MsvcMesh)(void*, vr::HiddenAreaMesh_t*, vr::EVREye, int);
		void* ret = ((MsvcMesh)fn)(sys, &mesh, (vr::EVREye)eye, 0);
#endif
		snprintf(buf, sizeof(buf), "slot %d, %u triangles at %p, %d bytes left on the stack", slot_of(&vr::IVRSystem::GetHiddenAreaMesh),
		    mesh.unTriangleCount, (const void*)mesh.pVertexData, left);
		check(left == 0 && ret == &mesh && mesh.unTriangleCount < 100000 && (mesh.unTriangleCount == 0) == (mesh.pVertexData == nullptr),
		    eye ? "GetHiddenAreaMesh right eye (MSVC call)" : "GetHiddenAreaMesh left eye (MSVC call)", buf);
	}

	// The interface is still whole after the struct returns (the bug these thunks fixed overwrote the vtable pointer)
	char model[128] = {};
	vr::ETrackedPropertyError perr;
	sys->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_RenderModelName_String, model, sizeof(model), &perr);
	snprintf(buf, sizeof(buf), "'%s' err %d", model, (int)perr);
	check(perr == vr::TrackedProp_Success, "GetStringTrackedDeviceProperty after struct returns", buf);

	// Batman: Arkham VR asks for IVRNotifications_002 and stops on a message box naming it when the answer is null
	// (/gvr reports 230, 308, 347). OpenComposite had no IVRNotifications: it accepts and logs one now.
	{
		vr::EVRInitError nerr = vr::VRInitError_None;
		auto* notes = (vr::IVRNotifications*)vr::VR_GetGenericInterface(vr::IVRNotifications_Version, &nerr);
		snprintf(buf, sizeof(buf), "%s -> %p, error %d", vr::IVRNotifications_Version, (void*)notes, (int)nerr);
		check(notes && nerr == vr::VRInitError_None, "VR_GetGenericInterface(IVRNotifications_002)", buf);
		if (notes) {
			vr::VRNotificationId id = 0;
			vr::EVRNotificationError ne = notes->CreateNotification(1, 0, vr::EVRNotificationType_Transient, "Ghost VR test",
			    vr::EVRNotificationStyle_Application, nullptr, &id);
			snprintf(buf, sizeof(buf), "error %d, id %u", (int)ne, (unsigned)id);
			check(ne == vr::VRNotificationError_OK && id != 0, "IVRNotifications_002::CreateNotification", buf);
			check(notes->RemoveNotification(id) == vr::VRNotificationError_OK, "IVRNotifications_002::RemoveNotification");
		}
	}

	// Steam's current Half-Life: Alyx asks for IVRIPCResourceManagerClient_004, past every published header, and stopped
	// on a box naming it (/gvr 336). It gets an object whose calls all answer false.
	{
		struct Ipc {
			virtual bool call0(uint32_t, uint32_t, uint32_t, bool, bool, bool, uint32_t, uint64_t*) = 0;
			virtual bool call1(uint32_t, uint32_t, uint64_t*) = 0;
			virtual bool call2(bool, uint64_t*) = 0;
			virtual bool call3(uint64_t, uint64_t*) = 0;
			virtual bool call4(uint64_t) = 0;
			virtual bool call5(uint32_t*, uint32_t*) = 0;
		};
		vr::EVRInitError ierr = vr::VRInitError_Driver_Failed;
		auto* ipc = (Ipc*)vr::VR_GetGenericInterface("IVRIPCResourceManagerClient_004", &ierr);
		snprintf(buf, sizeof(buf), "-> %p, error %d", (void*)ipc, (int)ierr);
		check(ipc && ierr == vr::VRInitError_None, "VR_GetGenericInterface(IVRIPCResourceManagerClient_004)", buf);
		if (ipc) {
			uint64_t handle = 7;
			uint32_t count = 3;
			bool any = ipc->call0(37, 16, 16, true, false, false, 0, &handle) || ipc->call1(64, 0, &handle) ||
			    ipc->call2(false, &handle) || ipc->call3(1, &handle) || ipc->call4(1) || ipc->call5(&count, nullptr);
			check(!any, "IVRIPCResourceManagerClient_004 calls answer false");
		}
		// Nothing has this one: the answer SteamVR gives, not a box that ends the game
		ierr = vr::VRInitError_None;
		void* none = vr::VR_GetGenericInterface("IVRGhostVrNoSuchThing_001", &ierr);
		snprintf(buf, sizeof(buf), "-> %p, error %d", none, (int)ierr);
		check(!none && ierr == vr::VRInitError_Init_InterfaceNotFound, "an unknown interface answers InterfaceNotFound", buf);
	}

#ifdef GVR_SDK_215
	// New in 2.12 / 2.15
	vr::DistortionCoordinate_t in[2] = { { 0.5f, 0.5f }, { 0.25f, 0.75f } }, out[2];
	bool dist = sys->ComputeDistortionSet(vr::Eye_Left, vr::EVRDistortionChannel::Green, false, 2, in, out);
	check(!dist, "IVRSystem_026::ComputeDistortionSet answers false (no distortion data)");
	vr::HmdVector2_t fl, fr;
	check(!sys->GetEyeTrackedFoveationCenter(&fl, &fr), "IVRSystem_026::GetEyeTrackedFoveationCenter answers false");
	check(!sys->GetEyeTrackedFoveationCenterForProjection(&proj, &fl), "IVRSystem_026::GetEyeTrackedFoveationCenterForProjection answers false");
	check(sys->SetSDKVersion(2, 15, 6) == vr::VRInitError_None, "IVRSystem_026::SetSDKVersion");

	vr::IVRApplications* apps = vr::VRApplications();
	check(apps != nullptr, "VRApplications() -> IVRApplications_008");
	if (apps)
		check(apps->RegisterSubprocess(GetCurrentProcessId()) == vr::VRApplicationError_None, "IVRApplications_008::RegisterSubprocess");
#else
	vr::IVRApplications* apps = vr::VRApplications();
	check(apps != nullptr, "VRApplications()");
	if (apps)
		check(apps->IsApplicationInstalled("gvr.not.installed") == false, "IVRApplications::IsApplicationInstalled");
#endif

	vr::IVROverlay* ov = vr::VROverlay();
	check(ov != nullptr, "VROverlay()");
	if (ov) {
		// A name asked for in the headset (Skyrim VR, Fallout 4 VR's New Game): no keyboard, but an answer. The game
		// places the keyboard after showing it, reads the text with its own buffer and waits for KeyboardDone.
		// The argument after the line mode is a set of flags in newer SDKs and the description in older ones.
		struct Show {
			static vr::EVROverlayError call(vr::IVROverlay* o, const char* text, uint32_t max, uint64_t user) { return go(o, &vr::IVROverlay::ShowKeyboard, text, max, user); }
			static vr::EVROverlayError go(vr::IVROverlay* o, vr::EVROverlayError (vr::IVROverlay::*f)(vr::EGamepadTextInputMode, vr::EGamepadTextInputLineMode, uint32_t, const char*, uint32_t, const char*, uint64_t), const char* text, uint32_t max, uint64_t user)
			{ return (o->*f)(vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeSingleLine, 0, "Name", max, text, user); }
			static vr::EVROverlayError go(vr::IVROverlay* o, vr::EVROverlayError (vr::IVROverlay::*f)(vr::EGamepadTextInputMode, vr::EGamepadTextInputLineMode, const char*, uint32_t, const char*, bool, uint64_t), const char* text, uint32_t max, uint64_t user)
			{ return (o->*f)(vr::k_EGamepadTextInputModeNormal, vr::k_EGamepadTextInputLineModeSingleLine, "Name", max, text, false, user); }
		};
		vr::HmdMatrix34_t at = { { { 1, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 0, 1, -1 } } };
		char name[64] = "?", tiny[4] = "??";
		bool done = false;
		check(Show::call(ov, "", 26, 77) == vr::VROverlayError_None, "ShowKeyboard with an empty field");
		ov->SetKeyboardTransformAbsolute(vr::TrackingUniverseStanding, &at);
		uint32_t n = ov->GetKeyboardText(name, sizeof(name));
		check(n == 10 && !strcmp(name, "Adventurer"), "an empty name gets one", name);
		n = ov->GetKeyboardText(tiny, sizeof(tiny));
		check(n == 3 && !strcmp(tiny, "Adv"), "a small buffer gets what fits", tiny);
		for (vr::VREvent_t ev; vr::VRSystem()->PollNextEvent(&ev, sizeof(ev));)
			done = done || (ev.eventType == vr::VREvent_KeyboardDone && ev.data.keyboard.uUserValue == 77);
		check(done, "KeyboardDone arrives with the game's value");
		ov->HideKeyboard();
		check(Show::call(ov, "Nate the Great", 4, 78) == vr::VROverlayError_None && ov->GetKeyboardText(name, sizeof(name)) == 4 && !strcmp(name, "Nate"),
		    "the game's own name stays, as long as it asked", name);
		ov->HideKeyboard();
	}
	vr::VROverlayHandle_t oh = vr::k_ulOverlayHandleInvalid, sub = 1;
	if (ov) {
		check(ov->CreateOverlay("gvr.test.overlay", "test", &oh) == vr::VROverlayError_None && oh != vr::k_ulOverlayHandleInvalid, "IVROverlay::CreateOverlay");
#ifdef GVR_SDK_215
		check(ov->CreateSubviewOverlay(oh, "gvr.test.sub", "sub", &sub) == vr::VROverlayError_RequestFailed && sub == vr::k_ulOverlayHandleInvalid,
		    "IVROverlay_028::CreateSubviewOverlay refused cleanly");
		check(ov->SetSubviewPosition(oh, 0, 0) == vr::VROverlayError_RequestFailed, "IVROverlay_028::SetSubviewPosition refused cleanly");
#endif
	}

#ifdef GVR_HAS_INPUT
	// IVRInput with an action manifest (2.15: with an eye tracking action)
	vr::IVRInput* input = vr::VRInput();
	check(input != nullptr, "VRInput()");
	vr::VRActionSetHandle_t setH = 0;
	vr::VRActionHandle_t fireH = 0, gazeH = 0;
	if (input) {
		char path[MAX_PATH];
		GetFullPathNameA("gvr_actions.json", MAX_PATH, path, nullptr);
		FILE* f = fopen(path, "w");
		fputs(kManifest, f);
		fclose(f);
		f = fopen("gvr_bindings_knuckles.json", "w");
		fputs(kBindings, f);
		fclose(f);
		vr::EVRInputError ie = input->SetActionManifestPath(path);
		snprintf(buf, sizeof(buf), "%d", (int)ie);
		check(ie == vr::VRInputError_None, "IVRInput_011::SetActionManifestPath", buf);
		check(input->GetActionSetHandle("/actions/main", &setH) == vr::VRInputError_None, "IVRInput_011::GetActionSetHandle");
		check(input->GetActionHandle("/actions/main/in/fire", &fireH) == vr::VRInputError_None, "IVRInput_011::GetActionHandle fire");
#ifdef GVR_SDK_215
		input->GetActionHandle("/actions/main/in/gaze", &gazeH);
		vr::VREyeTrackingData_t eye{};
		eye.bValid = true;
		vr::EVRInputError ee = input->GetEyeTrackingDataRelativeToNow(gazeH, vr::TrackingUniverseStanding, 0.0f, &eye, sizeof(eye));
		snprintf(buf, sizeof(buf), "%d, valid %d", (int)ee, (int)eye.bValid);
		check(ee == vr::VRInputError_NoData && !eye.bValid, "IVRInput_011::GetEyeTrackingDataRelativeToNow says no data", buf);
#else
		(void)gazeH;
#endif
	}
#else
	void* input = nullptr; // no IVRInput in this SDK
	uint64_t setH = 0;
#endif

	// D3D11 like the game: two eye textures, the compositor's frame loop
	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	snprintf(buf, sizeof(buf), "0x%08lx", (unsigned long)hr);
	check(SUCCEEDED(hr), "D3D11CreateDevice", buf);
	if (FAILED(hr)) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	ID3D11Texture2D* eyes[2];
	ID3D11RenderTargetView* rtv[2];
	const float colours[2][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 } };
	for (int i = 0; i < 2; i++) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = w;
		d.Height = h;
		d.MipLevels = 1;
		d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = 1;
		d.Usage = D3D11_USAGE_DEFAULT;
		d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		dev->CreateTexture2D(&d, nullptr, &eyes[i]);
		dev->CreateRenderTargetView(eyes[i], nullptr, &rtv[i]);
	}

	vr::IVRCompositor* comp = vr::VRCompositor();
	check(comp != nullptr, "VRCompositor()");
	int submitted = 0, submitErr = 0, events = 0, overlayEvents = 0, poseErr = 0;
	bool askedSubmitTexture = false;
	for (int frame = 0; comp && frame < 180; frame++) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		if (comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0) != vr::VRCompositorError_None)
			poseErr++;

		vr::VREvent_t ev;
		vr::TrackedDevicePose_t evPose;
		vr::VROverlayHandle_t evOverlay = 12345;
#ifdef GVR_SDK_215
		while (sys->PollNextEventWithPoseAndOverlays(vr::TrackingUniverseStanding, &ev, sizeof(ev), &evPose, &evOverlay)) {
			events++;
			if (evOverlay != vr::k_ulOverlayHandleInvalid)
				overlayEvents++;
		}
#else
		(void)evOverlay;
		while (sys->PollNextEventWithPose(vr::TrackingUniverseStanding, &ev, sizeof(ev), &evPose))
			events++;
#endif

#ifdef GVR_HAS_INPUT
		if (input && setH) {
			vr::VRActiveActionSet_t active{};
			active.ulActionSet = setH;
			input->UpdateActionState(&active, sizeof(active), 1);
			vr::InputDigitalActionData_t dig;
			input->GetDigitalActionData(fireH, &dig, sizeof(dig), vr::k_ulInvalidInputValueHandle);
		}
#endif

		for (int i = 0; i < 2; i++) {
			ctx->ClearRenderTargetView(rtv[i], colours[i]);
			vr::Texture_t tex = { eyes[i], vr::TextureType_DirectX, vr::ColorSpace_Gamma };
#ifdef GVR_SDK_215
			if (!askedSubmitTexture) {
				// 2.12's GetSubmitTexture: OpenComposite offers none, so the app submits its own (as before 2.12)
				vr::Texture_t shared{};
				bool flush = true;
				vr::EVRCompositorError ge = comp->GetSubmitTexture(&shared, &flush, vr::VRCompositorTextureUsage_Left, &tex);
				snprintf(buf, sizeof(buf), "%d, handle %p, flush %d", (int)ge, shared.handle, (int)flush);
				check(ge != vr::VRCompositorError_None && shared.handle == nullptr && !flush, "IVRCompositor_029::GetSubmitTexture offers none", buf);
				askedSubmitTexture = true;
			}
#else
			(void)askedSubmitTexture;
#endif
			vr::EVRCompositorError se = comp->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, &tex);
			if (se == vr::VRCompositorError_None)
				submitted++;
			else
				submitErr++;
		}
		comp->PostPresentHandoff();
	}
	snprintf(buf, sizeof(buf), "%d submitted, %d refused, %d WaitGetPoses errors", submitted, submitErr, poseErr);
	check(submitted == 360 && submitErr == 0, "180 frames through IVRCompositor::Submit", buf);
	snprintf(buf, sizeof(buf), "%d events, %d for overlays", events, overlayEvents);
	check(true, "event polling", buf);

	// The Lab's loading screen (0.9.16 on the console: it closed at CVROverlay::DestroyOverlay right after its eye
	// swapchain was recreated smaller, 7716x3935 -> 6708x3421): an overlay with a D3D11 texture over frames, Unity's
	// one double-wide eye texture with per-eye bounds, shrunk mid-run, then DestroyOverlay and more frames
	if (comp && ov) {
		auto make = [&](uint32_t tw, uint32_t th, ID3D11Texture2D** t) {
			D3D11_TEXTURE2D_DESC d{};
			d.Width = tw;
			d.Height = th;
			d.MipLevels = 1;
			d.ArraySize = 1;
			d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			return SUCCEEDED(dev->CreateTexture2D(&d, nullptr, t));
		};
		ID3D11Texture2D* loading = nullptr;
		make(512, 512, &loading);
		vr::VROverlayHandle_t lh = vr::k_ulOverlayHandleInvalid;
		bool made = ov->CreateOverlay("gvr.lab.loading", "loading", &lh) == vr::VROverlayError_None;
		vr::Texture_t lt = { loading, vr::TextureType_DirectX, vr::ColorSpace_Auto };
		int labErr = 0, labSubmitted = 0;
		if (made) {
			ov->SetOverlayWidthInMeters(lh, 2.0f);
			labErr += ov->SetOverlayTexture(lh, &lt) != vr::VROverlayError_None;
			labErr += ov->ShowOverlay(lh) != vr::VROverlayError_None;
		}
		const float scale[3] = { 1.0f, 0.85f, 0.85f };
		ID3D11Texture2D* wide = nullptr;
		for (int phase = 0; phase < 3; phase++) {
			uint32_t ew = (uint32_t)(w * scale[phase]) & ~1u, eh = (uint32_t)(h * scale[phase]) & ~1u;
			if (phase < 2) { // Unity recreates its eye texture when the render scale changes
				if (wide)
					wide->Release();
				make(ew * 2, eh, &wide);
				D3D11_BOX box = { 0, 0, 0, ew, eh, 1 };
				ctx->CopySubresourceRegion(wide, 0, 0, 0, 0, eyes[0], 0, &box);
				ctx->CopySubresourceRegion(wide, 0, ew, 0, 0, eyes[1], 0, &box);
			}
			for (int f = 0; f < 40; f++) {
				vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
				comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
				if (phase < 2 && made)
					labErr += ov->SetOverlayTexture(lh, &lt) != vr::VROverlayError_None;
				vr::Texture_t tex = { wide, vr::TextureType_DirectX, vr::ColorSpace_Gamma };
				vr::VRTextureBounds_t lb = { 0.0f, 0.0f, 0.5f, 1.0f }, rb = { 0.5f, 0.0f, 1.0f, 1.0f };
				labSubmitted += comp->Submit(vr::Eye_Left, &tex, &lb) == vr::VRCompositorError_None;
				labSubmitted += comp->Submit(vr::Eye_Right, &tex, &rb) == vr::VRCompositorError_None;
				comp->PostPresentHandoff();
			}
			if (phase == 1 && made) // LoadingScreenPackage.DestroyOverlays, after the eye swapchain changed size
				labErr += ov->DestroyOverlay(lh) != vr::VROverlayError_None;
		}
		snprintf(buf, sizeof(buf), "overlay calls failed %d, %d of 240 eye submits taken", labErr, labSubmitted);
		check(made && labErr == 0 && labSubmitted == 240, "The Lab's loading screen: overlay over a resized double-wide eye texture, then DestroyOverlay", buf);
		if (wide)
			wide->Release();
		loading->Release();
	}

	// Unity's threads (The Lab, 0.9.16 console crash in DXVK's FlushRenderingCommands, called by wineopenxr inside
	// xrDestroySwapchain inside DestroyOverlay): the render thread submits frames while the main thread's coroutine
	// sets and destroys overlays. OpenComposite copies overlay textures on the calling thread, and the runtime flushes
	// on it, both on the game's one immediate context.
	if (comp && ov) {
		struct RenderArgs {
			vr::IVRCompositor* comp;
			ID3D11DeviceContext* ctx;
			ID3D11RenderTargetView** rtv;
			ID3D11Texture2D** eyes;
			const float (*colours)[4];
			volatile LONG stop;
			int submitted;
		} ra = { comp, ctx, rtv, eyes, colours, 0, 0 };
		HANDLE th = CreateThread(nullptr, 0, [](LPVOID p) WINAPI -> DWORD {
			auto* a = (RenderArgs*)p;
			while (!a->stop) {
				vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
				a->comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
				for (int i = 0; i < 2; i++) {
					a->ctx->ClearRenderTargetView(a->rtv[i], a->colours[i]);
					vr::Texture_t tex = { a->eyes[i], vr::TextureType_DirectX, vr::ColorSpace_Gamma };
					a->submitted += a->comp->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, &tex) == vr::VRCompositorError_None;
				}
				a->comp->PostPresentHandoff();
			}
			return 0;
		}, &ra, 0, nullptr);
		ID3D11Texture2D* card = nullptr;
		{
			D3D11_TEXTURE2D_DESC d{};
			d.Width = d.Height = 256;
			d.MipLevels = d.ArraySize = 1;
			d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			dev->CreateTexture2D(&d, nullptr, &card);
		}
		// Without sleeps between calls by default: 0.9.17's OpenComposite died within 200-650 runtime flushes this way
		// (stub flushes like wineopenxr), 150 cycles with sleeps never hit it. GVR_THREAD_CYCLES (default 1500),
		// GVR_THREAD_HAMMER=0 for the gentle pace.
		const char* ce = getenv("GVR_THREAD_CYCLES");
		const int cyclesWanted = ce && atoi(ce) > 0 ? atoi(ce) : 1500;
		const bool hammer = !(getenv("GVR_THREAD_HAMMER") && !strcmp(getenv("GVR_THREAD_HAMMER"), "0"));
		int cycles = 0, threadErr = 0;
		for (; cycles < cyclesWanted; cycles++) {
			char key[48];
			snprintf(key, sizeof(key), "gvr.thread.%d", cycles);
			vr::VROverlayHandle_t th2 = vr::k_ulOverlayHandleInvalid;
			if (ov->CreateOverlay(key, "card", &th2) != vr::VROverlayError_None) {
				threadErr++;
				continue;
			}
			vr::Texture_t ct = { card, vr::TextureType_DirectX, vr::ColorSpace_Auto };
			for (int k = 0; k < 3; k++) {
				threadErr += ov->SetOverlayTexture(th2, &ct) != vr::VROverlayError_None;
				if (!hammer)
					Sleep(1);
			}
			ov->ShowOverlay(th2);
			if (!hammer)
				Sleep(2);
			threadErr += ov->DestroyOverlay(th2) != vr::VROverlayError_None;
		}
		ra.stop = 1;
		WaitForSingleObject(th, 10000);
		CloseHandle(th);
		card->Release();
		snprintf(buf, sizeof(buf), "%d overlay cycles on the main thread, %d failed calls, %d eye submits on the render thread", cycles, threadErr, ra.submitted);
		check(threadErr == 0 && ra.submitted > 0, "Unity's two threads: overlays set and destroyed while frames are submitted", buf);
	}

	if (ov && oh != vr::k_ulOverlayHandleInvalid)
		ov->DestroyOverlay(oh);
#ifdef GVR_SDK_215
	// A game that stops sending frames (Katana X 356, Takagi-san 352/353): OpenComposite says where it was (run.sh
	// looks for the line in its log)
	Sleep(17000);
#endif
	vr::VR_Shutdown();
	check(true, "VR_Shutdown returned");

	if (g_fail)
		printf("CLIENT FAIL (%d)\n", g_fail);
	else
		printf("CLIENT PASS\n");
	return g_fail ? 1 : 0;
}
