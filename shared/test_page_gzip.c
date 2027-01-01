/* heavy build cc -std=c89 shared/test_page_gzip.c -lz -o build/test_page_gzip */
#include <assert.h>
#include <string.h>
#include <zlib.h>
#include "page_gzip.h"

static unsigned char plain[155000], compressed[160000];
static struct pg_stream state;
static unsigned long received;

static int check(void *context, const char *bytes, unsigned int count)
{
	if (!context)
		return 0;
	assert(count <= 512 && received + count <= sizeof(plain));
	assert(!memcmp(plain + received, bytes, count));
	received += count;
	return 1;
}

static void test(int level, int strategy)
{
	z_stream z;
	unsigned long n, size, step;

	memset(&z, 0, sizeof(z));
	assert(deflateInit2(&z, level, Z_DEFLATED, 31, 8, strategy) == Z_OK);
	z.next_in = plain;
	z.avail_in = sizeof(plain);
	z.next_out = compressed;
	z.avail_out = sizeof(compressed);
	assert(deflate(&z, Z_FINISH) == Z_STREAM_END);
	size = z.total_out;
	assert(deflateEnd(&z) == Z_OK);
	for (step = 1; step < 10000; step *= 47) {
		memset(&state, 0, sizeof(state));
		received = 0;
		for (n = 0; n < size; n += step) {
			assert(!page_gzip_finish(&state));
			assert(page_gzip_feed(&state, (char *)compressed + n,
					      size - n < step ? size - n : step, check, &state));
		}
		assert(received == sizeof(plain) && page_gzip_finish(&state));
	}
	memset(&state, 0, sizeof(state));
	assert(!page_gzip_feed(&state, (char *)compressed, size, check, NULL));
	compressed[size - 8] ^= 1;
	memset(&state, 0, sizeof(state));
	received = 0;
	assert(!page_gzip_feed(&state, (char *)compressed, size, check, &state));
}

int main(void)
{
	unsigned long i;

	assert(page_gzip_size() < 49152);
	for (i = 0; i < sizeof(plain); i++)
		plain[i] = (unsigned char)((i % 29000) * (i % 79));
	test(0, Z_DEFAULT_STRATEGY);
	test(6, Z_FIXED);
	test(9, Z_DEFAULT_STRATEGY);
	test(4, Z_HUFFMAN_ONLY);
	return 0;
}
