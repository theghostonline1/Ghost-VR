/* What Wine's own headers give this source and mingw's do not (include/wmcodecdsp.idl, winecrt0). */
#pragma once
#include "../srcsnk/shim/compat.h"
#include <unknwn.h>
HRESULT WINAPI __wine_register_resources(void);
HRESULT WINAPI __wine_unregister_resources(void);
#ifndef __IWMResamplerProps_INTERFACE_DEFINED__
#define __IWMResamplerProps_INTERFACE_DEFINED__
typedef float ChMtxType;
DEFINE_GUID(IID_IWMResamplerProps, 0xe7e9984f, 0xf09f, 0x4da4, 0x90, 0x3f, 0x6e, 0x2e, 0x0e, 0xfe, 0x56, 0xb5);
typedef struct IWMResamplerProps IWMResamplerProps;
typedef struct IWMResamplerPropsVtbl
{
    HRESULT (WINAPI *QueryInterface)(IWMResamplerProps *iface, REFIID riid, void **out);
    ULONG (WINAPI *AddRef)(IWMResamplerProps *iface);
    ULONG (WINAPI *Release)(IWMResamplerProps *iface);
    HRESULT (WINAPI *SetHalfFilterLength)(IWMResamplerProps *iface, LONG length);
    HRESULT (WINAPI *SetUserChannelMtx)(IWMResamplerProps *iface, ChMtxType *conversion_matrix);
} IWMResamplerPropsVtbl;
struct IWMResamplerProps { const IWMResamplerPropsVtbl *lpVtbl; };
#endif
