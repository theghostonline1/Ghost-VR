/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * ghostvr_jitmap.dll, part five: what Venture's log lines ask for (jitmap.c's WriteFile hook hands each one here).
 *
 * - "[obb] Could not link": obbview.c gives Java's Android/obb the install's expansion files.
 * - "[startup-snapshot] No first frame" and "No frame submitted for": Venture logs the guest's threads, which shows an
 *   Unreal engine waiting in AndroidMain (696: FGenericPlatformProcess::Sleep), but not the Java side it waits for.
 *   Here every Java thread's stack goes in the log too, and the activities Venture runs, top first: whether the game
 *   started another activity (a downloader, a permission page), and where its main thread stands.
 * - The same two lines: the files the process has open, their size and file pointer, and which pointers moved 10 s on
 *   (718: a main thread 80 s in fread, no line saying what it read).
 * - "Invalid path: <path>" (android.os.StatFs, from NoSuchFileException in Java's WindowsFileStore): the same calls
 *   Java makes, in its order, each with its result, up to the first that fails. 696's Crashlytics got it for the app's
 *   own volumes\data, which Venture creates before it hands the path out; which call said "not found" wasn't shown.
 *   The calls after it (GetDriveType, GetVolumeInformation) aren't made: Java never got that far on the console. */
#include <windows.h>
#include <jni.h>
#include <string.h>

void log_line(const char *text);
void venture_log(const char *text);
void obbview_line(const char *text, DWORD n);

#define LINE 1800

static const char *find(const char *text, DWORD n, const char *what)
{
    DWORD m = lstrlenA(what), i;
    for (i = 0; i + m <= n; i++)
        if (text[i] == what[0] && !memcmp(text + i, what, m)) return text + i;
    return NULL;
}

static void add(char *line, const char *text)
{
    int have = lstrlenA(line);
    if (have < LINE - 1) lstrcpynA(line + have, text, LINE - have);
}

/* the exception a JNI call left, cleared: 1 when there was one */
static int thrown(JNIEnv *env)
{
    if (!(*env)->ExceptionCheck(env)) return 0;
    (*env)->ExceptionClear(env);
    return 1;
}

static void add_string(JNIEnv *env, char *line, jobject s)
{
    const char *utf;
    if (!s) { add(line, "?"); return; }
    utf = (*env)->GetStringUTFChars(env, (jstring)s, NULL);
    if (!utf) { thrown(env); add(line, "?"); return; }
    add(line, utf);
    (*env)->ReleaseStringUTFChars(env, (jstring)s, utf);
}

/* a String-returning method's result, NULL when it threw */
static jobject text_of(JNIEnv *env, jobject on, jmethodID m)
{
    jobject got = (*env)->CallObjectMethod(env, on, m);
    return thrown(env) ? NULL : got;
}

static jobject call(JNIEnv *env, jobject on, const char *klass, const char *name, const char *signature)
{
    jclass c = (*env)->FindClass(env, klass);
    jmethodID m = c ? (*env)->GetMethodID(env, c, name, signature) : NULL;
    jobject got;
    if (!m) { thrown(env); return NULL; }
    got = (*env)->CallObjectMethod(env, on, m);
    return thrown(env) ? NULL : got;
}

/* Venture's activity stack (AppMain.activities, an ArrayDeque used as a stack: the top first) */
static void activities(JNIEnv *env, const char *why)
{
    char line[LINE];
    jclass app = (*env)->FindClass(env, "com/venture/runtime/AppMain");
    jfieldID field = app ? (*env)->GetStaticFieldID(env, app, "activities", "Ljava/util/ArrayDeque;") : NULL;
    jobject stack = field ? (*env)->GetStaticObjectField(env, app, field) : NULL;
    jobjectArray all = stack ? (jobjectArray)call(env, stack, "java/util/ArrayDeque", "toArray", "()[Ljava/lang/Object;") : NULL;
    jsize i, n;

    wsprintfA(line, "jitmap: Java at the stall (%s): activities, top first: ", why);
    if (!all) {
        thrown(env);
        add(line, "unknown (Venture's AppMain.activities not found)");
        venture_log(line);
        return;
    }
    n = (*env)->GetArrayLength(env, all);
    if (!n) add(line, "none");
    for (i = 0; i < n; i++) {
        jobject activity = (*env)->GetObjectArrayElement(env, all, i);
        jobject klass = activity ? call(env, activity, "java/lang/Object", "getClass", "()Ljava/lang/Class;") : NULL;
        if (i) add(line, ", ");
        add_string(env, line, klass ? call(env, klass, "java/lang/Class", "getName", "()Ljava/lang/String;") : NULL);
    }
    venture_log(line);
}

static int service_thread(const char *name)
{
    static const char *const names[] = { "Reference Handler", "Finalizer", "Signal Dispatcher", "Attach Listener",
                                         "Common-Cleaner", "Notification Thread", "ghostvr-stall-dump" };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(*names); i++) if (!lstrcmpA(name, names[i])) return 1;
    return 0;
}

