/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* A Wine video decoder's IMFTransform::GetAttributes and ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER), out of a kit's
 * winegstreamer.dll (pc/wine-kit/patch_d3d_manager.py), called through the decoder's own table by this program and by a
 * DLL (caller.c). The decoder is a block of memory whose every pointer is a stand-in object: a sample allocator where the
 * code reads that, an attribute store elsewhere. They count what is asked of them.
 *   decoder.exe <dll> <the table's RVA, hex> <the allocator's offset from the interface, hex> <caller.dll> */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int set_manager, uninit, other, zeros, refs;
static GUID named[4];
static HRESULT WINAPI alloc_set_manager(void *self, void *manager) { (void)self; set_manager += manager ? 10 : 1; return S_OK; }
static HRESULT WINAPI alloc_uninit(void *self) { (void)self; uninit++; return S_OK; }
static HRESULT WINAPI unasked(void *self) { (void)self; other++; return E_FAIL; }
static ULONG WINAPI attr_addref(void *self) { (void)self; return ++refs; }
static HRESULT WINAPI attr_set_uint32(void *self, const GUID *key, UINT32 value) { (void)self; if (value || zeros > 3) other++; else named[zeros++] = *key; return S_OK; }

typedef HRESULT (WINAPI *process_message)(void *, int, ULONG_PTR);
typedef HRESULT (WINAPI *get_attributes)(void *, void **);
static const GUID d3d = {0xeaa35c29, 0x775e, 0x488e, {0x9b, 0x61, 0xb3, 0x28, 0x3e, 0x49, 0x58, 0x3b}};
static const GUID d3d11 = {0x206b4fc8, 0xfcf9, 0x4c51, {0xaf, 0xe3, 0x97, 0x64, 0x36, 0x9e, 0x33, 0xa0}};

int main(int argc, char **argv)
{
    static void *alloc_vtbl[8], *attr_vtbl[40], *allocator[1] = { alloc_vtbl }, *attributes[1] = { attr_vtbl }, *manager[4];
    static void *decoder[0x100] __attribute__((aligned(16)));
    HMODULE dll, lib;

    if (argc != 5) return 2;
    for (int i = 0; i < 8; i++) alloc_vtbl[i] = (void *)unasked;
    for (int i = 0; i < 40; i++) attr_vtbl[i] = (void *)unasked;
    alloc_vtbl[3] = (void *)alloc_set_manager, alloc_vtbl[4] = (void *)alloc_uninit;
    attr_vtbl[1] = (void *)attr_addref, attr_vtbl[21] = (void *)attr_set_uint32;
    if (!(dll = LoadLibraryA(argv[1])) || !(lib = LoadLibraryA(argv[4]))) { printf("RESULT no dll (%lu)\n", GetLastError()); return 1; }
    void **table = (void **)((char *)dll + strtoul(argv[2], NULL, 16));
    for (int i = 0; i < 0x100; i++) decoder[i] = attributes;
    decoder[0x80] = table;
    decoder[0x80 + strtoul(argv[3], NULL, 16) / 8] = allocator;
    void *self = &decoder[0x80], *got = NULL;

    for (int who = 0; who < 2; who++) {
        set_manager = uninit = other = zeros = refs = 0, got = NULL;
        memset(named, 0, sizeof(named));
        HRESULT (*dll_message)(void *, void *, int, ULONG_PTR) = (void *)GetProcAddress(lib, "dll_message");
        HRESULT (*dll_attributes)(void *, void *, void **) = (void *)GetProcAddress(lib, "dll_attributes");
        volatile HRESULT asked = who ? dll_attributes(table[8], self, &got) : ((get_attributes)table[8])(self, &got);
        volatile HRESULT nothing = who ? dll_attributes(table[8], self, NULL) : ((get_attributes)table[8])(self, NULL);
        volatile HRESULT with = who ? dll_message(table[23], self, 2, (ULONG_PTR)manager) : ((process_message)table[23])(self, 2, (ULONG_PTR)manager);
        const int with_calls = set_manager + uninit;
        volatile HRESULT none = who ? dll_message(table[23], self, 2, 0) : ((process_message)table[23])(self, 2, 0);
        const char *aware = !zeros ? "aware" : zeros == 2 && !memcmp(&named[0], &d3d, 16) && !memcmp(&named[1], &d3d11, 16) ? "not aware" : "?";
        printf("RESULT %s: attributes %08lx %s %s, none %08lx; manager %08lx calls %d, none %08lx calls %d, other %d\n", who ? "mf.dll" : "program",
               (unsigned long)asked, got == attributes && refs == 1 ? "given" : "?", aware, (unsigned long)nothing, (unsigned long)with, with_calls,
               (unsigned long)none, set_manager + uninit - with_calls, other);
    }
    return 0;
}
