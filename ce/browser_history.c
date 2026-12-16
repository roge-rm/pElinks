#include <string.h>

#include "browser_history.h"

void ce_history_update(struct ce_history *history, const struct ce_location *location)
{
	if (history->count)
		history->locations[history->selected] = *location;
}

void ce_history_visit(struct ce_history *history, const struct ce_location *location, int index)
{
	if (index >= 0 && index < history->count) {
		history->selected = index;
	} else {
		history->count = history->count ? history->selected + 1 : 0;
		if (history->count == CE_HISTORY_LIMIT) {
			memmove(history->locations, history->locations + 1,
				(CE_HISTORY_LIMIT - 1) * sizeof(*history->locations));
			--history->count;
		}
		history->selected = history->count++;
	}
	history->locations[history->selected] = *location;
}

const struct ce_location *ce_history_at(const struct ce_history *history, int index)
{
	return index >= 0 && index < history->count ? &history->locations[index] : NULL;
}
