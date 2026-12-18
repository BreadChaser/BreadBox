// Host test adapter: production uses devkitPro's mbedTLS one-shot SHA-256.
#pragma once
#include <openssl/evp.h>
#include <stddef.h>

static void mbedtls_sha256(const unsigned char *in, size_t len, unsigned char out[32], int is224)
{
	unsigned int got = 0;
	(void)is224;
	EVP_Digest(in, len, out, &got, EVP_sha256(), NULL);
}