/* One line a thread: name, state, its frames from the top, "class.method:line" joined by " < " */
static void thread_line(JNIEnv *env, jobject thread, jobjectArray frames, int main_pass)
{
    char line[LINE], name[LINE] = "";
    jclass element = (*env)->FindClass(env, "java/lang/StackTraceElement");
    jmethodID class_name = (*env)->GetMethodID(env, element, "getClassName", "()Ljava/lang/String;");
    jmethodID method_name = (*env)->GetMethodID(env, element, "getMethodName", "()Ljava/lang/String;");
    jmethodID line_number = (*env)->GetMethodID(env, element, "getLineNumber", "()I");
    jobject state;
    jsize i, n = frames ? (*env)->GetArrayLength(env, frames) : 0;
    int is_main;

    if (!class_name || !method_name || !line_number) { thrown(env); return; }
    add_string(env, name, call(env, thread, "java/lang/Thread", "getName", "()Ljava/lang/String;"));
    is_main = !lstrcmpA(name, "main");
    if (is_main != main_pass || service_thread(name) || !n) return;
    lstrcpyA(line, "jitmap: Java thread \"");
    add(line, name);
    add(line, "\" ");
    state = call(env, thread, "java/lang/Thread", "getState", "()Ljava/lang/Thread$State;");
    add_string(env, line, state ? call(env, state, "java/lang/Enum", "name", "()Ljava/lang/String;") : NULL);
    add(line, ": ");
    for (i = 0; i < n && i < (is_main ? 24 : 10); i++) {
        jobject frame = (*env)->GetObjectArrayElement(env, frames, i);
        char number[16];
        if (!frame) break;
        if (i) add(line, " < ");
        add_string(env, line, text_of(env, frame, class_name));
        add(line, ".");
        add_string(env, line, text_of(env, frame, method_name));
        wsprintfA(number, ":%d", (int)(*env)->CallIntMethod(env, frame, line_number));
        if (!thrown(env)) add(line, number);
        (*env)->DeleteLocalRef(env, frame);
    }
    if (i < n) add(line, " < ...");
    venture_log(line);
}

static void threads(JNIEnv *env)
{
    jclass thread = (*env)->FindClass(env, "java/lang/Thread");
    jmethodID all = thread ? (*env)->GetStaticMethodID(env, thread, "getAllStackTraces", "()Ljava/util/Map;") : NULL;
    jobject map = all ? (*env)->CallStaticObjectMethod(env, thread, all) : NULL;
    jobject set = map && !thrown(env) ? call(env, map, "java/util/Map", "entrySet", "()Ljava/util/Set;") : NULL;
    jobjectArray entries = set ? (jobjectArray)call(env, set, "java/util/Set", "toArray", "()[Ljava/lang/Object;") : NULL;
    jsize i, n;
    int pass;

    if (!entries) {
        thrown(env);
        venture_log("jitmap: Java at the stall: the threads' stacks couldn't be read");
        return;
    }
    n = (*env)->GetArrayLength(env, entries);
    for (pass = 1; pass >= 0; pass--) {
        for (i = 0; i < n && i < 64; i++) {
            jobject entry, key, value;
            if ((*env)->PushLocalFrame(env, 64) < 0) { thrown(env); return; }
            entry = (*env)->GetObjectArrayElement(env, entries, i);
            key = entry ? call(env, entry, "java/util/Map$Entry", "getKey", "()Ljava/lang/Object;") : NULL;
            value = entry ? call(env, entry, "java/util/Map$Entry", "getValue", "()Ljava/lang/Object;") : NULL;
            if (key) thread_line(env, key, (jobjectArray)value, pass);
            thrown(env);
            (*env)->PopLocalFrame(env, NULL);
        }
    }
}

