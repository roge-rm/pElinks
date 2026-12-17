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

void ce_history_update(struct ce_history *history, const struct ce_location *location);
/* A nonnegative index visits an existing entry; -1 adds a new visit. */
void ce_history_visit(struct ce_history *history, const struct ce_location *location, int index);
const struct ce_location *ce_history_at(const struct ce_history *history, int index);
void ce_history_record(struct ce_history *history, const struct ce_location *location);
void ce_history_load(struct ce_history *history);
int ce_history_save(const struct ce_history *history);

#endif
