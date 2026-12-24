// What three reports of The Thrill of the Fight did to OpenComposite, one mode each (run.sh):
//   skybox    629: a skybox and an overlay in BC1, a format the runtime has no swapchain for (err -26, the game ended)
//   formats   the same for every other kind of texture a game may hand over, and the app's own drawing state after it
//   eyes      eye pictures in 16-bit float, with several samples, that no shader may read
//   model     617: LoadIntoTextureD3D11_Async with the null pointer Unity gives for a texture not made yet
//   none      Cooking Simulator VR 582: textures with no picture behind them, for overlays and eyes, and an eye sent twice
//   window    Gal*Gun 2 593: no VR frames for five seconds while the game's window shows a movie, then VR again
//   still     the same silence with a window that draws nothing: the headset is left alone
//   copies    618: two copies of openvr_api.dll, VR started in one and asked for in the other
//   asks      690: a game that draws both eyes in one texture and asks about the eyes and the hands, as Borderlands 2 VR
//             might (its crosshair 20 degrees to the right); OpenComposite's log has to say what it asked and was told
//   placed    692: overlays on the head (Unreal 4's face-locked stereo layers), on a hand and in the other universe, each
//             drawn where SteamVR draws it, and their places in OpenComposite's log (Gal*Gun 2: "menus too close")
// Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n). The overlays' pixels are read by the stub runtime (GVR_STUB_QUADS).
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "openvr.h"

static int g_fail;
static void check(bool ok, const char* what, const char* detail = "")
{
	printf("CHECK %s %s%s%s\n", ok ? "ok  " : "FAIL", what, *detail ? ": " : "", detail);
	if (!ok)
		g_fail++;
}
static int done()
{
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	fflush(stdout);
	return g_fail ? 1 : 0;
}
static DWORD WINAPI watchdog(LPVOID p)
{
	Sleep((DWORD)(uintptr_t)p);
	printf("CHECK FAIL watchdog: the client hung (an abort's message box waits)\nCLIENT FAIL (hang)\n");
	fflush(stdout);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

static ID3D11Device* dev;
static ID3D11DeviceContext* ctx;
static const UINT N = 64;

// 64x64: top left red, top right green, bottom left blue, bottom right grey
static std::vector<uint8_t> picture(DXGI_FORMAT format, UINT& pitch)
{
	std::vector<uint8_t> out;
	const auto quarter = [](UINT x, UINT y, UINT n) { return (x >= n / 2 ? 1 : 0) + (y >= n / 2 ? 2 : 0); };
	static const uint16_t c565[4] = { 0xf800, 0x07e0, 0x001f, 16 << 11 | 32 << 5 | 16 };
	static const float cf[4][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { .5f, .5f, .5f, 1 } };
	const auto put = [&](const void* p, size_t n) { out.insert(out.end(), (const uint8_t*)p, (const uint8_t*)p + n); };
	const auto half = [](float f) -> uint16_t { return f == 1 ? 0x3c00 : f == .5f ? 0x3800 : 0; };
	switch (format) {
	case DXGI_FORMAT_BC1_TYPELESS:
	case DXGI_FORMAT_BC1_UNORM:
	case DXGI_FORMAT_BC1_UNORM_SRGB:
	case DXGI_FORMAT_BC2_UNORM:
	case DXGI_FORMAT_BC3_UNORM_SRGB: {
		const bool bc1 = format == DXGI_FORMAT_BC1_TYPELESS || format == DXGI_FORMAT_BC1_UNORM || format == DXGI_FORMAT_BC1_UNORM_SRGB;
		pitch = N / 4 * (bc1 ? 8 : 16);
		for (UINT y = 0; y < N / 4; y++)
			for (UINT x = 0; x < N / 4; x++) {
				static const uint8_t opaque2[8] = { 255, 255, 255, 255, 255, 255, 255, 255 }, opaque3[8] = { 255, 255 };
				if (!bc1)
					put(format == DXGI_FORMAT_BC2_UNORM ? opaque2 : opaque3, 8);
				const uint16_t c = c565[quarter(x, y, N / 4)], ends[2] = { c, c };
				const uint32_t first = 0;
				put(ends, 4), put(&first, 4);
			}
		break;
	}
	default:
		for (UINT y = 0; y < N; y++)
			for (UINT x = 0; x < N; x++) {
				const int q = quarter(x, y, N);
				const float* c = cf[q];
				if (format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
					const uint16_t h[4] = { half(c[0]), half(c[1]), half(c[2]), half(c[3]) };
					put(h, 8);
				} else if (format == DXGI_FORMAT_R16G16B16A16_UNORM) {
					const uint16_t h[4] = { (uint16_t)(c[0] * 65535), (uint16_t)(c[1] * 65535), (uint16_t)(c[2] * 65535), 65535 };
					put(h, 8);
				} else if (format == DXGI_FORMAT_B5G6R5_UNORM) {
					put(&c565[q], 2);
				} else {
					const uint8_t h[4] = { (uint8_t)(c[0] * 255), (uint8_t)(c[1] * 255), (uint8_t)(c[2] * 255), 255 };
					put(h, 4);
				}
			}
		pitch = (UINT)(out.size() / N);
	}
	return out;
}

static ID3D11Texture2D* texture(DXGI_FORMAT format, UINT bind = D3D11_BIND_SHADER_RESOURCE)
{
	UINT pitch = 0;
	std::vector<uint8_t> data = picture(format, pitch);
	D3D11_TEXTURE2D_DESC d{};
	d.Width = d.Height = N;
	d.MipLevels = d.ArraySize = 1;
	d.Format = format;
	d.SampleDesc.Count = 1;
	d.BindFlags = bind;
	D3D11_SUBRESOURCE_DATA init = { data.data(), pitch, 0 };
	ID3D11Texture2D* t = nullptr;
	HRESULT hr = dev->CreateTexture2D(&d, &init, &t);
	if (FAILED(hr))
		printf("texture in format %d: 0x%08lx\n", format, (unsigned long)hr);
	return t;
}

static ID3D11Texture2D* eye[2];
static ID3D11RenderTargetView* rtv[2];
static void frames(int n, const float colours[2][4])
{
	for (int f = 0; f < n; f++) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		for (int i = 0; i < 2; i++) {
			ctx->ClearRenderTargetView(rtv[i], colours[i]);
			vr::Texture_t tex = { eye[i], vr::TextureType_DirectX, vr::ColorSpace_Auto };
			vr::VRCompositor()->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, &tex);
		}
		vr::VRCompositor()->PostPresentHandoff();
	}
}
static const float kEyes[2][4] = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 } };

