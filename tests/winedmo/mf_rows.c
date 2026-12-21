/* Which way up a movie comes out of Media Foundation, for every way a game's player asks for it (Gal*Gun 2 692: "op video
 * is upside down"). The movie has a red top half and a blue bottom half (run.sh makes it).
 *   mf_rows.exe <movie> session [subtype]            Unreal's WmfMedia: source resolver, topology, sample grabber, media
 *                                                    session. Without a subtype it asks as Unreal does (unreal_wants)
 *   mf_rows.exe <movie> reader <subtype> [0|1|2]     a source reader: as it is, with video processing, with the advanced one
 *   mf_rows.exe <movie> window                       a session of the program's own that draws in a window (EVR)
 *   mf_rows.exe <movie> engine                       Media Foundation's own player (IMFMediaEngine), into a bitmap
 * One line each: what the stream says it is, what came, its stride, its first and last row as the bytes lie in memory. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mfmediaengine.h>
#include <evr.h>
#include <wincodec.h>
#include <stdio.h>
#include <string.h>

DEFINE_MEDIATYPE_GUID(Format_ABGR32, 32 /* D3DFMT_A8B8G8R8 */);

static const struct { const char *name; const GUID *guid; } formats[] = {
    {"RGB32", &MFVideoFormat_RGB32}, {"ARGB32", &MFVideoFormat_ARGB32}, {"ABGR32", &Format_ABGR32}, {"NV12", &MFVideoFormat_NV12},
    {"YUY2", &MFVideoFormat_YUY2}, {"I420", &MFVideoFormat_I420}, {"H264", &MFVideoFormat_H264},
};
static const char *name_of(const GUID *g)
{
    static char other[8];
    for (unsigned i = 0; i < ARRAYSIZE(formats); i++) if (IsEqualGUID(g, formats[i].guid)) return formats[i].name;
    memcpy(other, &g->Data1, 4);
    return other;
}
static const GUID *guid_of(const char *n)
{
    for (unsigned i = 0; i < ARRAYSIZE(formats); i++) if (!strcmp(n, formats[i].name)) return formats[i].guid;
    return NULL;
}

/* red, blue or neither, from the middle of a row of a tightly packed picture */
static const char *colour(const BYTE *p, DWORD size, const GUID *f, UINT w, UINT h, UINT row)
{
    int r, b;
    if (IsEqualGUID(f, &MFVideoFormat_NV12) || IsEqualGUID(f, &MFVideoFormat_I420))
    {
        const int nv = IsEqualGUID(f, &MFVideoFormat_NV12);
        const BYTE *uv = p + w * h;
        if (size < w * h * 3 / 2) return "short";
        const int y = p[row * w + w / 2];
        const int u = nv ? uv[row / 2 * w + (w / 2 & ~1u)] : uv[row / 2 * (w / 2) + w / 4];
        const int v = nv ? uv[row / 2 * w + (w / 2 & ~1u) + 1] : uv[w * h / 4 + row / 2 * (w / 2) + w / 4];
        /* a red picture's luma is 81, a blue one's 41: planes that disagree about up and down show here */
        if (v > 180 && u < 140) return y > 61 ? "red" : "red with blue's luma";
        if (u > 180 && v < 140) return y < 61 ? "blue" : "blue with red's luma";
        return "neither";
    }
    if (IsEqualGUID(f, &MFVideoFormat_YUY2))
    {
        if (size < w * h * 2) return "short";
        p += row * w * 2 + (w / 2 & ~1u) * 2;
        return p[3] > 180 && p[1] < 140 ? "red" : p[1] > 180 && p[3] < 140 ? "blue" : "neither";
    }
    if (size < w * h * 4) return "short";
    p += (row * w + w / 2) * 4;
    r = p[2], b = p[0];
    if (IsEqualGUID(f, &Format_ABGR32)) r = p[0], b = p[2];
    return r > 180 && b < 80 ? "red" : b > 180 && r < 80 ? "blue" : "neither";
}

