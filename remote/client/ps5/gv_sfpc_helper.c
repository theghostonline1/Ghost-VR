/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * gv-sfpc-helper - the Stream from PC title's resident helper payload.
 *
 * The title (Ghost VR Stream from PC, PPSA99492) is an app and cannot raise its
 * own credentials. Hand tracking needs the headset cameras (/dev/hmd2_image,
 * /dev/hmd2_leddet), which an app may not open (0x8a721003). This loader payload
 * runs with kernel access and, only when the title asks, gives the title's
 * process this payload's own credentials one step at a time - 1 capabilities,
 * 2 also attributes, 3 also the auth id - so it gets no more than the cameras
 * need. The title then opens the cameras itself, patches libSceVrHand's model
 * import in its own address space, and starts tracking (pc/ps5xr psvr2.c).
 *
 * The title carries /app0/gv-sfpc-helper.elf and sends it to the ELF loader on
 * 127.0.0.1:9021 when none answers 127.0.0.1:9096; loading it by hand
 * (nc <ps5> 9021 < gv-sfpc-helper.elf) still works. A second copy replaces the
 * first. This is PS5VR's hardware-validated helper (ps5vr-helper.c) trimmed to
 * ping + elevate and locked to this title.
 *
 * Build: prospero-clang -O2 -o gv-sfpc-helper.elf gv_sfpc_helper.c -lkernel_sys
 */
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <ps5/klog.h>

#define TITLE "PPSA99492"
#define NAME  "gv-sfpc-helper"
#define PORT  9096

typedef struct app_info {
    uint32_t app_id;
    uint64_t unknown1;
    char     title_id[14];
    char     unknown2[0x3c];
} app_info_t;
int sceKernelGetAppInfo(pid_t pid, app_info_t *info);

static void say(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    printf("[" NAME "] %s\n", line);
    klog_printf("[" NAME "] %s\n", line);
}

/* Walk the process list: callback(pid, comm) for each. */
static void for_each_proc(void (*fn)(pid_t, const char *, void *), void *arg)
{
    int mib[4] = {1, 14, 8, 0}; /* kern.proc.proc */
    size_t size = 0;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
        return;
    uint8_t *buf = malloc(size);
    if (!buf)
        return;
    if (sysctl(mib, 4, buf, &size, NULL, 0) == 0) {
        for (uint8_t *p = buf; p < buf + size;) {
            int structsize = *(int *)p;
            if (structsize <= 0)
                break;
            fn(*(pid_t *)&p[72], (const char *)&p[447], arg);
            p += structsize;
        }
    }
    free(buf);
}

/* An older copy still running: stop it, this one takes over. */
static void stop_other(pid_t pid, const char *comm, void *arg)
{
    (void)arg;
    if (pid != getpid() && !strcmp(comm, NAME)) {
        say("stopping previous helper pid %d", pid);
        kill(pid, SIGKILL);
    }
}

/* Give the title this payload's credentials, up to `level`, for the cameras. */
static const char *elevate(pid_t pid, int level)
{
    static char reply[160];
    app_info_t ai;
    memset(&ai, 0, sizeof ai);
    if (pid <= 0 || level < 1 || level > 3 || sceKernelGetAppInfo(pid, &ai) != 0 ||
        strncmp(ai.title_id, TITLE, 9))
        return "fail: not the Stream from PC title\n";
    uint8_t caps[16], attrs[32], mine[32];
    kernel_get_ucred_caps(pid, caps);
    kernel_get_ucred_attrs(pid, attrs);
    const uint64_t authid = kernel_get_ucred_authid(pid);
    int r1 = 0, r2 = 0, r3 = 0;
    kernel_get_ucred_caps(getpid(), mine);
    r1 = kernel_set_ucred_caps(pid, mine);
    if (level >= 2) {
        kernel_get_ucred_attrs(getpid(), mine);
        r2 = kernel_set_ucred_attrs(pid, mine);
    }
    if (level >= 3)
        r3 = kernel_set_ucred_authid(pid, kernel_get_ucred_authid(getpid()));
    snprintf(reply, sizeof reply,
             "%s level %d (was authid 0x%016llx caps %016llx%016llx attrs %02x%02x%02x%02x)\n",
             (r1 | r2 | r3) ? "fail" : "ok", level, (unsigned long long)authid,
             *(unsigned long long *)(caps + 8), *(unsigned long long *)caps, attrs[0], attrs[1],
             attrs[2], attrs[3]);
    say("title pid %d: %s", pid, reply);
    return reply;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    for_each_proc(stop_other, NULL);
    syscall(0x1d0 /* thr_set_name */, -1, NAME);
    int srv = -1;
    for (int tries = 0; srv < 0 && tries < 20; tries++) {
        srv = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_port = htons(PORT);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(srv, (struct sockaddr *)&a, sizeof a) != 0 || listen(srv, 4) != 0) {
            close(srv);
            srv = -1;
            sleep(1);
        }
    }
    if (srv < 0) {
        say("port %d is taken - not running", PORT);
        return 1;
    }
    say("running: Stream from PC (" TITLE ") gets camera access when it asks (127.0.0.1:%d)", PORT);
    for (;;) {
        int c = accept(srv, NULL, NULL);
        if (c < 0)
            continue;
        struct timeval tv = {2, 0};
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char line[256] = {0};
        ssize_t n = 0;
        while (n < (ssize_t)sizeof line - 1 && !memchr(line, '\n', (size_t)n)) {
            const ssize_t k = recv(c, line + n, sizeof line - 1 - (size_t)n, 0);
            if (k <= 0)
                break;
            n += k;
        }
        int pid = 0, level = 0;
        const char *reply = "fail: bad request\n";
        if (n >= 4 && !strncmp(line, "ping", 4))
            reply = "ok\n";
        else if (n > 0 && sscanf(line, "elevate %d %d", &pid, &level) == 2)
            reply = elevate(pid, level);
        send(c, reply, strlen(reply), 0);
        close(c);
    }
    return 0;
}
