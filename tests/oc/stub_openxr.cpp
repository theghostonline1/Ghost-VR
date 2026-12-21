// A stand-in OpenXR runtime (Windows DLL) so OpenComposite can be run under Wine on the Mac.
//
// It answers what OpenComposite asks during VR_Init and a frame loop: one D3D11 system with two 1984x2048 views
// (PS VR2's base eye size), the session state walk to FOCUSED, swapchains backed by real D3D11 textures made on
// the session's device, frame pacing at 90 Hz, still poses, and empty action states. It logs every call it does not
// know, and after frame 60 it reads back the centre pixel of each projection view so a test can check that what the
// app submitted reached the runtime. Not a headset: no lens maths, no input.
//
//   GVR_STUB_LOG   file for its log lines (default gvr_stub_openxr.log in the working directory)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "loader_interfaces.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#define EXPORT extern "C" __declspec(dllexport)

static std::recursive_mutex g_lock;
static FILE* g_log;

static void logf(const char* fmt, ...)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	if (!g_log) {
		const char* p = getenv("GVR_STUB_LOG");
		g_log = fopen(p && *p ? p : "gvr_stub_openxr.log", "w");
		if (!g_log)
			g_log = stderr;
	}
	va_list ap;
	va_start(ap, fmt);
	vfprintf(g_log, fmt, ap);
	va_end(ap);
	fputc('\n', g_log);
	fflush(g_log);
}

static XrTime now_ns()
{
	static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
	LARGE_INTEGER c;
	QueryPerformanceCounter(&c);
	return (XrTime)((double)c.QuadPart * 1e9 / (double)freq.QuadPart);
}

// ---- objects ----------------------------------------------------------------------------------------------------

static const uint32_t kEyeW = 1984, kEyeH = 2048;
static const XrSystemId kSystem = 0x5053; // any non-null id
static const XrTime kPeriod = 11111111; // 90 Hz

struct Instance {
	std::deque<XrEventDataBuffer> events;
	bool reattach = false; // XR_PS5XR_reattach_action_sets enabled
};
struct Swapchain;
struct Session {
	Instance* inst = nullptr;
	ID3D11Device* dev = nullptr;
	XrSessionState state = XR_SESSION_STATE_UNKNOWN;
	bool running = false;
	XrTime nextFrame = 0;
	uint64_t frames = 0, framesWithLayers = 0;
	std::set<Swapchain*> swapchains;
	bool attached = false, profileSent = false; // GVR_STUB_PROFILE: like PS5XR, a profile after the first sync
};
struct Swapchain {
	Session* sess = nullptr;
	XrSwapchainCreateInfo info{};
	std::vector<ID3D11Texture2D*> images;
	uint32_t next = 0;
	int lastReleased = -1;
};
struct Space {
	Session* sess;
	bool view;
	XrAction action = XR_NULL_HANDLE; // an action space's
	XrPath hand = XR_NULL_PATH;
	XrReferenceSpaceType ref = (XrReferenceSpaceType)0; // a reference space's type (0: an action space)
};
struct ActionSet {
	Instance* inst;
	std::string name;
};
struct Action {
	ActionSet* set;
	std::string name;
	XrActionType type;
};

static std::set<Instance*> g_instances;
static std::set<Session*> g_sessions;
// Destroyed swapchains stay allocated (never reused) so a layer naming one can be caught, as PS5XR would read freed images
static std::set<Swapchain*> g_live_swapchains, g_dead_swapchains;
static volatile LONG g_dead_layer_uses;
static std::vector<std::string> g_paths(1); // XrPath n = g_paths[n]; 0 = XR_NULL_PATH

static const char* kSessionStateNames[] = { "UNKNOWN", "IDLE", "READY", "SYNCHRONIZED", "VISIBLE", "FOCUSED", "STOPPING", "LOSS_PENDING", "EXITING" };

// DXVK's IDXGIVkInteropDevice (dxvk-interop.h's order)
struct VkInteropDevice {
	struct Vtbl {
		HRESULT(STDMETHODCALLTYPE* QueryInterface)(void*, REFIID, void**);
		ULONG(STDMETHODCALLTYPE* AddRef)(void*);
		ULONG(STDMETHODCALLTYPE* Release)(void*);
		void(STDMETHODCALLTYPE* GetVulkanHandles)(void*, void** instance, void** physical, void** device);
		void* GetSubmissionQueue;
		void* TransitionSurfaceLayout;
		void(STDMETHODCALLTYPE* FlushRenderingCommands)(void*);
		void(STDMETHODCALLTYPE* LockSubmissionQueue)(void*);
		void(STDMETHODCALLTYPE* ReleaseSubmissionQueue)(void*);
	} * lpVtbl;
};
static const GUID kIID_IDXGIVkInteropDevice = { 0xe2ef5fa5, 0xdc21, 0x4af7, { 0x90, 0xc4, 0xf6, 0x7e, 0xf6, 0xa0, 0x93, 0x23 } };

// GVR_STUB_WINEOPENXR=1: the game's queue as wineopenxr.dll holds it on the console (pc/wineopenxr/pe/wineopenxr.c
// queue_lock/queue_unlock): DXVK's submission queue locked around every runtime call that touches the queue, a
// FlushRenderingCommands first where wineopenxr drains (CreateSession, DestroySession, ReleaseSwapchainImage,
// DestroySwapchain), and PS5XR's vkDeviceWaitIdle on the game's device when a swapchain goes (xr_vulkan.c).
static bool stub_wineopenxr()
{
	const char* e = getenv("GVR_STUB_WINEOPENXR");
	return e && *e == '1';
}
static VkInteropDevice* interop_of(ID3D11Device* dev)
{
	VkInteropDevice* interop = nullptr;
	if (FAILED(dev->QueryInterface(kIID_IDXGIVkInteropDevice, (void**)&interop)))
		return nullptr;
	return interop;
}
static void wxr_queue_lock(ID3D11Device* dev, bool drain)
{
	if (!stub_wineopenxr() || !dev)
		return;
	if (VkInteropDevice* i = interop_of(dev)) {
		if (drain)
			i->lpVtbl->FlushRenderingCommands(i);
		i->lpVtbl->LockSubmissionQueue(i);
		i->lpVtbl->Release(i);
	}
}
static void wxr_queue_unlock(ID3D11Device* dev)
{
	if (!stub_wineopenxr() || !dev)
		return;
	if (VkInteropDevice* i = interop_of(dev)) {
		i->lpVtbl->ReleaseSubmissionQueue(i);
		i->lpVtbl->Release(i);
	}
}
static void wxr_device_wait_idle(ID3D11Device* dev)
{
	if (!stub_wineopenxr() || !dev)
		return;
	static auto wait = (LONG(WINAPI*)(void*))GetProcAddress(LoadLibraryA("vulkan-1.dll"), "vkDeviceWaitIdle");
	if (VkInteropDevice* i = interop_of(dev)) {
		void *inst = nullptr, *phys = nullptr, *vkdev = nullptr;
		i->lpVtbl->GetVulkanHandles(i, &inst, &phys, &vkdev);
		if (wait && vkdev)
			wait(vkdev);
		i->lpVtbl->Release(i);
	}
}

