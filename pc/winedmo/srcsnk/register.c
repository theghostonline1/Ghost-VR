// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 theghostonline
/* DllRegisterServer as Wine's winecrt0 gives its DLLs: every WINE_REGISTRY resource through ATL's registrar, %MODULE%
 * being the DLL's own path. */
#include <stdarg.h>
#include <windef.h>
#include <winbase.h>
#include <objbase.h>

typedef struct registrar { const struct registrar_vtbl *v; } registrar;
struct registrar_vtbl
{
    HRESULT (WINAPI *QueryInterface)( registrar *, REFIID, void ** );
    ULONG (WINAPI *AddRef)( registrar * );
    ULONG (WINAPI *Release)( registrar * );
    HRESULT (WINAPI *AddReplacement)( registrar *, LPCOLESTR, LPCOLESTR );
    HRESULT (WINAPI *ClearReplacements)( registrar * );
    HRESULT (WINAPI *ResourceRegisterSz)( registrar *, LPCOLESTR, LPCOLESTR, LPCOLESTR );
    HRESULT (WINAPI *ResourceUnregisterSz)( registrar *, LPCOLESTR, LPCOLESTR, LPCOLESTR );
    HRESULT (WINAPI *FileRegister)( registrar *, LPCOLESTR );
    HRESULT (WINAPI *FileUnregister)( registrar *, LPCOLESTR );
    HRESULT (WINAPI *StringRegister)( registrar *, LPCOLESTR );
    HRESULT (WINAPI *StringUnregister)( registrar *, LPCOLESTR );
};

static HMODULE module;

BOOL WINAPI DllMain( HINSTANCE instance, DWORD reason, void *reserved )
{
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls( module = instance );
    return TRUE;
}

struct run { registrar *to; BOOL add; HRESULT hr; };

static BOOL CALLBACK run_resource( HMODULE mod, LPCWSTR type, LPWSTR name, LONG_PTR arg )
{
    struct run *run = (struct run *)arg;
    HRSRC info = FindResourceW( mod, name, type );
    const char *text = info ? LockResource( LoadResource( mod, info ) ) : NULL;
    const DWORD size = info ? SizeofResource( mod, info ) : 0;
    const int len = text ? MultiByteToWideChar( CP_UTF8, 0, text, size, NULL, 0 ) : 0;
    WCHAR *wide = len ? CoTaskMemAlloc( (len + 1) * sizeof(WCHAR) ) : NULL;

    if (!wide) { run->hr = E_FAIL; return FALSE; }
    MultiByteToWideChar( CP_UTF8, 0, text, size, wide, len );
    wide[len] = 0;
    run->hr = run->add ? run->to->v->StringRegister( run->to, wide ) : run->to->v->StringUnregister( run->to, wide );
    CoTaskMemFree( wide );
    return SUCCEEDED( run->hr );
}

static HRESULT run_all( BOOL add )
{
    HMODULE atl = LoadLibraryW( L"atl100.dll" );
    HRESULT (WINAPI *create)( registrar ** ) = atl ? (void *)GetProcAddress( atl, "AtlCreateRegistrar" ) : NULL;
    struct run run = { .add = add };
    WCHAR path[MAX_PATH];

    if (!create) return E_NOINTERFACE;
    if (FAILED(run.hr = create( &run.to ))) return run.hr;
    GetModuleFileNameW( module, path, MAX_PATH );
    run.to->v->AddReplacement( run.to, L"MODULE", path );
    EnumResourceNamesW( module, L"WINE_REGISTRY", run_resource, (LONG_PTR)&run );
    run.to->v->Release( run.to );
    return run.hr;
}

HRESULT WINAPI DllRegisterServer(void) { return run_all( TRUE ); }
HRESULT WINAPI DllUnregisterServer(void) { return run_all( FALSE ); }
