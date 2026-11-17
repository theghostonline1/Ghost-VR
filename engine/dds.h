// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
//
// Home screen backgrounds as the console keeps them. A retail install leaves /user/appmeta/<title>/pic0.dds,
// pic1.dds and pic2.dds: 3840x2160 BC7 (DXGI 98) in a DX10 DDS, one mip level, 8,294,548 bytes each. A tile
// or app that only ships pic0.png shows no background behind its focused tile (Imperfect, 11-16: a pic0.dds
// in sce_sys fixes it), because nothing turns the PNG into the DDS outside a real install.
//
// dds_encode() fills a picture's BC7 blocks with mode 6 (one subset, 7-bit RGBA endpoints with a p-bit,
// 4-bit indices) and alpha 255: endpoints along each block's main colour axis, then one least-squares refit.
// Header-only so gv-tool (console) and mkdds (the Mac, for apps' sce_sys) share it.
#ifndef GHOSTVR_DDS_H
#define GHOSTVR_DDS_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define DDS_HEADER_BYTES 148

// The 148 bytes of the console's own pic0.dds for this size (flags CAPS|HEIGHT|WIDTH|PIXELFORMAT|MIPMAPCOUNT|
// LINEARSIZE, depth 1, one mip, FourCC DX10; DXGI 98, 2D, one array slice, straight alpha).
static void dds_header(uint8_t out[DDS_HEADER_BYTES], uint32_t w, uint32_t h) {
  memset(out, 0, DDS_HEADER_BYTES);
  uint32_t *u = (uint32_t *)(void *)(out + 4);
  memcpy(out, "DDS ", 4);
  u[0] = 124;                                   // header size
  u[1] = 0x000a1007;                            // flags
  u[2] = h;
  u[3] = w;
  u[4] = ((w + 3) / 4) * ((h + 3) / 4) * 16;    // linear size
  u[5] = 1;                                     // depth
  u[6] = 1;                                     // mip levels
  u[18] = 32;                                   // pixel format size
  u[19] = 4;                                    // DDPF_FOURCC
  memcpy(&u[20], "DX10", 4);
  u[26] = 0x1000;                               // DDSCAPS_TEXTURE
  u[31] = 98;                                   // DXGI_FORMAT_BC7_UNORM
  u[32] = 3;                                    // texture 2D
  u[33] = 0;
  u[34] = 1;                                    // array size
  u[35] = 1;                                    // straight alpha
}

static const int dds_w4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

static inline int dds_mix(int e0, int e1, int w) { return ((64 - w) * e0 + w * e1 + 32) >> 6; }

// 0..255 to the 7-bit endpoint whose value with p-bit 1 ((q << 1) | 1) is nearest.
static inline int dds_q7(float v) {
  int q = (int)lrintf((v - 1.0f) * 0.5f);
  return q < 0 ? 0 : q > 127 ? 127 : q;
}

static inline void dds_put(uint8_t *block, int *bit, uint32_t value, int n) {
  for (int i = 0; i < n; i++, (*bit)++)
    if (value >> i & 1) block[*bit >> 3] |= (uint8_t)(1u << (*bit & 7));
}

// Best index per pixel for these endpoints; returns the summed squared error.
static long dds_indices(const uint8_t px[16][3], const int q0[3], const int q1[3], int idx[16]) {
  int pal[16][3];
  for (int i = 0; i < 16; i++)
    for (int c = 0; c < 3; c++) pal[i][c] = dds_mix(q0[c] << 1 | 1, q1[c] << 1 | 1, dds_w4[i]);
  long total = 0;
  for (int p = 0; p < 16; p++) {
    long best = 1L << 30;
    int pick = 0;
    for (int i = 0; i < 16; i++) {
      const int dr = pal[i][0] - px[p][0], dg = pal[i][1] - px[p][1], db = pal[i][2] - px[p][2];
      const long e = (long)dr * dr + (long)dg * dg + (long)db * db;
      if (e < best) { best = e; pick = i; }
    }
    idx[p] = pick;
    total += best;
  }
  return total;
}

