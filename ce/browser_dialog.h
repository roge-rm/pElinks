#ifndef PELINKS_CE_BROWSER_DIALOG_H
#define PELINKS_CE_BROWSER_DIALOG_H

/* Text is both the initial value and result. Capacity includes the NUL. */
int ce_browser_text(HWND owner, HINSTANCE instance, const WCHAR *title,
		    WCHAR *text, int capacity, int secret, int multiline);

/* Returns 1 to open, 2 to remove and 0 to cancel. */
int ce_browser_choose(HWND owner, HINSTANCE instance, const WCHAR *title,
		      const char *const *items, int count, int *selected, int removable);

#ifdef PELINKS_WINDOWS_MOBILE
#ifndef WM_DISPLAYCHANGE
#define WM_DISPLAYCHANGE 0x007e
#endif

/* In the lParam of WM_KEYDOWN, when the key was down already. */
#define KEY_REPEATED 0x40000000

void ce_mobile_work_area(RECT *area, int reserve_sip_button);
/* How much of the bottom of this screen area is behind the keyboard button. */
int ce_mobile_covered_height(const RECT *page);
void ce_mobile_keyboard(int show);
void ce_mobile_fit_dialog(HWND dialog, int width, int height);
#endif

#endif
