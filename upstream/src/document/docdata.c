/** The document->data tools
 * @file */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <stdlib.h>

#include "elinks.h"

#include "document/docdata.h"
#include "document/document.h"
#include "util/error.h"

#ifdef CONFIG_OS_WINCE
#include "browser_memory.h"
#endif

struct line *
realloc_lines(struct document *document, int y)
{
	ELOG
	assert(document);
	if_assert_failed return NULL;

#ifdef CONFIG_OS_WINCE
	if (y < 0 || y >= CE_RENDER_MAX_ROWS) {
		ce_heap_fail_render(CE_RENDER_TOO_TALL);
		return NULL;
	}
#endif
	if (document->height <= y) {
		if (!ALIGN_LINES(&document->data, document->height, y + 1))
			return NULL;

		document->height = y + 1;
	}

	return &document->data[y];
}
