/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * A game that frees the runtime and loads it again (research/10 4.1), the way Unity games and
 * OpenComposite do on the console: their OpenXR loader probes with an instance, destroys it, frees
 * wineopenxr.dll, and Wine dlcloses the Unix library, which prospero-win unloads at reference zero.
 *
 * The runtime (PS5XR with the null headset and its real debug server, xr_debug.c) is its own image,
 * <WINE_PS5_NTDLL_DIR>/x86_64-unix/wineopenxr.so, loaded and freed through prospero-win's pw_wine_dl
 * rules (remote/tests/pw_dl_sim.c: exact paths, references, code taken away at zero, a fresh image
 * on the next load). Three times: load, init (as u_init), create an instance, ask the debug port
 * (PW_PS5XR_DEBUG_PORT) for "ping", destroy the instance, free the runtime.
 *
 * PASS: every load's debug port answers from a live image. 0.9.18's server (a detached thread
 * left waiting in accept() for ever) in an image that isn't pinned stays behind in the unloaded
 * code holding the port: the next image can't listen, and the connection wakes the orphan into
 * code that is gone, which is caught here (signal) and reported as FAIL instead of a crash dialog. */
#include "gv_runtime_pin.h"
#include <openxr/openxr.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

void *pw_sim_dlopen(const char *path, int mode);
void *pw_sim_dlsym(void *handle, const char *name);
int pw_sim_dlclose(void *handle);

static pthread_t main_thread;

static void on_fault(int sig, siginfo_t *info, void *ctx)
{
    (void)ctx;
    char msg[200];
    const int n = snprintf(msg, sizeof msg, "test_reload: FAIL: %s thread ran into an unloaded runtime image (signal %d at %p)\n",
                           pthread_equal(pthread_self(), main_thread) ? "the game's" : "another", sig, info->si_addr);
    if (write(1, msg, (size_t)n) < 0)
        _exit(2);
    _exit(1);
}

/* One "ping" on the debug port: 1 when "pong" comes back within 1 s. */
static int ping(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 0;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = 0;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0 && send(fd, "ping\n", 5, 0) == 5) {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        char buf[64] = {0};
        if (poll(&p, 1, 1000) > 0 && recv(fd, buf, sizeof buf - 1, 0) > 0)
            ok = !strncmp(buf, "pong", 4);
    }
    close(fd);
    return ok;
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    main_thread = pthread_self();
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    setvbuf(stdout, NULL, _IOLBF, 0);

    char path[1024];
    const char *port_s = getenv("PW_PS5XR_DEBUG_PORT");
    if (!gv_runtime_pin_path(getenv("WINE_PS5_NTDLL_DIR"), path, sizeof path) || !port_s) {
        printf("test_reload: FAIL: set WINE_PS5_NTDLL_DIR and PW_PS5XR_DEBUG_PORT\n");
        return 1;
    }
    const int port = atoi(port_s);
    const int cycles = 3;
    for (int c = 1; c <= cycles; c++) {
        void *h = pw_sim_dlopen(path, 2);
        int (*init)(void) = h ? (int (*)(void))pw_sim_dlsym(h, "wxr_sim_init") : NULL;
        PFN_xrCreateInstance create = h ? (PFN_xrCreateInstance)pw_sim_dlsym(h, "xrCreateInstance") : NULL;
        PFN_xrDestroyInstance destroy = h ? (PFN_xrDestroyInstance)pw_sim_dlsym(h, "xrDestroyInstance") : NULL;
        if (!init || !create || !destroy) {
            printf("test_reload: FAIL: load %d: the runtime image or its entry points are missing\n", c);
            return 1;
        }
        init();
        XrInstanceCreateInfo ci = {.type = XR_TYPE_INSTANCE_CREATE_INFO};
        snprintf(ci.applicationInfo.applicationName, sizeof ci.applicationInfo.applicationName, "reload test");
        ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        XrInstance inst = XR_NULL_HANDLE;
        XrResult r = create(&ci, &inst);
        if (XR_FAILED(r)) {
            printf("test_reload: FAIL: load %d: xrCreateInstance %d\n", c, (int)r);
            return 1;
        }
        int answered = 0;
        for (int t = 0; t < 20 && !answered; t++) { /* up to 2 s for the server to start */
            answered = ping(port);
            if (!answered)
                usleep(100000);
        }
        printf("test_reload: load %d: debug port %s\n", c, answered ? "answered" : "gave no answer");
        if (!answered) {
            printf("test_reload: FAIL: load %d: no debug port from the live image\n", c);
            return 1;
        }
        destroy(inst);
        pw_sim_dlclose(h); /* the game frees the runtime */
        usleep(300000);
    }
    printf("test_reload: PASS (%d loads, the debug port answered from each)\n", cycles);
    return 0;
}
