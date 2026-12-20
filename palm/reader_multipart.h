#ifndef PELINKS_PALM_READER_MULTIPART_H
#define PELINKS_PALM_READER_MULTIPART_H

#include <PalmOS.h>

#define PALM_MULTIPART_TYPE_SIZE 72

struct palm_page;

/* The caller owns the body and frees it with MemPtrFree. */
Boolean palm_form_multipart(const struct palm_page *page, int control, Char **body,
			    UInt32 *length, Char content_type[PALM_MULTIPART_TYPE_SIZE],
			    const Char **error);

#endif
