// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
// The Mbed TLS calls Playden's Steam code makes, on the OpenSSL PS5 React already links: one eboot
// can hold one TLS stack, so its curl and these hashes share that one.
#pragma once
#include <openssl/evp.h>
#include <cstddef>
#include <cstring>

#define MBEDTLS_AES_DECRYPT 0
#define MBEDTLS_AES_ENCRYPT 1

struct mbedtls_aes_context { unsigned char key[32]; };

inline void mbedtls_aes_init(mbedtls_aes_context *context) { std::memset(context, 0, sizeof *context); }
inline void mbedtls_aes_free(mbedtls_aes_context *context) { OPENSSL_cleanse(context, sizeof *context); }
inline int mbedtls_aes_setkey_dec(mbedtls_aes_context *context, const unsigned char *key, unsigned bits) {
  if (bits != 256) return -1;
  std::memcpy(context->key, key, sizeof context->key);
  return 0;
}
inline int mbedtls_aes_setkey_enc(mbedtls_aes_context *context, const unsigned char *key, unsigned bits) {
  return mbedtls_aes_setkey_dec(context, key, bits);
}

inline int ghostvr_aes(const EVP_CIPHER *cipher, const mbedtls_aes_context *context, int mode, const unsigned char *iv,
                       std::size_t length, const unsigned char *in, unsigned char *out) {
  EVP_CIPHER_CTX *cipher_context = EVP_CIPHER_CTX_new();
  if (!cipher_context) return -1;
  int written = 0;
  const bool ok = EVP_CipherInit_ex(cipher_context, cipher, nullptr, context->key, iv, mode) == 1 &&
                  EVP_CIPHER_CTX_set_padding(cipher_context, 0) == 1 &&
                  EVP_CipherUpdate(cipher_context, out, &written, in, static_cast<int>(length)) == 1 &&
                  static_cast<std::size_t>(written) == length;
  EVP_CIPHER_CTX_free(cipher_context);
  return ok ? 0 : -1;
}

inline int mbedtls_aes_crypt_ecb(mbedtls_aes_context *context, int mode, const unsigned char in[16], unsigned char out[16]) {
  return ghostvr_aes(EVP_aes_256_ecb(), context, mode, nullptr, 16, in, out);
}

// A chunk is one CBC run: the caller never continues from the IV, so it isn't updated as Mbed TLS would.
inline int mbedtls_aes_crypt_cbc(mbedtls_aes_context *context, int mode, std::size_t length, unsigned char iv[16],
                                 const unsigned char *in, unsigned char *out) {
  return ghostvr_aes(EVP_aes_256_cbc(), context, mode, iv, length, in, out);
}