static vr::VROverlayHandle_t show(const char* key, ID3D11Texture2D* t)
{
	vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
	vr::IVROverlay* ov = vr::VROverlay();
	ov->CreateOverlay(key, key, &h);
	ov->SetOverlayWidthInMeters(h, 1);
	vr::Texture_t tex = { t, vr::TextureType_DirectX, vr::ColorSpace_Auto };
	check(ov->SetOverlayTexture(h, &tex) == vr::VROverlayError_None, "SetOverlayTexture", key);
	ov->ShowOverlay(h);
	return h;
}

static int skybox()
{
	frames(5, kEyes);
	ID3D11Texture2D* t = texture(DXGI_FORMAT_BC1_UNORM_SRGB);
	vr::Texture_t six[6];
	for (auto& face : six)
		face = { t, vr::TextureType_DirectX, vr::ColorSpace_Auto };
	const vr::EVRCompositorError err = vr::VRCompositor()->SetSkyboxOverride(six, 6);
	check(err == vr::VRCompositorError_None, "SetSkyboxOverride with six BC1 pictures (629)");
	vr::VRCompositor()->ClearSkyboxOverride();
	frames(5, kEyes);
	show("bc1", t);
	frames(90, kEyes);
	check(true, "frames go on after it");
	return 0;
}

