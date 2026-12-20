// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
/* Wine's audio resampler as a movie uses it, taken out of a given DLL: the sound that comes out has the time that went in, at
 * every rate (at 48 kHz to 48 kHz it had none: Unity's "WindowsVideoMedia error 0xc00d36c8", Tin Can VR 624).
 *   dmo_client.exe <resampledmo.dll> [file for the sound that came out, to compare two DLLs] */
#define COBJMACROS
#include <initguid.h>
#include <windows.h>
#include <stdio.h>
#include <mfapi.h>
#include <mferror.h>
#include <mftransform.h>
#include <wmcodecdsp.h>

DEFINE_GUID(CLSID_Resampler, 0xf447b69e, 0x1884, 0x4a7e, 0x80, 0x55, 0x34, 0x6f, 0x74, 0xd6, 0xed, 0xb3);

static int bad;
static FILE *sound;
#define CHECK(ok, ...) do { const int k_ = (ok); printf("%s ", k_ ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); bad += !k_; } while (0)

static IMFTransform *make(HMODULE dll, const GUID *clsid) {
    HRESULT (WINAPI *get)(REFCLSID, REFIID, void **) = (void *)GetProcAddress(dll, "DllGetClassObject");
    IClassFactory *f = NULL;
    IMFTransform *t = NULL;
    if (get && SUCCEEDED(get(clsid, &IID_IClassFactory, (void **)&f))) {
        IClassFactory_CreateInstance(f, NULL, &IID_IMFTransform, (void **)&t);
        IClassFactory_Release(f);
    }
    return t;
}
static IMFMediaType *audio(const GUID *sub, int rate, int bits) {
    IMFMediaType *m;
    MFCreateMediaType(&m);
    IMFMediaType_SetGUID(m, &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
    IMFMediaType_SetGUID(m, &MF_MT_SUBTYPE, sub);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_NUM_CHANNELS, 2);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_BLOCK_ALIGNMENT, 2 * bits / 8);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * 2 * bits / 8);
    IMFMediaType_SetUINT32(m, &MF_MT_AUDIO_CHANNEL_MASK, 3);
    return m;
}
static void resample(HMODULE dll, int from, int to) {
    IMFTransform *t = make(dll, &CLSID_Resampler);
    if (!t) { CHECK(0, "no resampler in the DLL"); return; }
    HRESULT hr = IMFTransform_SetInputType(t, 0, audio(&MFAudioFormat_PCM, from, 16), 0);
    if (SUCCEEDED(hr)) hr = IMFTransform_SetOutputType(t, 0, audio(&MFAudioFormat_Float, to, 32), 0);
    LONGLONG none = 0, worst = 0, at = 0;
    int got = 0, loud = 0;
    const int block = from / 50; /* 20 ms, a movie's usual piece */
    for (int i = 0; SUCCEEDED(hr) && i < 100; i++) {
        IMFSample *in, *out;
        IMFMediaBuffer *b, *o;
        BYTE *p;
        DWORD n;
        MFCreateSample(&in);
        MFCreateMemoryBuffer(block * 4, &b);
        IMFMediaBuffer_Lock(b, &p, NULL, NULL);
        for (int k = 0; k < block; k++) ((short *)p)[2 * k] = ((short *)p)[2 * k + 1] = (k / 50) & 1 ? 8000 : -8000;
        IMFMediaBuffer_Unlock(b);
        IMFMediaBuffer_SetCurrentLength(b, block * 4);
        IMFSample_AddBuffer(in, b);
        IMFSample_SetSampleTime(in, 5000000 + i * 200000ll);
        IMFSample_SetSampleDuration(in, 200000);
        hr = IMFTransform_ProcessInput(t, 0, in, 0);
        IMFSample_Release(in), IMFMediaBuffer_Release(b);
        while (SUCCEEDED(hr)) {
            MFT_OUTPUT_DATA_BUFFER d = {0};
            DWORD st = 0;
            MFCreateSample(&out);
            MFCreateMemoryBuffer(to / 10 * 8, &o);
            IMFSample_AddBuffer(out, o);
            d.pSample = out;
            const HRESULT r = IMFTransform_ProcessOutput(t, 0, 1, &d, &st);
            if (SUCCEEDED(r) && SUCCEEDED(IMFMediaBuffer_GetCurrentLength(o, &n)) && n) {
                LONGLONG when;
                if (!got) at = 5000000;
                if (IMFSample_GetSampleTime(out, &when) == MF_E_NO_SAMPLE_TIMESTAMP) none++;
                else { const LONGLONG d2 = when > at ? when - at : at - when; if (d2 > worst) worst = d2; }
                at += (LONGLONG)(n / 8) * 10000000 / to;
                IMFMediaBuffer_Lock(o, &p, NULL, NULL);
                if (sound) fwrite(p, 1, n, sound);
                for (DWORD k = 0; k < n / 4; k++) if (((float *)p)[k] > 0.2f) loud++;
                IMFMediaBuffer_Unlock(o);
                got++;
            }
            IMFSample_Release(out), IMFMediaBuffer_Release(o);
            if (FAILED(r)) break;
        }
    }
    CHECK(SUCCEEDED(hr) && got >= 90 && loud > 1000 && !none && worst < 20000, "%d to %d Hz: %d pieces, %d without a time, off by at most %.2f ms (hr %08lx)",
          from, to, got, (int)none, worst / 1e4, hr);
    IMFTransform_Release(t);
}

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    HMODULE dll = LoadLibraryA(argv[1]);
    char path[MAX_PATH] = "";
    if (!dll) { printf("FAIL %s doesn't load (%lu)\n", argv[1], GetLastError()); return 2; }
    GetModuleFileNameA(dll, path, sizeof path);
    printf("%s\n", path);
    if (argc > 2) sound = fopen(argv[2], "wb");
    resample(dll, 44100, 44100), resample(dll, 44100, 48000), resample(dll, 48000, 44100), resample(dll, 48000, 48000);
    resample(dll, 22050, 48000), resample(dll, 96000, 48000), resample(dll, 48000, 96000), resample(dll, 192000, 192000);
    if (sound) fclose(sound);
    printf(bad ? "dmo: %d FAILED\n" : "dmo: all passed\n", bad);
    return bad != 0;
}
