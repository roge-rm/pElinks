#include "gzip.h"

static UInt32 crc32(const UInt8 *data, UInt16 length)
{
	static const UInt32 table[16] = {
		0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
		0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
		0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
		0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
	};
	UInt32 value = 0xffffffffUL;

	while (length--) {
		value ^= *data++;
		value = (value >> 4) ^ table[value & 15];
		value = (value >> 4) ^ table[value & 15];
	}
	return value ^ 0xffffffffUL;
}

static UInt16 little16(const UInt8 *data)
{
	return (UInt16)data[0] | (UInt16)data[1] << 8;
}

static UInt32 little32(const UInt8 *data)
{
	return (UInt32)data[0] | (UInt32)data[1] << 8 |
	       (UInt32)data[2] << 16 | (UInt32)data[3] << 24;
}

/* Skip optional gzip fields without reading into the deflate trailer. */
static const UInt8 *gzip_stream(const UInt8 *header, const UInt8 *trailer)
{
	const UInt8 *stream = header + 10;
	UInt8 flags = header[3], field;
	UInt16 length;

	if (flags & 4) {
		if (trailer - stream < 2)
			return NULL;
		length = little16(stream);
		stream += 2;
		if (length > (UInt16)(trailer - stream))
			return NULL;
		stream += length;
	}
	for (field = 8; field <= 16; field <<= 1) {
		if (flags & field) {
			while (stream < trailer && *stream)
				++stream;
			if (stream == trailer)
				return NULL;
			++stream;
		}
	}
	if (flags & 2) {
		if (trailer - stream < 2 ||
		    (crc32(header, (UInt16)(stream - header)) & 0xffffUL) != little16(stream))
			return NULL;
		stream += 2;
	}
	return stream < trailer ? stream : NULL;
}

UInt32 palm_gunzip_size(const Char *bytes, UInt16 length)
{
	return length < 18 ? 0 : little32((const UInt8 *)bytes + length - 4);
}

Char *palm_gunzip(const Char *bytes, UInt16 length, UInt16 limit, UInt16 *size)
{
	const UInt8 *header = (const UInt8 *)bytes;
	const UInt8 *trailer, *stream;
	UInt32 expanded_size;
	Char *expanded;

	*size = 0;
	if (length < 18 || header[0] != 0x1f || header[1] != 0x8b ||
	    header[2] != 8 || (header[3] & 0xe0))
		return NULL;
	trailer = header + length - 8;
	expanded_size = little32(trailer + 4);
	if (expanded_size > limit)
		return NULL;
	stream = gzip_stream(header, trailer);
	if (!stream)
		return NULL;
	expanded = MemPtrNew(expanded_size + 1);
	if (!expanded)
		return NULL;
	if (!palm_inflate_exact(expanded, expanded_size, (const Char *)stream, trailer - stream) ||
	    crc32((const UInt8 *)expanded, (UInt16)expanded_size) != little32(trailer)) {
		MemPtrFree(expanded);
		return NULL;
	}
	expanded[expanded_size] = '\0';
	*size = (UInt16)expanded_size;
	return expanded;
}
