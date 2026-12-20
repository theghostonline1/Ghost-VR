/* A player as Unity's VideoPlayer: the sound a little ahead of the picture, one sample at a time, and how much memory
 * the process has at most. A sound track that ends before its picture: the request past its end had Wine's media source
 * read, and winedmo decode, the rest of the picture into a queue (Arcade Paradise VR 653: 8.5 GB in 4 s).
 * Exit 0 when every frame came and the memory stayed under <limit MB>, 3 when it went over.
 *   mf_player.exe <movie> <frames> <limit MB> */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>

static size_t committed(void)
{
    MEMORY_BASIC_INFORMATION m;
    char *at = NULL;
    size_t n = 0;
    while (VirtualQuery(at, &m, sizeof(m)) == sizeof(m))
    {
        if (m.State == MEM_COMMIT && m.Type == MEM_PRIVATE) n += m.RegionSize;
        at = (char *)m.BaseAddress + m.RegionSize;
    }
    return n >> 20;
}

static void want(IMFSourceReader *r, DWORD stream, const GUID *major, const GUID *sub)
{
    IMFMediaType *t;
    MFCreateMediaType(&t);
    IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, major);
    IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, sub);
    IMFSourceReader_SetCurrentMediaType(r, stream, NULL, t);
    IMFMediaType_Release(t);
}

int wmain(int argc, wchar_t **argv)
{
    const size_t limit = argc > 3 ? _wtoi(argv[3]) : 400;
    const int expect = argc > 2 ? _wtoi(argv[2]) : 0;
    LONGLONG heard = 0, seen = -1;
    int sound_over = 0, picture_over = 0, frames = 0, blocks = 0, wrong = 0;
    size_t start, top;
    IMFSourceReader *r;
    HRESULT hr;

    MFStartup(MF_VERSION, 0);
    if (FAILED(hr = MFCreateSourceReaderFromURL(argv[1], NULL, &r))) { printf("mf_player: open failed 0x%08lx\n", hr); return 1; }
    want(r, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &MFMediaType_Video, &MFVideoFormat_RGB32);
    want(r, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &MFMediaType_Audio, &MFAudioFormat_PCM);
    start = top = committed();
    while (!sound_over || !picture_over)
    {
        const int sound = !sound_over && (picture_over || heard <= seen + 5000000);
        DWORD index, flags = 0;
        IMFSample *s = NULL;
        LONGLONG ts = 0;
        size_t now;
        hr = IMFSourceReader_ReadSample(r, sound ? MF_SOURCE_READER_FIRST_AUDIO_STREAM : MF_SOURCE_READER_FIRST_VIDEO_STREAM,
                                        0, &index, &flags, &ts, &s);
        if (FAILED(hr)) { printf("mf_player: read failed 0x%08lx\n", hr); return 1; }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { if (sound) sound_over = 1; else picture_over = 1; }
        if (s && sound) blocks++, heard = ts;
        else if (s) { if (ts <= seen) wrong++; frames++, seen = ts; }
        if (s) IMFSample_Release(s);
        if ((now = committed()) > top) top = now;
        if (top > limit) break;
    }
    printf("mf_player: %d of %d frames (%d out of order), %d sound blocks, %zu MB at the start and %zu MB at most (limit %zu)\n",
           frames, expect, wrong, blocks, start, top, limit);
    fflush(stdout);
    return top > limit ? 3 : frames == expect && blocks && !wrong ? 0 : 1;
}
