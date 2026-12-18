/* See mbedtls/sha256.h beside this file. */
#include "mbedtls/sha256.h"
#include <string.h>
void mbedtls_sha256_init(mbedtls_sha256_context *ctx) { memset(ctx, 0, sizeof *ctx); }
int mbedtls_sha256_starts_ret(mbedtls_sha256_context *ctx, int is224) { return is224 ? -1 : SHA256_Init(ctx) == 1 ? 0 : -1; }
int mbedtls_sha256_update_ret(mbedtls_sha256_context *ctx, const unsigned char *input, size_t ilen)
{
	return SHA256_Update(ctx, input, ilen) == 1 ? 0 : -1;
}
int mbedtls_sha256_finish_ret(mbedtls_sha256_context *ctx, unsigned char output[32]) { return SHA256_Final(output, ctx) == 1 ? 0 : -1; }
void mbedtls_sha256_free(mbedtls_sha256_context *ctx) { memset(ctx, 0, sizeof *ctx); }
