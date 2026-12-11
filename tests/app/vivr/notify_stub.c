// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The console's notification call for the Mac build of VIVR's vr_enable.c (test_payloadmods.mjs): each message is
// appended to SIM_NOTIFY instead of showing on the TV.
#include <stddef.h>
#include <stdio.h>

typedef struct notify_request {
    char useless1[45];
    char message[3075];
} notify_request_t;

int sceKernelSendNotificationRequest(int device, notify_request_t *req, size_t size, int blocking) {
    (void)device;
    (void)size;
    (void)blocking;
    FILE *f = fopen(SIM_NOTIFY, "a");
    if (f) {
        fprintf(f, "%s\n", req->message);
        fclose(f);
    }
    return 0;
}
