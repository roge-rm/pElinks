#ifndef PELINKS_CE_BROWSER_STATE_H
#define PELINKS_CE_BROWSER_STATE_H

#include <stddef.h>

enum ce_state_file {
	CE_STATE_SETTINGS,
	CE_STATE_HISTORY,
	CE_STATE_COOKIES,
	CE_STATE_GEMINI,
#ifdef PELINKS_WINDOWS_MOBILE
	CE_STATE_TOOLBAR
#endif
};

int ce_state_read(enum ce_state_file kind, void *data, size_t size);
/* For data that varies in size. The caller frees the result. */
void *ce_state_load(enum ce_state_file kind, size_t limit, size_t *size);
int ce_state_exists(enum ce_state_file kind);
int ce_state_write(enum ce_state_file kind, const void *data, size_t size);
int ce_state_clear(enum ce_state_file kind);

/* The newest saved data may be in the damaged file. */
#define CE_STATE_OLDER_COPY 1
#define CE_STATE_LOST 2
int ce_state_damaged(enum ce_state_file kind, size_t size);
/* Deletes the damaged files and keeps a good one. */
int ce_state_recover(enum ce_state_file kind, size_t size);

#endif
