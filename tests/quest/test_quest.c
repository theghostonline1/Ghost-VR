/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * ghostvr_jitmap.dll's answers for Robo Recall: Unplugged (696), under the Mac's Wine 11 (tests/quest/run.sh):
 * - workingset.c: Venture's process_memory (platform/win32/memory.cpp, copied below) fails on Wine's own
 *   K32QueryWorkingSet ("Process residency query failed") and works through the hook;
 * - obbview.c: Java code finds no expansion file under Android/obb/<package> while Venture's link is missing, and
 *   finds it once Venture's "[obb] Could not link" line is seen: through a stand-in java.dll and, with the Windows
 *   JDK of the Venture package, through the real java.dll and nio.dll;
 * - stall.c: the StatFs line's checks, and the Java dump at "No first frame" (real JVM: Venture's activity stack,
 *   the main thread in its looper).
 * Arguments: --game <install> --log <venture.log> --data <account data> --fake <stand-in java.dll> [--jdk <jdk>
 * --classes <folder>]. Prints PASS/FAIL lines and "N failed". */
#include <windows.h>
#include <psapi.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

BOOL WINAPI hook_K32QueryWorkingSet(HANDLE process, PVOID buffer, DWORD size);
extern BOOL (WINAPI *real_K32QueryWorkingSet)(HANDLE, PVOID, DWORD);
void obbview_start(void);
void jitmap_watch(const char *text, DWORD n);

static int failed;
static CRITICAL_SECTION lock;
static char logged[65536];

#define CHECK(cond, ...) do { if (cond) printf("PASS "); else { printf("FAIL "); failed++; } printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

void log_line(const char *text) { printf("jitmap.log: %s\n", text); fflush(stdout); }

void venture_log(const char *text)
{
    EnterCriticalSection(&lock);
    if (strlen(logged) + strlen(text) + 2 < sizeof(logged)) { strcat(logged, text); strcat(logged, "\n"); }
    LeaveCriticalSection(&lock);
    printf("venture.log: %s\n", text);
    fflush(stdout);
}

/* a line with all of these, waited for up to ms */
static int seen(const char *a, const char *b, DWORD ms)
{
    DWORD start = GetTickCount();
    do {
        int found = 0;
        EnterCriticalSection(&lock);
        for (const char *line = logged; *line && !found;) {
            const char *end = strchr(line, '\n');
            char one[4096];
            size_t n = end ? (size_t)(end - line) : strlen(line);
            if (n >= sizeof(one)) n = sizeof(one) - 1;
            memcpy(one, line, n);
            one[n] = 0;
            found = strstr(one, a) && (!b || strstr(one, b));
            line += n + (end != NULL);
        }
        LeaveCriticalSection(&lock);
        if (found) return 1;
        Sleep(50);
    } while (GetTickCount() - start < ms);
    return 0;
}

/* Venture 0.2.5.1 platform/win32/memory.cpp process_memory, with the query it calls */
static int venture_process_memory(BOOL (WINAPI *query)(HANDLE, PVOID, DWORD), unsigned long long *private_kb)
{
    SIZE_T entries = 8192;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        ULONG_PTR *buffer = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, entries * sizeof(ULONG_PTR));
        PSAPI_WORKING_SET_INFORMATION *ws = (PSAPI_WORKING_SET_INFORMATION *)buffer;
        if (query(GetCurrentProcess(), ws, (DWORD)(entries * sizeof(ULONG_PTR)))) {
            SYSTEM_INFO system;
            unsigned long long bytes = 0;
            GetSystemInfo(&system);
            for (ULONG_PTR i = 0; i < ws->NumberOfEntries; ++i) {
                const PSAPI_WORKING_SET_BLOCK *page = &ws->WorkingSetInfo[i];
                if (!page->Shared || page->ShareCount <= 1) bytes += system.dwPageSize;
            }
            *private_kb = bytes / 1024;
            HeapFree(GetProcessHeap(), 0, buffer);
            return 1;
        }
        DWORD error = GetLastError();
        SIZE_T want = ws->NumberOfEntries + 4096;
        HeapFree(GetProcessHeap(), 0, buffer);
        if (error != ERROR_BAD_LENGTH) return 0;
        entries = entries * 2 > want ? entries * 2 : want;
    }
    return 0;
}

