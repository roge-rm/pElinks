#ifndef PELINKS_CE_BROWSER_HISTORY_H
#define PELINKS_CE_BROWSER_HISTORY_H

#include "library.h"

#define CE_HISTORY_LIMIT 16

struct ce_location {
	char url[CE_LIBRARY_URL_SIZE];
	char title[CE_LIBRARY_TITLE_SIZE];
	int top;
	int active;
};

struct ce_history {
	struct ce_location locations[CE_HISTORY_LIMIT];
	int count;
	int selected;
};

/* Where a load goes in the history. An index of 0 or more is an existing entry. */
enum navigation {
	/* Loads the page and adds an entry, for a reload after the history was cleared. */
	NAV_RELOAD = -3,
	NAV_RELAYOUT = -2,
	NAV_OPEN = -1
};

/* True if the addresses differ only after the #. */
int ce_same_resource(const char *first, const char *second);
/* True if the address is a place in the page on screen. The entries from first to last are in that page. */
int ce_history_in_page(const char *current, const char *url, int navigation,
		       int selected, int first, int last);

void ce_history_update(struct ce_history *history, const struct ce_location *location);
/* An index of 0 or more visits an existing entry. Any other adds a new visit. */
void ce_history_visit(struct ce_history *history, const struct ce_location *location, int index);
const struct ce_location *ce_history_at(const struct ce_history *history, int index);
void ce_history_record(struct ce_history *history, const struct ce_location *location);
void ce_history_load(struct ce_history *history);
int ce_history_save(const struct ce_history *history);

#endif
