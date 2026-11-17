/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * SteamStub (Steam's DRM wrapper) unpacker for 64-bit PE programs, variant
 * 3.1 (header signature 0xC0DEC0DF, entry point in .bind). A compatibility step: on a PS5 a SteamStub-wrapped copy
 * closes at once because it wants a running Steam client; unwrapping the
 * player's OWN owned copy lets it run offline through gbe_fork, the same end
 * state a DRM-free copy already reaches. No licence is read, skipped or forged
 * past what the player's ownership already grants; it is the Steamless v3.1 x64
 * algorithm (atom0s, CC BY-NC-ND) reimplemented, applied to the player's file.
 *
 * Pure and host-testable: operates on an in-memory image, no filesystem, no
 * Wine/PS5 headers. gv_tool.c #includes this and exposes it as the `unbind`
 * verb; the test harness drives gv_unbind() directly.
 */
#ifndef GV_UNBIND_H
#define GV_UNBIND_H
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include "gv_aes256.h"

enum {
    GV_UNBIND_OK = 0,
    GV_UNBIND_NOT_PE,          /* not a 64-bit PE */
    GV_UNBIND_NO_BIND,         /* no .bind section: not SteamStub (or already clean) */
    GV_UNBIND_NO_SIGNATURE,    /* stub header signature not found (unknown variant) */
    GV_UNBIND_BAD_SECTION,     /* code section out of range */
    GV_UNBIND_OOM,
    GV_UNBIND_MALFORMED,       /* truncated / inconsistent headers */
    GV_UNBIND_INACTIVE,        /* .bind is there but the entry point is the program's own: nothing to do */
    GV_UNBIND_TLS,             /* the stub runs from a TLS callback (not unwrapped) */
};

#define GV_STUB_SIG 0xC0DEC0DFu
#define GV_STUB_HDR 0xF0u   /* 240 bytes */

/* Steamless SteamStub64Var31Header, field offsets as computed from the C# layout. */
struct gv_stub_header {           /* offset */
    uint32_t xor_key;             /* 0   (not used after SteamXor seeds from data) */
    uint32_t signature;           /* 4   == 0xC0DEC0DF */
    uint64_t image_base;          /* 8 */
    uint64_t address_of_ep;       /* 16 */
    uint32_t bind_section_offset;  /* 24 */
    uint32_t unknown0;            /* 28 */
    uint64_t original_entry_point; /* 32 */
    uint32_t unknown1;            /* 40 */
    uint32_t payload_size;        /* 44 */
    uint32_t drmp_dll_offset;     /* 48 */
    uint32_t drmp_dll_size;       /* 52 */
    uint32_t steam_app_id;        /* 56 */
    uint32_t flags;               /* 60 */
    uint32_t bind_vsize;          /* 64 */
    uint32_t unknown2;            /* 68 */
    uint64_t code_va;             /* 72  CodeSectionVirtualAddress (RVA) */
    uint64_t code_raw_size;       /* 80 */
    uint8_t  aes_key[32];         /* 88 */
    uint8_t  aes_iv[16];          /* 120 */
    uint8_t  code_stolen[16];     /* 136 */
    uint32_t enc_keys[4];         /* 152 */
    uint32_t unknown3[8];         /* 168 */
    uint64_t get_module_handle_a; /* 200 */
    uint64_t get_module_handle_w; /* 208 */
    uint64_t load_library_a;      /* 216 */
    uint64_t load_library_w;      /* 224 */
    uint64_t get_proc_address;    /* 232 */
};                                 /* 240 */

#define GV_STUB_FLAG_NO_ENCRYPTION 0x4   /* NoEncryption bit (Steamless) */

static inline uint16_t gv_rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static inline uint32_t gv_rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint64_t gv_rd64(const uint8_t *p) { return gv_rd32(p) | ((uint64_t)gv_rd32(p + 4) << 32); }
static inline void gv_wr16(uint8_t *p, uint16_t v) { p[0] = v & 0xff; p[1] = v >> 8; }
static inline void gv_wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (v >> (8 * i)) & 0xff; }

/* Steamless SteamXor: rolling 32-bit xor. With key==0 the first dword seeds the
 * key and is consumed (offset starts at 4). Decodes `size` bytes in place. */
static uint32_t gv_steam_xor(uint8_t *data, uint32_t size, uint32_t key) {
    uint32_t offset = 0;
    if (key == 0) { offset = 4; key = gv_rd32(data); }
    for (uint32_t x = offset; x + 4 <= size; x += 4) {
        uint32_t val = gv_rd32(data + x);
        gv_wr32(data + x, val ^ key);
        key = val;
    }
    return key;
}

/* Parse the stub header from a copy of the 0xF0 bytes ending at the EP file
 * offset. Returns 1 if the signature matched after XOR-decode. */