static void working_set(void)
{
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    BOOL (WINAPI *wine)(HANDLE, PVOID, DWORD) = (void *)GetProcAddress(kernel, "K32QueryWorkingSet");
    unsigned long long before = 0, after = 0;
    ULONG_PTR small[1 + 16];
    BYTE *block;
    SIZE_T i;

    CHECK(wine && !venture_process_memory(wine, &before),
          "Venture's residency query fails on Wine's own K32QueryWorkingSet (696's \"Process residency query failed\")");
    real_K32QueryWorkingSet = wine;
    CHECK(venture_process_memory(hook_K32QueryWorkingSet, &before) && before > 1024,
          "through the hook it answers: %llu KB private", before);
    block = VirtualAlloc(NULL, 64 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    for (i = 0; block && i < (64 << 20); i += 4096) block[i] = 1;
    CHECK(venture_process_memory(hook_K32QueryWorkingSet, &after) && after >= before + 60 * 1024,
          "64 MB committed and written show: %llu KB -> %llu KB", before, after);
    VirtualFree(block, 0, MEM_RELEASE);
    SetLastError(0);
    CHECK(!hook_K32QueryWorkingSet(GetCurrentProcess(), small, sizeof(small)) && GetLastError() == ERROR_BAD_LENGTH &&
          small[0] > 16, "a small buffer gets ERROR_BAD_LENGTH and the count (%lu entries)", (unsigned long)small[0]);
}

static const WCHAR *arg(const WCHAR *name, WCHAR *out)
{
    const WCHAR *line = GetCommandLineW(), *at = wcsstr(line, name);
    int n = 0;
    out[0] = 0;
    if (!at) return NULL;
    for (at += lstrlenW(name); *at == L' '; at++) {}
    if (*at == L'"') for (at++; *at && *at != L'"' && n < 1023; at++) out[n++] = *at;
    else for (; *at && *at != L' ' && n < 1023; at++) out[n++] = *at;
    out[n] = 0;
    return n ? out : NULL;
}

#define PKG L"com.test.game"
#define OBB L"main.7.com.test.game.obb"
static WCHAR game[1024], data[1024], view[1200], obb_path[1400];

static jstring jstr(JNIEnv *env, const WCHAR *s) { return (*env)->NewString(env, (const jchar *)s, lstrlenW(s)); }

int main(void)
{
    WCHAR fake[1024], jdk[1024], classes[1024], path[1400], line[1400];
    char utf[4096];
    HMODULE java = NULL;
    JavaVM *vm = NULL;
    JNIEnv *env = NULL;
    jclass check = NULL;
    jmethodID length = NULL, nio = NULL, listed = NULL;
    int (*exists)(const WCHAR *), (*is_folder)(const WCHAR *), (*lists)(const WCHAR *, const WCHAR *);
    LONGLONG (*size)(const WCHAR *);
    int (*read)(const WCHAR *, char *, DWORD);
    char first[8] = "";

    InitializeCriticalSection(&lock);
    working_set();

    if (!arg(L"--game", game) || !arg(L"--data", data) || !arg(L"--fake", fake)) { printf("FAIL arguments\n"); return 1; }
    wsprintfW(view, L"%s\\external\\Android\\obb\\%s", data, PKG);
    wsprintfW(obb_path, L"%s\\%s", view, OBB);
    obbview_start();

    /* the real Java runtime first, so its java.dll is patched as it loads (DLL notice) */
    if (arg(L"--jdk", jdk) && arg(L"--classes", classes)) {
        WCHAR bin[1100], server[1200];
        char option[4200];
        JavaVMOption options[3];
        JavaVMInitArgs init = { JNI_VERSION_1_8, 3, options, JNI_FALSE };
        jint (JNICALL *create)(JavaVM **, void **, void *);
        HMODULE jvm;

        wsprintfW(bin, L"%s\\bin", jdk);
        wsprintfW(server, L"%s\\bin\\server\\jvm.dll", jdk);
        SetDllDirectoryW(bin);
        jvm = LoadLibraryW(server);
        create = jvm ? (void *)GetProcAddress(jvm, "JNI_CreateJavaVM") : NULL;
        WideCharToMultiByte(CP_UTF8, 0, classes, -1, utf, sizeof(utf), NULL, NULL);
        snprintf(option, sizeof(option), "-Djava.class.path=%s", utf);
        options[0].optionString = option;
        options[1].optionString = "-Xmx64m";
        options[2].optionString = "-XX:-UsePerfData";
        if (create && create(&vm, (void **)&env, &init) == JNI_OK) {
            check = (*env)->FindClass(env, "ghostvr/test/ObbCheck");
            length = check ? (*env)->GetStaticMethodID(env, check, "fileLength", "(Ljava/lang/String;)J") : NULL;
            nio = check ? (*env)->GetStaticMethodID(env, check, "nioSize", "(Ljava/lang/String;)J") : NULL;
            listed = check ? (*env)->GetStaticMethodID(env, check, "listed", "(Ljava/lang/String;Ljava/lang/String;)Z") : NULL;
        }
        CHECK(length && nio && listed, "the Venture package's JDK runs under Wine (%ls)", jdk);
    } else {
        printf("SKIP the real JVM (no --jdk)\n");
    }

    /* the stand-in loads after obbview_start too */
    wsprintfW(path, L"%s\\java.dll", fake);
    java = LoadLibraryW(path);
    exists = (void *)GetProcAddress(java, "java_exists");
    is_folder = (void *)GetProcAddress(java, "java_is_folder");
    size = (void *)GetProcAddress(java, "java_length");
    read = (void *)GetProcAddress(java, "java_read");
    lists = (void *)GetProcAddress(java, "java_lists");
    CHECK(exists && is_folder && size && read && lists, "the stand-in java.dll loads");
    if (!exists) return 1;

    CHECK(!exists(obb_path), "before: Java finds no %ls under Android/obb (Venture's link missing, 696)", OBB);
    if (length) CHECK((*env)->CallStaticLongMethod(env, check, length, jstr(env, obb_path)) == -1,
                      "before: the real java.io.File finds none either");

    /* Venture's line, as 696's venture.log has it (its paths mix / and \) */
    {
        WCHAR mixed[1200];
        char text[8192];
        wsprintfW(mixed, L"%s/external/Android/obb\\%s", data, PKG);
        WideCharToMultiByte(CP_UTF8, 0, mixed, -1, utf, sizeof(utf), NULL, NULL);
        snprintf(text, sizeof(text), "       165.625    36 I [obb] Could not link %s to the expansion files beside the "
                 "install: General failure.\n       165.645    36 I [memory] A64 guest arena candidate\n", utf);
        jitmap_watch(text, (DWORD)strlen(text));
    }
    CHECK(seen("Android/obb/<package> follows", ".obb\\local", 0), "the mapping is logged in Venture's log");
    {
        LONGLONG bytes = exists(obb_path) ? size(obb_path) : -1;
        CHECK(bytes == 4219, "after: File.exists and length of the OBB (%lld bytes)", bytes);
    }
    CHECK(read(obb_path, first, 4) == 4 && !memcmp(first, "OBB7", 4), "after: its bytes read (a stream)");
    wsprintfW(path, L"\\\\?\\%s", obb_path);
    CHECK(exists(path), "after: a \\\\?\\ path too");
    CHECK(is_folder(view) && lists(view, OBB), "after: Android/obb/<package> is a folder that lists the OBB");
    wsprintfW(path, L"%s\\external\\Android\\obb\\%s2\\%s", data, PKG, OBB);
    CHECK(!exists(path), "another package's folder isn't taken");
    wsprintfW(path, L"%sx", view);
    CHECK(!exists(path), "a longer name beside it isn't taken");
    CHECK(seen("Java asks for Android/obb/<package>\\" "main.7.com.test.game.obb there: found", NULL, 0),
          "the first lookups are logged with what they found");
    if (length) {
        CHECK((*env)->CallStaticLongMethod(env, check, length, jstr(env, obb_path)) == 4219,
              "after: the real java.io.File (java.dll) finds it with its length");
        CHECK((*env)->CallStaticLongMethod(env, check, nio, jstr(env, obb_path)) == 4219,
              "after: java.nio.file.Files.size (nio.dll) too");
        CHECK((*env)->CallStaticBooleanMethod(env, check, listed, jstr(env, view), jstr(env, OBB)),
              "after: File.list of Android/obb/<package> has it");
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }

    /* StatFs's "Invalid path": the missing folder and one that is there */
    {
        char text[8192];
        wsprintfW(line, L"%s\\volumes\\data", data);
        WideCharToMultiByte(CP_UTF8, 0, line, -1, utf, sizeof(utf), NULL, NULL);
        snprintf(text, sizeof(text), "       187.320   412 E [CrashlyticsCore] Failed to execute task.\n"
                 "java.lang.IllegalArgumentException: Invalid path: %s\n\tat android.os.StatFs.restat(StatFs.java:28)\n", utf);
        jitmap_watch(text, (DWORD)strlen(text));
        CHECK(seen("StatFs path", "volumes\\data: not there (error ", 5000) && seen("StatFs path", "open: error", 0),
              "StatFs of a missing folder: not there, and Java's first step fails");
        WideCharToMultiByte(CP_UTF8, 0, data, -1, utf, sizeof(utf), NULL, NULL);
        snprintf(text, sizeof(text), "java.lang.IllegalArgumentException: Invalid path: %s\r\n", utf);
        jitmap_watch(text, (DWORD)strlen(text));
        CHECK(seen("StatFs path", ": a folder; final path", 5000) && seen("; final path", "; volume path", 0),
              "StatFs of a folder that is there: each of Java's steps");
    }

    if (env) {
        jclass app = (*env)->FindClass(env, "com/venture/runtime/AppMain");
        jmethodID stall = app ? (*env)->GetStaticMethodID(env, app, "stall", "()V") : NULL;
        static const char snapshot[] = "       216.101   204 W [startup-snapshot] No first frame; logging guest thread state\n";
        if (stall) (*env)->CallStaticVoidMethod(env, app, stall);
        CHECK(stall && !(*env)->ExceptionCheck(env), "the stand-in activities and main thread are up");
        jitmap_watch(snapshot, sizeof(snapshot) - 1);
        CHECK(seen("activities, top first: com.epicgames.ue4.DownloaderActivity, com.epicgames.ue4.GameActivity", NULL, 60000),
              "No first frame: Venture's activities, top first");
        CHECK(seen("Java thread \"main\" WAITING: ", "android.os.Looper.loop:", 30000),
              "No first frame: the main thread's stack, waiting in its looper");
        CHECK(!seen("ghostvr-stall-dump", NULL, 0) && !seen("\"Reference Handler\"", NULL, 0), "its own and the JVM's service threads left out");
        jitmap_watch(snapshot, sizeof(snapshot) - 1);
        Sleep(500);
        {
            int n = 0;
            for (const char *at = logged; (at = strstr(at, "activities, top first")); at++) n++;
            CHECK(n == 1, "one dump for a start (%d)", n);
        }
    }
    printf("%d failed\n", failed);
    fflush(stdout);
    ExitProcess(failed ? 1 : 0);
}
