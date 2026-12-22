#ifndef PELINKS_PALM_XBEL_H
#define PELINKS_PALM_XBEL_H

#include "http.h"

#define PALM_BOOKMARK_TITLE_SIZE 40

struct palm_bookmark {
	Char title[PALM_BOOKMARK_TITLE_SIZE];
	Char url[PALM_URL_CAPACITY];
};

/* Skipped counts the bookmarks that did not fit or can't be opened, but not repeats. */
Boolean palm_xbel_import(const Char *path, struct palm_bookmark *entries, UInt16 capacity,
			 UInt16 *count, UInt16 *added, UInt16 *skipped, const Char **error);
Boolean palm_xbel_export(const Char *path, const struct palm_bookmark *entries, UInt16 count,
			 const Char **error);

#endif
