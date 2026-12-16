#ifndef PELINKS_CE_BROWSER_FIND_H
#define PELINKS_CE_BROWSER_FIND_H

struct ce_page;

struct ce_match {
	int row;
	int column;
	int width;
};

/* A previous match may also be the result. The search wraps around the page. */
int ce_browser_find(const struct ce_page *page, const WCHAR *query,
		     const struct ce_match *previous, struct ce_match *result);

#endif
