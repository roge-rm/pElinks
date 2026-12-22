#ifndef PELINKS_CE_BROWSER_INSTANCE_H
#define PELINKS_CE_BROWSER_INSTANCE_H

/* What the first copy returns from WM_COPYDATA. */
#define CE_INSTANCE_ANSWER 0x704c

/* Returns 1 for the first running copy. Otherwise brings up the first copy,
 * gives it the address and returns 0. */
int ce_instance_claim(const WCHAR *address);
/* Lets later copies find this window. */
void ce_instance_ready(HWND window);
/* Copies the address, if any, from a later copy's WM_COPYDATA. Returns what
 * WM_COPYDATA should, 0 if the message came from something else. */
int ce_instance_address(const COPYDATASTRUCT *copy, WCHAR *address, unsigned int capacity);
void ce_instance_release(void);

#endif
