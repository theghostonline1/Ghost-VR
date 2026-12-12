// An OpenVR 0.9.11 app, the SDK Unreal Engine 4.10's SteamVR plugin ships (Engine/Binaries/ThirdParty/OpenVR/
// OpenVRv0.9.11, Trials on Tatooine /gvr 536). That SDK has no version strings in its start-up: the game calls the
// exported VR_Init, VRSystem() and VRCompositor() and gets IVRSystem_007 / IVRCompositor_008 back, which an
// OpenComposite that answers 0.9.12's _009 versions there hands it with the wrong vtables. Ghost VR's install puts
// `openvr0911 = on` in the opencomposite.ini beside such a DLL (install.js); run.sh writes the same file here.
//
// UE is built with MSVC: struct returns go through MSVC-shaped calls, as in openvr215_client.cpp.
// Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n). Left eye is cleared red, right eye green.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

#include <cmath>
#include <cstdio>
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

template <typename T>
static int slot_of(T mfp)
{
	uintptr_t v;
	memcpy(&v, &mfp, sizeof(v));
	return (int)((v - 1) / sizeof(void*));
}
static void* vslot(void* obj, int slot) { return (*(void***)obj)[slot]; }

// MSVC's member call: x64 is one convention (the struct pointer after `this`); i386 is thiscall, `this` in ecx and the
// struct pointer first on the stack (32-bit games, openvr_api32.dll)
#ifdef __i386__
#define MSVC_MEMBER __thiscall
#else
#define MSVC_MEMBER __cdecl
#endif
typedef vr::HmdMatrix44_t*(MSVC_MEMBER* MsvcProj)(void* self, vr::HmdMatrix44_t* ret, vr::Hmd_Eye, float, float, vr::GraphicsAPIConvention);
typedef vr::HmdMatrix34_t*(MSVC_MEMBER* MsvcEyeToHead)(void* self, vr::HmdMatrix34_t* ret, vr::Hmd_Eye);

int main()
{
	char buf[256];
	setvbuf(stdout, nullptr, _IONBF, 0);
	printf("SDK header: %s, %s\n", vr::IVRSystem_Version, vr::IVRCompositor_Version);

	vr::HmdError err = vr::HmdError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	snprintf(buf, sizeof(buf), "error %d", (int)err);
	check(sys && err == vr::HmdError_None, "VR_Init (exported, no version string)", buf);
	if (!sys) {
		printf("CLIENT FAIL (%d)\n", g_fail);
		return 1;
	}
	check(vr::VRSystem() == sys, "VRSystem() is the interface VR_Init gave");

	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);
	snprintf(buf, sizeof(buf), "%ux%u", w, h);
	check(w >= 1000 && h >= 1000, "IVRSystem_007::GetRecommendedRenderTargetSize", buf);

	// The slots that moved between 0.9.11 and 0.9.12: a 0.9.12 vtable here answers another method
	vr::HmdMatrix44_t proj{};
	auto* pr = ((MsvcProj)vslot(sys, slot_of(&vr::IVRSystem::GetProjectionMatrix)))(sys, &proj, vr::Eye_Left, 0.1f, 100.0f, vr::API_DirectX);
	snprintf(buf, sizeof(buf), "slot %d, m[0][0]=%.3f m[3][2]=%.3f", slot_of(&vr::IVRSystem::GetProjectionMatrix), proj.m[0][0], proj.m[3][2]);
	check(pr == &proj && std::isfinite(proj.m[0][0]) && proj.m[0][0] > 0.5f && proj.m[3][2] < -0.5f, "GetProjectionMatrix (MSVC call, DirectX convention)", buf);

	vr::HmdMatrix34_t e2h{};
	((MsvcEyeToHead)vslot(sys, slot_of(&vr::IVRSystem::GetEyeToHeadTransform)))(sys, &e2h, vr::Eye_Right);
	snprintf(buf, sizeof(buf), "x=%.4f", e2h.m[0][3]);
	check(std::isfinite(e2h.m[0][3]) && e2h.m[0][3] > 0.0f && e2h.m[0][3] < 0.1f, "GetEyeToHeadTransform right eye (MSVC call)", buf);

	check(sys->GetTrackedDeviceClass(vr::k_unTrackedDeviceIndex_Hmd) == vr::TrackedDeviceClass_HMD, "GetTrackedDeviceClass(0) is the HMD");
	char model[128] = {};
	vr::TrackedPropertyError perr = vr::TrackedProp_Success;
	sys->GetStringTrackedDeviceProperty(vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_RenderModelName_String, model, sizeof(model), &perr);
	snprintf(buf, sizeof(buf), "'%s' error %d", model, (int)perr);
	check(perr == vr::TrackedProp_Success && *model, "GetStringTrackedDeviceProperty(RenderModelName) after the struct returns", buf);

	vr::IVRCompositor* comp = vr::VRCompositor();
	vr::HmdError gerr = vr::HmdError_None;
	void* comp2 = vr::VR_GetGenericInterface(vr::IVRCompositor_Version, &gerr);
	snprintf(buf, sizeof(buf), "VRCompositor() %p, VR_GetGenericInterface(%s) %p error %d", (void*)comp, vr::IVRCompositor_Version, comp2, (int)gerr);
	check(comp && comp2, "IVRCompositor_008 both ways", buf);
	check(vr::VROverlay() != nullptr, "VROverlay() (IVROverlay_006)");
	check(vr::VRApplications() != nullptr, "VRApplications() (IVRApplications_001)");

	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	snprintf(buf, sizeof(buf), "0x%08lx", (unsigned long)hr);
	check(SUCCEEDED(hr), "D3D11CreateDevice", buf);
	if (FAILED(hr) || !comp) {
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

	// UE 4.10's frame: WaitGetPoses, PollNextEvent, then Submit(eye, API convention, raw texture, bounds, flags)
	int submitted = 0, poseErr = 0, events = 0, hmdPoses = 0;
	const vr::VRTextureBounds_t full = { 0, 0, 1, 1 };
	for (int frame = 0; frame < 120; frame++) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		if (comp->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0) != vr::VRCompositorError_None)
			poseErr++;
		else if (poses[vr::k_unTrackedDeviceIndex_Hmd].bPoseIsValid)
			hmdPoses++;
		vr::VREvent_t ev;
		while (sys->PollNextEvent(&ev) && events < 1000)
			events++;
		for (int i = 0; i < 2; i++) {
			ctx->ClearRenderTargetView(rtv[i], colours[i]);
			if (comp->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, vr::API_DirectX, eyes[i], &full, vr::Submit_Default) == vr::VRCompositorError_None)
				submitted++;
		}
		comp->PostPresentHandoff();
	}
	snprintf(buf, sizeof(buf), "%d of 240 eye submits, %d pose errors, %d frames with an HMD pose, %d events", submitted, poseErr, hmdPoses, events);
	check(submitted == 240 && poseErr == 0 && hmdPoses > 0, "120 frames: WaitGetPoses + Submit(eye, API_DirectX, texture)", buf);

	vr::VR_Shutdown();
	check(true, "VR_Shutdown returned");
	if (g_fail)
		printf("CLIENT FAIL (%d)\n", g_fail);
	else
		printf("CLIENT PASS\n");
	return g_fail ? 1 : 0;
}
