/* ghostvr_jitmap.dll, part two: Venture's APK conversion inside the game's JVM.
 *
 * Venture converts an APK's Java by starting its converter (venture-java.exe, which starts
 * more JVMs). A PS5 title can't start processes, so on the console every new game stopped
 * there, and its Java had to be converted on a Mac by hand.
 *
 * Here the converter is never started. When Venture asks for it (CreateProcessW of
 * venture-java.exe <request.json>), the conversion runs in Venture's own JVM instead:
 * com.venture.dex.GvConvert (quest/java, java/ghostvr-quest.jar beside Venture's own converter)
 * runs Venture's converter steps in-process and returns the app.jar (from Venture's cache when
 * nothing changed), and the "process" exits 0.
 * - Venture 0.2.0.1 on starts its JVM first (JNI_CreateJavaVM, found through GetProcAddress) and
 *   asks for the converter after: the conversion runs there and then, on the asking thread, and
 *   result.json names the converted jar, which Venture loads the way it loads the converter's.
 * - If the request comes before the JVM, Venture is told the converter succeeded with an empty
 *   jar, and the conversion runs as soon as the JVM exists, before any of the game's classes is
 *   looked up; its jar joins the system class path through JVMTI (Venture's app class loader is
 *   the system class loader). */
#include <windows.h>
#include <jni.h>
#include <jvmti.h>

void log_line(const char *text);

static BOOL (WINAPI *real_CreateProcessW)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD,
                                          LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
static BOOL (WINAPI *real_GetExitCodeProcess)(HANDLE, LPDWORD);
static FARPROC (WINAPI *real_GetProcAddress)(HMODULE, LPCSTR);
static jint (JNICALL *real_JNI_CreateJavaVM)(JavaVM **, void **, void *);

#define MAX_ARGS 64
static char *pending[MAX_ARGS];  /* the converter's arguments after its class name, UTF-8 */
static int pending_count;
static char *pending_tools;      /* Venture's java/dex/classes */
static HANDLE fake_process;
static JavaVM *the_vm;           /* Venture's JVM, once it exists */

static char *dup_range(const char *from, size_t n)
{
    char *s = HeapAlloc(GetProcessHeap(), 0, n + 1);
    if (s) { CopyMemory(s, from, n); s[n] = 0; }
    return s;
}

/* The strings of {"command": [...]} as nlohmann::json writes them (UTF-8, \\ \" \/ \uXXXX). */
static int parse_command(const char *json, char **out, int max)
{
    const char *p = json;
    int n = 0;

    while (*p && *p != '[') p++;
    if (*p++ != '[') return -1;
    for (;;) {
        char buf[2048];
        size_t len = 0;

        while (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r' || *p == '\t') p++;
        if (*p == ']') return n;
        if (*p++ != '"') return -1;
        while (*p && *p != '"') {
            char c = *p++;
            if (c == '\\') {
                c = *p++;
                if (c == 'u') {
                    unsigned v = 0;
                    for (int i = 0; i < 4 && *p; i++, p++)
                        v = v * 16 + (unsigned)(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10);
                    /* to UTF-8 (paths here have no surrogate pairs) */
                    if (v < 0x80) c = (char)v;
                    else if (v < 0x800) { if (len < sizeof(buf) - 2) { buf[len++] = (char)(0xc0 | v >> 6); } c = (char)(0x80 | (v & 0x3f)); }
                    else { if (len < sizeof(buf) - 3) { buf[len++] = (char)(0xe0 | v >> 12); buf[len++] = (char)(0x80 | ((v >> 6) & 0x3f)); } c = (char)(0x80 | (v & 0x3f)); }
                } else if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'r') c = '\r';
                else if (c == 'b') c = '\b';
                else if (c == 'f') c = '\f';
            }
            if (len < sizeof(buf) - 1) buf[len++] = c;
        }
        if (*p++ != '"') return -1;
        if (n < max) out[n++] = dup_range(buf, len);
    }
}

static char *read_file(const WCHAR *path)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD size, got = 0;
    char *text;

    if (f == INVALID_HANDLE_VALUE) return NULL;
    size = GetFileSize(f, NULL);
    text = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size + 1);
    if (text && !ReadFile(f, text, size, &got, NULL)) got = 0;
    CloseHandle(f);
    if (text) text[got] = 0;
    return text;
}

static void write_file_utf8(const char *path, const void *data, DWORD size)
{
    WCHAR wide[1024];
    HANDLE f;
    DWORD n;

    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024)) return;
    f = CreateFileW(wide, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    WriteFile(f, data, size, &n, NULL);
    CloseHandle(f);
}

