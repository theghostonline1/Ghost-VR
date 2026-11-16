/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * prospero-win's pw_wine_dl (wine/ps5/pw_wine_dl.c, ntdll's dlopen/dlsym/
 * dlclose for Wine's Unix libraries) for the Mac unload test, in the game
 * stand-in (tests/xr_pattern.c built as xr_pattern_unload):
 *   - modules are matched by the exact path asked for, with a reference count;
 *   - at reference zero the module is unloaded (sceKernelStopUnloadModule).
 * macOS keeps a dylib's pages after dlclose, so "unloaded" here takes its code
 * away instead (__TEXT made inaccessible): a thread still running in it faults
 * the way the console's did (Quest RC1, 11-14: the network thread returning
 * from poll() into unmapped code).
 * A load after that maps a new image, as sceKernelLoadStartModule does on the
 * console (fresh statics, another address): macOS would hand back the same one,
 * so it loads a copy of the file (<path>.image<N>).
 * Exported from the executable (-export_dynamic) like ntdll's exports, which
 * the runtime image finds by name (tests/mac_runtime/bridge_sim.c). */
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

typedef struct
{
    char path[1024];
    void *real;
    unsigned references;
} pw_sim_module;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pw_sim_module modules[8];
static unsigned images; /* images unloaded so far: the next load of one maps a copy */

/* A new image of the file at path: a copy at <path>.image<n> (out), loaded on its own. */
static int copy_image(const char *path, unsigned n, char *out, size_t size)
{
    snprintf(out, size, "%s.image%u", path, n);
    FILE *in = fopen(path, "rb"), *to = fopen(out, "wb");
    char buf[1 << 16];
    size_t got;
    int ok = in && to;
    while (ok && (got = fread(buf, 1, sizeof buf, in)) > 0)
        ok = fwrite(buf, 1, got, to) == got;
    if (in)
        fclose(in);
    if (to)
        fclose(to);
    return ok;
}

static void take_code_away(void *real)
{
    Dl_info info;
    void *any = dlsym(real, "__wine_unix_call_funcs");
    if (!any || !dladdr(any, &info) || !info.dli_fbase) {
        printf("pw-sim: can't find the module's image to unload\n");
        return;
    }
    const struct mach_header_64 *mh = info.dli_fbase;
    const struct load_command *lc = (const void *)(mh + 1);
    for (uint32_t i = 0; i < mh->ncmds; i++, lc = (const void *)((const char *)lc + lc->cmdsize)) {
        if (lc->cmd != LC_SEGMENT_64)
            continue;
        const struct segment_command_64 *seg = (const void *)lc;
        if (strcmp(seg->segname, "__TEXT"))
            continue;
        /* __TEXT starts at the image's header, this load command included: read it all first */
        const uint64_t size = seg->vmsize;
        printf("pw-sim: unloading %s (reference zero, sceKernelStopUnloadModule): its %llu KiB of code go away\n",
               info.dli_fname, (unsigned long long)size / 1024);
        /* The header's page stays readable (not executable): macOS's dyld reads every loaded image's
         * header when another image loads, which the console's loader doesn't. A thread running
         * code in that page still faults. */
        const uint64_t page = (uint64_t)getpagesize();
        if (mprotect((void *)mh, page, PROT_READ) == 0 &&
            (size <= page || mprotect((char *)mh + page, size - page, PROT_NONE) == 0))
            printf("pw-sim: unloaded\n");
        else
            perror("pw-sim: mprotect");
        return;
    }
}

void *pw_sim_dlopen(const char *path, int mode)
{
    (void)mode;
    pthread_mutex_lock(&lock);
    for (unsigned i = 0; i < 8; i++)
        if (modules[i].references && !strcmp(modules[i].path, path)) {
            modules[i].references++;
            printf("pw-sim: %s opened again (%u references)\n", path, modules[i].references);
            pthread_mutex_unlock(&lock);
            return &modules[i];
        }
    char copy[1100];
    const char *file = path;
    if (images) {
        if (copy_image(path, images, copy, sizeof copy))
            file = copy;
        else
            printf("pw-sim: can't copy %s for a new image\n", path);
    }
    void *real = dlopen(file, RTLD_NOW | RTLD_LOCAL);
    pw_sim_module *m = NULL;
    for (unsigned i = 0; real && i < 8 && !m; i++)
        if (!modules[i].references)
            m = &modules[i];
    if (m) {
        snprintf(m->path, sizeof m->path, "%s", path);
        m->real = real;
        m->references = 1;
        Dl_info info;
        void *any = dlsym(real, "__wine_unix_call_funcs");
        printf("pw-sim: loaded %s at %p\n", path, any && dladdr(any, &info) ? info.dli_fbase : NULL);
    } else
        printf("pw-sim: can't load %s: %s\n", path, real ? "too many modules" : dlerror());
    pthread_mutex_unlock(&lock);
    return m;
}

void *pw_sim_dlsym(void *handle, const char *name)
{
    pw_sim_module *m = handle;
    return m && m->references ? dlsym(m->real, name) : NULL;
}

int pw_sim_dlclose(void *handle)
{
    pw_sim_module *m = handle;
    pthread_mutex_lock(&lock);
    if (!m || !m->references) {
        pthread_mutex_unlock(&lock);
        return -1;
    }
    if (--m->references) {
        printf("pw-sim: %s closed, %u references left: stays loaded\n", m->path, m->references);
    } else {
        take_code_away(m->real);
        memset(m, 0, sizeof *m);
        images++;
    }
    pthread_mutex_unlock(&lock);
    return 0;
}
