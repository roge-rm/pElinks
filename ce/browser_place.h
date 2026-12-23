#ifndef PELINKS_CE_BROWSER_PLACE_H
#define PELINKS_CE_BROWSER_PLACE_H

#define CE_PLACE_TEXT 24

struct ce_page;

/* The text at the top of the screen, to find it again in another layout of the page. */
struct ce_place {
	unsigned int text[CE_PLACE_TEXT];
	int count;
	/* Characters on the page before it. */
	int before;
	/* Rows from the top of the screen down to it. */
	int offset;
	int page_top;
};

void ce_place_mark(const struct ce_page *page, int top, struct ce_place *place);
/* Returns the row to put at the top, which can be past the last full screen. */
int ce_place_find(const struct ce_page *page, const struct ce_place *place);

#endif