static DWORD WINAPI java_dump(LPVOID why)
{
    typedef jint (JNICALL *CREATED)(JavaVM **, jsize, jsize *);
    HMODULE jvm = GetModuleHandleW(L"jvm.dll");
    CREATED created = jvm ? (CREATED)GetProcAddress(jvm, "JNI_GetCreatedJavaVMs") : NULL;
    JavaVMAttachArgs args = { JNI_VERSION_1_8, (char *)"ghostvr-stall-dump", NULL };
    JavaVM *vm = NULL;
    JNIEnv *env = NULL;
    jsize count = 0;

    if (!created || created(&vm, 1, &count) != JNI_OK || !count || !vm) {
        venture_log("jitmap: Java at the stall: no Java VM yet");
        return 0;
    }
    if ((*vm)->AttachCurrentThreadAsDaemon(vm, (void **)&env, &args) != JNI_OK || !env) {
        venture_log("jitmap: Java at the stall: couldn't join the Java VM");
        return 0;
    }
    if ((*env)->PushLocalFrame(env, 128) >= 0) {
        activities(env, (const char *)why);
        (*env)->PopLocalFrame(env, NULL);
    }
    thrown(env);
    threads(env);
    (*vm)->DetachCurrentThread(vm);
    return 0;
}

/* Java's WindowsFileStore.create(path) as far as it goes: GetFinalPathNameByHandle of the path opened, then
 * GetVolumePathName of that. Each result, up to the first that fails. */
static DWORD WINAPI statfs_check(LPVOID data)
{
    WCHAR *path = data, final[1024], volume[1024];
    char line[LINE], part[2400];
    DWORD attributes = GetFileAttributesW(path), error = GetLastError(), got;
    HANDLE file;

    wsprintfA(line, "jitmap: StatFs path %ls: ", path);
    if (attributes == INVALID_FILE_ATTRIBUTES) wsprintfA(part, "not there (error %lu)", error);
    else wsprintfA(part, "a %s", attributes & FILE_ATTRIBUTE_DIRECTORY ? "folder" : "file");
    add(line, part);
    file = CreateFileW(path, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        wsprintfA(part, "; open: error %lu (Java's first step)", GetLastError());
        add(line, part);
    } else {
        got = GetFinalPathNameByHandleW(file, final, 1024, 0);
        error = GetLastError();
        CloseHandle(file);
        if (!got || got >= 1024) {
            wsprintfA(part, "; final path: error %lu", error);
            add(line, part);
        } else {
            const WCHAR *plain = final[0] == L'\\' && final[1] == L'\\' && final[2] == L'?' && final[3] == L'\\' ? final + 4 : final;
            wsprintfA(part, "; final path %ls", plain);
            add(line, part);
            if (!GetVolumePathNameW(plain, volume, 1024)) wsprintfA(part, "; volume path: error %lu", GetLastError());
            else wsprintfA(part, "; volume path %ls (so GetDriveType or GetVolumeInformation of it said not found)", volume);
            add(line, part);
        }
    }
    venture_log(line);
    HeapFree(GetProcessHeap(), 0, path);
    return 0;
}

/* The files the process has open at the stall: each one's path, size and file pointer, and 10 s later which pointers
 * moved. 718 (GTA Vice City VR, a port that reads the player's own game files) sat 80 s and more with its main thread
 * in fread under CText::Load (Venture's guest stacks), and nothing said which file, how big, or whether the reads went
 * on. The handles come from Wine's handle table (NtQuerySystemInformation class 64); without one, each handle value is
 * tried. Logs and loaded modules are left out, and so is the account's folder name (<data>\users\<account>), as Venture
 * leaves it out of its own lines. */
