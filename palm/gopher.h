#ifndef PELINKS_PALM_GOPHER_H
#define PELINKS_PALM_GOPHER_H

#include <PalmOS.h>

/* path includes the type and excludes the fragment. */
Boolean palm_gopher_request(const Char *path, const Char *end, Char *out, UInt16 *length,
			   Char *type);
Char *palm_gopher_markup(Char type, const Char *body, UInt16 *length, UInt16 limit);

#endif