static int none()
{
	vr::VROverlayHandle_t h = vr::k_ulOverlayHandleInvalid;
	vr::IVROverlay* ov = vr::VROverlay();
	ov->CreateOverlay("none", "none", &h);
	vr::Texture_t empty = { nullptr, vr::TextureType_DirectX, vr::ColorSpace_Auto };
	char buf[96];
	const auto refused = [&](const char* when) {
		const int err = ov->SetOverlayTexture(h, &empty);
		snprintf(buf, sizeof(buf), "answered %d", err);
		check(err == vr::VROverlayError_InvalidTexture, when, buf);
	};
	refused("an overlay with no picture, before the first frame");
	frames(5, kEyes);
	refused("an overlay with no picture, first texture of it (582)");
	ov->ShowOverlay(h);
	frames(5, kEyes);
	ID3D11Texture2D* t = texture(DXGI_FORMAT_R8G8B8A8_UNORM);
	vr::Texture_t good = { t, vr::TextureType_DirectX, vr::ColorSpace_Auto }, odd = { t, (vr::ETextureType)77, vr::ColorSpace_Auto };
	check(ov->SetOverlayTexture(h, &good) == vr::VROverlayError_None, "then a real one");
	refused("and none again: it keeps the one it has");
	check(ov->SetOverlayTexture(h, &odd) == vr::VROverlayError_InvalidTexture, "a kind of texture nobody has");
	frames(5, kEyes);
	for (int f = 0; f < 6; f++) { // an eye with none, the other one, both, and an eye twice
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		for (int i = 0; i < 2; i++) {
			vr::Texture_t tex = { f == 2 || f == i ? nullptr : eye[i], vr::TextureType_DirectX, vr::ColorSpace_Auto };
			const int err = vr::VRCompositor()->Submit(i == 0 ? vr::Eye_Left : vr::Eye_Right, &tex);
			if (err != vr::VRCompositorError_None)
				snprintf(buf, sizeof(buf), "frame %d eye %d: %d", f, i, err), check(false, "Submit", buf);
			if (f == 4 && i == 0) {
				const int twice = vr::VRCompositor()->Submit(vr::Eye_Left, &tex);
				snprintf(buf, sizeof(buf), "answered %d", twice);
				check(twice == 108, "the same eye twice in a frame", buf); // AlreadySubmitted, newer than this header
			}
		}
		vr::VRCompositor()->PostPresentHandoff();
	}
	frames(90, kEyes);
	check(true, "frames go on after it");
	return 0;
}