#define OPEN_SHOWN 40

typedef struct {
    PVOID object;
    ULONG_PTR process, handle;
    ULONG access;
    USHORT back_trace, type;
    ULONG attributes, reserved;
} handle_entry;

typedef struct {
    ULONG_PTR count, reserved;
    handle_entry entries[1];
} handle_table;

static void add_u64(char *line, ULONGLONG v)
{
    char digits[24];
    int i = 23;
    digits[i] = 0;
    do digits[--i] = (char)('0' + v % 10); while ((v /= 10) && i);
    add(line, digits + i);
}

static int ends_with(const WCHAR *path, const WCHAR *what)
{
    int n = lstrlenW(path), m = lstrlenW(what), i;
    if (n < m) return 0;
    for (i = 0; i < m; i++) {
        WCHAR c = path[n - m + i];
        if ((c >= L'A' && c <= L'Z' ? c + 32 : c) != what[i]) return 0;
    }
    return 1;
}

/* <...>\data\users\<account>\<...> with the account's folder as "<account>" */
static void without_account(const WCHAR *path, WCHAR *out, int room)
{
    static const WCHAR mark[] = L"\\data\\users\\";
    int i, j, m = lstrlenW(mark), o = 0;
    for (i = 0; path[i] && o < room - 12; i++) {
        for (j = 0; j < m && path[i + j]; j++) {
            WCHAR c = path[i + j];
            if ((c >= L'A' && c <= L'Z' ? c + 32 : c) != mark[j]) break;
        }
        out[o++] = path[i];
        if (j == m) {
            for (j = 1; j < m; j++) out[o++] = path[i + j];
            i += m;
            lstrcpyW(out + o, L"<account>");
            o += 9;
            while (path[i] && path[i] != L'\\') i++;
            i--;
        }
    }
    out[o] = 0;
}

/* 1 for a file on disk the dump keeps (its pointer in *pointer), logged when log is set; was >= 0: where the pointer
 * stood 10 s before */
static int open_file(HANDLE h, const char *why, int log, LONGLONG *pointer, LONGLONG was)
{
    WCHAR path[1024], shown[1024];
    const WCHAR *plain = path;
    BY_HANDLE_FILE_INFORMATION info;
    LARGE_INTEGER zero = { 0 }, at;
    char line[LINE];
    DWORD got;

    if (GetFileType(h) != FILE_TYPE_DISK) return 0;
    got = GetFinalPathNameByHandleW(h, path, 1024, 0);
    if (!got || got >= 1024) return 0;
    if (path[0] == L'\\' && path[1] == L'\\' && path[2] == L'?' && path[3] == L'\\') plain = path + 4;
    if (ends_with(plain, L".log") || ends_with(plain, L".dll") || ends_with(plain, L".exe")) return 0;
    if (!GetFileInformationByHandle(h, &info)) return 0;
    *pointer = SetFilePointerEx(h, zero, &at, FILE_CURRENT) ? at.QuadPart : -1;
    if (!log) return 1;
    without_account(plain, shown, 1024);
    wsprintfA(line, "jitmap: open at the stall (%s)%s: %ls", why, was >= 0 ? ", 10 s later" : "", shown);
    if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
        add(line, ", a folder");
    } else {
        add(line, ", ");
        add_u64(line, ((ULONGLONG)info.nFileSizeHigh << 32) | info.nFileSizeLow);
        add(line, " bytes");
        if (*pointer >= 0) {
            add(line, ", pointer at ");
            add_u64(line, (ULONGLONG)*pointer);
        }
        if (was >= 0) {
            add(line, " (was ");
            add_u64(line, (ULONGLONG)was);
            add(line, ")");
        }
    }
    venture_log(line);
    return 1;
}