static void push_state(Session* s, XrSessionState st)
{
	s->state = st;
	XrEventDataBuffer buf{ XR_TYPE_EVENT_DATA_BUFFER };
	auto* e = (XrEventDataSessionStateChanged*)&buf;
	e->type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
	e->next = nullptr;
	e->session = (XrSession)s;
	e->state = st;
	e->time = now_ns();
	s->inst->events.push_back(buf);
	logf("session %p -> %s", (void*)s, (unsigned)st < 9 ? kSessionStateNames[st] : "?");
}

// ---- instance -------------------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateInstanceExtensionProperties(const char* layer, uint32_t cap, uint32_t* count, XrExtensionProperties* props)
{
	// D3D11 for the app, Vulkan because PS5XR offers it too and DXVK's OpenVR helper asks OpenComposite for Vulkan
	// extensions as soon as a D3D11 device is made
	// OpenGL because wineopenxr offers it since 1.4.2: OpenComposite mustn't take it (run.sh looks; it has its own bridge)
	// GVR_STUB_REATTACH=1 adds PS5XR's XR_PS5XR_reattach_action_sets (a second attach replaces the sets)
	static const struct { const char* name; uint32_t ver; } exts[] = { { XR_KHR_D3D11_ENABLE_EXTENSION_NAME, XR_KHR_D3D11_enable_SPEC_VERSION },
		{ "XR_KHR_vulkan_enable", 8 }, { "XR_KHR_opengl_enable", 10 }, { XR_KHR_COMPOSITION_LAYER_COLOR_SCALE_BIAS_EXTENSION_NAME, 5 },
		{ "XR_PS5XR_reattach_action_sets", 1 } };
	const char* re = getenv("GVR_STUB_REATTACH");
	const uint32_t n = sizeof(exts) / sizeof(exts[0]) - (re && *re == '1' ? 0 : 1);
	*count = n;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < n)
		return XR_ERROR_SIZE_INSUFFICIENT;
	for (uint32_t i = 0; i < n; i++) {
		strcpy(props[i].extensionName, exts[i].name);
		props[i].extensionVersion = exts[i].ver;
	}
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateApiLayerProperties(uint32_t cap, uint32_t* count, XrApiLayerProperties*)
{
	*count = 0;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateInstance(const XrInstanceCreateInfo* info, XrInstance* out)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	std::string exts;
	for (uint32_t i = 0; i < info->enabledExtensionCount; i++)
		exts += std::string(" ") + info->enabledExtensionNames[i];
	logf("xrCreateInstance app='%s' engine='%s' extensions:%s", info->applicationInfo.applicationName, info->applicationInfo.engineName, exts.c_str());
	auto* i = new Instance;
	for (uint32_t k = 0; k < info->enabledExtensionCount; k++)
		i->reattach |= !strcmp(info->enabledExtensionNames[k], "XR_PS5XR_reattach_action_sets");
	g_instances.insert(i);
	*out = (XrInstance)i;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroyInstance(XrInstance inst)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	logf("xrDestroyInstance");
	g_instances.erase((Instance*)inst);
	delete (Instance*)inst;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetInstanceProperties(XrInstance, XrInstanceProperties* p)
{
	p->runtimeVersion = XR_MAKE_VERSION(0, 1, 0);
	strcpy(p->runtimeName, "Ghost VR stub runtime");
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrPollEvent(XrInstance inst, XrEventDataBuffer* buf)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* i = (Instance*)inst;
	if (i->events.empty())
		return XR_EVENT_UNAVAILABLE;
	*buf = i->events.front();
	i->events.pop_front();
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrResultToString(XrInstance, XrResult r, char buffer[XR_MAX_RESULT_STRING_SIZE])
{
	snprintf(buffer, XR_MAX_RESULT_STRING_SIZE, "XR_RESULT_%d", (int)r);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrStructureTypeToString(XrInstance, XrStructureType t, char buffer[XR_MAX_STRUCTURE_NAME_SIZE])
{
	snprintf(buffer, XR_MAX_STRUCTURE_NAME_SIZE, "XR_TYPE_%d", (int)t);
	return XR_SUCCESS;
}

// ---- system ---------------------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetSystem(XrInstance, const XrSystemGetInfo* info, XrSystemId* id)
{
	if (info->formFactor != XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY)
		return XR_ERROR_FORM_FACTOR_UNSUPPORTED;
	*id = kSystem;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetSystemProperties(XrInstance, XrSystemId, XrSystemProperties* p)
{
	p->systemId = kSystem;
	p->vendorId = 0x054c;
	strcpy(p->systemName, "Ghost VR stub (PS VR2 sizes)");
	p->graphicsProperties.maxSwapchainImageWidth = 4096;
	p->graphicsProperties.maxSwapchainImageHeight = 4096;
	p->graphicsProperties.maxLayerCount = 16;
	p->trackingProperties.orientationTracking = XR_TRUE;
	p->trackingProperties.positionTracking = XR_TRUE;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateViewConfigurations(XrInstance, XrSystemId, uint32_t cap, uint32_t* count, XrViewConfigurationType* types)
{
	*count = 1;
	if (cap >= 1)
		types[0] = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetViewConfigurationProperties(XrInstance, XrSystemId, XrViewConfigurationType t, XrViewConfigurationProperties* p)
{
	if (t != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
		return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
	p->viewConfigurationType = t;
	p->fovMutable = XR_TRUE;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateViewConfigurationViews(XrInstance, XrSystemId, XrViewConfigurationType t, uint32_t cap, uint32_t* count, XrViewConfigurationView* v)
{
	if (t != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO)
		return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
	*count = 2;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < 2)
		return XR_ERROR_SIZE_INSUFFICIENT;
	for (int i = 0; i < 2; i++) {
		v[i].recommendedImageRectWidth = kEyeW;
		v[i].recommendedImageRectHeight = kEyeH;
		v[i].maxImageRectWidth = 4096;
		v[i].maxImageRectHeight = 4096;
		v[i].recommendedSwapchainSampleCount = 1;
		v[i].maxSwapchainSampleCount = 1;
	}
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateEnvironmentBlendModes(XrInstance, XrSystemId, XrViewConfigurationType, uint32_t cap, uint32_t* count, XrEnvironmentBlendMode* m)
{
	*count = 1;
	if (cap >= 1)
		m[0] = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetD3D11GraphicsRequirementsKHR(XrInstance, XrSystemId, XrGraphicsRequirementsD3D11KHR* r)
{
	// The first adapter DXGI lists, like a single-GPU PC
	memset(&r->adapterLuid, 0, sizeof(r->adapterLuid));
	IDXGIFactory1* f = nullptr;
	if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f)) && f) {
		IDXGIAdapter1* a = nullptr;
		if (SUCCEEDED(f->EnumAdapters1(0, &a)) && a) {
			DXGI_ADAPTER_DESC1 d;
			if (SUCCEEDED(a->GetDesc1(&d)))
				r->adapterLuid = d.AdapterLuid;
			a->Release();
		}
		f->Release();
	}
	r->minFeatureLevel = D3D_FEATURE_LEVEL_11_0;
	logf("xrGetD3D11GraphicsRequirementsKHR luid %08lx:%08lx", (unsigned long)r->adapterLuid.HighPart, (unsigned long)r->adapterLuid.LowPart);
	return XR_SUCCESS;
}

// XR_KHR_vulkan_enable without the Vulkan headers: XrGraphicsRequirementsVulkanKHR's layout
struct GraphicsRequirementsVulkan {
	XrStructureType type;
	void* next;
	XrVersion minApiVersionSupported;
	XrVersion maxApiVersionSupported;
};

static XrResult copy_string(const char* str, uint32_t cap, uint32_t* count, char* buf)
{
	*count = (uint32_t)strlen(str) + 1;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < *count)
		return XR_ERROR_SIZE_INSUFFICIENT;
	memcpy(buf, str, *count);
	return XR_SUCCESS;
}

// What a desktop runtime typically lists (an empty list reaches DXVK as one extension with an empty name)
static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetVulkanInstanceExtensionsKHR(XrInstance, XrSystemId, uint32_t cap, uint32_t* count, char* buf)
{
	return copy_string("VK_KHR_external_memory_capabilities VK_KHR_get_physical_device_properties2", cap, count, buf);
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetVulkanDeviceExtensionsKHR(XrInstance, XrSystemId, uint32_t cap, uint32_t* count, char* buf)
{
	return copy_string("VK_KHR_external_memory VK_KHR_dedicated_allocation", cap, count, buf);
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetVulkanGraphicsRequirementsKHR(XrInstance, XrSystemId, GraphicsRequirementsVulkan* r)
{
	r->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
	r->maxApiVersionSupported = XR_MAKE_VERSION(1, 3, 0);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetVulkanGraphicsDeviceKHR(XrInstance, XrSystemId, void* vkInstance, void* vkPhysicalDevice)
{
	logf("xrGetVulkanGraphicsDeviceKHR: Vulkan sessions are not simulated");
	return XR_ERROR_RUNTIME_FAILURE;
}

// ---- session --------------------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateSession(XrInstance inst, const XrSessionCreateInfo* info, XrSession* out)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	ID3D11Device* dev = nullptr;
	for (auto* n = (const XrBaseInStructure*)info->next; n; n = n->next)
		if (n->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR)
			dev = ((const XrGraphicsBindingD3D11KHR*)n)->device;
	if (!dev) {
		logf("xrCreateSession without a D3D11 binding: refused");
		return XR_ERROR_GRAPHICS_DEVICE_INVALID;
	}
	dev->AddRef();
	wxr_queue_lock(dev, true); // wineopenxr's w_CreateSession
	wxr_queue_unlock(dev);
	auto* s = new Session;
	s->inst = (Instance*)inst;
	s->dev = dev;
	g_sessions.insert(s);
	logf("xrCreateSession %p device %p (%zu sessions)", (void*)s, (void*)dev, g_sessions.size());
	push_state(s, XR_SESSION_STATE_IDLE);
	push_state(s, XR_SESSION_STATE_READY);
	*out = (XrSession)s;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroySession(XrSession sess)
{
	wxr_queue_lock(((Session*)sess)->dev, true); // wineopenxr's w_DestroySession
	wxr_queue_unlock(((Session*)sess)->dev);
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	logf("xrDestroySession %p after %llu frames (%llu with layers)", (void*)s, (unsigned long long)s->frames, (unsigned long long)s->framesWithLayers);
	// Events still queued for this session would point at freed memory
	auto& q = s->inst->events;
	for (auto it = q.begin(); it != q.end();) {
		auto* e = (XrEventDataSessionStateChanged*)&*it;
		// (an interaction profile event names its session at the same place)
		if ((e->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED || e->type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED)
		    && e->session == sess)
			it = q.erase(it);
		else
			++it;
	}
	g_sessions.erase(s);
	s->dev->Release();
	delete s;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrBeginSession(XrSession sess, const XrSessionBeginInfo* info)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	if (s->state != XR_SESSION_STATE_READY)
		return XR_ERROR_SESSION_NOT_READY;
	s->running = true;
	s->nextFrame = now_ns();
	logf("xrBeginSession %p", (void*)s);
	push_state(s, XR_SESSION_STATE_SYNCHRONIZED);
	push_state(s, XR_SESSION_STATE_VISIBLE);
	push_state(s, XR_SESSION_STATE_FOCUSED);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEndSession(XrSession sess)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	s->running = false;
	logf("xrEndSession %p", (void*)s);
	push_state(s, XR_SESSION_STATE_IDLE);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrRequestExitSession(XrSession sess)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	logf("xrRequestExitSession %p", (void*)s);
	push_state(s, XR_SESSION_STATE_STOPPING);
	return XR_SUCCESS;
}

// ---- spaces ---------------------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateReferenceSpaces(XrSession, uint32_t cap, uint32_t* count, XrReferenceSpaceType* t)
{
	static const XrReferenceSpaceType all[] = { XR_REFERENCE_SPACE_TYPE_VIEW, XR_REFERENCE_SPACE_TYPE_LOCAL, XR_REFERENCE_SPACE_TYPE_STAGE };
	*count = 3;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < 3)
		return XR_ERROR_SIZE_INSUFFICIENT;
	memcpy(t, all, sizeof(all));
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateReferenceSpace(XrSession sess, const XrReferenceSpaceCreateInfo* info, XrSpace* out)
{
	Space* sp = new Space{ (Session*)sess, info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW };
	sp->ref = info->referenceSpaceType;
	*out = (XrSpace)sp;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateActionSpace(XrSession sess, const XrActionSpaceCreateInfo* info, XrSpace* out)
{
	*out = (XrSpace) new Space{ (Session*)sess, false, info->action, info->subactionPath };
	return XR_SUCCESS;
}

// GVR_STUB_AIM="px,py,pz,tx,ty,tz": the right hand's aim pose is at p and looks at t, the left one's looks at the floor
// (menu_client.cpp). Unset, every pose sits at the origin.
static int aimed_hand(const Space* sp); // 0 not an aim pose, 1 left, 2 right
static bool g_aim_asked; // the pointer is in use: the presses' clock may start
static XrPosef aim_pose(int hand)
{
	static float a[6];
	static const bool set = sscanf(getenv("GVR_STUB_AIM"), "%f,%f,%f,%f,%f,%f", a, a + 1, a + 2, a + 3, a + 4, a + 5) == 6;
	if (!set || hand == 1)
		return { { -0.7071068f, 0, 0, 0.7071068f }, { -0.2f, -0.3f, 0 } };
	const float dx = a[3] - a[0], dy = a[4] - a[1], dz = a[5] - a[2];
	const float yaw = atan2f(-dx, -dz), pitch = atan2f(dy, sqrtf(dx * dx + dz * dz));
	const float cy = cosf(yaw / 2), sy = sinf(yaw / 2), cp = cosf(pitch / 2), sp = sinf(pitch / 2);
	return { { cy * sp, sy * cp, -sy * sp, cy * cp }, { a[0], a[1], a[2] } };
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroySpace(XrSpace sp)
{
	delete (Space*)sp;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrLocateSpace(XrSpace sp, XrSpace base, XrTime, XrSpaceLocation* loc)
{
	// Everything sits still at the origin; the head is 1.6 m above a standing floor
	loc->pose.orientation = { 0, 0, 0, 1 };
	loc->pose.position = { 0, 0, 0 };
	loc->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT
	    | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
	if (const int hand = getenv("GVR_STUB_AIM") ? aimed_hand((Space*)sp) : 0) {
		g_aim_asked = true;
		loc->pose = aim_pose(hand);
	}
	// GVR_STUB_HEAD="x,y,z,yaw": the head (the view space) is there in every other space, turned yaw degrees to the left
	static float head[4];
	static const bool moved = getenv("GVR_STUB_HEAD") && sscanf(getenv("GVR_STUB_HEAD"), "%f,%f,%f,%f", head, head + 1, head + 2, head + 3) == 4;
	if (moved && ((Space*)sp)->view && !((Space*)base)->view) {
		const float half = head[3] / 57.29578f / 2;
		loc->pose = { { 0, sinf(half), 0, cosf(half) }, { head[0], head[1], head[2] } };
	}
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetReferenceSpaceBoundsRect(XrSession, XrReferenceSpaceType, XrExtent2Df* b)
{
	b->width = b->height = 0;
	return XR_SPACE_BOUNDS_UNAVAILABLE;
}

// ---- views and frames -----------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrLocateViews(XrSession, const XrViewLocateInfo*, XrViewState* st, uint32_t cap, uint32_t* count, XrView* v)
{
	*count = 2;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < 2)
		return XR_ERROR_SIZE_INSUFFICIENT;
	st->viewStateFlags = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT
	    | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT;
	const float a = 0.785398f; // 45 degrees each way
	// GVR_STUB_FOV=out,in,top,bottom: the tangents PS VR2 gives (psvr2: FOV ... in the console's log), each eye wider outwards
	static float t[4];
	static const bool ps = getenv("GVR_STUB_FOV") && sscanf(getenv("GVR_STUB_FOV"), "%f,%f,%f,%f", t, t + 1, t + 2, t + 3) == 4;
	for (int i = 0; i < 2; i++) {
		v[i].pose.orientation = { 0, 0, 0, 1 };
		v[i].pose.position = { i == 0 ? -0.032f : 0.032f, 0, 0 };
		v[i].fov = { -a, a, a, -a };
		if (ps)
			v[i].fov = { -atanf(t[i == 0 ? 0 : 1]), atanf(t[i == 0 ? 1 : 0]), atanf(t[2]), -atanf(t[3]) };
	}
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrWaitFrame(XrSession sess, const XrFrameWaitInfo*, XrFrameState* fs)
{
	Session* s = (Session*)sess;
	XrTime target;
	{
		std::lock_guard<std::recursive_mutex> l(g_lock);
		if (!s->running)
			return XR_ERROR_SESSION_NOT_RUNNING;
		s->nextFrame += kPeriod;
		XrTime t = now_ns();
		if (s->nextFrame < t)
			s->nextFrame = t;
		target = s->nextFrame;
	}
	XrTime wait = target - now_ns();
	if (wait > 0)
		Sleep((DWORD)(wait / 1000000));
	fs->predictedDisplayTime = target + kPeriod;
	fs->predictedDisplayPeriod = kPeriod;
	fs->shouldRender = s->state == XR_SESSION_STATE_VISIBLE || s->state == XR_SESSION_STATE_FOCUSED;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrBeginFrame(XrSession sess, const XrFrameBeginInfo*)
{
	wxr_queue_lock(((Session*)sess)->dev, false);
	wxr_queue_unlock(((Session*)sess)->dev);
	return ((Session*)sess)->running ? XR_SUCCESS : XR_ERROR_SESSION_NOT_RUNNING;
}

static void read_centre(Session* s, Swapchain* sc, const XrRect2Di& rect, const char* what)
{
	if (sc->lastReleased < 0) {
		logf("%s: no image released yet", what);
		return;
	}
	ID3D11Texture2D* src = sc->images[sc->lastReleased];
	D3D11_TEXTURE2D_DESC d;
	src->GetDesc(&d);
	D3D11_TEXTURE2D_DESC sd = d;
	sd.Usage = D3D11_USAGE_STAGING;
	sd.BindFlags = 0;
	sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	sd.MiscFlags = 0;
	sd.MipLevels = 1;
	sd.ArraySize = 1;
	ID3D11Texture2D* st = nullptr;
	if (FAILED(s->dev->CreateTexture2D(&sd, nullptr, &st)) || !st) {
		logf("%s: staging texture failed", what);
		return;
	}
	ID3D11DeviceContext* ctx = nullptr;
	s->dev->GetImmediateContext(&ctx);
	ctx->CopySubresourceRegion(st, 0, 0, 0, 0, src, 0, nullptr);
	D3D11_MAPPED_SUBRESOURCE m;
	if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
		// the centre of the rectangle the layer shows, not of the whole image
		uint32_t cx = rect.extent.width > 0 ? (uint32_t)(rect.offset.x + rect.extent.width / 2) : d.Width / 2;
		uint32_t cy = rect.extent.height > 0 ? (uint32_t)(rect.offset.y + rect.extent.height / 2) : d.Height / 2;
		if (cx >= d.Width || cy >= d.Height) {
			logf("%s: rect outside the %ux%u image", what, d.Width, d.Height);
			ctx->Unmap(st, 0);
			ctx->Release();
			st->Release();
			return;
		}
		const uint8_t* p = (const uint8_t*)m.pData + cy * m.RowPitch + cx * 4;
		bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
		logf("%s: centre pixel rgba %02x %02x %02x %02x (format %d, %ux%u)", what, p[bgra ? 2 : 0], p[1], p[bgra ? 0 : 2], p[3], (int)d.Format,
		    d.Width, d.Height);
		ctx->Unmap(st, 0);
	} else {
		logf("%s: map failed", what);
	}
	ctx->Release();
	st->Release();
}

// A quad's picture as it is seen: the middle of each quarter (top left, top right, bottom left, bottom right), through the
// layer's rectangle, whose height is negative for a picture shown upside down
static void read_quad(Session* s, Swapchain* sc, const XrRect2Di& rect, const char* what)
{
	if (sc->lastReleased < 0)
		return logf("%s: no image released yet", what);
	ID3D11Texture2D* src = sc->images[sc->lastReleased];
	D3D11_TEXTURE2D_DESC d;
	src->GetDesc(&d);
	const bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
	D3D11_TEXTURE2D_DESC sd = d;
	sd.Usage = D3D11_USAGE_STAGING;
	sd.BindFlags = 0;
	sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	sd.MiscFlags = 0;
	sd.MipLevels = sd.ArraySize = 1;
	ID3D11Texture2D* st = nullptr;
	if (FAILED(s->dev->CreateTexture2D(&sd, nullptr, &st)) || !st)
		return logf("%s: staging texture failed", what);
	ID3D11DeviceContext* ctx = nullptr;
	s->dev->GetImmediateContext(&ctx);
	ctx->CopySubresourceRegion(st, 0, 0, 0, 0, src, 0, nullptr);
	D3D11_MAPPED_SUBRESOURCE m;
	if (SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m))) {
		std::string seen;
		for (int q = 0; q < 4; q++) {
			const int x = rect.offset.x + rect.extent.width * (q & 1 ? 3 : 1) / 4, y = rect.offset.y + rect.extent.height * (q & 2 ? 3 : 1) / 4;
			char px[16] = " outside";
			if (x >= 0 && y >= 0 && x < (int)d.Width && y < (int)d.Height) {
				const uint8_t* p = (const uint8_t*)m.pData + y * m.RowPitch + x * 4;
				const uint32_t v = *(const uint32_t*)p;
				if (d.Format == DXGI_FORMAT_R10G10B10A2_UNORM)
					snprintf(px, sizeof(px), " %02x%02x%02x", v >> 2 & 255, v >> 12 & 255, v >> 22 & 255);
				else
					snprintf(px, sizeof(px), " %02x%02x%02x", p[bgra ? 2 : 0], p[1], p[bgra ? 0 : 2]);
			}
			seen += px;
		}
		logf("%s: quarters%s (format %d, %ux%u)", what, seen.c_str(), (int)d.Format, d.Width, d.Height);
		ctx->Unmap(st, 0);
	}
	ctx->Release();
	st->Release();
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEndFrame(XrSession sess, const XrFrameEndInfo* info)
{
	// A runtime reads the layers some time into xrEndFrame (PS5XR records its layer jobs, then waits for the GPU):
	// an app thread that destroys a swapchain meanwhile leaves a layer pointing at freed images. The pause stands for
	// that time; the check below says when it happened.
	// wineopenxr holds the game's queue over PS5XR's whole xrEndFrame (its layer jobs go on that queue and it waits
	// for them): the pause under the lock stands for that. The stub's own read-back below is D3D11 work PS5XR never
	// does, so it runs after the queue is given back (DXVK would wait on itself under the lock).
	wxr_queue_lock(((Session*)sess)->dev, false);
	Sleep(1);
	wxr_queue_unlock(((Session*)sess)->dev);
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	if (!s->running)
		return XR_ERROR_SESSION_NOT_RUNNING;
	for (uint32_t i = 0; i < info->layerCount; i++) {
		const XrCompositionLayerBaseHeader* layer = info->layers[i];
		std::vector<XrSwapchain> used;
		if (layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
			used.push_back(((const XrCompositionLayerQuad*)layer)->subImage.swapchain);
		else if (layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
			for (uint32_t v = 0; v < ((const XrCompositionLayerProjection*)layer)->viewCount; v++)
				used.push_back(((const XrCompositionLayerProjection*)layer)->views[v].subImage.swapchain);
		for (XrSwapchain h : used) {
			if (g_live_swapchains.count((Swapchain*)h))
				continue;
			LONG n = InterlockedIncrement(&g_dead_layer_uses);
			if (n <= 5)
				logf("xrEndFrame: layer %u (type %d) uses a %s swapchain %p", i, (int)layer->type,
				    g_dead_swapchains.count((Swapchain*)h) ? "destroyed" : "unknown", (void*)h);
			return XR_ERROR_HANDLE_INVALID;
		}
	}
	s->frames++;
	if (info->layerCount)
		s->framesWithLayers++;
	// The first frames a quad's swapchain is in (GVR_STUB_QUADS: the formats client)
	static const bool tell_quads = getenv("GVR_STUB_QUADS") != nullptr;
	for (uint32_t i = 0; tell_quads && i < info->layerCount; i++) {
		static std::map<XrSwapchain, int> told;
		const auto* quad = (const XrCompositionLayerQuad*)info->layers[i];
		if (quad->type != XR_TYPE_COMPOSITION_LAYER_QUAD || told[quad->subImage.swapchain]++ >= 2)
			continue;
		char what[64];
		snprintf(what, sizeof(what), "quad %u of %u, swapchain %p", i, info->layerCount, (void*)quad->subImage.swapchain);
		read_quad(s, (Swapchain*)quad->subImage.swapchain, quad->subImage.imageRect, what);
		// its colour scale (XR_KHR_composition_layer_color_scale_bias), as PS5XR multiplies it in: the overlay's colour and alpha
		const XrCompositionLayerColorScaleBiasKHR* cb = nullptr;
		for (const auto* n = (const XrBaseInStructure*)quad->next; n; n = n->next)
			if (n->type == XR_TYPE_COMPOSITION_LAYER_COLOR_SCALE_BIAS_KHR)
				cb = (const XrCompositionLayerColorScaleBiasKHR*)n;
		if (cb)
			logf("%s: scale %.2f %.2f %.2f %.2f", what, cb->colorScale.r, cb->colorScale.g, cb->colorScale.b, cb->colorScale.a);
		else
			logf("%s: scale none", what);
		const XrQuaternionf& o = quad->pose.orientation;
		logf("%s: size %.2f x %.2f, turn %.2f %.2f %.2f %.2f", what, quad->size.width, quad->size.height, o.x, o.y, o.z, o.w);
		// the space it is in and where in it (Gal*Gun 2 692: a menu on the head was drawn still, a metre from the space's middle)
		const XrReferenceSpaceType ref = quad->space ? ((const Space*)quad->space)->ref : (XrReferenceSpaceType)0;
		const char* in = ref == XR_REFERENCE_SPACE_TYPE_VIEW ? "view" : ref == XR_REFERENCE_SPACE_TYPE_LOCAL ? "local"
		    : ref == XR_REFERENCE_SPACE_TYPE_STAGE ? "stage" : ref ? "another" : "action";
		const XrVector3f& at = quad->pose.position;
		logf("%s: in the %s space at %.2f %.2f %.2f", what, in, at.x, at.y, at.z);
	}
	// Every frame in one line, with the colours of a quad that is alone, or has only the pointer's dot with it, now and
	// then (GVR_STUB_FRAMES: the window and menu clients)
	static const bool tell_frames = getenv("GVR_STUB_FRAMES") != nullptr;
	if (tell_frames) {
		static ULONGLONG start = GetTickCount64();
		const auto* quad = info->layerCount ? (const XrCompositionLayerQuad*)info->layers[0] : nullptr;
		bool lone = info->layerCount >= 1 && info->layerCount <= 2;
		for (uint32_t i = 0; i < info->layerCount; i++)
			lone &= info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD;
		logf("at %llu ms: %s", GetTickCount64() - start, !quad ? "nothing" : lone ? "window" : "game");
		static int lones;
		if (lone && lones++ % 20 == 0) {
			const XrVector3f& p = quad->pose.position;
			logf("window %.2f x %.2f m at %.2f %.2f %.2f, flags %llu", quad->size.width, quad->size.height, p.x, p.y, p.z, (unsigned long long)quad->layerFlags);
			read_quad(s, (Swapchain*)quad->subImage.swapchain, quad->subImage.imageRect, "window");
			if (info->layerCount == 2) {
				const auto* dot = (const XrCompositionLayerQuad*)info->layers[1];
				const XrVector3f& d = dot->pose.position;
				logf("dot %.3f m at %.2f %.2f %.2f, flags %llu", dot->size.width, d.x, d.y, d.z, (unsigned long long)dot->layerFlags);
			}
		}
	}
	const XrCompositionLayerProjection* proj = nullptr;
	for (uint32_t i = 0; i < info->layerCount; i++)
		if (info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
			proj = (const XrCompositionLayerProjection*)info->layers[i];
	if (s->frames == 1 || s->frames % 60 == 0) {
		int quads = 0;
		for (uint32_t i = 0; i < info->layerCount; i++)
			quads += info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD;
		logf("frame %llu: %u layers (%d quad), projection %s", (unsigned long long)s->frames, info->layerCount, quads, proj ? "yes" : "no");
		if (proj && s->framesWithLayers >= 60) {
			for (uint32_t v = 0; v < proj->viewCount && v < 2; v++) {
				const auto& sub = proj->views[v].subImage;
				char what[96];
				snprintf(what, sizeof(what), "frame %llu view %u rect %dx%d", (unsigned long long)s->frames, v, sub.imageRect.extent.width, sub.imageRect.extent.height);
				read_centre(s, (Swapchain*)sub.swapchain, sub.imageRect, what);
			}
		}
	}
	return XR_SUCCESS;
}

// ---- swapchains -----------------------------------------------------------------------------------------------

// What wineopenxr offers a D3D11 game on the console (pc/wineopenxr/pe/formats.h over PS5XR's xr_formats.h). Any other
// format is refused: The Thrill of the Fight 629 ended at `Cannot create DX texture swap chain: err -26`.
static const int64_t kFormats[] = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8X8_UNORM_SRGB,
	DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8X8_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
	DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_D32_FLOAT_S8X24_UINT,
	DXGI_FORMAT_D16_UNORM };

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateSwapchainFormats(XrSession, uint32_t cap, uint32_t* count, int64_t* f)
{
	const auto& fmts = kFormats;
	*count = sizeof(fmts) / sizeof(fmts[0]);
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < *count)
		return XR_ERROR_SIZE_INSUFFICIENT;
	memcpy(f, fmts, sizeof(fmts));
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateSwapchain(XrSession sess, const XrSwapchainCreateInfo* info, XrSwapchain* out)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	bool offered = false;
	for (int64_t f : kFormats)
		offered |= f == info->format;
	if (!offered) {
		logf("xrCreateSwapchain %ux%u format %lld: not offered, XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED", info->width, info->height, (long long)info->format);
		return XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED;
	}
	auto* sc = new Swapchain;
	sc->sess = s;
	sc->info = *info;
	D3D11_TEXTURE2D_DESC d{};
	d.Width = info->width;
	d.Height = info->height;
	d.MipLevels = info->mipCount ? info->mipCount : 1;
	d.ArraySize = info->arraySize ? info->arraySize : 1;
	d.Format = (DXGI_FORMAT)info->format;
	d.SampleDesc.Count = info->sampleCount ? info->sampleCount : 1;
	d.Usage = D3D11_USAGE_DEFAULT;
	if (info->usageFlags & XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT)
		d.BindFlags |= D3D11_BIND_RENDER_TARGET;
	if (info->usageFlags & XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)
		d.BindFlags |= D3D11_BIND_DEPTH_STENCIL;
	if (info->usageFlags & XR_SWAPCHAIN_USAGE_SAMPLED_BIT)
		d.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
	if (info->usageFlags & XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT)
		d.BindFlags |= D3D11_BIND_UNORDERED_ACCESS;
	for (int i = 0; i < 3; i++) {
		ID3D11Texture2D* t = nullptr;
		HRESULT hr = s->dev->CreateTexture2D(&d, nullptr, &t);
		if (FAILED(hr) || !t) {
			logf("xrCreateSwapchain %ux%u format %lld: CreateTexture2D 0x%08lx", info->width, info->height, (long long)info->format, (unsigned long)hr);
			for (auto* x : sc->images)
				x->Release();
			delete sc;
			return XR_ERROR_RUNTIME_FAILURE;
		}
		sc->images.push_back(t);
	}
	s->swapchains.insert(sc);
	g_live_swapchains.insert(sc);
	logf("xrCreateSwapchain %p %ux%u format %lld usage 0x%llx array %u", (void*)sc, info->width, info->height, (long long)info->format,
	    (unsigned long long)info->usageFlags, d.ArraySize);
	*out = (XrSwapchain)sc;
	return XR_SUCCESS;
}


static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroySwapchain(XrSwapchain h)
{
	auto* sc = (Swapchain*)h;
	// What wineopenxr does before PS5XR frees the images (queue_lock with drain): flush DXVK's work on the app's
	// device, on whatever thread the app destroys from. GVR_STUB_INTEROP_FLUSH=0 leaves it out.
	const char* flush = getenv("GVR_STUB_INTEROP_FLUSH");
	if (stub_wineopenxr()) {
		wxr_queue_lock(sc->sess->dev, true);
		wxr_device_wait_idle(sc->sess->dev);
		wxr_queue_unlock(sc->sess->dev);
		static volatile LONG n;
		if (InterlockedIncrement(&n) <= 3)
			logf("xrDestroySwapchain: wineopenxr's queue lock + drain and PS5XR's vkDeviceWaitIdle, thread %lu", GetCurrentThreadId());
	} else if (!flush || strcmp(flush, "0")) {
		VkInteropDevice* interop = nullptr;
		static volatile LONG flushes;
		if (SUCCEEDED(sc->sess->dev->QueryInterface(kIID_IDXGIVkInteropDevice, (void**)&interop)) && interop) {
			interop->lpVtbl->FlushRenderingCommands(interop);
			interop->lpVtbl->Release(interop);
			LONG n = InterlockedIncrement(&flushes);
			if (n == 1 || n % 50 == 0)
				logf("xrDestroySwapchain: DXVK FlushRenderingCommands from thread %lu (%ld so far)", GetCurrentThreadId(), n);
		} else {
			logf("xrDestroySwapchain: the device has no DXVK interop");
		}
	}
	std::lock_guard<std::recursive_mutex> l(g_lock);
	for (auto* t : sc->images)
		t->Release();
	sc->images.clear();
	sc->sess->swapchains.erase(sc);
	g_live_swapchains.erase(sc);
	g_dead_swapchains.insert(sc); // kept, see g_dead_swapchains
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateSwapchainImages(XrSwapchain h, uint32_t cap, uint32_t* count, XrSwapchainImageBaseHeader* imgs)
{
	auto* sc = (Swapchain*)h;
	*count = (uint32_t)sc->images.size();
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < *count)
		return XR_ERROR_SIZE_INSUFFICIENT;
	auto* d = (XrSwapchainImageD3D11KHR*)imgs;
	for (uint32_t i = 0; i < *count; i++)
		d[i].texture = sc->images[i];
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrAcquireSwapchainImage(XrSwapchain h, const XrSwapchainImageAcquireInfo*, uint32_t* index)
{
	auto* sc = (Swapchain*)h;
	wxr_queue_lock(sc->sess->dev, false);
	wxr_queue_unlock(sc->sess->dev);
	*index = sc->next;
	sc->next = (sc->next + 1) % sc->images.size();
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrWaitSwapchainImage(XrSwapchain, const XrSwapchainImageWaitInfo*)
{
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrReleaseSwapchainImage(XrSwapchain h, const XrSwapchainImageReleaseInfo*)
{
	auto* sc = (Swapchain*)h;
	wxr_queue_lock(sc->sess->dev, true);
	wxr_queue_unlock(sc->sess->dev);
	sc->lastReleased = (int)((sc->next + sc->images.size() - 1) % sc->images.size());
	return XR_SUCCESS;
}

// ---- paths and actions ----------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrStringToPath(XrInstance, const char* str, XrPath* out)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	for (size_t i = 1; i < g_paths.size(); i++)
		if (g_paths[i] == str) {
			*out = i;
			return XR_SUCCESS;
		}
	g_paths.push_back(str);
	*out = g_paths.size() - 1;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrPathToString(XrInstance, XrPath p, uint32_t cap, uint32_t* count, char* buf)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	if (p == 0 || p >= g_paths.size())
		return XR_ERROR_PATH_INVALID;
	const std::string& s = g_paths[p];
	*count = (uint32_t)s.size() + 1;
	if (cap == 0)
		return XR_SUCCESS;
	if (cap < *count)
		return XR_ERROR_SIZE_INSUFFICIENT;
	memcpy(buf, s.c_str(), *count);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateActionSet(XrInstance inst, const XrActionSetCreateInfo* info, XrActionSet* out)
{
	*out = (XrActionSet) new ActionSet{ (Instance*)inst, info->actionSetName };
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroyActionSet(XrActionSet h)
{
	delete (ActionSet*)h;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrCreateAction(XrActionSet set, const XrActionCreateInfo* info, XrAction* out)
{
	*out = (XrAction) new Action{ (ActionSet*)set, info->actionName, info->actionType };
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrDestroyAction(XrAction h)
{
	delete (Action*)h;
	return XR_SUCCESS;
}

// GVR_STUB_PRESS="/user/hand/right/input/a/click@500-900,..." presses buttons, in milliseconds from the first
// xrSyncActions with a set (inputs_client.cpp): what each action is bound to in the Touch profile decides what it reads,
// as on PS5XR. A float action reads 1 from a pressed button, as OpenXR has it; "path=0.8@500-900" is a trigger that far in.
struct Press {
	std::string path;
	int64_t from_ms, to_ms;
	float value;
};
struct Source {
	bool down = false, changed = false;
	float value = 0;
	XrTime changed_at = 0;
};
static std::map<XrAction, std::vector<std::string>> g_touch_bindings;
static std::map<std::string, Source> g_sources;
static XrTime g_first_sync;

static const std::vector<Press>& stub_presses()
{
	static const std::vector<Press> presses = [] {
		std::vector<Press> out;
		const char* e = getenv("GVR_STUB_PRESS");
		std::string all = e ? e : "";
		for (size_t at = 0; at < all.size();) {
			size_t end = all.find(',', at);
			if (end == std::string::npos)
				end = all.size();
			std::string one = all.substr(at, end - at);
			at = end + 1;
			size_t sign = one.find('@');
			long long from, to;
			if (sign != std::string::npos && sscanf(one.c_str() + sign + 1, "%lld-%lld", &from, &to) == 2) {
				const size_t is = one.find('=');
				const bool part = is != std::string::npos && is < sign;
				out.push_back({ one.substr(0, part ? is : sign), from, to, part ? (float)atof(one.c_str() + is + 1) : 1.0f });
			}
		}
		return out;
	}();
	return presses;
}

static int aimed_hand(const Space* sp)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto it = g_touch_bindings.find(sp->action);
	if (it == g_touch_bindings.end())
		return 0;
	const std::string hand = sp->hand && sp->hand < g_paths.size() ? g_paths[sp->hand] : "";
	for (const auto& path : it->second)
		if (path.compare(0, hand.size(), hand) == 0 && path.find("/input/aim/pose") != std::string::npos)
			return path.find("/left/") != std::string::npos ? 1 : 2;
	return 0;
}

static void sync_sources()
{
	if (stub_presses().empty() || (getenv("GVR_STUB_AIM") && !g_aim_asked))
		return;
	const XrTime now = now_ns();
	if (!g_first_sync) {
		g_first_sync = now;
		logf("presses: the clock starts");
	}
	const int64_t ms = (now - g_first_sync) / 1000000;
	std::map<std::string, float> down;
	for (const auto& p : stub_presses()) {
		float& value = down[p.path];
		if (ms >= p.from_ms && ms < p.to_ms)
			value = p.value;
	}
	for (const auto& [path, value] : down) {
		Source& s = g_sources[path];
		const bool on = value > 0;
		s.changed = s.value != value;
		s.value = value;
		if (s.changed) {
			s.changed_at = now;
			logf("press %s %s at %lld ms", path.c_str(), on ? "down" : "up", (long long)ms);
		}
		s.down = on;
	}
}

// What an action reads: any of its bindings on the asked hand
static Source action_source(const XrActionStateGetInfo* info, bool* bound)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	Source out;
	*bound = false;
	auto it = g_touch_bindings.find(info->action);
	if (it == g_touch_bindings.end())
		return out;
	const std::string hand = info->subactionPath && info->subactionPath < g_paths.size() ? g_paths[info->subactionPath] : "";
	for (const auto& path : it->second) {
		if (path.compare(0, hand.size(), hand) != 0)
			continue;
		*bound = true;
		auto s = g_sources.find(path);
		if (s == g_sources.end())
			continue;
		if (s->second.down || !out.down) {
			const bool changed = out.changed;
			out = s->second;
			out.changed |= changed;
		}
	}
	return out;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrSuggestInteractionProfileBindings(XrInstance, const XrInteractionProfileSuggestedBinding* b)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	if (b->interactionProfile >= g_paths.size() || g_paths[b->interactionProfile] != "/interaction_profiles/oculus/touch_controller")
		return XR_SUCCESS;
	g_touch_bindings.clear();
	for (uint32_t i = 0; i < b->countSuggestedBindings; i++)
		g_touch_bindings[b->suggestedBindings[i].action].push_back(g_paths[b->suggestedBindings[i].binding]);
	if (!stub_presses().empty())
		logf("touch bindings: %u", b->countSuggestedBindings);
	return XR_SUCCESS;
}

// GVR_STUB_PROFILE=1 answers as PS5XR does on the console: once action sets are attached, the first xrSyncActions
// raises XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED and both hands report the Touch profile (opencomposite.log on
// the console: `Creating infoset`, then `/user/hand/left - Using interaction profile: .../oculus/touch_controller`).
// Unset, no profile ever (the stub's old answer).
static bool stub_profile()
{
	const char* e = getenv("GVR_STUB_PROFILE");
	return e && *e == '1';
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrAttachSessionActionSets(XrSession sess, const XrSessionActionSetsAttachInfo* info)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	// OpenXR: once per session; PS5XR with XR_PS5XR_reattach_action_sets: again, replacing the sets
	if (s->attached && !s->inst->reattach) {
		logf("xrAttachSessionActionSets: %u sets refused, already attached", info->countActionSets);
		return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
	}
	logf("xrAttachSessionActionSets: %u sets%s", info->countActionSets, s->attached ? " (again, on the running session)" : "");
	s->attached = true;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetCurrentInteractionProfile(XrSession sess, XrPath, XrInteractionProfileState* st)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	st->interactionProfile = XR_NULL_PATH;
	if (stub_profile() && ((Session*)sess)->profileSent)
		s_xrStringToPath(XR_NULL_HANDLE, "/interaction_profiles/oculus/touch_controller", &st->interactionProfile);
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrSyncActions(XrSession sess, const XrActionsSyncInfo*)
{
	std::lock_guard<std::recursive_mutex> l(g_lock);
	auto* s = (Session*)sess;
	if (s->attached && s->profileSent)
		sync_sources();
	if (stub_profile() && s->attached && !s->profileSent) {
		s->profileSent = true;
		XrEventDataBuffer buf{ XR_TYPE_EVENT_DATA_BUFFER };
		auto* e = (XrEventDataInteractionProfileChanged*)&buf;
		e->type = XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED;
		e->next = nullptr;
		e->session = sess;
		s->inst->events.push_back(buf);
		logf("session %p: interaction profile changed (touch)", (void*)s);
	}
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetActionStateBoolean(XrSession, const XrActionStateGetInfo* info, XrActionStateBoolean* st)
{
	bool bound;
	const Source s = action_source(info, &bound);
	st->currentState = s.down;
	st->changedSinceLastSync = s.changed;
	st->lastChangeTime = s.changed_at;
	st->isActive = bound;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetActionStateFloat(XrSession, const XrActionStateGetInfo* info, XrActionStateFloat* st)
{
	bool bound;
	const Source s = action_source(info, &bound);
	st->currentState = s.value;
	st->changedSinceLastSync = s.changed;
	st->lastChangeTime = s.changed_at;
	st->isActive = bound;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetActionStateVector2f(XrSession, const XrActionStateGetInfo*, XrActionStateVector2f* st)
{
	st->currentState = { 0, 0 };
	st->changedSinceLastSync = XR_FALSE;
	st->lastChangeTime = 0;
	st->isActive = XR_FALSE;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetActionStatePose(XrSession, const XrActionStateGetInfo*, XrActionStatePose* st)
{
	st->isActive = XR_FALSE;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrEnumerateBoundSourcesForAction(XrSession, const XrBoundSourcesForActionEnumerateInfo*, uint32_t, uint32_t* count, XrPath*)
{
	*count = 0;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetInputSourceLocalizedName(XrSession, const XrInputSourceLocalizedNameGetInfo*, uint32_t cap, uint32_t* count, char* buf)
{
	*count = 1;
	if (cap >= 1)
		buf[0] = 0;
	return XR_SUCCESS;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrApplyHapticFeedback(XrSession, const XrHapticActionInfo*, const XrHapticBaseHeader* h)
{
	// what PS5XR and the OpenXR spec refuse
	const auto* v = (const XrHapticVibration*)h;
	const bool trigger_code = v->frequency <= -100000.0f && v->frequency > -200000.0f;
	const bool ok = (v->frequency >= 0 || trigger_code) && v->amplitude >= 0 && v->amplitude <= 1
	    && (v->duration > 0 || v->duration == XR_MIN_HAPTIC_DURATION);
	logf("vibration %s: %.2f s, frequency %.0f, strength %.2f", ok ? "taken" : "refused", v->duration / 1e9, v->frequency, v->amplitude);
	return ok ? XR_SUCCESS : XR_ERROR_VALIDATION_FAILURE;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrStopHapticFeedback(XrSession, const XrHapticActionInfo*)
{
	return XR_SUCCESS;
}

// ---- dispatch -------------------------------------------------------------------------------------------------

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetInstanceProcAddr(XrInstance inst, const char* name, PFN_xrVoidFunction* fn);

static const std::map<std::string, PFN_xrVoidFunction>& table()
{
#define F(n) { #n, (PFN_xrVoidFunction)s_##n }
	static const std::map<std::string, PFN_xrVoidFunction> t = {
		F(xrGetInstanceProcAddr), F(xrEnumerateInstanceExtensionProperties), F(xrEnumerateApiLayerProperties), F(xrCreateInstance),
		F(xrDestroyInstance), F(xrGetInstanceProperties), F(xrPollEvent), F(xrResultToString), F(xrStructureTypeToString),
		F(xrGetSystem), F(xrGetSystemProperties), F(xrEnumerateViewConfigurations), F(xrGetViewConfigurationProperties),
		F(xrEnumerateViewConfigurationViews), F(xrEnumerateEnvironmentBlendModes), F(xrGetD3D11GraphicsRequirementsKHR),
		F(xrGetVulkanInstanceExtensionsKHR), F(xrGetVulkanDeviceExtensionsKHR), F(xrGetVulkanGraphicsRequirementsKHR), F(xrGetVulkanGraphicsDeviceKHR),
		F(xrCreateSession), F(xrDestroySession), F(xrBeginSession), F(xrEndSession), F(xrRequestExitSession),
		F(xrEnumerateReferenceSpaces), F(xrCreateReferenceSpace), F(xrCreateActionSpace), F(xrDestroySpace), F(xrLocateSpace),
		F(xrGetReferenceSpaceBoundsRect), F(xrLocateViews), F(xrWaitFrame), F(xrBeginFrame), F(xrEndFrame),
		F(xrEnumerateSwapchainFormats), F(xrCreateSwapchain), F(xrDestroySwapchain), F(xrEnumerateSwapchainImages),
		F(xrAcquireSwapchainImage), F(xrWaitSwapchainImage), F(xrReleaseSwapchainImage), F(xrStringToPath), F(xrPathToString),
		F(xrCreateActionSet), F(xrDestroyActionSet), F(xrCreateAction), F(xrDestroyAction), F(xrSuggestInteractionProfileBindings),
		F(xrAttachSessionActionSets), F(xrGetCurrentInteractionProfile), F(xrSyncActions), F(xrGetActionStateBoolean),
		F(xrGetActionStateFloat), F(xrGetActionStateVector2f), F(xrGetActionStatePose), F(xrEnumerateBoundSourcesForAction),
		F(xrGetInputSourceLocalizedName), F(xrApplyHapticFeedback), F(xrStopHapticFeedback),
	};
#undef F
	return t;
}

static XRAPI_ATTR XrResult XRAPI_CALL s_xrGetInstanceProcAddr(XrInstance inst, const char* name, PFN_xrVoidFunction* fn)
{
	auto it = table().find(name);
	if (it != table().end()) {
		*fn = it->second;
		return XR_SUCCESS;
	}
	*fn = nullptr;
	static std::set<std::string> told;
	std::lock_guard<std::recursive_mutex> l(g_lock);
	if (told.insert(name).second)
		logf("not provided: %s", name);
	return XR_ERROR_FUNCTION_UNSUPPORTED;
}

EXPORT XrResult XRAPI_CALL xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo* loaderInfo, XrNegotiateRuntimeRequest* req)
{
	if (!loaderInfo || !req || loaderInfo->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO
	    || req->structType != XR_LOADER_INTERFACE_STRUCT_RUNTIME_REQUEST)
		return XR_ERROR_INITIALIZATION_FAILED;
	req->runtimeInterfaceVersion = XR_CURRENT_LOADER_RUNTIME_VERSION;
	req->runtimeApiVersion = XR_CURRENT_API_VERSION;
	req->getInstanceProcAddr = s_xrGetInstanceProcAddr;
	logf("negotiated with the loader");
	return XR_SUCCESS;
}