static void dds_block(const uint8_t px[16][3], uint8_t out[16]) {
  float mean[3] = {0, 0, 0};
  for (int p = 0; p < 16; p++)
    for (int c = 0; c < 3; c++) mean[c] += px[p][c] / 16.0f;
  float cov[6] = {0};
  for (int p = 0; p < 16; p++) {
    const float d[3] = {px[p][0] - mean[0], px[p][1] - mean[1], px[p][2] - mean[2]};
    cov[0] += d[0] * d[0]; cov[1] += d[0] * d[1]; cov[2] += d[0] * d[2];
    cov[3] += d[1] * d[1]; cov[4] += d[1] * d[2]; cov[5] += d[2] * d[2];
  }
  float axis[3] = {1, 1, 1};
  for (int it = 0; it < 6; it++) {   // power iteration for the main axis
    const float a[3] = {cov[0] * axis[0] + cov[1] * axis[1] + cov[2] * axis[2],
                        cov[1] * axis[0] + cov[3] * axis[1] + cov[4] * axis[2],
                        cov[2] * axis[0] + cov[4] * axis[1] + cov[5] * axis[2]};
    const float len = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (len < 1e-6f) break;
    for (int c = 0; c < 3; c++) axis[c] = a[c] / len;
  }
  float lo = 1e9f, hi = -1e9f;
  for (int p = 0; p < 16; p++) {
    const float t = (px[p][0] - mean[0]) * axis[0] + (px[p][1] - mean[1]) * axis[1] + (px[p][2] - mean[2]) * axis[2];
    if (t < lo) lo = t;
    if (t > hi) hi = t;
  }
  int q0[3], q1[3], idx[16];
  for (int c = 0; c < 3; c++) {
    q0[c] = dds_q7(mean[c] + lo * axis[c]);
    q1[c] = dds_q7(mean[c] + hi * axis[c]);
  }
  long err = dds_indices(px, q0, q1, idx);

  // One least-squares refit of both endpoints against the chosen weights.
  if (err > 0) {
    float aa = 0, ab = 0, bb = 0, ax[3] = {0, 0, 0}, bx[3] = {0, 0, 0};
    for (int p = 0; p < 16; p++) {
      const float b = dds_w4[idx[p]] / 64.0f, a = 1.0f - b;
      aa += a * a; ab += a * b; bb += b * b;
      for (int c = 0; c < 3; c++) { ax[c] += a * px[p][c]; bx[c] += b * px[p][c]; }
    }
    const float det = aa * bb - ab * ab;
    if (fabsf(det) > 1e-6f) {
      int r0[3], r1[3], ridx[16];
      for (int c = 0; c < 3; c++) {
        r0[c] = dds_q7((bb * ax[c] - ab * bx[c]) / det);
        r1[c] = dds_q7((aa * bx[c] - ab * ax[c]) / det);
      }
      const long rerr = dds_indices(px, r0, r1, ridx);
      if (rerr < err) {
        memcpy(q0, r0, sizeof q0); memcpy(q1, r1, sizeof q1); memcpy(idx, ridx, sizeof idx);
      }
    }
  }
  if (idx[0] & 8) {   // the anchor (pixel 0) stores 3 bits: its top bit must be 0
    for (int c = 0; c < 3; c++) { const int t = q0[c]; q0[c] = q1[c]; q1[c] = t; }
    for (int p = 0; p < 16; p++) idx[p] = 15 - idx[p];
  }
  memset(out, 0, 16);
  int bit = 0;
  dds_put(out, &bit, 1u << 6, 7);   // mode 6
  for (int c = 0; c < 3; c++) { dds_put(out, &bit, (uint32_t)q0[c], 7); dds_put(out, &bit, (uint32_t)q1[c], 7); }
  dds_put(out, &bit, 127, 7);       // alpha 255 at both ends (with p-bit 1)
  dds_put(out, &bit, 127, 7);
  dds_put(out, &bit, 1, 1);         // p-bits
  dds_put(out, &bit, 1, 1);
  dds_put(out, &bit, (uint32_t)idx[0], 3);
  for (int p = 1; p < 16; p++) dds_put(out, &bit, (uint32_t)idx[p], 4);
}

// A whole DDS file (header + blocks) for a w x h RGB picture, malloc'd; *size gets its length. NULL when out of memory.
static uint8_t *dds_encode(const uint8_t *rgb, int w, int h, size_t *size) {
  const int bw = (w + 3) / 4, bh = (h + 3) / 4;
  *size = DDS_HEADER_BYTES + (size_t)bw * bh * 16;
  uint8_t *file = (uint8_t *)malloc(*size);
  if (!file) return NULL;
  dds_header(file, (uint32_t)w, (uint32_t)h);
  uint8_t *blocks = file + DDS_HEADER_BYTES;
  for (int by = 0; by < bh; by++) {
    for (int bx = 0; bx < bw; bx++) {
      uint8_t px[16][3];
      for (int y = 0; y < 4; y++) {
        const int sy = by * 4 + y < h ? by * 4 + y : h - 1;
        for (int x = 0; x < 4; x++) {
          const int sx = bx * 4 + x < w ? bx * 4 + x : w - 1;
          memcpy(px[y * 4 + x], rgb + ((size_t)sy * w + sx) * 3, 3);
        }
      }
      dds_block((const uint8_t (*)[3])px, blocks + ((size_t)by * bw + bx) * 16);
    }
  }
  return file;
}

// Reads a mode-6 block back (what the console's GPU draws); for tests.
static void dds_decode_block(const uint8_t in[16], uint8_t px[16][3]) {
  int bit = 7;
  int e[3][2];
  for (int c = 0; c < 3; c++)
    for (int k = 0; k < 2; k++) {
      int v = 0;
      for (int i = 0; i < 7; i++, bit++) v |= (in[bit >> 3] >> (bit & 7) & 1) << i;
      e[c][k] = v;
    }
  bit += 14;
  const int p0 = in[bit >> 3] >> (bit & 7) & 1; bit++;
  const int p1 = in[bit >> 3] >> (bit & 7) & 1; bit++;
  for (int p = 0; p < 16; p++) {
    const int n = p ? 4 : 3;
    int v = 0;
    for (int i = 0; i < n; i++, bit++) v |= (in[bit >> 3] >> (bit & 7) & 1) << i;
    for (int c = 0; c < 3; c++) px[p][c] = (uint8_t)dds_mix(e[c][0] << 1 | p0, e[c][1] << 1 | p1, dds_w4[v]);
  }
}

#endif
