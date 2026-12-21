/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Media Foundation's part of the test: the same calls, from a DLL (as mf.dll makes them) and not from the program. */
#include <windows.h>
typedef HRESULT (WINAPI *process_message)(void *, int, ULONG_PTR);
typedef HRESULT (WINAPI *get_attributes)(void *, void **);
__declspec(dllexport) HRESULT dll_message(void *fn, void *self, int message, ULONG_PTR param) { volatile HRESULT hr = ((process_message)fn)(self, message, param); return hr; }
__declspec(dllexport) HRESULT dll_attributes(void *fn, void *self, void **out) { volatile HRESULT hr = ((get_attributes)fn)(self, out); return hr; }
