/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A game recording the microphone, the ways Windows games do: WASAPI shared mode at the device's own
 * format (what Unity's FMOD does), WASAPI at a format of its own with an event, and winmm's waveIn.
 * Every path measures the tone it got: the main frequency must be the 440 Hz the fake microphone plays.
 *
 * usage: mic_client.exe [expect-silence]
 */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmsystem.h>
#include <functiondiscoverykeys_devpkey.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

DEFINE_GUID(CLSID_MMDeviceEnumerator_, 0xBCDE0395, 0xE52F, 0x467C, 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E);
DEFINE_GUID(IID_IMMDeviceEnumerator_, 0xA95664D2, 0x9614, 0x4F35, 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6);
DEFINE_GUID(IID_IAudioClient_, 0x1CB9AD4C, 0xDBFA, 0x4C32, 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2);
DEFINE_GUID(SUBTYPE_FLOAT_, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
DEFINE_GUID(IID_IAudioCaptureClient_, 0xC8ADBD64, 0xE71E, 0x48A0, 0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17);

static int failures, expect_silence;

/* zero crossings give the tone's frequency; level tells silence from sound */
static void judge(const char *what, const float *samples, size_t count, unsigned rate)
{
    size_t crossings = 0;
    double sum = 0;
    for (size_t i = 1; i < count; i++) {
        if (samples[i - 1] < 0 && samples[i] >= 0) crossings++;
        sum += samples[i] * samples[i];
    }
    double level = count ? sqrt(sum / count) : 0, hz = count ? crossings * (double)rate / count : 0;
    int good = expect_silence ? count > 0 && level < 0.001 : count > 0 && fabs(hz - 440) < 8 && level > 0.2 && level < 0.5;
    printf("%s: %zu frames at %u Hz, tone %.1f Hz, level %.3f: %s\n", what, count, rate, hz, level, good ? "ok" : "WRONG");
    if (!good) failures++;
}

static float sample_of(const BYTE *data, const WAVEFORMATEX *format, int subfloat)
{
    switch (format->wBitsPerSample) {
    case 8: return (*data - 128) / 128.0f;
    case 16: return *(const INT16 *)data / 32768.0f;
    case 24: return ((data[2] << 24 | data[1] << 16 | data[0] << 8) >> 8) / 8388608.0f;
    default: return subfloat ? *(const float *)data : *(const INT32 *)data / 2147483648.0f;
    }
}

static int is_float(const WAVEFORMATEX *format)
{
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return 1;
    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        return !memcmp(&((const WAVEFORMATEXTENSIBLE *)format)->SubFormat, &SUBTYPE_FLOAT_, sizeof(GUID));
    return 0;
}

static void record(IMMDevice *device, const char *what, WAVEFORMATEX *wanted, int use_event, DWORD extra)
{
    IAudioClient *client = NULL;
    IAudioCaptureClient *capture = NULL;
    WAVEFORMATEX *format = NULL;
    HANDLE event = NULL;
    UINT32 total = 0, discontinuities = 0;
    static float samples[48000 * 4];
    HRESULT hr = IMMDevice_Activate(device, &IID_IAudioClient_, CLSCTX_ALL, NULL, (void **)&client);
    if (FAILED(hr)) { printf("%s: Activate 0x%lx\n", what, hr); failures++; return; }
    if (wanted) format = wanted;
    else if (FAILED(hr = IAudioClient_GetMixFormat(client, &format))) { printf("%s: GetMixFormat 0x%lx\n", what, hr); failures++; return; }
    printf("%s: format tag 0x%x, %u ch, %lu Hz, %u bits\n", what, format->wFormatTag, format->nChannels,
           format->nSamplesPerSec, format->wBitsPerSample);
    hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, (use_event ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0) | extra,
                                 2000000, 0, format, NULL);
    if (FAILED(hr)) { printf("%s: Initialize 0x%lx\n", what, hr); failures++; return; }
    if (use_event) { event = CreateEventA(NULL, FALSE, FALSE, NULL); IAudioClient_SetEventHandle(client, event); }
    if (FAILED(hr = IAudioClient_GetService(client, &IID_IAudioCaptureClient_, (void **)&capture))) {
        printf("%s: GetService 0x%lx\n", what, hr); failures++; return;
    }
    if (FAILED(hr = IAudioClient_Start(client))) { printf("%s: Start 0x%lx\n", what, hr); failures++; return; }
    int floaty = is_float(format);
    DWORD until = GetTickCount() + 1500;
    while (GetTickCount() < until) {
        if (use_event) {
            if (WaitForSingleObject(event, 1000) != WAIT_OBJECT_0) { printf("%s: no event for 1 s\n", what); failures++; break; }
        } else Sleep(10);
        UINT32 packet = 0;
        while (SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(capture, &packet)) && packet) {
            BYTE *data; UINT32 frames; DWORD flags; UINT64 position, qpc;
            hr = IAudioCaptureClient_GetBuffer(capture, &data, &frames, &flags, &position, &qpc);
            if (FAILED(hr)) { printf("%s: GetBuffer 0x%lx\n", what, hr); failures++; break; }
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) discontinuities++;
            for (UINT32 i = 0; i < frames && total < sizeof(samples) / sizeof(*samples); i++)
                samples[total++] = sample_of(data + i * format->nBlockAlign, format, floaty);
            IAudioCaptureClient_ReleaseBuffer(capture, frames);
        }
    }
    IAudioClient_Stop(client);
    /* the first 100 ms hold the start of the stream; judge what follows */
    size_t skip = format->nSamplesPerSec / 10;
    judge(what, samples + (total > skip ? skip : 0), total > skip ? total - skip : 0, format->nSamplesPerSec);
    printf("%s: %u discontinuities\n", what, discontinuities);
    if (discontinuities > 1) { printf("%s: too many discontinuities\n", what); failures++; }
    IAudioCaptureClient_Release(capture);
    IAudioClient_Release(client);
}

