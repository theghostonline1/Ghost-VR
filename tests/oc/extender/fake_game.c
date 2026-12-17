/* Stands in for SkyrimVR.exe / Fallout4VR.exe: the same version resource, the import a script extender hooks, an
 * openvr_api.dll it links, and 160 MB of writable image where the real program's code and data would be, for the
 * extender's patches. Prints what happened to it. Built by run_extender.sh, with GAME_SKYRIM or GAME_FALLOUT. */
#include <windows.h>
#include <stdio.h>
__declspec(dllimport) void *__cdecl VR_GetGenericInterface(const char *, int *); /* SKSEVR wraps this one */
__declspec(dllimport) unsigned __cdecl VR_InitInternal2(int *, int, const char *);
__declspec(dllimport) void __cdecl VR_ShutdownInternal(void);
__declspec(dllimport) unsigned __cdecl VR_GetInitToken(void);
__declspec(dllimport) HRESULT __stdcall DirectInput8Create(HINSTANCE, DWORD, REFIID, void **, IUnknown *);
#ifdef GAME_SKYRIM
__declspec(dllimport) void __cdecl __telemetry_main_invoke_trigger(void *);
#define EARLY() __telemetry_main_invoke_trigger(NULL)
static const char *core[] = { "sksevr_1_4_15.dll", "sksevr_steam_loader.dll" };
#define COMMANDS 0x01e83fb0 /* the console command table, which the extender puts its own version command in */
#else
__declspec(dllimport) int __cdecl __crtGetShowWindowMode(void);
#define EARLY() __crtGetShowWindowMode()
static const char *core[] = { "f4sevr_1_2_72.dll", "f4sevr_steam_loader.dll" };
#define COMMANDS 0x0372c440
#endif
struct command { const char *name, *short_name; DWORD opcode, pad; void *rest[7]; } *commands;
char image[160 << 20];
void *volatile keep[5];
static void say(const char *format, ...)
{
    char text[512]; DWORD put; va_list args;
    va_start(args, format); int n = wvsprintfA(text, format, args); va_end(args);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, n, &put, NULL);
}
void start(void)
{
    int i, patched = 0;
    commands = (struct command *)((char *)GetModuleHandleA(NULL) + COMMANDS);
    commands->name = "ForceRSXCrash"; commands->opcode = 0x101;
    say("loader before the start code %d\r\n", GetModuleHandleA(core[1]) != NULL);
    EARLY();
    say("core loaded %d\r\n", GetModuleHandleA(core[0]) != NULL);
    for (i = 0; i + 5 <= (int)sizeof(image); i++) if ((BYTE)image[i] == 0xe9 || (BYTE)image[i] == 0xff) patched++;
    say("patches %s\r\n", patched > 10 ? "yes" : patched ? "few" : "none");
    say("command %s\r\n", commands->name);
    keep[0] = VR_GetGenericInterface; keep[1] = VR_InitInternal2; keep[2] = VR_ShutdownInternal; keep[3] = VR_GetInitToken; keep[4] = DirectInput8Create;
    ExitProcess(0);
}