static void make_dirs_utf8(const char *dir)
{
    WCHAR wide[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, dir, -1, wide, 1024)) return;
    for (WCHAR *p = wide + 3; *p; p++)
        if (*p == L'\\' || *p == L'/') { WCHAR c = *p; *p = 0; CreateDirectoryW(wide, NULL); *p = c; }
    CreateDirectoryW(wide, NULL);
}

/* JSON string body for a path (backslashes and quotes escaped). */
static void json_escape(char *out, size_t max, const char *in)
{
    size_t n = 0;
    for (; *in && n + 2 < max; in++) {
        if (*in == '\\' || *in == '"') out[n++] = '\\';
        out[n++] = *in;
    }
    out[n] = 0;
}

static const char *convert_in(JNIEnv *env);

static BOOL WINAPI hook_CreateProcessW(LPCWSTR app, LPWSTR command, LPSECURITY_ATTRIBUTES pa, LPSECURITY_ATTRIBUTES ta,
                                       BOOL inherit, DWORD flags, LPVOID env, LPCWSTR dir, LPSTARTUPINFOW si,
                                       LPPROCESS_INFORMATION pi)
{
    char *args[MAX_ARGS], *json, text[4096], esc[2048], *cache = NULL, *result = NULL, *tools = NULL;
    WCHAR request[1024];
    const WCHAR *p, *q;
    int n, i, first = -1;

    if (!command || !wcsstr(command, L"venture-java.exe"))
        return real_CreateProcessW(app, command, pa, ta, inherit, flags, env, dir, si, pi);
    /* venture-java.exe "<request.json>": the second word */
    p = command;
    if (*p == L'"') { p = wcschr(p + 1, L'"'); p = p ? p + 1 : command; } else { while (*p && *p != L' ') p++; }
    while (*p == L' ') p++;
    if (*p == L'"') p++;
    for (q = p; *q && *q != L'"'; q++) {}
    if (q - p >= 1023 || q == p) goto refuse;
    CopyMemory(request, p, (q - p) * sizeof(WCHAR));
    request[q - p] = 0;
    if (!(json = read_file(request))) goto refuse;
    n = parse_command(json, args, MAX_ARGS);
    HeapFree(GetProcessHeap(), 0, json);
    if (n <= 0) goto refuse;
    for (i = 0; i < n; i++) {
        if (!lstrcmpA(args[i], "com.venture.dex.ApkCache") && first < 0) first = i + 1;
        if (!lstrcmpA(args[i], "-cp") && i + 1 < n && !tools) tools = args[i + 1];
        if (!lstrcmpA(args[i], "--cache") && i + 1 < n) cache = args[i + 1];
        if (!lstrcmpA(args[i], "--result-file") && i + 1 < n) result = args[i + 1];
    }
    if (first < 0 || !cache || !result || !tools) goto refuse;
    pending_count = 0;
    for (i = first; i < n && pending_count < MAX_ARGS; i++) pending[pending_count++] = args[i];
    pending_tools = tools;

    {
        static const unsigned char empty_zip[22] = { 'P', 'K', 5, 6 };
        char jar[1024];
        const char *converted = NULL;

        if (the_vm) {
            /* The JVM is up: convert now, on this thread, and hand Venture the jar. */
            JNIEnv *jni = NULL;
            int attached = 0;
            jint got = (*the_vm)->GetEnv(the_vm, (void **)&jni, JNI_VERSION_1_8);
            if (got == JNI_EDETACHED && (*the_vm)->AttachCurrentThread(the_vm, (void **)&jni, NULL) == JNI_OK) attached = 1;
            else if (got != JNI_OK) jni = NULL;
            if (jni) converted = convert_in(jni);
            if (attached) (*the_vm)->DetachCurrentThread(the_vm);
            pending_count = 0;
            if (!converted) log_line("jitmap: no converted jar; the game's classes will be missing");
        } else {
            log_line("jitmap: APK conversion deferred to the game's JVM");
        }
        if (converted) {
            lstrcpynA(jar, converted, sizeof(jar));
        } else {
            /* An empty jar on Venture's class path; a deferred conversion's jar is appended later. */
            wsprintfA(jar, "%s\\ghostvr", cache);
            make_dirs_utf8(jar);
            lstrcatA(jar, "\\empty.jar");
            write_file_utf8(jar, empty_zip, sizeof(empty_zip));
        }
        json_escape(esc, sizeof(esc), jar);
        wsprintfA(text, "{\"jar\": \"%s\", \"report\": \"\", \"ready\": true, \"translation_complete\": true, "
                  "\"classes\": 0, \"failures\": 0, \"seconds\": 0}", esc);
        write_file_utf8(result, text, lstrlenA(text));
    }
    fake_process = CreateEventW(NULL, TRUE, TRUE, NULL);
    ZeroMemory(pi, sizeof(*pi));
    pi->hProcess = fake_process;
    pi->hThread = CreateEventW(NULL, TRUE, TRUE, NULL);
    return TRUE;
refuse:
    log_line("jitmap: couldn't read Venture's converter request");
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}