static void slow_reader(IMMDevice *device)
{
    IAudioClient *client = NULL;
    IAudioCaptureClient *capture = NULL;
    WAVEFORMATEX *format = NULL;
    IMMDevice_Activate(device, &IID_IAudioClient_, CLSCTX_ALL, NULL, (void **)&client);
    IAudioClient_GetMixFormat(client, &format);
    IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, 0, 500000, 0, format, NULL);
    IAudioClient_GetService(client, &IID_IAudioCaptureClient_, (void **)&capture);
    IAudioClient_Start(client);
    Sleep(400);     /* eight times its 50 ms buffer */
    BYTE *data; UINT32 frames = 0; DWORD flags = 0;
    HRESULT hr = IAudioCaptureClient_GetBuffer(capture, &data, &frames, &flags, NULL, NULL);
    int told = SUCCEEDED(hr) && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY);
    printf("reader too slow: told by a discontinuity: %d\n", told);
    if (!told && !expect_silence) failures++;
    if (SUCCEEDED(hr)) IAudioCaptureClient_ReleaseBuffer(capture, frames);
    IAudioClient_Stop(client);
    IAudioClient_Release(client);
}

static void wave_in(void)
{
    static INT16 data[4][8000];
    WAVEHDR headers[4];
    WAVEFORMATEX format = {WAVE_FORMAT_PCM, 1, 16000, 32000, 2, 16, 0};
    HWAVEIN wave;
    HANDLE done = CreateEventA(NULL, FALSE, FALSE, NULL);
    static float samples[64000];
    size_t total = 0;
    printf("waveIn devices: %u\n", waveInGetNumDevs());
    MMRESULT rc = waveInOpen(&wave, WAVE_MAPPER, &format, (DWORD_PTR)done, 0, CALLBACK_EVENT);
    if (rc != MMSYSERR_NOERROR) { printf("waveInOpen %u\n", rc); failures++; return; }
    for (int i = 0; i < 4; i++) {
        memset(&headers[i], 0, sizeof(headers[i]));
        headers[i].lpData = (char *)data[i];
        headers[i].dwBufferLength = sizeof(data[i]);
        waveInPrepareHeader(wave, &headers[i], sizeof(headers[i]));
        waveInAddBuffer(wave, &headers[i], sizeof(headers[i]));
    }
    waveInStart(wave);
    DWORD until = GetTickCount() + 2500;
    while (GetTickCount() < until) {
        int all = 1;
        WaitForSingleObject(done, 200);
        for (int i = 0; i < 4; i++) all &= !!(headers[i].dwFlags & WHDR_DONE);
        if (all) break;
    }
    waveInReset(wave);
    for (int i = 0; i < 4; i++) {
        for (DWORD j = 0; j < headers[i].dwBytesRecorded / 2; j++) samples[total++] = data[i][j] / 32768.0f;
        waveInUnprepareHeader(wave, &headers[i], sizeof(headers[i]));
    }
    waveInClose(wave);
    judge("waveIn 16 kHz 16-bit", samples + (total > 1600 ? 1600 : 0), total > 1600 ? total - 1600 : 0, 16000);
}

