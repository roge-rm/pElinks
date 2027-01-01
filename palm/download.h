#ifndef PELINKS_PALM_DOWNLOAD_H
#define PELINKS_PALM_DOWNLOAD_H

#include <PalmOS.h>

struct palm_download;

/* A NULL path stages a confirmed install in internal storage. Always call close. */
struct palm_download *palm_download_open(const Char *path, const Char **error);
Boolean palm_download_write(struct palm_download *download, const void *data, UInt16 length,
			    const Char **error);
/* On success an install returns its status through the message pointer. */
Boolean palm_download_finish(struct palm_download *download, const Char **error);
/* Frees the sink and removes its temporary file if the download is incomplete. */
void palm_download_close(struct palm_download *download);

#endif
