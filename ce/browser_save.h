#ifndef PELINKS_CE_BROWSER_SAVE_H
#define PELINKS_CE_BROWSER_SAVE_H

/* Returns 1 when saved, 0 when cancelled and -1 on a write or rename error. */
int ce_browser_save(HWND owner, const char *name, const void *content, DWORD length);

#endif