static int formats()
{
	frames(5, kEyes);
	// the app's own state, as its renderer left it: still there after a picture was drawn for the runtime
	ID3D11Texture2D* own = texture(DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
	ID3D11ShaderResourceView* srv = nullptr;
	dev->CreateShaderResourceView(own, nullptr, &srv);
	const D3D11_VIEWPORT vp = { 3, 5, 77, 99, 0, 1 };

	static const struct { DXGI_FORMAT f; const char* name; } kinds[] = { { DXGI_FORMAT_BC1_UNORM_SRGB, "bc1-srgb" }, { DXGI_FORMAT_BC1_UNORM, "bc1" },
		{ DXGI_FORMAT_BC1_TYPELESS, "bc1-typeless" }, { DXGI_FORMAT_BC2_UNORM, "bc2" }, { DXGI_FORMAT_BC3_UNORM_SRGB, "bc3-srgb" },
		{ DXGI_FORMAT_B5G6R5_UNORM, "b5g6r5" }, { DXGI_FORMAT_R16G16B16A16_FLOAT, "rgba16f" }, { DXGI_FORMAT_R16G16B16A16_UNORM, "rgba16" },
		{ DXGI_FORMAT_R8G8B8A8_UNORM, "rgba8" }, { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, "rgba8-srgb" } };
	for (const auto& k : kinds) {
		ID3D11Texture2D* t = texture(k.f);
		if (!t) {
			check(false, "texture", k.name);
			continue;
		}
		ctx->OMSetRenderTargets(1, &rtv[0], nullptr);
		ctx->RSSetViewports(1, &vp);
		ctx->PSSetShaderResources(0, 1, &srv);
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
		const vr::VROverlayHandle_t h = show(k.name, t);
		ID3D11RenderTargetView* rt = nullptr;
		ID3D11ShaderResourceView* sr = nullptr;
		D3D11_VIEWPORT now{};
		UINT one = 1;
		D3D11_PRIMITIVE_TOPOLOGY topo;
		ctx->OMGetRenderTargets(1, &rt, nullptr);
		ctx->RSGetViewports(&one, &now);
		ctx->PSGetShaderResources(0, 1, &sr);
		ctx->IAGetPrimitiveTopology(&topo);
		check(rt == rtv[0] && sr == srv && !memcmp(&now, &vp, sizeof(vp)) && topo == D3D11_PRIMITIVE_TOPOLOGY_LINELIST,
		    "the app's drawing state is as it was", k.name);
		printf("SHOWN %s\n", k.name);
		frames(4, kEyes);
		vr::VROverlay()->DestroyOverlay(h);
		frames(1, kEyes);
	}
	return 0;
}

// Duck Season 683 (Stress Level Zero, as Boneworks): overlays hidden by an alpha of 0 stayed in front of the player.
// One at alpha 0, one at half with a colour, one as made: only the last two are sent, the second scaled. A fourth is
// turned a quarter to the left, 0.5 m to the right: it is sent turned, 1 m wide (it had no width, a cosine of its turn).
static int alpha()
{
	frames(5, kEyes);
	ID3D11Texture2D* t = texture(DXGI_FORMAT_R8G8B8A8_UNORM);
	vr::IVROverlay* ov = vr::VROverlay();
	const vr::VROverlayHandle_t hid = show("hidden", t), half = show("half", t), plain = show("plain", t), turned = show("turned", t);
	const vr::HmdMatrix34_t quarter = { { { 0, 0, 1, 0.5f }, { 0, 1, 0, 1.2f }, { -1, 0, 0, -1.0f } } };
	ov->SetOverlayTransformAbsolute(turned, vr::TrackingUniverseStanding, &quarter);
	ov->SetOverlayAlpha(hid, 0.0f);
	ov->SetOverlayAlpha(half, 0.5f);
	ov->SetOverlayColor(half, 1.0f, 0.5f, 1.0f);
	frames(10, kEyes);
	printf("SHOWN hidden half plain turned\n");
	ov->SetOverlayAlpha(hid, 1.0f); // and back: it is drawn again
	frames(10, kEyes);
	printf("SHOWN hidden again\n");
	(void)plain;
	return 0;
}

// Gal*Gun 2 692 ("some menus shows too much closer to the player"): Unreal 4 puts its face-locked stereo layers on the head,
// SetOverlayTransformTrackedDeviceRelative on device 0, and OpenComposite drew them still, 1.01 m in front of the tracking
// space's middle. One on the head 2.5 m ahead and 0.3 m down, one in the seated universe 1.5 m ahead while the game's views
// are standing, and one on the right hand 0.1 m ahead of it.
static int placed()
{
	frames(5, kEyes);
	vr::VRControllerState_t st{}; // the game reads its controllers, and they come up
	vr::VRSystem()->GetControllerState(1, &st, sizeof(st));
	frames(5, kEyes);
	ID3D11Texture2D* t = texture(DXGI_FORMAT_R8G8B8A8_UNORM);
	vr::IVROverlay* ov = vr::VROverlay();
	const vr::VROverlayHandle_t head = show("head", t), seated = show("seated", t), hand = show("hand", t);
	const vr::HmdMatrix34_t ahead = { { { 1, 0, 0, 0 }, { 0, 1, 0, -0.3f }, { 0, 0, 1, -2.5f } } };
	const vr::HmdMatrix34_t there = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, -1.5f } } };
	const vr::HmdMatrix34_t tip = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, -0.1f } } };
	check(ov->SetOverlayTransformTrackedDeviceRelative(head, vr::k_unTrackedDeviceIndex_Hmd, &ahead) == vr::VROverlayError_None, "on the head");
	ov->SetOverlayTransformAbsolute(seated, vr::TrackingUniverseSeated, &there);
	const vr::TrackedDeviceIndex_t right = vr::VRSystem()->GetTrackedDeviceIndexForControllerRole(vr::TrackedControllerRole_RightHand);
	ov->SetOverlayTransformTrackedDeviceRelative(hand, right, &tip);
	vr::TrackedDeviceIndex_t dev = 99;
	vr::HmdMatrix34_t got{};
	const int back = ov->GetOverlayTransformTrackedDeviceRelative(head, &dev, &got);
	char buf[96];
	snprintf(buf, sizeof(buf), "answered %d, device %u, at %.2f %.2f", back, dev, got.m[1][3], got.m[2][3]);
	check(back == vr::VROverlayError_None && dev == vr::k_unTrackedDeviceIndex_Hmd && fabsf(got.m[1][3] + 0.3f) < 1e-4f && fabsf(got.m[2][3] + 2.5f) < 1e-4f,
	    "the head one's place reads back", buf);
	vr::ETrackingUniverseOrigin origin = vr::TrackingUniverseRawAndUncalibrated;
	ov->GetOverlayTransformAbsolute(seated, &origin, &got);
	check(origin == vr::TrackingUniverseSeated, "the seated one's universe reads back");
	printf("CLIENT right hand is device %u\n", right);
	frames(10, kEyes);
	// where the hand one belongs: 0.1 m ahead of the hand's pose, as the game reads that pose
	vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount] = {};
	vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0, poses, vr::k_unMaxTrackedDeviceCount);
	if (right < vr::k_unMaxTrackedDeviceCount && poses[right].bPoseIsValid) {
		const vr::HmdMatrix34_t& h = poses[right].mDeviceToAbsoluteTracking;
		printf("CLIENT the hand one belongs at %.2f %.2f %.2f\n", h.m[0][3] - 0.1f * h.m[0][2], h.m[1][3] - 0.1f * h.m[1][2],
		    h.m[2][3] - 0.1f * h.m[2][2]);
	}
	return 0;
}

