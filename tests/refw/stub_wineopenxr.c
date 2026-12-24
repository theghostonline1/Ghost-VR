/* A stand-in wineopenxr.dll for tests/refw/test_gvr_window.c: its gvrWindow hands the call to the test. */
#include <windows.h>
typedef INT32(WINAPI *handler_fn)(void *);
static handler_fn handler;
__declspec(dllexport) void WINAPI stub_set(handler_fn h) { handler = h; }
__declspec(dllexport) INT32 WINAPI gvrWindow(void *io) { return handler ? handler(io) : -1; }
