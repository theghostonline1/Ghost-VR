/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 theghostonline */
/* A stand-in for Valve's steamclient64.dll, for running Ghost VR's steam.exe (engine/steam-host) under Wine on the Mac
 * (test/run_host_sim.sh). It answers the slots the host calls by position (win/host.c's k* constants, Steam client
 * builds 1788652215 / 1792618285) and writes what it was asked to C:\ghostvr\stub-client.log, so the test can check
 * the token and SteamID the host passed on, the app it asked about and the status message it sent. It never reaches
 * a network. The sign-in "finishes" 300 ms after LogOn and the app counts as owned 1 s after that, as the real client
 * does after its licence fetch (about 2.5 s on the console). STUB_NEVER_OWNED in the log file's folder: never owned. */
#include <stddef.h>
#include <stdint.h>

typedef void* HANDLE;
typedef uint16_t WCHAR;
#define WINAPI __stdcall
__declspec(dllimport) HANDLE WINAPI CreateFileW(const WCHAR*, uint32_t, uint32_t, void*, uint32_t, uint32_t, HANDLE);
__declspec(dllimport) int WINAPI WriteFile(HANDLE, const void*, uint32_t, uint32_t*, void*);
__declspec(dllimport) int WINAPI CloseHandle(HANDLE);
__declspec(dllimport) uint64_t WINAPI GetTickCount64(void);

#define INVALID ((HANDLE)(intptr_t)-1)

/* No C runtime: what the compiler calls for array initialisers. */
void* memcpy(void* dst, const void* src, size_t n) {
  for (size_t i = 0; i < n; ++i) ((char*)dst)[i] = ((const char*)src)[i];
  return dst;
}
void* memset(void* dst, int value, size_t n) {
  for (size_t i = 0; i < n; ++i) ((char*)dst)[i] = (char)value;
  return dst;
}

static void Write(const char* text) {
  HANDLE file = CreateFileW(L"C:\\ghostvr\\stub-client.log", 4 /* FILE_APPEND_DATA */, 3, 0, 4 /* OPEN_ALWAYS */, 0x80, 0);
  if (file == INVALID) return;
  uint32_t n = 0, written;
  while (text[n]) ++n;
  WriteFile(file, text, n, &written, 0);
  CloseHandle(file);
}

static void WriteNumber(const char* label, uint64_t value) {
  char line[96];
  int at = 0;
  while (*label && at < 60) line[at++] = *label++;
  char digits[24];
  int n = 0;
  do {
    digits[n++] = (char)('0' + value % 10);
    value /= 10;
  } while (value);
  while (n) line[at++] = digits[--n];
  line[at++] = '\n';
  line[at] = 0;
  Write(line);
}

static void WriteText(const char* label, const char* text) {
  char line[2300];
  int at = 0;
  while (*label && at < 64) line[at++] = *label++;
  while (text && *text && at < 2290) line[at++] = *text++;
  line[at++] = '\n';
  line[at] = 0;
  Write(line);
}

static int never_owned(void) {
  HANDLE probe = CreateFileW(L"C:\\ghostvr\\STUB_NEVER_OWNED", 0x80000000u, 1, 0, 3 /* OPEN_EXISTING */, 0, 0);
  if (probe == INVALID) return 0;
  CloseHandle(probe);
  return 1;
}

static void* Zero(void) { return 0; }

static uint64_t logon_at;  /* GetTickCount64 of LogOn; 0 before */

/* IClientEngine */
static void* EngineCreateGlobalUser(void* self, int* pipe) {
  (void)self;
  *pipe = 7;
  Write("engine: CreateGlobalUser\n");
  return (void*)(intptr_t)1;
}
static void* user_object;
static void* friends_object;
static void* utils_object;
static void* shared_object;
static void* EngineGetUser(void* self, void* user, void* pipe) { (void)self, (void)user, (void)pipe; return &user_object; }
static void* EngineGetFriends(void* self, void* user, void* pipe) { (void)self, (void)user, (void)pipe; return &friends_object; }
static void* EngineGetUtils(void* self, void* pipe) { (void)self, (void)pipe; return &utils_object; }
static void* EngineGetShared(void* self, void* user, void* pipe) { (void)self, (void)user, (void)pipe; return &shared_object; }

