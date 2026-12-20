#ifndef PELINKS_TLS_CA_KEY_H
#define PELINKS_TLS_CA_KEY_H

#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"

static int name_hash_part(mbedtls_sha256_context *sha, const mbedtls_x509_buf *part,
			  int is_value)
{
	unsigned char prefix[5];
	unsigned char folded[64];
	int fold = is_value && (part->tag == MBEDTLS_ASN1_UTF8_STRING ||
			        part->tag == MBEDTLS_ASN1_PRINTABLE_STRING);
	const unsigned char *data = part->p;
	size_t remaining = part->len;
	int status;

	prefix[0] = (unsigned char)(fold ? MBEDTLS_ASN1_UTF8_STRING : part->tag);
	prefix[1] = (unsigned char)(part->len >> 24);
	prefix[2] = (unsigned char)(part->len >> 16);
	prefix[3] = (unsigned char)(part->len >> 8);
	prefix[4] = (unsigned char)part->len;
	status = mbedtls_sha256_update(sha, prefix, sizeof(prefix));
	if (status || !fold)
		return status ? status : mbedtls_sha256_update(sha, data, remaining);

	while (remaining) {
		size_t count = remaining < sizeof(folded) ? remaining : sizeof(folded);
		size_t index;

		for (index = 0; index < count; ++index) {
			unsigned char byte = data[index];

			folded[index] = (byte >= 'A' && byte <= 'Z') ? byte + ('a' - 'A') : byte;
		}
		status = mbedtls_sha256_update(sha, folded, count);
		if (status)
			break;
		data += count;
		remaining -= count;
	}
	return status;
}

/* Match the CA index's subset of name normalisation. Mbed TLS verifies
 * the actual issuer and key against all candidates returned by this index. */
static int issuer_key(const mbedtls_x509_name *name, unsigned char key[32])
{
	mbedtls_sha256_context sha;
	int status;

	mbedtls_sha256_init(&sha);
	status = mbedtls_sha256_starts(&sha, 0);
	while (!status && name && name->oid.p) {
		unsigned char merged = name->MBEDTLS_PRIVATE(next_merged) != 0;

		status = name_hash_part(&sha, &name->oid, 0);
		if (!status)
			status = name_hash_part(&sha, &name->val, 1);
		if (!status)
			status = mbedtls_sha256_update(&sha, &merged, 1);
		name = name->next;
	}
	if (!status)
		status = mbedtls_sha256_finish(&sha, key);
	mbedtls_sha256_free(&sha);
	return status;
}

#endif