static int model()
{
	vr::IVRRenderModels* rm = vr::VRRenderModels();
	const int none = rm->LoadIntoTextureD3D11_Async(0, nullptr);
	char buf[64];
	snprintf(buf, sizeof(buf), "answered %d", none);
	check(none == vr::VRRenderModelError_InvalidArg, "LoadIntoTextureD3D11_Async with no texture (617)", buf);
	for (DXGI_FORMAT f : { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_BC1_UNORM }) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = d.Height = N;
		d.MipLevels = f == DXGI_FORMAT_BC1_UNORM ? 1 : 7;
		d.ArraySize = 1;
		d.Format = f;
		d.SampleDesc.Count = 1;
		d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		ID3D11Texture2D *t = nullptr, *st = nullptr;
		dev->CreateTexture2D(&d, nullptr, &t);
		const int err = rm->LoadIntoTextureD3D11_Async(0, t);
		if (f == DXGI_FORMAT_BC1_UNORM) {
			check(err == vr::VRRenderModelError_InvalidTexture, "a compressed texture is refused");
			continue;
		}
		D3D11_TEXTURE2D_DESC s = d;
		s.Usage = D3D11_USAGE_STAGING, s.BindFlags = 0, s.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		dev->CreateTexture2D(&s, nullptr, &st);
		ctx->CopyResource(st, t);
		bool same = true;
		uint32_t first = 0;
		for (UINT mip = 0; mip < 7; mip++) {
			D3D11_MAPPED_SUBRESOURCE m{};
			if (FAILED(ctx->Map(st, mip, D3D11_MAP_READ, 0, &m))) {
				same = false;
				break;
			}
			if (!mip)
				first = *(uint32_t*)m.pData;
			for (UINT y = 0; y < (N >> mip); y++)
				for (UINT x = 0; x < (N >> mip); x++)
					same &= ((uint32_t*)((char*)m.pData + y * m.RowPitch))[x] == first;
			ctx->Unmap(st, mip);
		}
		snprintf(buf, sizeof(buf), "format %d, answered %d, pixel %08x", f, err, first);
		check(err == vr::VRRenderModelError_None && same && first >> 24 == 0xff, "the model's colour is on every pixel and mip", buf);
	}
	frames(5, kEyes);
	return 0;
}

