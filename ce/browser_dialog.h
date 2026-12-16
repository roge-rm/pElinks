#ifndef PELINKS_CE_BROWSER_DIALOG_H
#define PELINKS_CE_BROWSER_DIALOG_H

/* Text is both the initial value and result. Capacity includes the NUL. */
int ce_browser_text(HWND owner, HINSTANCE instance, const WCHAR *title,
		    WCHAR *text, int capacity, int secret, int multiline);

/* Returns 1 to open, 2 to remove and 0 to cancel. */
int ce_browser_choose(HWND owner, HINSTANCE instance, const WCHAR *title,
		      const char *const *items, int count, int *selected, int removable);

#endif
