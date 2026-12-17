#ifndef PELINKS_CE_BROWSER_XBEL_H
#define PELINKS_CE_BROWSER_XBEL_H

struct ce_library;

void ce_browser_xbel_import(HWND owner, struct ce_library *library);
void ce_browser_xbel_export(HWND owner, const struct ce_library *library);

#endif
