/* A Media Foundation client as games use it (Unity's WindowsVideoMedia, Unreal's WmfMedia read movies through the
 * source resolver): opens a movie by URL with a source reader, asks for RGB32 video and PCM audio, and reads 30
 * frames and some audio. Exit 0 when every frame is width*height*4 bytes with rising times.
 *   mf_client.exe <movie> */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>

static HRESULT want(IMFSourceReader *r, DWORD stream, const GUID *major, const GUID *sub)
{
    IMFMediaType *t = NULL;
    HRESULT hr = MFCreateMediaType(&t);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, major);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, sub);
    if (SUCCEEDED(hr)) hr = IMFSourceReader_SetCurrentMediaType(r, stream, NULL, t);
    if (t) IMFMediaType_Release(t);
    return hr;
}

int wmain(int argc, wchar_t **argv)
{
    IMFSourceReader *r = NULL;
    IMFMediaType *cur = NULL;
    UINT64 frame_size = 0;
    UINT32 w = 0, h = 0;
    int video = 0, audio = 0, bad = 0;
    LONGLONG last = -1;
    HRESULT hr;

    if (argc < 2) return 2;
    MFStartup(MF_VERSION, 0);
    hr = MFCreateSourceReaderFromURL(argv[1], NULL, &r);
    if (FAILED(hr)) { printf("mf_client: open failed 0x%08lx\n", hr); return 1; }
    hr = want(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &MFMediaType_Video, &MFVideoFormat_RGB32);
    printf("mf_client: video as RGB32 0x%08lx\n", hr);
    hr = want(r, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &MFMediaType_Audio, &MFAudioFormat_PCM);
    printf("mf_client: audio as PCM 0x%08lx\n", hr);
    if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur)))
    {
        IMFMediaType_GetUINT64(cur, &MF_MT_FRAME_SIZE, &frame_size);
        w = (UINT32)(frame_size >> 32), h = (UINT32)frame_size;
        IMFMediaType_Release(cur);
    }
    while (video < 30)
    {
        DWORD index = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *s = NULL;
        DWORD len = 0;
        hr = IMFSourceReader_ReadSample(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &index, &flags, &ts, &s);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
        if (!s) continue;
        IMFSample_GetTotalLength(s, &len);
        if (len != w * h * 4 || ts <= last) bad++;
        last = ts;
        video++;
        IMFSample_Release(s);
    }
    while (audio < 10)
    {
        DWORD index = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *s = NULL;
        hr = IMFSourceReader_ReadSample(r, MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &index, &flags, &ts, &s);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
        if (s) { audio++; IMFSample_Release(s); }
    }
    printf("mf_client: %ux%u, %d video frames (%d wrong), %d audio blocks, last hr 0x%08lx\n", w, h, video, bad, audio, hr);
    IMFSourceReader_Release(r);
    return video == 30 && !bad && audio == 10 ? 0 : 1;
}
