// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// Mbed TLS's hash calls on OpenSSL's digests (see aes.h beside this file).
#pragma once
#include <openssl/evp.h>
#include <cstddef>

struct ghostvr_digest { EVP_MD_CTX *context = nullptr; };

inline void ghostvr_digest_init(ghostvr_digest *digest) { digest->context = EVP_MD_CTX_new(); }
inline void ghostvr_digest_free(ghostvr_digest *digest) { EVP_MD_CTX_free(digest->context); digest->context = nullptr; }
inline int ghostvr_digest_start(ghostvr_digest *digest, const EVP_MD *kind) {
  return digest->context && EVP_DigestInit_ex(digest->context, kind, nullptr) == 1 ? 0 : -1;
}
inline int ghostvr_digest_update(ghostvr_digest *digest, const unsigned char *data, std::size_t length) {
  return EVP_DigestUpdate(digest->context, data, length) == 1 ? 0 : -1;
}
inline int ghostvr_digest_finish(ghostvr_digest *digest, unsigned char *out) {
  return EVP_DigestFinal_ex(digest->context, out, nullptr) == 1 ? 0 : -1;
}
inline int ghostvr_digest_once(const EVP_MD *kind, const unsigned char *data, std::size_t length, unsigned char *out) {
  return EVP_Digest(data, length, out, nullptr, kind, nullptr) == 1 ? 0 : -1;
}
