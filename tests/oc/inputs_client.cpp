// What a SteamVR binding file can ask of a button besides "click": held, single, long, double, a toggle_button and a
// button that sets an analog action (scalar_constant). cyubeVR (/gvr 650, 658) binds all its buttons as held and got
// 11 of 69 actions; Blade & Sorcery's alternate use and repel are constants on A and X.
//
// The stand-in runtime presses the buttons (GVR_STUB_PRESS, run_inputs.sh); this game writes its own manifest and
// Touch bindings, asks for every action for any hand and for each hand, as Unity does, and compares
// when each action was on with when SteamVR would have it on.
//
// Prints CHECK lines and CLIENT PASS / CLIENT FAIL (n).
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <stdio.h>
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

static DWORD WINAPI watchdog(LPVOID)
{
	Sleep(60000);
	printf("CHECK FAIL watchdog: the client hung\nCLIENT FAIL (hang)\n");
	fflush(stdout);
	TerminateProcess(GetCurrentProcess(), 3);
	return 0;
}

static const char kManifest[] = R"({
 "default_bindings": [ { "controller_type": "oculus_touch", "binding_url": "touch.json" } ],
 "actions": [
  { "name": "/actions/main/in/First", "type": "boolean" },
  { "name": "/actions/main/in/PlaceBlock", "type": "boolean" },
  { "name": "/actions/main/in/Grab", "type": "boolean" },
  { "name": "/actions/main/in/GrabGrip", "type": "boolean" },
  { "name": "/actions/main/in/Bucket", "type": "boolean" },
  { "name": "/actions/main/in/Use", "type": "vector1" },
  { "name": "/actions/main/in/ShortLong", "type": "boolean" },
  { "name": "/actions/main/in/Single", "type": "boolean" },
  { "name": "/actions/main/in/Menu", "type": "boolean" },
  { "name": "/actions/main/in/Map", "type": "boolean" },
  { "name": "/actions/main/in/Crouch", "type": "boolean" },
  { "name": "/actions/main/in/Long", "type": "boolean" },
  { "name": "/actions/main/in/Recenter", "type": "boolean" },
  { "name": "/actions/main/in/Both", "type": "boolean" },
  { "name": "/actions/main/in/Clicked", "type": "vector1" },
  { "name": "/actions/main/in/Pulled", "type": "vector1" },
  { "name": "/actions/main/in/ClickedAndPulled", "type": "vector1" },
  { "name": "/actions/main/out/Buzz", "type": "vibration" }
 ],
 "action_sets": [ { "name": "/actions/main", "usage": "leftright" } ],
 "localization": []
})";

static const char kTouch[] = R"({
 "controller_type": "oculus_touch", "name": "test",
 "bindings": { "/actions/main": {
 "haptics": [ { "output": "/actions/main/out/Buzz", "path": "/user/hand/right/output/haptic" } ], "sources": [
  { "mode": "button", "path": "/user/hand/right/input/trigger", "inputs": { "click": { "output": "/actions/main/in/First" } } },
  { "mode": "button", "path": "/user/hand/right/input/trigger", "inputs": { "held": { "output": "/actions/main/in/PlaceBlock" } } },
  { "mode": "button", "path": "/user/hand/right/input/trigger", "inputs": { "held": { "output": "/actions/main/in/grab" } } },
  { "mode": "button", "path": "/user/hand/right/input/grip", "inputs": { "held": { "output": "/actions/main/in/GrabGrip" } } },
  { "mode": "button", "path": "/user/hand/right/input/a", "inputs": { "held": { "output": "/actions/main/in/Bucket" } } },
  { "mode": "scalar_constant", "path": "/user/hand/right/input/a", "inputs": { "value": { "output": "/actions/main/in/Use" } } },
  { "mode": "button", "path": "/user/hand/right/input/a", "parameters": { "long_press_delay": "0.5" },
    "inputs": { "long": { "output": "/actions/main/in/ShortLong" } } },
  { "mode": "complex_button", "path": "/user/hand/left/input/y",
    "inputs": { "single": { "output": "/actions/main/in/Single" }, "double": { "output": "/actions/main/in/Menu" } } },
  { "mode": "button", "path": "/user/hand/left/input/y", "inputs": { "double": { "output": "/actions/main/in/Map" } } },
  { "mode": "toggle_button", "path": "/user/hand/left/input/joystick", "inputs": { "click": { "output": "/actions/main/in/Crouch" } } },
  { "mode": "button", "path": "/user/hand/left/input/grip", "inputs": { "long": { "output": "/actions/main/in/Long" } } },
  { "mode": "button", "path": "/user/hand/left/input/grip", "parameters": { "long_press_delay": 0.5, "long_press_expiry": 1.2 },
    "inputs": { "long": { "output": "/actions/main/in/Recenter" } } },
  { "mode": "button", "path": "/user/hand/right/input/b", "inputs": { "click": { "output": "/actions/main/in/Both" } } },
  { "mode": "button", "path": "/user/hand/left/input/x", "inputs": { "long": { "output": "/actions/main/in/Both" } } },
  { "mode": "trigger", "path": "/user/hand/left/input/trigger", "inputs": { "click": { "output": "/actions/main/in/clicked" }, "pull": { "output": "/actions/main/in/Pulled" } } },
  { "mode": "trigger", "path": "/user/hand/left/input/trigger", "inputs": { "click": { "output": "/actions/main/in/ClickedAndPulled" }, "pull": { "output": "/actions/main/in/ClickedAndPulled" } } }
 ] } }
})";

