/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * ghostvr_jitmap.dll, part four: Android/obb for Java code.
 *
 * Venture publishes a game's expansion files in <install>\.obb\<account> and points Android/obb/<package> in the
 * game's external storage at that folder with an NTFS mount point (saves_migration.cpp obb_view_for, file_ops.cpp
 * link_directory), because Java code looks there and not in Context.getObbDir(): Google's downloader library in
 * Unreal's GameActivity checks getExternalStorageDirectory() + "/Android/obb/" + package (Helpers.getSaveFilePath).
 * A PS5 title can't make the mount point ("[obb] Could not link ... General failure."), so Unreal finds no expansion
 * file, starts its downloader activity instead of the engine (overridePendingTransition right after it: "[Activity]
 * Window transition animations unavailable"), and the engine waits in AndroidMain for nativeResumeMainInit for ever
 * (Robo Recall: Unplugged, 696).
 *
 * The app can't lay that link in prospero-win's link table either. Wine doesn't call a table link a reparse point,
 * so Venture takes it for a copied folder and empties it at every start (obb_view_for: "Games folder is on another
 * drive; removing the copied view"), and a table written while Wine runs is never read (pw_wine_cwd.h: once a folder).
 *
 * So the link is made where Java looks. When Venture logs that it couldn't make it, the Java runtime's file calls
 * (java.dll and nio.dll: File.exists, length and list, streams, NIO) under that folder go to Venture's .obb folder, as
 * the mount point would send them. Native code isn't touched: Venture's file layer gives the guest's Android/obb that
 * folder already. Nothing changes when the link was made. */
#include <windows.h>
#include <string.h>
#include <wchar.h>

void log_line(const char *text);
void venture_log(const char *text);

#define VIEW_MAX 1024
static WCHAR view[VIEW_MAX], beside[VIEW_MAX];
static int view_length;
static volatile LONG mapped, told;

/* a and b name the same path start: ASCII case folded, / and \ alike */
static int same_start(const WCHAR *a, const WCHAR *b, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        WCHAR x = a[i] == L'/' ? L'\\' : a[i], y = b[i] == L'/' ? L'\\' : b[i];
        if (x >= L'A' && x <= L'Z') x += 32;
        if (y >= L'A' && y <= L'Z') y += 32;
        if (x != y || !x) return 0;
    }
    return 1;
}

#define IS_SEP(c) ((c) == L'/' || (c) == L'\\')

/* how much of path is the folder `view` names, or -1: as same_start, and a run of / or \ counts as one, as Windows
 * and Java read a\\b as a\b. Java hands the hooks its normalized path, so a doubled separator in Venture's own path
 * (the test suite's TMPDIR ends in /: T\\ghostvr-tests, 12-22) took the redirect away from java.io.File and NIO. */
static int view_start(const WCHAR *path)
{
    int i = 0, j = 0;
    while (j < view_length) {
        WCHAR x = path[i], y = view[j];
        if (IS_SEP(x) || IS_SEP(y)) {
            if (!IS_SEP(x) || !IS_SEP(y)) return -1;
            while (IS_SEP(path[i])) i++;
            while (j < view_length && IS_SEP(view[j])) j++;
            continue;
        }
        if (x >= L'A' && x <= L'Z') x += 32;
        if (y >= L'A' && y <= L'Z') y += 32;
        if (x != y || !x) return -1;
        i++, j++;
    }
    return path[i] && !IS_SEP(path[i]) ? -1 : i;
}

/* a run of \ as one, past a leading \\ (UNC): `beside` goes after a \\?\ prefix too, which Windows takes as it is */
static void one_separator(WCHAR *s)
{
    WCHAR *r = s, *w = s;
    if (r[0] == L'\\' && r[1] == L'\\') *w++ = *r++, *w++ = *r++;
    for (; *r; r++)
        if (!(*r == L'\\' && w > s && w[-1] == L'\\')) *w++ = *r;
    *w = 0;
}

/* path under the unlinked Android/obb/<package>: the same path under Venture's .obb folder, in out */
const WCHAR *obbview_redirect(const WCHAR *path, WCHAR *out, int room)
{
    const WCHAR *p = path;
    int prefix = 0, rest, at;

    if (!mapped || !path) return path;
    if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') p += 4, prefix = 4;
    if ((at = view_start(p)) < 0)
        return path;
    rest = lstrlenW(p + at);
    if (prefix + lstrlenW(beside) + rest + 1 > room) return path;
    lstrcpynW(out, path, prefix + 1);
    lstrcatW(out, beside);
    lstrcatW(out, p + at);
    return out;
}

/* the first lookups that went there, so a log says whether the game's Java looked for its files and found them */
static void note(const WCHAR *path, const WCHAR *what, BOOL found)
{
    char text[VIEW_MAX + 160];
    DWORD error = GetLastError();
    const WCHAR *p = path;
    LONG n = InterlockedIncrement(&told);

    if (n <= 12) {
        if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') p += 4;
        int at = view_start(p);
        wsprintfA(text, "jitmap: Java %ls Android/obb/<package>%ls there: %s", what, at < 0 ? p : p + at, found ? "found" : "not there");
        venture_log(text);
    }
    SetLastError(error);
}

static DWORD WINAPI hook_GetFileAttributesW(LPCWSTR path)
{
    WCHAR to[VIEW_MAX * 2];
    const WCHAR *at = obbview_redirect(path, to, VIEW_MAX * 2);
    DWORD got = GetFileAttributesW(at);
    if (at != path) note(path, L"asks for", got != INVALID_FILE_ATTRIBUTES);
    return got;
}

static BOOL WINAPI hook_GetFileAttributesExW(LPCWSTR path, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    WCHAR to[VIEW_MAX * 2];
    const WCHAR *at = obbview_redirect(path, to, VIEW_MAX * 2);
    BOOL got = GetFileAttributesExW(at, level, info);
    if (at != path) note(path, L"asks for", got);
    return got;
}

static HANDLE WINAPI hook_CreateFileW(LPCWSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD how,
                                      DWORD flags, HANDLE model)
{
    WCHAR to[VIEW_MAX * 2];
    const WCHAR *at = obbview_redirect(path, to, VIEW_MAX * 2);
    HANDLE got = CreateFileW(at, access, share, sa, how, flags, model);
    if (at != path) note(path, L"opens", got != INVALID_HANDLE_VALUE);
    return got;
}

static HANDLE WINAPI hook_FindFirstFileW(LPCWSTR path, LPWIN32_FIND_DATAW found)
{
    WCHAR to[VIEW_MAX * 2];
    const WCHAR *at = obbview_redirect(path, to, VIEW_MAX * 2);
    HANDLE got = FindFirstFileW(at, found);
    if (at != path) note(path, L"lists", got != INVALID_HANDLE_VALUE);
    return got;
}

static const struct { const char *name; void *hook; } file_hooks[] = {
    { "GetFileAttributesW", hook_GetFileAttributesW },
    { "GetFileAttributesExW", hook_GetFileAttributesExW },
    { "CreateFileW", hook_CreateFileW },
    { "FindFirstFileW", hook_FindFirstFileW },
};

/* Point a module's imports of those four here; how many were. */
unsigned obbview_patch_module(HMODULE module)
{
    BYTE *base = (BYTE *)module;
    IMAGE_NT_HEADERS64 *nt;
    IMAGE_DATA_DIRECTORY *dir;
    IMAGE_IMPORT_DESCRIPTOR *d;
    unsigned patched = 0;

    if (!base || ((IMAGE_DOS_HEADER *)base)->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    nt = (IMAGE_NT_HEADERS64 *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return 0;
    dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir->VirtualAddress) return 0;
    for (d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir->VirtualAddress); d->Name; d++) {
        IMAGE_THUNK_DATA64 *names = (IMAGE_THUNK_DATA64 *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        IMAGE_THUNK_DATA64 *iat = (IMAGE_THUNK_DATA64 *)(base + d->FirstThunk);

        for (; names->u1.AddressOfData; names++, iat++) {
            const char *name;
            unsigned i;

            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            name = (const char *)((IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData))->Name;
            for (i = 0; i < sizeof(file_hooks) / sizeof(*file_hooks); i++) {
                DWORD old;
                if (lstrcmpA(name, file_hooks[i].name)) continue;
                if (!VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), PAGE_READWRITE, &old)) continue;
                iat->u1.Function = (ULONGLONG)file_hooks[i].hook;
                VirtualProtect(&iat->u1.Function, sizeof(iat->u1.Function), old, &old);
                patched++;
            }
        }
    }
    return patched;
}

