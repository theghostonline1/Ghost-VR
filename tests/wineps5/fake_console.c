/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * The console as wineps5's microphone sees it, for a Linux Wine: the module list, sceKernelDlsym,
 * libSceSysmodule, libSceUserService and libSceAudioIn. The "microphone" gives a 440 Hz tone in real
 * time, 256 samples per call, and checks each call the way the console's library does.
 * FAKE_MIC=nomodule | noopen | badinput | nouser makes that step fail. FAKE_MIC_LOG=<file> gets one line per event.
 */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { H_SYS = 10, H_USER = 11, H_AUDIO = 12, MIC_HANDLE = 0x30000007, USER = 0x11eadf7e };

static int audio_loaded, opened, closes, inputs;
static double phase;

static void say(const char *format, ...)
{
    const char *path = getenv("FAKE_MIC_LOG");
    FILE *file = path ? fopen(path, "a") : NULL;
    va_list args;
    if (!file) return;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}

static int mode(const char *name)
{
    const char *value = getenv("FAKE_MIC");
    return value && !strcmp(value, name);
}

typedef struct { uint64_t size; char name[256]; char rest[80]; } info_t;

int sceKernelGetModuleList(int *handles, size_t count, size_t *actual)
{
    size_t n = 0;
    if (count < 3) return -1;
    handles[n++] = H_SYS;
    handles[n++] = H_USER;
    if (audio_loaded) handles[n++] = H_AUDIO;
    *actual = n;
    return 0;
}

int sceKernelGetModuleInfo(int handle, info_t *info)
{
    const char *name = handle == H_SYS ? "libSceSysmodule.sprx" : handle == H_USER ? "libSceUserService.sprx"
                     : handle == H_AUDIO ? "libSceAudioIn.sprx" : NULL;
    if (!name || info->size != sizeof(*info) + 0 * 1) { if (!name) return -1; }
    strcpy(info->name, name);
    return 0;
}

static int load_module(unsigned id)
{
    say("sysmodule load 0x%x", id);
    if (mode("nomodule")) return (int)0x805a1000;
    if (id == 0x0002 || id == 0x80000002) audio_loaded = 1;
    return 0;
}
static int load_internal(unsigned id) { return load_module(id); }

static int user_init(const void *params) { (void)params; return 0; }
static int foreground(int *user) { *user = mode("nouser") ? -1 : USER; return mode("nouser") ? -1 : 0; }
static int initial(int *user) { *user = mode("nouser") ? -1 : USER; return mode("nouser") ? -1 : 0; }

static int in_init(void) { say("sceAudioInInit"); return 0; }

static int in_open(int user, unsigned type, unsigned index, unsigned grain, unsigned rate, unsigned param)
{
    say("sceAudioInOpen user=0x%x type=%u index=%u grain=%u rate=%u param=%u", user, type, index, grain, rate, param);
    if (mode("noopen")) return (int)0x80260109;
    if (user != USER || type != 1 || index != 0 || grain != 256 || rate != 16000 || param != 0) return (int)0x80260103;
    opened++;
    return MIC_HANDLE;
}

static int in_input(int handle, void *samples)
{
    int16_t *out = samples;
    struct timespec wait = {0, 16000000};   /* 256 samples at 16 kHz */
    if (handle != MIC_HANDLE) return (int)0x80260101;
    if (mode("badinput")) return (int)0x80260105;
    nanosleep(&wait, NULL);
    for (int i = 0; i < 256; i++) {
        out[i] = (int16_t)(sin(phase) * 16000);
        phase += 2 * M_PI * 440 / 16000;
    }
    if (++inputs == 1) say("first grain delivered");
    return 256;
}

static int in_close(int handle)
{
    say("sceAudioInClose handle=0x%x inputs=%d", handle, inputs);
    closes++;
    return 0;
}

int sceKernelDlsym(int handle, const char *name, void **address)
{
    static const struct { int handle; const char *name; void *fn; } table[] = {
        {H_SYS, "sceSysmoduleLoadModule", load_module}, {H_SYS, "sceSysmoduleLoadModuleInternal", load_internal},
        {H_USER, "sceUserServiceInitialize", user_init}, {H_USER, "sceUserServiceGetForegroundUser", foreground},
        {H_USER, "sceUserServiceGetInitialUser", initial},
        {H_AUDIO, "sceAudioInInit", in_init}, {H_AUDIO, "sceAudioInOpen", in_open},
        {H_AUDIO, "sceAudioInInput", in_input}, {H_AUDIO, "sceAudioInClose", in_close},
    };
    for (size_t i = 0; i < sizeof(table) / sizeof(*table); i++)
        if (table[i].handle == handle && !strcmp(table[i].name, name)) { *address = table[i].fn; return 0; }
    return -1;
}

/* the title's audio sink, so the render side keeps working in the same run */
int pw_wine_audio_available(void) { return 1; }
int pw_wine_audio_output(const int16_t *frames)
{
    struct timespec wait = {0, 5333333};
    (void)frames;
    nanosleep(&wait, NULL);
    return 0;
}
