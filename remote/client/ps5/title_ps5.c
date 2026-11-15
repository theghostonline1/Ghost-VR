/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Stream from PC title glue:
 *  - start: PS5XR's native-title platform layer (ps5xr/port/platform.c, linked
 *    in by build_ps5.sh) sends standard error to klog and dismisses the shell's
 *    splash before WiVRn's main runs; catchReturnFromMain closes the title.
 *  - hand-tracking cameras: the title is an app and cannot raise its own
 *    credentials, which /dev/hmd2_image and _leddet need. gv-sfpc-helper.elf
 *    (a loader payload) does it. gv_hand_cameras_ready() sends it to the ELF
 *    loader on 127.0.0.1:9021 when none answers 127.0.0.1:9096, asks it to
 *    "elevate <pid> <level>" a step at a time, and returns 1 once the cameras
 *    open. psvr2.c then loads libSceVrHand and tracks. This is PS5VR's
 *    hardware-validated flow, pointed at this title's own helper.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

void platform_init(const char *title_name);

__attribute__((constructor)) static void gv_sfpc_start(void)
{
    platform_init("Stream from PC");
}

#define HELPER_PORT 9096
#define LOADER_PORT 9021

/* One request to 127.0.0.1:port, its one-line answer into reply (size bytes).
 * Returns 0 on a reply, -1 otherwise. */
static int ask(int port, const char *req, char *reply, size_t size)
{
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return -1;
    struct timeval tv = {3, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = -1;
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0 && send(s, req, strlen(req), 0) > 0) {
        ssize_t n = recv(s, reply, size - 1, 0);
        if (n > 0) {
            reply[n] = 0;
            rc = 0;
        }
    }
    close(s);
    return rc;
}

static int helper_answers(void)
{
    char reply[32] = {0};
    return ask(HELPER_PORT, "ping\n", reply, sizeof reply) == 0 && !strncmp(reply, "ok", 2);
}

/* Send /app0/gv-sfpc-helper.elf to the ELF loader; the loader runs what it
 * reads. The connection stays open until the helper answers (a loader may stop
 * reading when it closes). */
static int helper_start(void)
{
    if (helper_answers())
        return 0;
    int elf = open("/app0/gv-sfpc-helper.elf", O_RDONLY);
    if (elf < 0)
        return -1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        close(elf);
        return -1;
    }
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(LOADER_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = -1;
    if (connect(s, (struct sockaddr *)&a, sizeof a) == 0) {
        char buf[0x4000];
        ssize_t n;
        ok = 0;
        while ((n = read(elf, buf, sizeof buf)) > 0)
            if (send(s, buf, (size_t)n, 0) != n) {
                ok = -1;
                break;
            }
        /* wait for it to come up (keep the loader socket open meanwhile) */
        for (int i = 0; ok == 0 && i < 30 && !helper_answers(); i++)
            usleep(100000);
        if (ok == 0 && !helper_answers())
            ok = -1;
    }
    close(s);
    close(elf);
    return ok;
}

/* psvr2.c calls this before it opens the cameras. Start the helper if needed,
 * raise the title's credentials a step at a time until both camera devices
 * open, and leave them for libSceVrHand. Returns 1 when the cameras are open. */
int gv_hand_cameras_ready(void)
{
    static int done = -1;
    if (done >= 0)
        return done;
    /* Parked (user 11-15): with the cameras open sceVrHandInitialize still fails 0x8a8700ff (the model
     * import patch didn't run, WIVRN-CLIENT-HANDOFF 000). Until that works the title doesn't send its
     * helper to the ELF loader at all; /data/ghostvr/sfpc/hands turns the attempt on for testing. */
    if (access("/data/ghostvr/sfpc/hands", F_OK) != 0) {
        fprintf(stderr, "sfpc: hand tracking off (not working yet; /data/ghostvr/sfpc/hands tries it)\n");
        return (done = 0);
    }
    if (helper_start() != 0) {
        fprintf(stderr, "sfpc: hand tracking needs gv-sfpc-helper on the ELF loader (port 9021)\n");
        return (done = 0);
    }
    const pid_t pid = getpid();
    for (int level = 1; level <= 3; level++) {
        char req[48], reply[160];
        snprintf(req, sizeof req, "elevate %d %d\n", (int)pid, level);
        if (ask(HELPER_PORT, req, reply, sizeof reply) != 0) {
            fprintf(stderr, "sfpc: gv-sfpc-helper did not answer elevate\n");
            return (done = 0);
        }
        fprintf(stderr, "sfpc: %s", reply);
        int open_n = 0;
        static const char *const dev[] = {"/dev/hmd2_image", "/dev/hmd2_leddet"};
        for (int d = 0; d < 2; d++) {
            int fd = open(dev[d], O_RDWR);
            if (fd >= 0) {
                close(fd);
                open_n++;
            }
        }
        if (open_n == 2) {
            fprintf(stderr, "sfpc: headset cameras open (level %d)\n", level);
            return (done = 1);
        }
    }
    fprintf(stderr, "sfpc: headset cameras stayed closed; hand tracking off\n");
    return (done = 0);
}
