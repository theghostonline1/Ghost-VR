/* SPDX-License-Identifier: CC0-1.0 */
/* Minimal AES-256 (ECB block + CBC decrypt), public-domain style, no deps.
 * Derived from the well-known compact tiny-AES design, trimmed to AES-256
 * decrypt + a single-block ECB decrypt. 16-byte blocks, 32-byte key. */
#ifndef GV_AES256_H
#define GV_AES256_H
#include <stdint.h>
#include <string.h>

#define AES256_KEYLEN 32
#define AES_BLOCK 16
#define AES256_ROUNDS 14
#define AES256_EXPKEYLEN 240  /* (ROUNDS+1)*16 */

static const uint8_t gv_aes_sbox[256] = {
0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};

static uint8_t gv_aes_rsbox[256];
static const uint8_t gv_aes_rcon[11] = {0x8d,0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36};

static void gv_aes_init_rsbox(void) {
    static int done;
    if (done) return;
    for (int i = 0; i < 256; i++) gv_aes_rsbox[gv_aes_sbox[i]] = (uint8_t)i;
    done = 1;
}

static uint8_t gv_mul(uint8_t x, uint8_t y) {
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) { if (y & 1) r ^= x; uint8_t hi = x & 0x80; x <<= 1; if (hi) x ^= 0x1b; y >>= 1; }
    return r;
}

/* Key expansion for AES-256 -> 240 bytes. */
static void gv_aes256_expand(const uint8_t key[32], uint8_t out[AES256_EXPKEYLEN]) {
    const int Nk = 8, Nr = AES256_ROUNDS;
    memcpy(out, key, 32);
    uint8_t t[4];
    for (int i = Nk; i < 4 * (Nr + 1); i++) {
        memcpy(t, out + (i - 1) * 4, 4);
        if (i % Nk == 0) {
            uint8_t tmp = t[0]; t[0] = t[1]; t[1] = t[2]; t[2] = t[3]; t[3] = tmp;
            for (int j = 0; j < 4; j++) t[j] = gv_aes_sbox[t[j]];
            t[0] ^= gv_aes_rcon[i / Nk];
        } else if (i % Nk == 4) {
            for (int j = 0; j < 4; j++) t[j] = gv_aes_sbox[t[j]];
        }
        for (int j = 0; j < 4; j++) out[i * 4 + j] = out[(i - Nk) * 4 + j] ^ t[j];
    }
}

static void gv_add_round_key(uint8_t st[16], const uint8_t *rk) {
    for (int i = 0; i < 16; i++) st[i] ^= rk[i];
}
static void gv_inv_sub(uint8_t st[16]) { for (int i = 0; i < 16; i++) st[i] = gv_aes_rsbox[st[i]]; }
static void gv_inv_shift(uint8_t s[16]) {
    uint8_t t;
    t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
    t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
}
static void gv_inv_mix(uint8_t s[16]) {
    for (int c = 0; c < 4; c++) {
        uint8_t *col = s + c * 4;
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        col[0] = gv_mul(a0,14) ^ gv_mul(a1,11) ^ gv_mul(a2,13) ^ gv_mul(a3,9);
        col[1] = gv_mul(a0,9) ^ gv_mul(a1,14) ^ gv_mul(a2,11) ^ gv_mul(a3,13);
        col[2] = gv_mul(a0,13) ^ gv_mul(a1,9) ^ gv_mul(a2,14) ^ gv_mul(a3,11);
        col[3] = gv_mul(a0,11) ^ gv_mul(a1,13) ^ gv_mul(a2,9) ^ gv_mul(a3,14);
    }
}

/* Decrypt one 16-byte block in place using an expanded key. */
static void gv_aes256_decrypt_block(const uint8_t exp[AES256_EXPKEYLEN], uint8_t st[16]) {
    const int Nr = AES256_ROUNDS;
    gv_aes_init_rsbox();
    gv_add_round_key(st, exp + Nr * 16);
    for (int round = Nr - 1; round > 0; round--) {
        gv_inv_shift(st); gv_inv_sub(st);
        gv_add_round_key(st, exp + round * 16);
        gv_inv_mix(st);
    }
    gv_inv_shift(st); gv_inv_sub(st);
    gv_add_round_key(st, exp);
}

/* ECB-decrypt one block: out = AES256_dec(key, in). */
static void gv_aes256_ecb_decrypt(const uint8_t key[32], const uint8_t in[16], uint8_t out[16]) {
    uint8_t exp[AES256_EXPKEYLEN];
    gv_aes256_expand(key, exp);
    memcpy(out, in, 16);
    gv_aes256_decrypt_block(exp, out);
}

/* CBC-decrypt data in place. len must be a multiple of 16. iv is consumed. */
static void gv_aes256_cbc_decrypt(const uint8_t key[32], const uint8_t iv[16], uint8_t *data, uint32_t len) {
    uint8_t exp[AES256_EXPKEYLEN];
    gv_aes256_expand(key, exp);
    uint8_t prev[16], cur[16], dec[16];
    memcpy(prev, iv, 16);
    for (uint32_t off = 0; off + 16 <= len; off += 16) {
        memcpy(cur, data + off, 16);
        memcpy(dec, cur, 16);
        gv_aes256_decrypt_block(exp, dec);
        for (int i = 0; i < 16; i++) data[off + i] = dec[i] ^ prev[i];
        memcpy(prev, cur, 16);
    }
}
#endif
