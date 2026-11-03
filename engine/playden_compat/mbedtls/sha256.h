// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#pragma once
#include "digest_compat.h"

using mbedtls_sha256_context = ghostvr_digest;

inline void mbedtls_sha256_init(mbedtls_sha256_context *context) { ghostvr_digest_init(context); }
inline void mbedtls_sha256_free(mbedtls_sha256_context *context) { ghostvr_digest_free(context); }
inline int mbedtls_sha256_starts(mbedtls_sha256_context *context, int) { return ghostvr_digest_start(context, EVP_sha256()); }
inline int mbedtls_sha256_update(mbedtls_sha256_context *context, const unsigned char *data, std::size_t length) {
  return ghostvr_digest_update(context, data, length);
}
inline int mbedtls_sha256_finish(mbedtls_sha256_context *context, unsigned char out[32]) { return ghostvr_digest_finish(context, out); }
inline int mbedtls_sha256(const unsigned char *data, std::size_t length, unsigned char out[32], int) {
  return ghostvr_digest_once(EVP_sha256(), data, length, out);
}