static int copies()
{
	typedef void*(__cdecl * Get)(const char*, vr::EVRInitError*);
	typedef uint32_t(__cdecl * Init)(vr::EVRInitError*, vr::EVRApplicationType, const char*);
	typedef bool(__cdecl * Present)();
	typedef void(__cdecl * Shut)();
	char path[MAX_PATH];
	GetModuleFileNameA(nullptr, path, sizeof(path));
	strcpy(strrchr(path, '\\'), "\\second\\openvr_api.dll");
	HMODULE here = GetModuleHandleA("openvr_api.dll"), second = LoadLibraryA(path);
	check(second && second != here, "a second copy of the DLL is loaded");
	if (!second)
		return 1;
	auto get = (Get)(void*)GetProcAddress(second, "VR_GetGenericInterface");
	auto init = (Init)(void*)GetProcAddress(second, "VR_InitInternal2");
	auto present = (Present)(void*)GetProcAddress(second, "VR_IsHmdPresent");
	auto shut = (Shut)(void*)GetProcAddress(second, "VR_ShutdownInternal");

	frames(5, kEyes);
	vr::EVRInitError err = vr::VRInitError_Unknown;
	auto* sys = (vr::IVRSystem*)get(vr::IVRSystem_Version, &err);
	check(sys && err == vr::VRInitError_None, "the copy that didn't start VR hands out IVRSystem (618)");
	if (sys) {
		uint32_t w = 0, h = 0;
		sys->GetRecommendedRenderTargetSize(&w, &h);
		vr::VRControllerState_t st{};
		sys->GetControllerState(1, &st, sizeof(st));
		check(w && h && sys == vr::VRSystem(), "it is the running copy's, controllers and all");
	}
	if (!sys)
		return 1; // the released DLL: a second start would only end it
	check(present(), "VR_IsHmdPresent from the second copy");
	check(init(&err, vr::VRApplication_Scene, nullptr) != 0 && err == vr::VRInitError_None, "VR_Init from the second copy");
	check(get(vr::IVRCompositor_Version, &err) == (void*)vr::VRCompositor(), "its compositor is the running copy's");
	shut();
	frames(30, kEyes);
	check(get(vr::IVRSystem_Version, &err) != nullptr, "VR goes on after the second copy's VR_Shutdown");
	vr::VR_Shutdown();
	check(!get(vr::IVRSystem_Version, &err) && err == vr::VRInitError_Init_NotInitialized, "after the first one's, the second has nothing to hand out");
	return 0;
}

// The same controller read as copies does, from the one copy: a game with one thread whose first read comes after five frames
static int state()
{
	frames(5, kEyes);
	vr::VRControllerState_t st{};
	vr::VRSystem()->GetControllerState(1, &st, sizeof(st));
	frames(5, kEyes);
	check(true, "frames go on after the first controller read");
	return 0;
}

// A movie played the way Unreal's blocking movie player does: VR frames stop and the window goes on by itself. Each second
// has its own colour. Afterwards VR frames come again.
static int window(bool draws)
{
	HWND hwnd = CreateWindowExA(0, "STATIC", "game", WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
	IDXGIDevice* dxgi = nullptr;
	IDXGIAdapter* adapter = nullptr;
	IDXGIFactory* factory = nullptr;
	IDXGISwapChain* chain = nullptr;
	DXGI_SWAP_CHAIN_DESC desc{};
	desc.BufferDesc.Width = 640, desc.BufferDesc.Height = 360;
	desc.BufferDesc.Format = DXGI_FORMAT_R10G10B10A2_UNORM; // Unreal's own choice
	desc.SampleDesc.Count = 1;
	desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	desc.BufferCount = 1;
	desc.OutputWindow = hwnd;
	desc.Windowed = TRUE;
	dev->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
	dxgi->GetAdapter(&adapter);
	adapter->GetParent(__uuidof(IDXGIFactory), (void**)&factory);
	const HRESULT made = factory->CreateSwapChain(dev, &desc, &chain);
	check(SUCCEEDED(made), "the game's window has a swap chain");
	if (FAILED(made))
		return 1;
	ID3D11Texture2D* back = nullptr;
	ID3D11RenderTargetView* view = nullptr;
	chain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
	dev->CreateRenderTargetView(back, nullptr, &view);
	const auto present = [&](const float colour[4]) {
		ctx->ClearRenderTargetView(view, colour);
		return chain->Present(0, 0);
	};
	static const float black[4] = { 0, 0, 0, 1 };
	for (int f = 0; f < 60; f++)
		frames(1, kEyes), present(black); // the game's monitor picture while VR runs: never shown in the headset
	printf("SILENT\n");
	static const float seconds[5][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 1, 1, 0, 0 }, { 1, 0, 1, 0 } }; // see-through, as a window's alpha may be
	const ULONGLONG start = GetTickCount64();
	int shown = 0;
	HRESULT last = S_OK;
	for (ULONGLONG at; (at = GetTickCount64() - start) < 5000; Sleep(16))
		if (draws)
			last = present(seconds[at / 1000]), shown++;
	printf("WINDOW %d frames\n", shown);
	check(SUCCEEDED(last), "the window draws on");
	const ULONGLONG again = GetTickCount64();
	frames(60, kEyes);
	printf("AGAIN 60 frames in %llu ms\n", (unsigned long long)(GetTickCount64() - again));
	for (int f = 0; f < 60; f++)
		frames(1, kEyes), present(black);
	check(true, "VR frames go on after the movie");
	view->Release(), back->Release(), chain->Release(), factory->Release(), adapter->Release(), dxgi->Release();
	DestroyWindow(hwnd);
	return 0;
}