static void say(const char *how, IMFMediaType *native, IMFMediaType *got, const GUID *f, const BYTE *p, DWORD size)
{
    UINT64 dim = 0;
    UINT32 stride = 0, own = 0;
    GUID sub = {0};
    IMFMediaType_GetGUID(native, &MF_MT_SUBTYPE, &sub);
    IMFMediaType_GetUINT64(native, &MF_MT_FRAME_SIZE, &dim);
    IMFMediaType_GetUINT32(native, &MF_MT_DEFAULT_STRIDE, &own);
    if (got) IMFMediaType_GetUINT32(got, &MF_MT_DEFAULT_STRIDE, &stride);
    const UINT w = dim >> 32, h = (UINT)dim;
    printf("ROWS %s: stream %s stride %d; %s stride %d, %lu bytes, first row %s, last row %s\n", how, name_of(&sub), (int)own,
           name_of(f), (int)stride, size, colour(p, size, f, w, h, 1), colour(p, size, f, w, h, h - 2));
    fflush(stdout);
}

/* What Unreal 4's CreateOutputType asks for, by what the stream says it is: RGB stays RGB32 ("it goes from RGB32 to
 * RGB32"), everything else becomes YUY2, or NV12 where Windows decodes it (Epic, forums.unrealengine.com/t/373715). */
static const GUID *unreal_wants(const GUID *stream)
{
    return IsEqualGUID(stream, &MFVideoFormat_RGB32) || IsEqualGUID(stream, &MFVideoFormat_ARGB32) ? &MFVideoFormat_RGB32
           : IsEqualGUID(stream, &MFVideoFormat_H264) || IsEqualGUID(stream, &MFVideoFormat_NV12) ? &MFVideoFormat_NV12 : &MFVideoFormat_YUY2;
}

static BYTE *grabbed;
static DWORD grabbed_size;
static HANDLE grabbed_event;
static HRESULT WINAPI cb_QueryInterface(IMFSampleGrabberSinkCallback *i, REFIID id, void **o)
{
    *o = IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &IID_IMFClockStateSink) || IsEqualGUID(id, &IID_IMFSampleGrabberSinkCallback) ? i : NULL;
    return *o ? S_OK : E_NOINTERFACE; /* not the second callback interface */
}
static ULONG WINAPI cb_AddRef(IMFSampleGrabberSinkCallback *i) { return 2; }
static ULONG WINAPI cb_Release(IMFSampleGrabberSinkCallback *i) { return 1; }
static HRESULT WINAPI cb_start(IMFSampleGrabberSinkCallback *i, MFTIME t, LONGLONG o) { return S_OK; }
static HRESULT WINAPI cb_time(IMFSampleGrabberSinkCallback *i, MFTIME t) { return S_OK; }
static HRESULT WINAPI cb_rate(IMFSampleGrabberSinkCallback *i, MFTIME t, float r) { return S_OK; }
static HRESULT WINAPI cb_clock(IMFSampleGrabberSinkCallback *i, IMFPresentationClock *c) { return S_OK; }
static HRESULT WINAPI cb_sample(IMFSampleGrabberSinkCallback *i, REFGUID m, DWORD f, LONGLONG t, LONGLONG d, const BYTE *p, DWORD n)
{
    if (!grabbed && (grabbed = malloc(n))) { memcpy(grabbed, p, n); grabbed_size = n; SetEvent(grabbed_event); }
    return S_OK;
}
static HRESULT WINAPI cb_shutdown(IMFSampleGrabberSinkCallback *i) { return S_OK; }
static IMFSampleGrabberSinkCallbackVtbl cb_vtbl = {cb_QueryInterface, cb_AddRef, cb_Release, cb_start, cb_time, cb_time, cb_time,
                                                   cb_rate, cb_clock, cb_sample, cb_shutdown};
static IMFSampleGrabberSinkCallback callback = {&cb_vtbl};

static const GUID any_time; /* GUID_NULL */
#define DO(x) do { if (FAILED(hr = (x))) { printf("ROWS %s: FAILED 0x%08lx at %s\n", how, hr, #x); return 1; } } while (0)

