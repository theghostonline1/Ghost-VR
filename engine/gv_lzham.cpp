// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// One chunk of a Titanfall 2 archive, unpacked with LZHAM's decoder (third_party/lzham, MIT). The game uses LZHAM's
// 2012 stream with a 1 MiB dictionary, which later LZHAM releases don't read: this is pg9182's copy of it (tf2lzham).
#include "gv_vpkpatch.h"
#include "lzham_core.h"
#include "lzham_decomp.h"

#include <stdlib.h>

// The decoder asks for its few objects with new: malloc, so the tool needs no C++ library on the console.
void *operator new(size_t size) { return malloc(size ? size : 1); }
void operator delete(void *data) noexcept { free(data); }
void operator delete(void *data, size_t) noexcept { free(data); }

extern "C" int gv_lzham(unsigned char *out, size_t out_size, const unsigned char *in, size_t in_size) {
  lzham_decompress_params params = {};
  params.m_struct_size = sizeof params;
  params.m_dict_size_log2 = 20;
  params.m_decompress_flags = LZHAM_DECOMP_FLAG_OUTPUT_UNBUFFERED | LZHAM_DECOMP_FLAG_COMPUTE_ADLER32;
  size_t got = out_size;
  lzham_uint32 adler = 0, crc = 0;
  const lzham_decompress_status_t status = lzham::lzham_lib_decompress_memory(&params, out, &got, in, in_size, &adler, &crc);
  return status == LZHAM_DECOMP_STATUS_SUCCESS && got == out_size ? 0 : 1 + (int)status;
}
