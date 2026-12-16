#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "util/memory.h"
#include "http_wire.h"
#include "http_gzip.h"

#define STBI_ONLY_ZLIB
#define STBI_SUPPORT_ZLIB
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(condition) ((void)0)
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "terminal/stb_image.h"

static unsigned long crc32(const unsigned char *data, int length)
{
	static const unsigned long table[16] = {
		0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
		0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
		0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
		0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
	};
	unsigned long value = 0xffffffffUL;

	while (length--) {
		value ^= *data++;
		value = (value >> 4) ^ table[value & 15];
		value = (value >> 4) ^ table[value & 15];
	}
	return value ^ 0xffffffffUL;
}

static unsigned long get_le32(const unsigned char *data)
{
	return (unsigned long)data[0] | (unsigned long)data[1] << 8 |
	       (unsigned long)data[2] << 16 | (unsigned long)data[3] << 24;
}

/* Gzip adds a header and an integrity trailer to a raw deflate stream. */
enum ce_http_error ce_http_gunzip(const char *input, int length, int limit,
				      char **output, int *size)
{
	const unsigned char *start = (const unsigned char *)input;
	const unsigned char *trailer;
	const unsigned char *stream;
	unsigned int flags, field;
	unsigned long expanded_size;
	char *expanded;
	int count;

	if (length < 18 || start[0] != 0x1f || start[1] != 0x8b || start[2] != 8 || (start[3] & 0xe0))
		return CE_HTTP_BAD_RESPONSE;
	flags = start[3];
	trailer = start + length - 8;
	stream = start + 10;

	if (flags & 4) {
		unsigned int extra;

		if (trailer - stream < 2)
			return CE_HTTP_BAD_RESPONSE;
		extra = stream[0] | (unsigned int)stream[1] << 8;
		stream += 2;
		if (extra > (unsigned int)(trailer - stream))
			return CE_HTTP_BAD_RESPONSE;
		stream += extra;
	}
	for (field = 8; field <= 16; field <<= 1) {
		if (flags & field) {
			const unsigned char *end = memchr(stream, 0, trailer - stream);

			if (!end)
				return CE_HTTP_BAD_RESPONSE;
			stream = end + 1;
		}
	}
	if (flags & 2) {
		unsigned int checksum;

		if (trailer - stream < 2)
			return CE_HTTP_BAD_RESPONSE;
		checksum = stream[0] | (unsigned int)stream[1] << 8;
		if ((crc32(start, stream - start) & 0xffff) != checksum)
			return CE_HTTP_BAD_RESPONSE;
		stream += 2;
	}
	if (stream == trailer)
		return CE_HTTP_BAD_RESPONSE;

	expanded_size = get_le32(trailer + 4);
	if (expanded_size > (unsigned long)limit)
		return CE_HTTP_TOO_LARGE;
	expanded = mem_alloc(expanded_size + 1);
	if (!expanded)
		return CE_HTTP_NO_MEMORY;
	count = stbi_zlib_decode_noheader_buffer(expanded, expanded_size,
						(const char *)stream, trailer - stream);
	if (count < 0 || (unsigned long)count != expanded_size ||
	    crc32((const unsigned char *)expanded, count) != get_le32(trailer)) {
		mem_free(expanded);
		return CE_HTTP_BAD_RESPONSE;
	}
	expanded[count] = 0;
	*output = expanded;
	*size = count;
	return CE_HTTP_OK;
}
