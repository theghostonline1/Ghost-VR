// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
#pragma once
#include "digest_compat.h"

using mbedtls_sha1_context = ghostvr_digest;

inline void mbedtls_sha1_init(mbedtls_sha1_context *context) { ghostvr_digest_init(context); }
inline void mbedtls_sha1_free(mbedtls_sha1_context *context) { ghostvr_digest_free(context); }
inline int mbedtls_sha1_starts(mbedtls_sha1_context *context) { return ghostvr_digest_start(context, EVP_sha1()); }
inline int mbedtls_sha1_update(mbedtls_sha1_context *context, const unsigned char *data, std::size_t length) {
  return ghostvr_digest_update(context, data, length);
}
inline int mbedtls_sha1_finish(mbedtls_sha1_context *context, unsigned char out[20]) { return ghostvr_digest_finish(context, out); }
inline int mbedtls_sha1(const unsigned char *data, std::size_t length, unsigned char out[20]) {
  return ghostvr_digest_once(EVP_sha1(), data, length, out);
}
