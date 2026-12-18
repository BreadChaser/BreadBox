/* Host stand-in for the 3DS portlib's mbedtls SHA-256 (the folder build's NES owner digest), on OpenSSL. Only for host
 * suites in the folder profile (tests/common/folder_profile.sh): the host has no mbedtls. */
#pragma once
#ifndef OPENSSL_SUPPRESS_DEPRECATED
#define OPENSSL_SUPPRESS_DEPRECATED
#endif
#include <openssl/sha.h>
#include <stddef.h>
typedef SHA256_CTX mbedtls_sha256_context;
void mbedtls_sha256_init(mbedtls_sha256_context *ctx);
int mbedtls_sha256_starts_ret(mbedtls_sha256_context *ctx, int is224);
int mbedtls_sha256_update_ret(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen);
int mbedtls_sha256_finish_ret(mbedtls_sha256_context *ctx, unsigned char output[32]);
void mbedtls_sha256_free(mbedtls_sha256_context *ctx);