/* The Java runtime's file code: java.io (java.dll) and NIO (nio.dll) */
static int java_module(const WCHAR *name, int length)
{
    static const WCHAR *const names[] = { L"java.dll", L"nio.dll" };
    unsigned i;
    for (i = 0; i < 2; i++)
        if (lstrlenW(names[i]) == length && same_start(name, names[i], length)) return 1;
    return 0;
}

typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } DLL_NAME;
typedef struct { ULONG Flags; const DLL_NAME *FullDllName, *BaseDllName; PVOID DllBase; ULONG SizeOfImage; } DLL_LOADED;
typedef NTSTATUS (NTAPI *REGISTER)(ULONG, void (CALLBACK *)(ULONG, const DLL_LOADED *, PVOID), PVOID, PVOID *);

static void CALLBACK loaded(ULONG reason, const DLL_LOADED *dll, PVOID context)
{
    if (reason == 1 && dll && dll->BaseDllName && java_module(dll->BaseDllName->Buffer, dll->BaseDllName->Length / 2))
        obbview_patch_module(dll->DllBase);
}

/* At the DLL's start: patch java.dll and nio.dll as they load. They pass every call on until obbview_line maps. */
void obbview_start(void)
{
    static PVOID cookie;
    REGISTER reg = (REGISTER)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification");
    if (!reg || reg(0, loaded, NULL, &cookie) < 0) log_line("jitmap: no DLL load notice; Java's Android/obb can't follow Venture's .obb folder");
    obbview_patch_module(GetModuleHandleW(L"java.dll"));
    obbview_patch_module(GetModuleHandleW(L"nio.dll"));
}