static int gv_parse_header(const uint8_t *decoded, struct gv_stub_header *h) {
    if (gv_rd32(decoded + 4) != GV_STUB_SIG) return 0;
    h->xor_key = gv_rd32(decoded + 0);
    h->signature = gv_rd32(decoded + 4);
    h->image_base = gv_rd64(decoded + 8);
    h->address_of_ep = gv_rd64(decoded + 16);
    h->bind_section_offset = gv_rd32(decoded + 24);
    h->original_entry_point = gv_rd64(decoded + 32);
    h->payload_size = gv_rd32(decoded + 44);
    h->drmp_dll_offset = gv_rd32(decoded + 48);
    h->drmp_dll_size = gv_rd32(decoded + 52);
    h->steam_app_id = gv_rd32(decoded + 56);
    h->flags = gv_rd32(decoded + 60);
    h->code_va = gv_rd64(decoded + 72);
    h->code_raw_size = gv_rd64(decoded + 80);
    memcpy(h->aes_key, decoded + 88, 32);
    memcpy(h->aes_iv, decoded + 120, 16);
    memcpy(h->code_stolen, decoded + 136, 16);
    return 1;
}

struct gv_section { char name[8]; uint32_t vsize, va, rawsize, rawptr; };

/* Result of an unwrap; the image is changed in place (same size). */
struct gv_unbind_result {
    uint32_t app_id;     /* SteamAppId from the stub (0 if none) */
    uint32_t flags;      /* the stub's DRM flags */
    uint64_t oep;        /* restored OriginalEntryPoint (RVA) */
    int decrypted;       /* the code section was encrypted and is now plain */
};

/* Where a SteamStub v3.1 x64 stub takes over, as Steamless Step1 finds it: the entry point, or (its
 * TlsAsOep case) the first TLS callback, inside .bind. A .bind section alone is not a wrapper: copies
 * downloaded from Steam keep .bind with a valid header while the entry point is already the program's
 * own (RE2 883710 and Stray 1332010 on our console, 11-17: AddressOfEntryPoint == the header's
 * OriginalEntryPoint, code plain), and those run without the Steam client. */
enum { GV_STUB_NONE = 0, GV_STUB_EP = 1, GV_STUB_TLS = 2 };

static int gv_rva_section(const struct gv_section *s, int n, uint64_t rva) {
    for (int i = 0; i < n; i++)
        if (rva >= s[i].va && rva < (uint64_t)s[i].va + (s[i].vsize ? s[i].vsize : s[i].rawsize)) return i;
    return -1;
}

/* Section table of a PE32+ image (or of its first bytes). Returns the count, -1 if not PE32+. */
static int gv_pe_sections(const uint8_t *in, uint32_t len, struct gv_section *out, int max, uint32_t *pe_at) {
    if (len < 0x40 || in[0] != 'M' || in[1] != 'Z') return -1;
    uint32_t pe = gv_rd32(in + 0x3c);
    if ((uint64_t)pe + 24 + 112 + 16 * 8 > len || memcmp(in + pe, "PE\0\0", 4) || gv_rd16(in + pe + 24) != 0x20b) return -1;
    int n = gv_rd16(in + pe + 6);
    uint32_t tbl = pe + 24 + gv_rd16(in + pe + 20);
    if (n > max || (uint64_t)tbl + (uint64_t)n * 40 > len) return -1;
    for (int i = 0; i < n; i++) {
        const uint8_t *s = in + tbl + i * 40;
        memcpy(out[i].name, s, 8);
        out[i].vsize = gv_rd32(s + 8); out[i].va = gv_rd32(s + 12);
        out[i].rawsize = gv_rd32(s + 16); out[i].rawptr = gv_rd32(s + 20);
    }
    *pe_at = pe;
    return n;
}

static int gv_bind_index(const struct gv_section *s, int n) {
    for (int i = 0; i < n; i++) if (!memcmp(s[i].name, ".bind\0", 6)) return i;
    return -1;
}

/* Core. `img`/`len` is the whole wrapped file, unwrapped IN PLACE (one buffer, so a 150 MB program
 * needs 150 MB, not twice that), as Steamless's v3.1 x64 unpacker does it:
 *  - header: the 0xF0 bytes before the entry point, SteamXor-decoded, signature 0xC0DEC0DF;
 *  - code (unless NoEncryption): AES-256-CBC over [16 stolen bytes from the header] + the section's raw
 *    data, IV = AES-ECB-decrypt(header IV). Steamless writes the result at the section's own raw pointer
 *    and the next section's data then overwrites the 16 bytes past its end, so the section is the FIRST
 *    SizeOfRawData bytes of the decrypt and no section moves (Steamless Step5/Step6);
 *  - entry point = OriginalEntryPoint, checksum 0, .bind dropped from the section table. Its raw bytes
 *    stay where they are (nothing maps them), so file offsets past it (the certificate) stay true.
 * v3.0 (signature 0xC0DEC0DE, a 0xB0/0xD0 header) and the TLS-callback form are not unwrapped:
 * GV_UNBIND_NO_SIGNATURE / GV_UNBIND_TLS leave the file as it was. */