struct Span {
	double from, to; // ms on the stand-in runtime's clock
};
struct Want {
	const char* name;
	const char* what;
	std::vector<Span> on;
	vr::VRActionHandle_t handle = 0;
	std::vector<Span> seen;
	bool last = false;
	int changes = 0, active = 0;
	bool one_hand = false, both_hands = false;
	float number = 0; // an analog action: on while it reads this
};

static bool write_file(const char* name, const char* text)
{
	FILE* f = fopen(name, "wb");
	if (!f)
		return false;
	fwrite(text, 1, strlen(text), f);
	fclose(f);
	return true;
}

int main()
{
	setvbuf(stdout, nullptr, _IONBF, 0);
	CreateThread(nullptr, 0, watchdog, nullptr, 0, nullptr);
	vr::EVRInitError err = vr::VRInitError_None;
	vr::IVRSystem* sys = vr::VR_Init(&err, vr::VRApplication_Scene);
	check(sys && err == vr::VRInitError_None, "VR_Init");
	if (!sys)
		return 1;
	write_file("actions.json", kManifest);
	write_file("touch.json", kTouch);
	char path[MAX_PATH];
	GetFullPathNameA("actions.json", sizeof path, path, nullptr);
	vr::IVRInput* in = vr::VRInput();
	check(in->SetActionManifestPath(path) == vr::VRInputError_None, "SetActionManifestPath");

	// what run_inputs.sh presses, as SteamVR would tell it
	std::vector<Want> want = {
		{ "First", "a plain click", { { 500, 1500 } } },
		{ "PlaceBlock", "a trigger's held is on from the press to the release", { { 500, 1500 } } },
		{ "Grab", "a second action held on the same trigger", { { 500, 1500 } } },
		{ "GrabGrip", "a grip's held", { { 1700, 1900 } } },
		{ "Bucket", "a button's held", { { 2000, 2800 } } },
		{ "Use", "a button that sets an analog action to 1", { { 2000, 2800 } }, 0, {}, false, 0, 0, false, false, 1 },
		{ "ShortLong", "long, after the 0.5 s its binding asks for", { { 2500, 2800 } } },
		{ "Single", "single is every press", { { 3000, 3100 }, { 3250, 3400 }, { 8000, 8100 } } },
		{ "Menu", "double, at the second press, and not for one press read twice", { { 3250, 3400 } } },
		{ "Map", "a second action on the same double", { { 3250, 3400 } } },
		{ "Crouch", "a toggle button stays on until the next press", { { 4000, 4400 } } },
		{ "Long", "long, after SteamVR's own 1 s", { { 6000, 6700 } } },
		{ "Recenter", "long with an expiry goes off again", { { 5500, 6200 } } },
		{ "Both", "a click beside a long press on another button", { { 7000, 7300 } } },
		// I Expect You To Die 2 (/gvr 578): its trigger and grip are numbers bound to a click, and a trigger 0.8 in did nothing
		{ "Clicked", "a click bound to a number is 1 from the click on, and nothing before it", { { 8800, 9100 } }, 0, {}, false, 0, 0, false, false, 1 },
		{ "Pulled", "a pull is the trigger's own value", { { 8800, 9100 } }, 0, {}, false, 0, 0, false, false, 0.8f },
		{ "ClickedAndPulled", "with both, the trigger's own value", { { 8800, 9100 } }, 0, {}, false, 0, 0, false, false, 0.8f },
	};
	vr::VRInputValueHandle_t hands[2] = {};
	in->GetInputSourceHandle("/user/hand/left", &hands[0]);
	in->GetInputSourceHandle("/user/hand/right", &hands[1]);
	vr::VRActionSetHandle_t set = 0;
	in->GetActionSetHandle("/actions/main", &set);
	for (auto& w : want)
		in->GetActionHandle((std::string("/actions/main/in/") + w.name).c_str(), &w.handle);

	vr::VRActionHandle_t buzz = 0;
	in->GetActionHandle("/actions/main/out/Buzz", &buzz);

	uint32_t wd = 0, ht = 0;
	sys->GetRecommendedRenderTargetSize(&wd, &ht);
	ID3D11Device* dev = nullptr;
	ID3D11DeviceContext* ctx = nullptr;
	if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx))) {
		printf("CLIENT FAIL (no D3D11)\n");
		return 1;
	}
	D3D11_TEXTURE2D_DESC d{};
	d.Width = 256;
	d.Height = 256;
	d.MipLevels = d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	ID3D11Texture2D* eye = nullptr;
	dev->CreateTexture2D(&d, nullptr, &eye);

	const auto wall = [] { LARGE_INTEGER f, c; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c); return c.QuadPart * 1000.0 / f.QuadPart; };
	// The clock: the first action's press is at 500 ms
	double zero = 0, now = 0;
	const double start = wall();
	vr::EVRInputError worst = vr::VRInputError_None;
	while ((!zero && wall() - start < 20000) || (zero && now < 9800)) {
		vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
		vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
		vr::Texture_t tex = { eye, vr::TextureType_DirectX, vr::ColorSpace_Gamma };
		vr::VRCompositor()->Submit(vr::Eye_Left, &tex);
		vr::VRCompositor()->Submit(vr::Eye_Right, &tex);
		vr::VRActiveActionSet_t active{};
		active.ulActionSet = set;
		in->UpdateActionState(&active, sizeof active, 1);
		for (auto& w : want) {
			bool on = false, changed = false, other = false;
			// any hand, then each one, as Unity's SteamVR plugin does every frame (Vertigo Remastered's menu is a double press, and
			// one press already opened it: /gvr 566)
			for (int hand = 0; hand < 3; hand++) {
				vr::EVRInputError e;
				const vr::VRInputValueHandle_t from = hand ? hands[hand - 1] : vr::k_ulInvalidInputValueHandle;
				if (w.number) {
					vr::InputAnalogActionData_t a{};
					e = in->GetAnalogActionData(w.handle, &a, sizeof a, from);
					on = hand ? on : fabsf(a.x - w.number) < 0.01f;
					w.active += a.bActive;
				} else {
					vr::InputDigitalActionData_t a{};
					e = in->GetDigitalActionData(w.handle, &a, sizeof a, from);
					w.one_hand |= hand && a.bState;
					w.both_hands |= hand == 2 && a.bState && other;
					other = a.bState;
					on = hand ? on : a.bState;
					changed |= !hand && a.bChanged;
					w.active += a.bActive;
				}
				if (e != vr::VRInputError_None)
					worst = e;
			}
			if (!zero && !strcmp(w.name, "First") && on)
				zero = wall() - 500;
			now = zero ? wall() - zero : 0;
			w.changes += changed;
			if (on && !w.last)
				w.seen.push_back({ now, 1e9 });
			if (!on && w.last)
				w.seen.back().to = now;
			w.last = on;
		}
	}
	check(worst == vr::VRInputError_None, "no action data call failed");
	// Vibrations with numbers SteamVR takes and OpenXR doesn't: one ended Fruit Ninja VR 2 (/gvr 655)
	const float odd[][3] = { // length, frequency, strength
		{ 0.1f, 160, 0.5f }, { 0.1f, -1, 0.5f }, { 0.1f, 160, 4 }, { 5, 80, 1 }, { 0, 0, 1 }, { -1, 1, -1 }, { NAN, NAN, NAN }, { INFINITY, INFINITY, INFINITY },
		{ 0.1f, -121000, 1 },
	};
	bool taken = true;
	for (const auto& o : odd)
		taken &= in->TriggerHapticVibrationAction(buzz, 0, o[0], o[1], o[2], vr::k_ulInvalidInputValueHandle) == vr::VRInputError_None;
	check(taken, "vibrations with any numbers leave the game running");
	for (const auto& w : want) {
		std::string seen, expected;
		char b[64];
		bool ok = w.seen.size() == w.on.size();
		for (const auto& s : w.seen) {
			snprintf(b, sizeof b, " %.0f-%.0f", s.from, s.to);
			seen += b;
		}
		for (size_t i = 0; i < w.on.size(); i++) {
			snprintf(b, sizeof b, " %.0f-%.0f", w.on[i].from, w.on[i].to);
			expected += b;
			// a frame or two late, and a little early: long presses are judged at the frame's display time
			if (ok && (fabs(w.seen[i].from - w.on[i].from) > 90 || fabs(w.seen[i].to - w.on[i].to) > 90))
				ok = false;
		}
		const std::string line = std::string(w.name) + " on" + (seen.empty() ? " never" : seen) + " ms, should be" + expected
		    + (w.active ? "" : ", not bound at all");
		check(ok, w.what, line.c_str());
		if (ok && !w.number && (!w.one_hand || w.both_hands))
			check(false, "the hand that pressed has it, the other one doesn't", w.name);
		if (ok && !strcmp(w.name, "Both")) {
			snprintf(b, sizeof b, "%d of 2", w.changes);
			check(w.changes == 2, "its press and its release are both told as changes", b);
		}
	}
	vr::VR_Shutdown();
	printf(g_fail ? "CLIENT FAIL (%d)\n" : "CLIENT PASS\n", g_fail);
	return g_fail ? 1 : 0;
}