/* IClientUser */
static void* UserLogOn(void* self, uint64_t steam_id) {
  (void)self;
  WriteNumber("user: LogOn steam_id=", steam_id);
  logon_at = GetTickCount64();
  return 0;
}
static void* UserLogOff(void* self) { (void)self; Write("user: LogOff\n"); return 0; }
static void* UserLoggedOn(void* self) { (void)self; return (void*)(intptr_t)(logon_at && GetTickCount64() - logon_at >= 300); }
static void* UserSetLanguage(void* self, const char* language) { (void)self; WriteText("user: SetLanguage ", language); return 0; }
static void* UserHasCached(void* self, const char* account) { (void)self, (void)account; Write("user: HasCachedCredentials\n"); return 0; }
static void* UserSetCachedLogin(void* self, const char* account, void* b) { (void)self, (void)account, (void)b; return 0; }
static void* UserSetLoginToken(void* self, const char* token, const char* account) {
  (void)self;
  WriteText("user: SetLoginToken token=", token);
  WriteText("user: SetLoginToken account=", account);
  return 0;
}
static void* UserIsSubscribedApp(void* self, uint32_t app) {
  (void)self;
  const int owned = !never_owned() && logon_at && GetTickCount64() - logon_at >= 1300;
  static int said;
  if (owned && !said) {
    said = 1;
    WriteNumber("user: IsSubscribedApp owned app=", app);
  }
  return (void*)(intptr_t)owned;
}

/* IClientUtils */
static void* UtilsSetAppID(void* self, uint32_t app, int track) {
  (void)self, (void)track;
  WriteNumber("utils: SetAppIDForCurrentPipe app=", app);
  return 0;
}
static void* UtilsGetAppID(void* self) { (void)self; return 0; }

/* IClientSharedConnection */
static void* SharedAllocate(void* self) { (void)self; return (void*)(intptr_t)3; }
static void* SharedSend(void* self, int handle, const uint8_t* bytes, uint32_t size) {
  (void)self, (void)handle;
  char line[200] = "shared: SendMessage bytes=";
  int at = 26;
  static const char hex[] = "0123456789abcdef";
  for (uint32_t i = 0; i < size && at < 190; ++i) {
    line[at++] = hex[bytes[i] >> 4];
    line[at++] = hex[bytes[i] & 15];
  }
  line[at++] = '\n';
  line[at] = 0;
  Write(line);
  return (void*)(intptr_t)1;
}

/* IClientFriends */
static void* FriendsSetPersonaState(void* self, int state) {
  (void)self;
  WriteNumber("friends: SetPersonaState state=", (uint64_t)state);
  return 0;
}

static void* engine_table[0x240 / 8];
static void* user_table[0x5b0 / 8];
static void* friends_table[0x620 / 8];
static void* utils_table[0xa0 / 8];
static void* shared_table[0x20 / 8];
static void** engine_object = engine_table;

static void Fill(void** table, size_t slots) {
  for (size_t i = 0; i < slots; ++i) table[i] = (void*)Zero;
}

static void Build(void) {
  Fill(engine_table, sizeof engine_table / 8);
  Fill(user_table, sizeof user_table / 8);
  Fill(friends_table, sizeof friends_table / 8);
  Fill(utils_table, sizeof utils_table / 8);
  Fill(shared_table, sizeof shared_table / 8);
  engine_table[0x10 / 8] = (void*)EngineCreateGlobalUser;
  engine_table[0x40 / 8] = (void*)EngineGetUser;
  engine_table[0x68 / 8] = (void*)EngineGetFriends;
  engine_table[0x70 / 8] = (void*)EngineGetUtils;
  engine_table[0x228 / 8] = (void*)EngineGetShared;
  user_table[0x08 / 8] = (void*)UserLogOn;
  user_table[0x18 / 8] = (void*)UserLogOff;
  user_table[0x20 / 8] = (void*)UserLoggedOn;
  user_table[0x160 / 8] = (void*)UserSetLanguage;
  user_table[0x188 / 8] = (void*)UserHasCached;
  user_table[0x190 / 8] = (void*)UserSetCachedLogin;
  user_table[0x1c0 / 8] = (void*)UserSetLoginToken;
  user_table[0x5a8 / 8] = (void*)UserIsSubscribedApp;
  friends_table[0x28 / 8] = (void*)FriendsSetPersonaState;
  utils_table[0x90 / 8] = (void*)UtilsSetAppID;
  utils_table[0x98 / 8] = (void*)UtilsGetAppID;
  shared_table[0x00 / 8] = (void*)SharedAllocate;
  shared_table[0x10 / 8] = (void*)SharedSend;
  user_object = user_table;
  friends_object = friends_table;
  utils_object = utils_table;
  shared_object = shared_table;
}

static int Same(const char* a, const char* b) {
  while (*a && *a == *b) ++a, ++b;
  return *a == *b;
}

__declspec(dllexport) void* CreateInterface(const char* name, int* error) {
  static int built;
  if (!built) Build(), built = 1;
  WriteText("CreateInterface ", name);
  if (Same(name, "CLIENTENGINE_INTERFACE_VERSION005")) {
    if (error) *error = 0;
    return &engine_object;
  }
  if (error) *error = 1;
  return 0;
}

__declspec(dllexport) int Steam_BGetCallback(int pipe, void* message, int* call) {
  (void)pipe, (void)message, (void)call;
  return 0;
}

__declspec(dllexport) void Steam_FreeLastCallback(int pipe) { (void)pipe; }

int __stdcall DllMain(void* instance, uint32_t reason, void* reserved) {
  (void)instance, (void)reason, (void)reserved;
  return 1;
}
