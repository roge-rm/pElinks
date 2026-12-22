#ifndef PELINKS_PALM_GZIP_H
#define PELINKS_PALM_GZIP_H

#include <PalmOS.h>

/* The caller frees the returned NUL-terminated block with MemPtrFree. */
Char *palm_gunzip(const Char *bytes, UInt16 length, UInt16 limit, UInt16 *size);

/* The size a gzip response says it expands to, or 0. */
UInt32 palm_gunzip_size(const Char *bytes, UInt16 length);

/* The inflater uses the same 32-bit length ABI as the image decoder. */
Boolean palm_inflate_exact(Char *output, UInt32 size, const Char *input, UInt32 length);

#endif
