// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// wininet under many threads, the way Google Earth VR used it when it crashed (reports 52, 55, 66):
// one session and one connection shared by every thread, each thread opening requests on the shared
// connection and connections on the shared session, sending to a port that refuses (12029, as the
// testers' logs show) and closing them, then the shared handles closed while children remain.
// Prints "wininet_stress: done N rounds" when it lives through it.
// x86_64-w64-mingw32-gcc -O2 -o wininet_stress.exe wininet_stress.c -lwininet
#include <windows.h>
#include <wininet.h>
#include <stdio.h>

#define THREADS 16
#define LOOPS 150
#define ROUNDS 6

static HINTERNET g_session, g_conn;
static volatile LONG g_failed, g_sent;

static DWORD WINAPI worker(LPVOID arg)
{
    (void)arg;
    for (int i = 0; i < LOOPS; i++) {
        HINTERNET c = InternetConnectA(g_session, "127.0.0.1", 9, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
        HINTERNET r = HttpOpenRequestA(g_conn, "GET", "/tile", NULL, NULL, NULL,
                                       INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
        HINTERNET r2 = c ? HttpOpenRequestA(c, "GET", "/tile", NULL, NULL, NULL, INTERNET_FLAG_RELOAD, 0) : NULL;
        if (r && !HttpSendRequestA(r, NULL, 0, NULL, 0)) InterlockedIncrement(&g_failed);
        InterlockedIncrement(&g_sent);
        if (r) InternetCloseHandle(r);
        if (i & 1) {
            if (c) InternetCloseHandle(c); /* the parent before its child r2 */
            if (r2) InternetCloseHandle(r2);
        } else {
            if (r2) InternetCloseHandle(r2);
            if (c) InternetCloseHandle(c);
        }
    }
    return 0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    for (int round = 0; round < ROUNDS; round++) {
        g_session = InternetOpenA("wininet_stress", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
        DWORD timeout = 2000;
        InternetSetOptionA(g_session, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof timeout);
        g_conn = InternetConnectA(g_session, "127.0.0.1", 9, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 0);
        if (!g_session || !g_conn) {
            printf("wininet_stress: open failed %lu\n", GetLastError());
            return 1;
        }
        HANDLE t[THREADS];
        for (int i = 0; i < THREADS; i++) t[i] = CreateThread(NULL, 0, worker, NULL, 0, NULL);
        /* the last round closes the shared handles while the threads still work on them */
        if (round == ROUNDS - 1) {
            Sleep(300);
            InternetCloseHandle(g_conn);
            InternetCloseHandle(g_session);
        }
        WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
        for (int i = 0; i < THREADS; i++) CloseHandle(t[i]);
        if (round != ROUNDS - 1) {
            InternetCloseHandle(g_conn);
            InternetCloseHandle(g_session);
        }
        printf("wininet_stress: round %d, %ld requests, %ld refused\n", round, g_sent, g_failed);
    }
    printf("wininet_stress: done %d rounds\n", ROUNDS);
    return 0;
}