static BOOL WINAPI hook_GetExitCodeProcess(HANDLE process, LPDWORD code)
{
    if (process && process == fake_process) {
        *code = 0;
        return TRUE;
    }
    return real_GetExitCodeProcess(process, code);
}

static jobject file_url(JNIEnv *env, const char *path)
{
    jclass file = (*env)->FindClass(env, "java/io/File");
    jmethodID init = (*env)->GetMethodID(env, file, "<init>", "(Ljava/lang/String;)V");
    jmethodID to_uri = (*env)->GetMethodID(env, file, "toURI", "()Ljava/net/URI;");
    jclass uri = (*env)->FindClass(env, "java/net/URI");
    jmethodID to_url = (*env)->GetMethodID(env, uri, "toURL", "()Ljava/net/URL;");
    jobject f, u;
    if (!file || !init || !to_uri || !uri || !to_url || (*env)->ExceptionCheck(env)) return NULL;
    f = (*env)->NewObject(env, file, init, (*env)->NewStringUTF(env, path));
    if (!f || (*env)->ExceptionCheck(env)) return NULL;
    u = (*env)->CallObjectMethod(env, f, to_uri);
    if (!u || (*env)->ExceptionCheck(env)) return NULL;
    return (*env)->CallObjectMethod(env, u, to_url);
}

/* Converter class path: ours first (its ApkCache runs steps in-process), then Venture's. Venture's
 * java folder is found from this DLL's own folder (Venture's): the tools path in the request can mix
 * / and \ (on the console it did, and walking up from it missed the jar). */
static int converter_paths(char paths[][1024], int max)
{
    char deps[1024], glob[1100];
    WCHAR wide[1100], self[1024];
    WIN32_FIND_DATAW found;
    HANDLE h;
    HMODULE module = NULL;
    int n = 0;
    WCHAR *slash;

    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)converter_paths, &module);
    if (!module || !GetModuleFileNameW(module, self, 1024)) return 0;
    if ((slash = wcsrchr(self, L'\\'))) *slash = 0;
    lstrcatW(self, L"\\java");
    WideCharToMultiByte(CP_UTF8, 0, self, -1, deps, sizeof(deps), NULL, NULL);
    wsprintfA(paths[n++], "%s\\ghostvr-quest.jar", deps);
    lstrcpynA(paths[n++], pending_tools, 1024);
    wsprintfA(paths[n++], "%s\\asm\\asm.jar", deps);
    wsprintfA(glob, "%s\\dex2jar\\lib\\*.jar", deps);
    MultiByteToWideChar(CP_UTF8, 0, glob, -1, wide, 1100);
    if ((h = FindFirstFileW(wide, &found)) != INVALID_HANDLE_VALUE) {
        do {
            char name[512];
            WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, name, sizeof(name), NULL, NULL);
            if (n < max) wsprintfA(paths[n++], "%s\\dex2jar\\lib\\%s", deps, name);
        } while (FindNextFileW(h, &found));
        FindClose(h);
    }
    return n;
}

