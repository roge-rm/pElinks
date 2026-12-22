/* The shared decoder is compiled separately with 32-bit int on Palm. */
#define PALM_IMAGE_DECODE
#include "block.h"
#include "../ce/image_decode.c"

#include "gzip.h"

Boolean palm_inflate_exact(Char *output, UInt32 size, const Char *input, UInt32 length)
{
	stbi__zbuf *decoder = MemPtrNew(sizeof(*decoder));
	Boolean ok;

	if (!decoder)
		return false;
	decoder->zbuffer = (stbi_uc *)input;
	decoder->zbuffer_end = decoder->zbuffer + length;
	ok = stbi__do_zlib(decoder, output, (int)size, 0, 0) &&
	     (UInt32)(decoder->zout - decoder->zout_start) == size;
	MemPtrFree(decoder);
	return ok;
}
