#ifndef PELINKS_PALM_LOCAL_H
#define PELINKS_PALM_LOCAL_H

#include "http.h"

Boolean palm_local_available(void);
Boolean palm_local_choose(Char path[PALM_URL_CAPACITY], const Char **error);
Boolean palm_local_choose_xbel(Char path[PALM_URL_CAPACITY], const Char **error);
Boolean palm_local_choose_upload(Char path[PALM_URL_CAPACITY], const Char **error);
Boolean palm_local_url(const Char *path, Char url[PALM_URL_CAPACITY]);
Boolean palm_local_resolve(const Char *base, const Char *reference, Char output[PALM_URL_CAPACITY]);

/*
 * The caller owns the returned block and frees it with MemPtrFree. When there is no room
 * for the file, the length is still set.
 */
Boolean palm_local_read(const Char *url, enum palm_http_asset asset, Char **body,
			UInt16 *length, Boolean *html, const Char **error);
Boolean palm_local_read_xbel(const Char *path, Char **body, UInt16 *length, const Char **error);
/* A NULL destination only checks the size against the capacity. */
Boolean palm_local_read_upload(const Char *path, void *destination, UInt32 capacity,
			       UInt32 *length, const Char **error);
Boolean palm_local_write(const Char *path, const void *body, UInt16 length, const Char **error);

#endif
