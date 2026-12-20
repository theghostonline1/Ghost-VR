/* A Media Foundation client as games use it (Unity's WindowsVideoMedia, Unreal's WmfMedia read movies through the
 * source resolver): opens a movie by URL with a source reader, asks for RGB32 video and PCM audio, and reads 30
 * frames and some audio. Then, as Unity's player does when a clip loops, it reads every sample to the end, seeks
 * back to the start and reads again, asking each sample its time (IMFSample::GetSampleTime): Blade and Sorcery
 * 564 logged 796 "WindowsVideoMedia error 0xc00d36c8 ... DiscardSamples : IMFSample::GetSampleTime ... Timestamp
 * is not set for the sample". Exit 0 when every frame is width*height*4 bytes with rising times and every
 * sample has a time.
 *   mf_client.exe <movie> [rate]      with a rate, the sound is asked for in 16 bits, two channels and that rate, as a
 *                                    game's mixer wants it: Media Foundation puts its resampler in between */
#define COBJMACROS
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>

static int rate;
static HRESULT want(IMFSourceReader *r, DWORD stream, const GUID *major, const GUID *sub)
{
    IMFMediaType *t = NULL;
    HRESULT hr = MFCreateMediaType(&t);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_MAJOR_TYPE, major);
    if (SUCCEEDED(hr)) hr = IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, sub);
    if (SUCCEEDED(hr) && rate && stream == (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM)
    {
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_NUM_CHANNELS, 2);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 4);
    }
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
    if (argc > 2) rate = _wtoi(argv[2]);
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
    /* to the end and once more from the start, every sample asked its time */
    {
        int pass, samples = 0, untimed = 0;
        for (pass = 0; pass < 2; pass++)
        {
            if (pass)
            {
                PROPVARIANT start;
                PropVariantInit(&start);
                start.vt = VT_I8;
                start.hVal.QuadPart = 0;
                IMFSourceReader_SetCurrentPosition(r, &GUID_NULL, &start);
            }
            for (;;)
            {
                DWORD index = 0, flags = 0;
                LONGLONG ts = 0, time = 0;
                IMFSample *s = NULL;
                HRESULT got = IMFSourceReader_ReadSample(r, MF_SOURCE_READER_ANY_STREAM, 0, &index, &flags, &ts, &s);
                if (FAILED(got) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
                if (!s) continue;
                samples++;
                if (FAILED(IMFSample_GetSampleTime(s, &time)))
                {
                    if (untimed < 3) printf("mf_client: stream %lu sample %d has no time\n", index, samples);
                    untimed++;
                }
                IMFSample_Release(s);
                if (pass && samples > 4000) break;
            }
        }
        printf("mf_client: %ux%u, %d video frames (%d wrong), %d audio blocks, %d samples read to the end and again,"
               " %d without a time, last hr 0x%08lx\n", w, h, video, bad, audio, samples, untimed, hr);
        IMFSourceReader_Release(r);
        return video == 30 && !bad && audio == 10 && samples && !untimed ? 0 : 1;
    }
}