/* Venture's converter steps in this JVM; the converted jar's path, or NULL (logged). */
static const char *convert_in(JNIEnv *env)
{
    static char paths[48][1024], done[1024];
    char text[1300];
    DWORD began = GetTickCount();
    int n = converter_paths(paths, 48), i;
    jclass url = (*env)->FindClass(env, "java/net/URL");
    jclass loader_class = (*env)->FindClass(env, "java/net/URLClassLoader");
    jclass class_loader = (*env)->FindClass(env, "java/lang/ClassLoader");
    jclass string = (*env)->FindClass(env, "java/lang/String");
    jobjectArray urls = (*env)->NewObjectArray(env, n, url, NULL), args;
    jobject platform, loader, cls, jar;
    jmethodID m;

#define STEP(ok) do { if (!(ok) || (*env)->ExceptionCheck(env)) goto failed; } while (0)
    STEP(n > 1 && url && loader_class && class_loader && string && urls);
    for (i = 0; i < n; i++) {
        jobject u = file_url(env, paths[i]);
        STEP(u);
        (*env)->SetObjectArrayElement(env, urls, i, u);
        (*env)->DeleteLocalRef(env, u);
    }
    m = (*env)->GetStaticMethodID(env, class_loader, "getPlatformClassLoader", "()Ljava/lang/ClassLoader;");
    STEP(m);
    platform = (*env)->CallStaticObjectMethod(env, class_loader, m);
    STEP(platform);
    m = (*env)->GetMethodID(env, loader_class, "<init>", "([Ljava/net/URL;Ljava/lang/ClassLoader;)V");
    STEP(m);
    loader = (*env)->NewObject(env, loader_class, m, urls, platform);
    STEP(loader);
    m = (*env)->GetMethodID(env, class_loader, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    STEP(m);
    cls = (*env)->CallObjectMethod(env, loader, m, (*env)->NewStringUTF(env, "com.venture.dex.GvConvert"));
    STEP(cls);
    args = (*env)->NewObjectArray(env, pending_count, string, NULL);
    STEP(args);
    for (i = 0; i < pending_count; i++) {
        jstring a = (*env)->NewStringUTF(env, pending[i]);
        STEP(a);
        (*env)->SetObjectArrayElement(env, args, i, a);
        (*env)->DeleteLocalRef(env, a);
    }
    m = (*env)->GetStaticMethodID(env, (jclass)cls, "convert", "([Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
    STEP(m);
    jar = (*env)->CallStaticObjectMethod(env, (jclass)cls, m, args, (*env)->NewStringUTF(env, pending_tools));
    STEP(jar);
#undef STEP
    {
        const char *path = (*env)->GetStringUTFChars(env, jar, NULL);
        if (!path) goto failed;
        lstrcpynA(done, path, sizeof(done));
        (*env)->ReleaseStringUTFChars(env, jar, path);
    }
    wsprintfA(text, "jitmap: converted the app's Java in %u ms: %s", (unsigned)(GetTickCount() - began), done);
    log_line(text);
    return done;
failed:
    wsprintfA(text, "jitmap: APK conversion in the game's JVM failed (class path %d entries, first %.900s, tools %.200s); "
              "the exception follows on stderr", n, n ? paths[0] : "-", pending_tools);
    log_line(text);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
    return NULL;
}

/* A conversion asked for before the JVM existed: its jar joins the system class path. */
static void convert_now(JavaVM *vm, JNIEnv *env)
{
    const char *path = convert_in(env);
    jvmtiEnv *jvmti = NULL;
    jvmtiError e;
    char text[1300];

    if (!path) return;
    if ((*vm)->GetEnv(vm, (void **)&jvmti, JVMTI_VERSION_1_2) != JNI_OK || !jvmti) e = JVMTI_ERROR_INTERNAL;
    else e = (*jvmti)->AddToSystemClassLoaderSearch(jvmti, path);
    wsprintfA(text, "jitmap: the converted jar joins the system class path (JVMTI %d)", (int)e);
    log_line(text);
}

static jint JNICALL hook_JNI_CreateJavaVM(JavaVM **vm, void **env, void *args)
{
    jint result = real_JNI_CreateJavaVM(vm, env, args);

    if (result == JNI_OK) the_vm = *vm;
    if (result == JNI_OK && pending_count) {
        convert_now(*vm, (JNIEnv *)*env);
        pending_count = 0;
    }
    return result;
}

static FARPROC WINAPI hook_GetProcAddress(HMODULE module, LPCSTR name)
{
    FARPROC real = real_GetProcAddress(module, name);

    if (real && HIWORD((ULONG_PTR)name) && !lstrcmpA(name, "JNI_CreateJavaVM")) {
        real_JNI_CreateJavaVM = (void *)real;
        return (FARPROC)hook_JNI_CreateJavaVM;
    }
    return real;
}

/* For jitmap.c's hook table. */
void *convert_hook(const char *name, void ***real)
{
    if (!lstrcmpA(name, "CreateProcessW")) { *real = (void **)&real_CreateProcessW; return hook_CreateProcessW; }
    if (!lstrcmpA(name, "GetExitCodeProcess")) { *real = (void **)&real_GetExitCodeProcess; return hook_GetExitCodeProcess; }
    if (!lstrcmpA(name, "GetProcAddress")) { *real = (void **)&real_GetProcAddress; return hook_GetProcAddress; }
    return NULL;
}

void convert_defaults(void)
{
    if (!real_CreateProcessW) real_CreateProcessW = CreateProcessW;
    if (!real_GetExitCodeProcess) real_GetExitCodeProcess = GetExitCodeProcess;
    if (!real_GetProcAddress) real_GetProcAddress = GetProcAddress;
}
