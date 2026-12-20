/* What Wine's own headers give these sources and mingw's do not. */
#pragma once
#define COBJMACROS
#define CONST_VTABLE
#define WIDL_C_INLINE_WRAPPERS
#include "ntstatus.h"
#define WIN32_NO_STATUS
#include <stdarg.h>
#include <stdlib.h>
#include <windef.h>
#include <winbase.h>
#include <objbase.h>
#include <initguid.h>
#include <cguid.h>
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif
#define wine_dbgstr_w debugstr_w
DEFINE_GUID(MF_PD_TOTAL_FILE_SIZE, 0x6c990d34, 0xbb8e, 0x477a, 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a);
DEFINE_GUID(MF_PD_MIME_TYPE, 0x6c990d37, 0xbb8e, 0x477a, 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a);

#include <propsys.h>
#include <mfidl.h>
/* include/mfidl.idl */
typedef struct IMFByteStreamHandler IMFByteStreamHandler;
DEFINE_GUID(IID_IMFByteStreamHandler, 0xbb420aa4, 0x765b, 0x4a1f, 0x91, 0xfe, 0xd6, 0xa8, 0xa1, 0x43, 0x92, 0x4c);
typedef struct IMFByteStreamHandlerVtbl
{
    HRESULT (WINAPI *QueryInterface)(IMFByteStreamHandler *iface, REFIID riid, void **out);
    ULONG (WINAPI *AddRef)(IMFByteStreamHandler *iface);
    ULONG (WINAPI *Release)(IMFByteStreamHandler *iface);
    HRESULT (WINAPI *BeginCreateObject)(IMFByteStreamHandler *iface, IMFByteStream *stream, const WCHAR *url, DWORD flags,
            IPropertyStore *props, IUnknown **cancel_cookie, IMFAsyncCallback *callback, IUnknown *state);
    HRESULT (WINAPI *EndCreateObject)(IMFByteStreamHandler *iface, IMFAsyncResult *result, MF_OBJECT_TYPE *obj_type,
            IUnknown **object);
    HRESULT (WINAPI *CancelObjectCreation)(IMFByteStreamHandler *iface, IUnknown *cancel_cookie);
    HRESULT (WINAPI *GetMaxNumberOfBytesRequiredForResolution)(IMFByteStreamHandler *iface, QWORD *bytes);
} IMFByteStreamHandlerVtbl;
struct IMFByteStreamHandler { const IMFByteStreamHandlerVtbl *lpVtbl; };
static inline HRESULT IMFByteStreamHandler_QueryInterface(IMFByteStreamHandler *iface, REFIID riid, void **out)
{
    return iface->lpVtbl->QueryInterface(iface, riid, out);
}
static inline ULONG IMFByteStreamHandler_AddRef(IMFByteStreamHandler *iface) { return iface->lpVtbl->AddRef(iface); }
static inline ULONG IMFByteStreamHandler_Release(IMFByteStreamHandler *iface) { return iface->lpVtbl->Release(iface); }