// The struct-returning methods, called as an MSVC-built game calls them (the struct's pointer after `this`; i386: thiscall)
#ifdef __i386__
#define MSVC_MEMBER __thiscall
#else
#define MSVC_MEMBER __cdecl
#endif
typedef vr::HmdMatrix44_t*(MSVC_MEMBER* MsvcProj)(void* self, vr::HmdMatrix44_t* ret, vr::EVREye, float, float);
typedef vr::HmdMatrix34_t*(MSVC_MEMBER* MsvcEyeToHead)(void* self, vr::HmdMatrix34_t* ret, vr::EVREye);
template <typename T>
static int slot_of(T mfp)
{
	// GCC's pointer to a virtual member: 1 + the byte offset in the table
	ptrdiff_t raw;
	memcpy(&raw, &mfp, sizeof(raw));
	return (int)((raw - 1) / (ptrdiff_t)sizeof(void*));
}
static void* vslot(void* obj, int slot) { return (*(void***)obj)[slot]; }

// Both eyes side by side in one texture, 310 pictures; each picture the game asks what OpenVR games ask for their view and hands
static void asks(vr::IVRSystem* sys)
{
	D3D11_TEXTURE2D_DESC d{};
	d.Width = 1024, d.Height = 512, d.MipLevels = d.ArraySize = 1, d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1, d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	ID3D11Texture2D* both = nullptr;
	ID3D11RenderTargetView* view = nullptr;
	dev->CreateTexture2D(&d, nullptr, &both);
	dev->CreateRenderTargetView(both, nullptr, &view);
	uint32_t w = 0, h = 0;
	sys->GetRecommendedRenderTargetSize(&w, &h);
	float l = 0, r = 0, t = 0, b = 0;
	sys->GetProjectionRaw(vr::Eye_Left, &l, &r, &t, &b);
	char buf[160];
	snprintf(buf, sizeof(buf), "left %.4f right %.4f top %.4f bottom %.4f", l, r, t, b);
	check(l < -1.8f && r > 0.9f && r < 1.0f, "the left eye's edges are PS VR2's", buf);
	float side = 0;
	for (int f = 0; f < 310; f++) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		for (int e = 0; e < 2; e++) {
			vr::HmdMatrix44_t proj;
			vr::HmdMatrix34_t at;
			((MsvcProj)vslot(sys, slot_of(&vr::IVRSystem::GetProjectionMatrix)))(sys, &proj, (vr::EVREye)e, 0.1f, 1000.0f);
			((MsvcEyeToHead)vslot(sys, slot_of(&vr::IVRSystem::GetEyeToHeadTransform)))(sys, &at, (vr::EVREye)e);
		}
		vr::TrackedDevicePose_t ahead[vr::k_unMaxTrackedDeviceCount];
		sys->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.02f, ahead, vr::k_unMaxTrackedDeviceCount);
		vr::RenderModel_ComponentState_t tip{};
		vr::RenderModel_ControllerMode_State_t mode{};
		vr::VRRenderModels()->GetComponentState("oculus_quest2_controller_right", "tip", nullptr, &mode, &tip);
		if (f == 309) {
			// by the name the right hand reports for itself, as SteamVR's Unity plugin asks once the hands are there
			// (Gorilla Tag 703): SteamVR's tip on a Quest 2 controller, 1.7 cm left, 2.5 down and 2.5 back of the hand,
			// turned 37.4 degrees down. Before the runtime names the hands' profile there is no hand to ask.
			const vr::HmdMatrix34_t& m = tip.mTrackingToComponentLocal;
			snprintf(buf, sizeof(buf), "%.4f %.4f %.4f, -z up %.3f", m.m[0][3], m.m[1][3], m.m[2][3], -m.m[1][2]);
			check(fabsf(m.m[0][3] + 0.016694f) < 1e-3f && fabsf(m.m[1][3] + 0.02522f) < 1e-3f && fabsf(m.m[2][3] - 0.024687f) < 1e-3f
			        && fabsf(-m.m[1][2] + 0.607f) < 0.01f,
			    "the right controller's tip by its own render model name is its place, not the hand itself", buf);
		}
		// ... and its hands, as 699's game reads them: what they are, their sticks and triggers (GVR_STUB_PRESS)
		for (uint32_t hand = 1; hand <= 2; hand++) {
			vr::VRControllerState_t state{};
			sys->GetControllerState(hand, &state, sizeof(state));
			if (state.rAxis[0].x < side)
				side = state.rAxis[0].x;
			char name[64] = "";
			sys->GetStringTrackedDeviceProperty(hand, vr::Prop_ModelNumber_String, name, sizeof(name));
			sys->GetInt32TrackedDeviceProperty(hand, vr::Prop_Axis0Type_Int32);
		}
		const float colour[4] = { (float)(f & 1), 0, 1, 1 };
		ctx->ClearRenderTargetView(view, colour);
		vr::Texture_t tex = { both, vr::TextureType_DirectX, vr::ColorSpace_Auto };
		const vr::VRTextureBounds_t half[2] = { { 0, 0, .5f, 1 }, { .5f, 0, 1, 1 } };
		for (int e = 0; e < 2; e++)
			if (vr::VRCompositor()->Submit((vr::EVREye)e, &tex, &half[e]) != vr::VRCompositorError_None && !f)
				check(false, "Submit with bounds");
		vr::VRCompositor()->PostPresentHandoff();
	}
	check(true, "310 pictures of both eyes in one texture");
	snprintf(buf, sizeof(buf), "%.2f", side);
	check(side > -0.77f && side < -0.75f, "the game gets the right stick as far as it is pushed", buf);
}

