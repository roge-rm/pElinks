#include <string.h>

#include "browser_history.h"
#include "browser_state.h"

int ce_same_resource(const char *first, const char *second)
{
	size_t length = strcspn(first, "#");

	return length == strcspn(second, "#") && !memcmp(first, second, length);
}

int ce_history_in_page(const char *current, const char *url, int navigation,
		       int selected, int first, int last)
{
	if (navigation == NAV_OPEN)
		return ce_same_resource(current, url) && (strchr(url, '#') || strcmp(current, url));
	return navigation >= first && navigation <= last && navigation != selected;
}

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

void ce_history_record(struct ce_history *history, const struct ce_location *location)
{
	int index;

	for (index = 0; index < history->count; ++index) {
		if (!strcmp(history->locations[index].url, location->url)) {
			--history->count;
			memmove(history->locations + index, history->locations + index + 1,
				(history->count - index) * sizeof(*history->locations));
			break;
		}
	}
	history->selected = history->count - 1;
	ce_history_visit(history, location, -1);
}

void ce_history_load(struct ce_history *history)
{
	int i;

	if (!ce_state_read(CE_STATE_HISTORY, history, sizeof(*history)))
		return;
	if (history->count > 0 && history->count <= CE_HISTORY_LIMIT &&
	    history->selected == history->count - 1) {
		for (i = 0; i < history->count; ++i) {
			const struct ce_location *location = &history->locations[i];

			if (!location->url[0] || location->url[CE_LIBRARY_URL_SIZE - 1] ||
			    location->title[CE_LIBRARY_TITLE_SIZE - 1])
				break;
		}
		if (i == history->count)
			return;
	}
	memset(history, 0, sizeof(*history));
}

int ce_history_save(const struct ce_history *history)
{
	return ce_state_write(CE_STATE_HISTORY, history, sizeof(*history));
}
