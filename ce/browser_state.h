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
int ce_state_exists(enum ce_state_file kind);
int ce_state_write(enum ce_state_file kind, const void *data, size_t size);
int ce_state_clear(enum ce_state_file kind);

#endif