/* The --game folder Venture was started with (the install) */
static int game_folder(WCHAR *game, int room)
{
    const WCHAR *line = GetCommandLineW(), *at = line ? wcsstr(line, L"--game") : NULL;
    int n = 0;
    if (!at) return 0;
    for (at += 6; *at == L' ' || *at == L'='; at++) {}
    if (*at == L'"') for (at++; *at && *at != L'"' && n < room - 1; at++) game[n++] = *at;
    else for (; *at && *at != L' ' && n < room - 1; at++) game[n++] = *at;
    while (n && (game[n - 1] == L'\\' || game[n - 1] == L'/')) n--;
    game[n] = 0;
    return n;
}

/* Venture's log line "[obb] Could not link <view> to the expansion files beside the install: <why>" (text, n bytes,
 * from the line's "Could not link "): Java's lookups under <view> go to <--game>\.obb\<account> from now on. */
void obbview_line(const char *text, DWORD n)
{
    static const char end[] = " to the expansion files beside the install";
    WCHAR path[VIEW_MAX], game[VIEW_MAX], to[VIEW_MAX];
    const WCHAR *users, *account;
    char line[VIEW_MAX * 3 + 200];
    DWORD i, length = 0, folder;
    int got, a;

    for (i = 0; i + sizeof(end) - 1 <= n; i++)
        if (!memcmp(text + i, end, sizeof(end) - 1)) { length = i; break; }
    if (!length || length >= VIEW_MAX || mapped) return;
    got = MultiByteToWideChar(CP_UTF8, 0, text, (int)length, path, VIEW_MAX - 1);
    if (got <= 0) return;
    path[got] = 0;
    for (a = 0; a < got; a++) if (path[a] == L'/') path[a] = L'\\';
    /* <data>\users\<account>\<package>\external\Android\obb\<package> */
    users = NULL;
    for (a = 0; a + 7 <= got; a++) if (same_start(path + a, L"\\users\\", 7)) users = path + a;
    if (!users || !game_folder(game, VIEW_MAX)) return;
    account = users + 7;
    for (a = 0; account[a] && account[a] != L'\\'; a++) {}
    if (!a || lstrlenW(game) + 6 + a + 1 > VIEW_MAX) return;
    wsprintfW(to, L"%s\\.obb\\", game);
    lstrcpynW(to + lstrlenW(to), account, a + 1);
    one_separator(to);
    folder = GetFileAttributesW(to);
    if (folder == INVALID_FILE_ATTRIBUTES || !(folder & FILE_ATTRIBUTE_DIRECTORY)) {
        wsprintfA(line, "jitmap: Venture's .obb folder %ls isn't there; Java's Android/obb stays empty", to);
        venture_log(line);
        return;
    }
    lstrcpyW(view, path);
    lstrcpyW(beside, to);
    view_length = got;
    InterlockedExchange(&mapped, 1);
    obbview_patch_module(GetModuleHandleW(L"java.dll"));
    obbview_patch_module(GetModuleHandleW(L"nio.dll"));
    wsprintfA(line, "jitmap: Java's Android/obb/<package> follows %ls (in place of Venture's link)", beside);
    venture_log(line);
}