static int session(const WCHAR *movie, const char *want, HWND window)
{
    char how[64];
    IMFSourceResolver *resolver;
    IMFMediaSource *source;
    IMFPresentationDescriptor *pd;
    IMFTopology *topology;
    IMFMediaSession *s;
    IMFMediaType *native = NULL;
    IUnknown *object;
    MF_OBJECT_TYPE type;
    const GUID *f = want ? guid_of(want) : NULL;
    DWORD count = 0;
    HRESULT hr;
    snprintf(how, sizeof(how), "%s", window ? "window" : "session ");
    if (!window) strcat(how, want ? want : "as Unreal");
    DO(MFCreateSourceResolver(&resolver));
    DO(IMFSourceResolver_CreateObjectFromURL(resolver, movie, MF_RESOLUTION_MEDIASOURCE, NULL, &type, &object));
    DO(IUnknown_QueryInterface(object, &IID_IMFMediaSource, (void **)&source));
    DO(IMFMediaSource_CreatePresentationDescriptor(source, &pd));
    DO(MFCreateTopology(&topology));
    DO(IMFPresentationDescriptor_GetStreamDescriptorCount(pd, &count));
    for (DWORD i = 0; i < count; i++)
    {
        IMFStreamDescriptor *sd;
        IMFMediaTypeHandler *handler;
        IMFMediaType *out;
        IMFTopologyNode *from, *to;
        IMFActivate *sink;
        BOOL selected;
        GUID major, sub;
        DO(IMFPresentationDescriptor_GetStreamDescriptorByIndex(pd, i, &selected, &sd));
        DO(IMFStreamDescriptor_GetMediaTypeHandler(sd, &handler));
        DO(IMFMediaTypeHandler_GetMajorType(handler, &major));
        if (!IsEqualGUID(&major, &MFMediaType_Video)) { IMFPresentationDescriptor_DeselectStream(pd, i); continue; }
        DO(IMFPresentationDescriptor_SelectStream(pd, i));
        DO(IMFMediaTypeHandler_GetCurrentMediaType(handler, &native));
        DO(IMFMediaType_GetGUID(native, &MF_MT_SUBTYPE, &sub));
        if (!f) f = unreal_wants(&sub);
        DO(MFCreateMediaType(&out));
        DO(IMFMediaType_SetGUID(out, &MF_MT_MAJOR_TYPE, &MFMediaType_Video));
        DO(IMFMediaType_SetGUID(out, &MF_MT_SUBTYPE, f));
        DO(IMFMediaType_SetUINT32(out, &MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
        if (window) DO(MFCreateVideoRendererActivate(window, &sink));
        else
        {
            DO(MFCreateSampleGrabberSinkActivate(out, &callback, &sink));
            DO(IMFActivate_SetUINT32(sink, &MF_SAMPLEGRABBERSINK_IGNORE_CLOCK, TRUE));
        }
        DO(MFCreateTopologyNode(MF_TOPOLOGY_SOURCESTREAM_NODE, &from));
        DO(IMFTopologyNode_SetUnknown(from, &MF_TOPONODE_SOURCE, (IUnknown *)source));
        DO(IMFTopologyNode_SetUnknown(from, &MF_TOPONODE_PRESENTATION_DESCRIPTOR, (IUnknown *)pd));
        DO(IMFTopologyNode_SetUnknown(from, &MF_TOPONODE_STREAM_DESCRIPTOR, (IUnknown *)sd));
        DO(MFCreateTopologyNode(MF_TOPOLOGY_OUTPUT_NODE, &to));
        DO(IMFTopologyNode_SetObject(to, (IUnknown *)sink));
        DO(IMFTopologyNode_SetUINT32(to, &MF_TOPONODE_STREAMID, 0));
        DO(IMFTopology_AddNode(topology, from));
        DO(IMFTopology_AddNode(topology, to));
        DO(IMFTopologyNode_ConnectOutput(from, 0, to, 0));
    }
    if (!native) { printf("ROWS %s: no video\n", how); return 1; }
    DO(MFCreateMediaSession(NULL, &s));
    DO(IMFMediaSession_SetTopology(s, 0, topology));
    {
        PROPVARIANT start;
        PropVariantInit(&start);
        DO(IMFMediaSession_Start(s, &any_time, &start));
    }
    for (const DWORD until = GetTickCount() + 8000; !grabbed && (int)(until - GetTickCount()) > 0; )
    {
        IMFMediaEvent *e = NULL;
        MediaEventType t = 0;
        HRESULT status = S_OK;
        if (WaitForSingleObject(grabbed_event, 5) == WAIT_OBJECT_0) break;
        if (window)
        {
            BITMAPINFOHEADER dib = {.biSize = sizeof(dib)};
            IMFVideoDisplayControl *display;
            LONGLONG time = 0;
            DWORD size = 0;
            BYTE *p = NULL;
            MSG m;
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (FAILED(MFGetService((IUnknown *)s, &MR_VIDEO_RENDER_SERVICE, &IID_IMFVideoDisplayControl, (void **)&display))) continue;
            hr = IMFVideoDisplayControl_GetCurrentImage(display, &dib, &p, &size, &time);
            IMFVideoDisplayControl_Release(display);
            if (FAILED(hr) || !size || dib.biHeight < 8) continue;
            /* a bitmap: its first row in memory is the bottom of the window. Turned over here, so it reads as the others do */
            const UINT pitch = dib.biWidth * 4, h = dib.biHeight, row = (h - 2) * pitch + pitch / 2, last = pitch + pitch / 2;
            if (!(p[row] | p[row + 2]) && !(p[last] | p[last + 2])) { CoTaskMemFree(p); continue; } /* nothing drawn yet */
            printf("ROWS window: %ldx%ld, top row %s, bottom row %s\n", dib.biWidth, dib.biHeight,
                   colour(p, size, &MFVideoFormat_RGB32, dib.biWidth, h, h - 2), colour(p, size, &MFVideoFormat_RGB32, dib.biWidth, h, 1));
            return 0;
        }
        if (FAILED(IMFMediaSession_GetEvent(s, MF_EVENT_FLAG_NO_WAIT, &e))) continue;
        IMFMediaEvent_GetType(e, &t);
        IMFMediaEvent_GetStatus(e, &status);
        IMFMediaEvent_Release(e);
        if (FAILED(status)) { printf("ROWS %s: FAILED 0x%08lx, event %lu\n", how, status, t); return 1; }
    }
    if (!grabbed) { printf("ROWS %s: no picture\n", how); return 1; }
    say(how, native, NULL, f, grabbed, grabbed_size);
    return 0;
}

static int reader(const WCHAR *movie, const char *want, int processing)
{
    char how[64];
    const GUID *f = guid_of(want);
    IMFAttributes *attributes;
    IMFSourceReader *r;
    IMFMediaType *native, *type, *got;
    HRESULT hr;
    snprintf(how, sizeof(how), "reader %s%s", want, processing == 2 ? " advanced" : processing ? " processing" : "");
    DO(MFCreateAttributes(&attributes, 1));
    if (processing) IMFAttributes_SetUINT32(attributes, processing == 2 ? &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING
                                                                        : &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    DO(MFCreateSourceReaderFromURL(movie, attributes, &r));
    DO(IMFSourceReader_GetNativeMediaType(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &native));
    DO(MFCreateMediaType(&type));
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, f);
    DO(IMFSourceReader_SetCurrentMediaType(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, type));
    DO(IMFSourceReader_GetCurrentMediaType(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &got));
    for (int i = 0; i < 20; i++)
    {
        DWORD index, flags = 0, size;
        LONGLONG time;
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer;
        BYTE *p;
        DO(IMFSourceReader_ReadSample(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &time, &sample));
        if (!sample) continue;
        DO(IMFSample_ConvertToContiguousBuffer(sample, &buffer));
        DO(IMFMediaBuffer_Lock(buffer, &p, NULL, &size));
        say(how, native, got, f, p, size);
        return 0;
    }
    printf("ROWS %s: no picture\n", how);
    return 1;
}

static HRESULT WINAPI en_QueryInterface(IMFMediaEngineNotify *i, REFIID id, void **o)
{
    *o = IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &IID_IMFMediaEngineNotify) ? i : NULL;
    return *o ? S_OK : E_NOINTERFACE;
}
static ULONG WINAPI en_AddRef(IMFMediaEngineNotify *i) { return 2; }
static ULONG WINAPI en_Release(IMFMediaEngineNotify *i) { return 1; }
static HRESULT WINAPI en_event(IMFMediaEngineNotify *i, DWORD event, DWORD_PTR a, DWORD b)
{
    if (event == MF_MEDIA_ENGINE_EVENT_ERROR) printf("ROWS engine: FAILED 0x%08lx, error %lu\n", b, (DWORD)a);
    return S_OK;
}
static IMFMediaEngineNotifyVtbl en_vtbl = {en_QueryInterface, en_AddRef, en_Release, en_event};
static IMFMediaEngineNotify notify = {&en_vtbl};

static int engine(const WCHAR *movie)
{
    static const char how[] = "engine";
    IMFMediaEngineClassFactory *factory;
    IMFAttributes *attributes;
    IMFMediaEngine *e;
    IWICImagingFactory *wic;
    HRESULT hr;
    DO(CoCreateInstance(&CLSID_MFMediaEngineClassFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IMFMediaEngineClassFactory, (void **)&factory));
    DO(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wic));
    DO(MFCreateAttributes(&attributes, 2));
    DO(IMFAttributes_SetUnknown(attributes, &MF_MEDIA_ENGINE_CALLBACK, (IUnknown *)&notify));
    DO(IMFAttributes_SetUINT32(attributes, &MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, 87 /* DXGI_FORMAT_B8G8R8A8_UNORM */));
    DO(IMFMediaEngineClassFactory_CreateInstance(factory, 0, attributes, &e));
    DO(IMFMediaEngine_SetSource(e, SysAllocString(movie)));
    DO(IMFMediaEngine_Play(e));
    for (const DWORD until = GetTickCount() + 8000; (int)(until - GetTickCount()) > 0; Sleep(5))
    {
        LONGLONG time;
        DWORD w = 0, h = 0;
        IWICBitmap *bitmap;
        BYTE *p;
        RECT all = {0};
        if (IMFMediaEngine_OnVideoStreamTick(e, &time) != S_OK || FAILED(IMFMediaEngine_GetNativeVideoSize(e, &w, &h)) || !w) continue;
        DO(IWICImagingFactory_CreateBitmap(wic, w, h, &GUID_WICPixelFormat32bppBGRA, WICBitmapCacheOnLoad, &bitmap));
        all.right = w, all.bottom = h;
        DO(IMFMediaEngine_TransferVideoFrame(e, (IUnknown *)bitmap, NULL, &all, NULL));
        p = malloc(w * h * 4);
        DO(IWICBitmap_CopyPixels(bitmap, NULL, w * 4, w * h * 4, p));
        printf("ROWS engine: %lux%lu, top row %s, bottom row %s\n", w, h, colour(p, w * h * 4, &MFVideoFormat_RGB32, w, h, 1),
               colour(p, w * h * 4, &MFVideoFormat_RGB32, w, h, h - 2));
        return 0;
    }
    printf("ROWS engine: no picture\n");
    return 1;
}

int main(void)
{
    int argc, ret = 2;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    char want[16] = "";
    if (argc < 3) return 2;
    if (argc > 3) WideCharToMultiByte(CP_ACP, 0, argv[3], -1, want, sizeof(want), NULL, NULL);
    if (want[0] && !guid_of(want)) return 2;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, 0);
    grabbed_event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!lstrcmpW(argv[2], L"session")) ret = session(argv[1], want[0] ? want : NULL, NULL);
    else if (!lstrcmpW(argv[2], L"engine")) ret = engine(argv[1]);
    else if (!lstrcmpW(argv[2], L"window"))
        ret = session(argv[1], NULL, CreateWindowExW(0, L"static", L"rows", WS_POPUP | WS_VISIBLE, 0, 0, 320, 240, NULL, NULL, NULL, NULL));
    else if (want[0]) ret = reader(argv[1], want, argc > 4 ? _wtoi(argv[4]) : 0);
    fflush(stdout);
    ExitProcess(ret); /* the session's threads end with it */
}
