// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// wininet in its asynchronous mode, under many threads: requests on one shared session and
// connection, sent with INTERNET_FLAG_ASYNC so wininet's own worker threads run them, fail them
// (a port that refuses: 12029, as in reports 52, 55, 66) and release them while the program's
// threads open new children on the same parents and close others. Google Earth VR fetches its
// tiles this way. Prints "wininet_stress_async: done" when it lives through it.
// x86_64-w64-mingw32-gcc -O2 -o wininet_stress_async.exe wininet_stress_async.c -lwininet
#include <windows.h>
#include <wininet.h>
#include <stdio.h>

#define THREADS 24
#define LOOPS 300
#define ROUNDS 4

static HINTERNET g_session, g_conn;
static volatile LONG g_done, g_opened;

static void CALLBACK status(HINTERNET h, DWORD_PTR ctx, DWORD st, LPVOID info, DWORD len)
{
    (void)ctx, (void)info, (void)len;
    if (st == INTERNET_STATUS_REQUEST_COMPLETE) {
        InterlockedIncrement(&g_done);
        InternetCloseHandle(h); /* closed from wininet's own thread, as a callback-driven program does */
    }
}

static DWORD WINAPI worker(LPVOID arg)
{
    DWORD_PTR id = (DWORD_PTR)arg;
    for (int i = 0; i < LOOPS; i++) {
        HINTERNET c = InternetConnectA(g_session, "127.0.0.1", 9, NULL, NULL, INTERNET_SERVICE_HTTP, 0, id);
        HINTERNET r = HttpOpenRequestA(g_conn, "GET", "/tile", NULL, NULL, NULL,
                                       INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, id);
        if (r) {
            InterlockedIncrement(&g_opened);
            if (!HttpSendRequestA(r, NULL, 0, NULL, 0) && GetLastError() != ERROR_IO_PENDING)
                InternetCloseHandle(r); /* failed at once: ours to close */
        }
        HINTERNET r2 = c ? HttpOpenRequestA(c, "GET", "/x", NULL, NULL, NULL, INTERNET_FLAG_RELOAD, id) : NULL;
        if (r2 && !HttpSendRequestA(r2, NULL, 0, NULL, 0) && GetLastError() != ERROR_IO_PENDING)
            InternetCloseHandle(r2);
        if (c && (i % 3) == 0) InternetCloseHandle(c); /* a parent closed while its child is in flight */
        if ((i & 7) == 0) Sleep(1);
    }
    return 0;
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    {   /* which wininet is in memory: its image size (stock kit012 0x63000 or 0x82000, ours 0x66000) */
        HMODULE m = GetModuleHandleA("wininet.dll");
        IMAGE_NT_HEADERS *nt = m ? (IMAGE_NT_HEADERS *)((BYTE *)m + ((IMAGE_DOS_HEADER *)m)->e_lfanew) : NULL;
        char path[MAX_PATH] = "";
        if (m) GetModuleFileNameA(m, path, sizeof path);
        printf("wininet_stress_async: wininet %s image 0x%lx\n", path, nt ? (unsigned long)nt->OptionalHeader.SizeOfImage : 0ul);
    }
    for (int round = 0; round < ROUNDS; round++) {
        g_session = InternetOpenA("wininet_stress_async", INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, INTERNET_FLAG_ASYNC);
        if (!g_session) { printf("wininet_stress_async: open failed %lu\n", GetLastError()); return 1; }
        InternetSetStatusCallbackA(g_session, status);
        DWORD timeout = 2000;
        InternetSetOptionA(g_session, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof timeout);
        g_conn = InternetConnectA(g_session, "127.0.0.1", 9, NULL, NULL, INTERNET_SERVICE_HTTP, 0, 1);
        HANDLE t[THREADS];
        for (int i = 0; i < THREADS; i++) t[i] = CreateThread(NULL, 0, worker, (LPVOID)(DWORD_PTR)(i + 2), 0, NULL);
        WaitForMultipleObjects(THREADS, t, TRUE, INFINITE);
        for (int i = 0; i < THREADS; i++) CloseHandle(t[i]);
        Sleep(500);
        InternetCloseHandle(g_conn);   /* the parents go with children still open */
        InternetCloseHandle(g_session);
        Sleep(300);
        printf("wininet_stress_async: round %d, %ld opened, %ld completed\n", round, g_opened, g_done);
    }
    printf("wininet_stress_async: done %d rounds\n", ROUNDS);
    return 0;
}