static int gv_unbind(uint8_t *img, uint32_t len, struct gv_unbind_result *out) {
    memset(out, 0, sizeof *out);
    struct gv_section sects[96];
    uint32_t pe;
    int nsect = gv_pe_sections(img, len, sects, 96, &pe);
    if (nsect < 0) return GV_UNBIND_NOT_PE;
    int bind_idx = gv_bind_index(sects, nsect);
    if (bind_idx < 0) return GV_UNBIND_NO_BIND;
    uint32_t sect_tbl = pe + 24 + gv_rd16(img + pe + 20);

    uint32_t ep_rva = gv_rd32(img + pe + 24 + 16);
    int ep_sec = gv_rva_section(sects, nsect, ep_rva);
    if (ep_sec != bind_idx) {
        /* the TLS form: the first callback in .bind (Steamless TlsAsOep) */
        uint32_t tls_rva = gv_rd32(img + pe + 24 + 112 + 9 * 8);
        int ts = tls_rva ? gv_rva_section(sects, nsect, tls_rva) : -1;
        uint64_t image_base = gv_rd64(img + pe + 24 + 24);
        if (ts >= 0) {
            uint64_t at = (uint64_t)sects[ts].rawptr + (tls_rva - sects[ts].va);
            if (at + 0x28 <= len) {
                uint64_t list_va = gv_rd64(img + at + 24);
                int ls = list_va > image_base ? gv_rva_section(sects, nsect, list_va - image_base) : -1;
                uint64_t list_at = ls >= 0 ? sects[ls].rawptr + (list_va - image_base - sects[ls].va) : 0;
                uint64_t first = ls >= 0 && list_at + 8 <= len ? gv_rd64(img + list_at) : 0;
                if (first > image_base && gv_rva_section(sects, nsect, first - image_base) == bind_idx) return GV_UNBIND_TLS;
            }
        }
        return GV_UNBIND_INACTIVE;
    }
    uint64_t ep_file = (uint64_t)sects[ep_sec].rawptr + (ep_rva - sects[ep_sec].va);
    if (ep_file < GV_STUB_HDR || ep_file > len) return GV_UNBIND_MALFORMED;

    uint8_t hdrbuf[GV_STUB_HDR];
    memcpy(hdrbuf, img + ep_file - GV_STUB_HDR, GV_STUB_HDR);
    gv_steam_xor(hdrbuf, GV_STUB_HDR, 0);
    struct gv_stub_header h;
    if (!gv_parse_header(hdrbuf, &h)) return GV_UNBIND_NO_SIGNATURE;
    if (gv_rva_section(sects, nsect, h.original_entry_point) < 0 || gv_rva_section(sects, nsect, h.original_entry_point) == bind_idx)
        return GV_UNBIND_MALFORMED;

    if (!(h.flags & GV_STUB_FLAG_NO_ENCRYPTION)) {
        int code_sec = gv_rva_section(sects, nsect, h.code_va);
        if (code_sec < 0 || code_sec == bind_idx) return GV_UNBIND_BAD_SECTION;
        uint32_t raw = sects[code_sec].rawsize, rawptr = sects[code_sec].rawptr;
        if ((uint64_t)rawptr + raw > len || raw % 16u != 0) return GV_UNBIND_BAD_SECTION;
        if (raw) {
            /* CBC over [stolen][raw blocks 0..n-1]; plain block i = D(c_i) ^ c_(i-1), where c_0 is the
             * stolen block and c_i (i >= 1) is raw block i-1. Plain block i lands on raw block i, so walk
             * from the end: each step reads raw blocks i-1 and i-2, which are still ciphertext. */
            uint8_t exp[AES256_EXPKEYLEN], iv[16], blk[16];
            gv_aes256_expand(h.aes_key, exp);
            memcpy(iv, h.aes_iv, 16);
            gv_aes256_decrypt_block(exp, iv);                       /* Steamless RebuildIv */
            uint8_t *code = img + rawptr;
            uint32_t n = raw / 16;
            for (uint32_t i = n - 1; i >= 1; i--) {
                memcpy(blk, code + (i - 1) * 16, 16);
                gv_aes256_decrypt_block(exp, blk);
                const uint8_t *prev = i >= 2 ? code + (i - 2) * 16 : h.code_stolen;
                for (int k = 0; k < 16; k++) code[i * 16 + k] = blk[k] ^ prev[k];
            }
            memcpy(blk, h.code_stolen, 16);
            gv_aes256_decrypt_block(exp, blk);
            for (int k = 0; k < 16; k++) code[k] = blk[k] ^ iv[k];
            out->decrypted = 1;
        }
    }

    gv_wr32(img + pe + 24 + 16, (uint32_t)h.original_entry_point);   /* AddressOfEntryPoint */
    gv_wr32(img + pe + 24 + 64, 0);                                   /* CheckSum */
    for (int i = bind_idx; i < nsect - 1; i++)
        memmove(img + sect_tbl + i * 40, img + sect_tbl + (i + 1) * 40, 40);
    memset(img + sect_tbl + (nsect - 1) * 40, 0, 40);
    gv_wr16(img + pe + 6, (uint16_t)(nsect - 1));

    out->app_id = h.steam_app_id;
    out->flags = h.flags;
    out->oep = h.original_entry_point;
    return GV_UNBIND_OK;
}
#endif