int main(int argc, char **argv)
{
    expect_silence = argc > 1 && !strcmp(argv[1], "expect-silence");
    IMMDeviceEnumerator *enumerator = NULL;
    IMMDevice *device = NULL;
    IPropertyStore *props = NULL;
    PROPVARIANT name;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator_, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator_, (void **)&enumerator);
    if (FAILED(hr)) { printf("no enumerator 0x%lx\n", hr); return 1; }
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eCapture, eConsole, &device);
    if (FAILED(hr)) { printf("RESULT: no capture device 0x%lx\n", hr); return 1; }
    PropVariantInit(&name);
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(device, STGM_READ, &props)) &&
        SUCCEEDED(IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR)
        printf("capture device: %ls\n", name.pwszVal);

    /* the speakers still play beside the microphone: a render stream's position moves */
    {
        IMMDevice *speakers = NULL;
        IAudioClient *client = NULL;
        WAVEFORMATEX *format = NULL;
        UINT64 freq = 0, before = 0, after = 0, qpc;
        IAudioClock *clock = NULL;
        static const GUID IID_IAudioClock_ = {0xCD63314F, 0x3FBA, 0x4a1b, {0x81, 0x2C, 0xEF, 0x96, 0x35, 0x87, 0x28, 0xE7}};
        static const GUID IID_IAudioRenderClient_ = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
        IAudioRenderClient *render = NULL;
        UINT32 frames = 0;
        BYTE *data;
        int ok = SUCCEEDED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(enumerator, eRender, eConsole, &speakers)) &&
                 SUCCEEDED(IMMDevice_Activate(speakers, &IID_IAudioClient_, CLSCTX_ALL, NULL, (void **)&client)) &&
                 SUCCEEDED(IAudioClient_GetMixFormat(client, &format)) &&
                 SUCCEEDED(IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, format, NULL)) &&
                 SUCCEEDED(IAudioClient_GetBufferSize(client, &frames)) &&
                 SUCCEEDED(IAudioClient_GetService(client, &IID_IAudioRenderClient_, (void **)&render)) &&
                 SUCCEEDED(IAudioRenderClient_GetBuffer(render, frames, &data)) &&
                 SUCCEEDED(IAudioRenderClient_ReleaseBuffer(render, frames, AUDCLNT_BUFFERFLAGS_SILENT)) &&
                 SUCCEEDED(IAudioClient_GetService(client, &IID_IAudioClock_, (void **)&clock)) &&
                 SUCCEEDED(IAudioClock_GetFrequency(clock, &freq)) && SUCCEEDED(IAudioClock_GetPosition(clock, &before, &qpc)) &&
                 SUCCEEDED(IAudioClient_Start(client));
        Sleep(500);
        if (ok) ok = SUCCEEDED(IAudioClock_GetPosition(clock, &after, &qpc)) && after > before;
        printf("speakers play beside the microphone: %d (%.2f s of 0.5)\n", ok, freq ? (double)(after - before) / freq : 0.0);
        if (!ok) failures++;
        if (client) { IAudioClient_Stop(client); IAudioClient_Release(client); }
    }
    record(device, "WASAPI mix format", NULL, 0, 0);
    WAVEFORMATEX s16 = {WAVE_FORMAT_PCM, 2, 44100, 44100 * 4, 4, 16, 0};
    /* a format of its own: in shared mode Windows takes it only with the converter asked for, as games do */
    const DWORD convert = 0x80000000 /* AUTOCONVERTPCM */ | 0x08000000 /* SRC_DEFAULT_QUALITY */;
    record(device, "WASAPI 44.1 kHz stereo 16-bit, event", &s16, 1, convert);
    WAVEFORMATEX u8 = {WAVE_FORMAT_PCM, 1, 22050, 22050, 1, 8, 0};
    record(device, "WASAPI 22.05 kHz mono 8-bit", &u8, 0, convert);
    WAVEFORMATEX s24 = {WAVE_FORMAT_PCM, 1, 48000, 48000 * 3, 3, 24, 0};
    record(device, "WASAPI 48 kHz mono 24-bit", &s24, 1, 0);
    slow_reader(device);
    wave_in();
    printf(failures ? "RESULT: %d failures\n" : "RESULT: ok\n", failures);
    return failures ? 1 : 0;
}