int main(int argc, char** argv)
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	CreateThread(nullptr, 0, watchdog, (LPVOID)(uintptr_t)30000, 0, nullptr);
	const std::string mode = argc > 1 ? argv[1] : "skybox";

	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	check(sys && err == vr::VRInitError_None, "VR_Init");
	if (!sys)
		return done();
	D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	check(dev != nullptr, "D3D11CreateDevice");
	if (!dev)
		return done();
	for (int i = 0; i < 2; i++) {
		D3D11_TEXTURE2D_DESC d{};
		d.Width = d.Height = 512;
		d.MipLevels = d.ArraySize = 1;
		d.Format = mode == "eyes" ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = mode == "eyes" ? 4 : 1;
		d.BindFlags = D3D11_BIND_RENDER_TARGET | (mode == "eyes" ? 0 : D3D11_BIND_SHADER_RESOURCE);
		dev->CreateTexture2D(&d, nullptr, &eye[i]);
		dev->CreateRenderTargetView(eye[i], nullptr, &rtv[i]);
	}
	if (mode == "skybox")
		skybox();
	else if (mode == "formats")
		formats();
	else if (mode == "none")
		none();
	else if (mode == "model")
		model();
	else if (mode == "placed")
		placed();
	else if (mode == "alpha")
		alpha();
	else if (mode == "copies")
		copies();
	else if (mode == "state")
		state();
	else if (mode == "asks")
		asks(sys);
	else if (mode == "window" || mode == "still")
		window(mode == "window");
	else {
		// half of full in linear light: 188 of 255 as the headset's picture stores it
		static const float half[2][4] = { { .5f, 0, 0, 1 }, { 0, .5f, 0, 1 } };
		frames(130, half);
		check(true, "130 frames of 16-bit float eye pictures with 4 samples");
	}
	if (mode != "copies")
		vr::VR_Shutdown();
	return done();
}