static DWORD WINAPI open_files(LPVOID data)
{
    typedef LONG (WINAPI *QUERY)(ULONG, PVOID, ULONG, PULONG);
    const char *why = data;
    QUERY query = (QUERY)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
    ULONG size = 1 << 16, need = 0;
    LONG status = -1;
    handle_table *table = NULL;
    HANDLE kept[OPEN_SHOWN];
    LONGLONG at[OPEN_SHOWN], now;
    ULONG_PTR i, self = GetCurrentProcessId(), count;
    int shown = 0, files = 0, moved = 0, k;
    char line[LINE];

    while (query && size <= (1u << 26)) {
        if (!(table = HeapAlloc(GetProcessHeap(), 0, size))) break;
        status = query(64, table, size, &need);
        if (status != (LONG)0xC0000004) break;
        HeapFree(GetProcessHeap(), 0, table);
        table = NULL;
        size = need > size ? need + 4096 : size * 2;
    }
    if (!table || status) {
        wsprintfA(line, "jitmap: open at the stall (%s): no handle table (status 0x%08lx), each handle value tried", why,
                  (unsigned long)status);
        venture_log(line);
    }
    count = table && !status ? table->count : 0x10000 / 4;
    for (i = 0; i < count; i++) {
        HANDLE h;
        if (table && !status) {
            if (table->entries[i].process != self) continue;
            h = (HANDLE)table->entries[i].handle;
        } else {
            h = (HANDLE)((i + 1) * 4);
        }
        if (!open_file(h, why, shown < OPEN_SHOWN, &now, -1)) continue;
        files++;
        if (shown < OPEN_SHOWN) kept[shown] = h, at[shown++] = now;
    }
    if (table) HeapFree(GetProcessHeap(), 0, table);
    wsprintfA(line, "jitmap: open at the stall (%s): %d files", why, files);
    if (files > shown) add(line, ", the first 40 shown");
    venture_log(line);

    /* 10 s on: which pointers moved (reads going on) and which stood still */
    Sleep(10000);
    for (k = 0; k < shown; k++) {
        if (!open_file(kept[k], why, 0, &now, -1) || now == at[k] || at[k] < 0) continue;
        open_file(kept[k], why, 1, &now, at[k]);
        moved++;
    }
    wsprintfA(line, "jitmap: open at the stall (%s), 10 s later: %d of the %d files' pointers moved", why, moved, shown);
    venture_log(line);
    return 0;
}

static void start(LPTHREAD_START_ROUTINE routine, LPVOID data)
{
    HANDLE thread = CreateThread(NULL, 0, routine, data, 0, NULL);
    if (thread) CloseHandle(thread);
}

/* One write to Venture's log (one or more lines), as Venture wrote it */
void jitmap_watch(const char *text, DWORD n)
{
    static volatile LONG first_frame, frame_stall, statfs;
    const char *at;

    if ((at = find(text, n, "[obb] Could not link "))) {
        at += 21;
        obbview_line(at, n - (DWORD)(at - text));
    }
    if (find(text, n, "[startup-snapshot] No first frame") && !InterlockedExchange(&first_frame, 1)) {
        start(java_dump, (LPVOID)"no first frame");
        start(open_files, (LPVOID)"no first frame");
    }
    if (find(text, n, "[startup-snapshot] No frame submitted for") && !InterlockedExchange(&frame_stall, 1)) {
        start(java_dump, (LPVOID)"no frame for a while");
        start(open_files, (LPVOID)"no frame for a while");
    }
    if ((at = find(text, n, "Invalid path: ")) && InterlockedIncrement(&statfs) <= 2) {
        const char *from = at + 14, *to = from;
        WCHAR *path = HeapAlloc(GetProcessHeap(), 0, 1024 * sizeof(WCHAR));
        int got;
        while (to < text + n && *to != '\r' && *to != '\n') to++;
        got = path && to > from ? MultiByteToWideChar(CP_UTF8, 0, from, (int)(to - from), path, 1023) : 0;
        if (got > 0) {
            path[got] = 0;
            start(statfs_check, path);
        } else if (path) {
            HeapFree(GetProcessHeap(), 0, path);
        }
    }
}
