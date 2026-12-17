/* Decodes a WMA-in-WAV tone the way XAudio2 (FAudio) does for xWMA voices: the WMA decoder of wmadmod.dll, as an
 * IMFTransform, one packet at a time. Prints the number of samples, the tone's frequency and its level. */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <mfapi.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <stdio.h>
#include <math.h>
DEFINE_GUID(CLSID_wmadec,0x2eeb4adf,0x4578,0x4d10,0xbc,0xa7,0xbb,0x95,0x5f,0x56,0x32,0x0a);
#define CHECK(x) do { HRESULT h = (x); if (FAILED(h)) { printf("%s: %08lx\n", #x, h); return 1; } } while (0)
int main(int argc, char **argv)
{
    static BYTE file[1 << 20]; static short out[1 << 20]; DWORD n = 0, size, i, status, total = 0, cross = 0, peak = 0, in_packets = 0;
    FILE *f = fopen(argv[1], "rb"); size = fread(file, 1, sizeof(file), f); fclose(f);
    WAVEFORMATEX *fmt = NULL; BYTE *data = NULL; DWORD data_size = 0;
    for (i = 12; i + 8 <= size; i += 8 + ((*(DWORD*)(file + i + 4) + 1) & ~1)) {
        if (!memcmp(file + i, "fmt ", 4)) fmt = (WAVEFORMATEX*)(file + i + 8);
        if (!memcmp(file + i, "data", 4)) { data = file + i + 8; data_size = min(*(DWORD*)(file + i + 4), size - i - 8); break; }
    }
    printf("tag %x rate %lu align %u extra %u data %lu\n", fmt->wFormatTag, fmt->nSamplesPerSec, fmt->nBlockAlign, fmt->cbSize, data_size);
    IMFTransform *t; IMFMediaType *in, *type; IMFSample *is, *os; IMFMediaBuffer *ib, *ob; MFT_OUTPUT_STREAM_INFO info; MFT_OUTPUT_DATA_BUFFER db;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CHECK(CoCreateInstance(&CLSID_wmadec, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform, (void**)&t));
    CHECK(MFStartup(MF_VERSION, MFSTARTUP_FULL));
    CHECK(MFCreateMediaType(&in));
    CHECK(IMFMediaType_SetGUID(in, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio));
    CHECK(IMFMediaType_SetGUID(in, &MF_MT_SUBTYPE, &MFAudioFormat_WMAudioV8));
    CHECK(IMFMediaType_SetBlob(in, &MF_MT_USER_DATA, (BYTE*)(fmt + 1), fmt->cbSize));
    CHECK(IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, fmt->nAvgBytesPerSec));
    CHECK(IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_BLOCK_ALIGNMENT, fmt->nBlockAlign));
    CHECK(IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16));
    CHECK(IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_NUM_CHANNELS, fmt->nChannels));
    CHECK(IMFMediaType_SetUINT32(in, &MF_MT_AUDIO_SAMPLES_PER_SECOND, fmt->nSamplesPerSec));
    CHECK(IMFTransform_SetInputType(t, 0, in, 0));
    for (i = 0; ; i++) { GUID g; UINT32 bits = 0; CHECK(IMFTransform_GetOutputAvailableType(t, 0, i, &type));
        IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &g); IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
        if (IsEqualGUID(&g, &MFAudioFormat_PCM) && bits == 16) break; IMFMediaType_Release(type); }
    CHECK(IMFTransform_SetOutputType(t, 0, type, 0));
    CHECK(IMFTransform_GetOutputStreamInfo(t, 0, &info));
    CHECK(IMFTransform_ProcessMessage(t, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
    CHECK(MFCreateMemoryBuffer(max(info.cbSize, 1 << 16), &ob)); CHECK(MFCreateSample(&os)); CHECK(IMFSample_AddBuffer(os, ob));
    for (n = 0; n <= data_size; n += fmt->nBlockAlign) {
        if (n + fmt->nBlockAlign <= data_size) { BYTE *p;
            CHECK(MFCreateMemoryBuffer(fmt->nBlockAlign, &ib)); CHECK(IMFMediaBuffer_Lock(ib, &p, NULL, NULL)); memcpy(p, data + n, fmt->nBlockAlign);
            IMFMediaBuffer_Unlock(ib); IMFMediaBuffer_SetCurrentLength(ib, fmt->nBlockAlign); CHECK(MFCreateSample(&is)); IMFSample_AddBuffer(is, ib);
            CHECK(IMFTransform_ProcessInput(t, 0, is, 0)); in_packets++; IMFSample_Release(is); IMFMediaBuffer_Release(ib);
        } else CHECK(IMFTransform_ProcessMessage(t, MFT_MESSAGE_COMMAND_DRAIN, 0));
        for (;;) { BYTE *p; DWORD len; memset(&db, 0, sizeof(db)); db.pSample = os; IMFMediaBuffer_SetCurrentLength(ob, 0);
            HRESULT h = IMFTransform_ProcessOutput(t, 0, 1, &db, &status); if (h == MF_E_TRANSFORM_NEED_MORE_INPUT) break; CHECK(h);
            IMFMediaBuffer_Lock(ob, &p, NULL, &len); if (total + len / 2 <= ARRAYSIZE(out)) { memcpy(out + total, p, len); total += len / 2; } IMFMediaBuffer_Unlock(ob); if (!len) break; }
    }
    for (i = 4410; i + 4410 < total; i++) { if (out[i] < 0 && out[i + 1] >= 0) cross++; if (abs(out[i]) > peak) peak = abs(out[i]); }
    printf("packets %lu samples %lu tone %.0f Hz peak %lu\n", in_packets, total, total > 8820 ? cross * (double)fmt->nSamplesPerSec / (total - 8820) : 0., peak);
    return 0;
}
