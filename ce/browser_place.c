#include <string.h>

#include "elinks.h"
#include "terminal/draw.h"

#include "browser_place.h"
#include "document.h"

/* How many characters further away a match may be for each character more that fits. */
#define MATCH_WORTH 256

/* Spaces, frames and images depend on the width. */
static int is_text(const struct screen_char *cell)
{
	return !(cell->attr & (SCREEN_ATTR_FRAME | SCREEN_ATTR_UNSEARCHABLE)) && cell->data > ' ' &&
		cell->data != UCS_NO_BREAK_SPACE && cell->data != UCS_NO_CHAR;
}

void ce_place_mark(const struct ce_page *page, int top, struct ce_place *place)
{
	int height = ce_page_height(page);
	int last = 0;
	int row;

	memset(place, 0, sizeof(*place));
	place->page_top = top == 0;
	for (row = 0; row < height; ++row) {
		unsigned int length, column;
		const struct screen_char *cells = ce_page_row(page, row, &length);
		int gap = 0;

		for (column = 0; column < length; ++column) {
			if (cells[column].data == UCS_NO_CHAR)
				continue;
			if (!is_text(&cells[column])) {
				/* Two spaces are often between the columns of a table. */
				if (place->count && ++gap == 2)
					break;
				continue;
			}
			gap = 0;
			last = row;
			if (row < top) {
				++place->before;
			} else {
				if (place->count == CE_PLACE_TEXT)
					break;
				place->text[place->count++] = cells[column].data;
			}
		}
		if (place->count) {
			place->offset = row - top;
			return;
		}
	}
	place->offset = last - top;
}

static int match_length(const struct ce_page *page, int row, unsigned int column, const struct ce_place *place)
{
	int height = ce_page_height(page);
	int matched = 0;

	for (; row < height; ++row, column = 0) {
		unsigned int length;
		const struct screen_char *cells = ce_page_row(page, row, &length);

		for (; column < length; ++column) {
			if (!is_text(&cells[column]))
				continue;
			if (matched == place->count || cells[column].data != place->text[matched])
				return matched;
			++matched;
		}
	}
	return matched;
}

int ce_place_find(const struct ce_page *page, const struct ce_place *place)
{
	int height = ce_page_height(page);
	int position = 0, found = 0;
	int best = -1;
	int row;

	if (place->page_top)
		return 0;
	for (row = 0; row < height; ++row) {
		unsigned int length, column;
		const struct screen_char *cells = ce_page_row(page, row, &length);

		for (column = 0; column < length; ++column) {
			int distance, cost;

			if (!is_text(&cells[column]))
				continue;
			/* Without text below the top, the place is after the last character. */
			if (!place->count)
				found = row;
			distance = position > place->before ? position - place->before : place->before - position;
			++position;
			if (best >= 0 && distance >= best) {
				if (position > place->before)
					return found > place->offset ? found - place->offset : 0;
				continue;
			}
			cost = distance + (place->count - match_length(page, row, column, place)) * MATCH_WORTH;
			if (place->count && (best < 0 || cost < best)) {
				best = cost;
				found = row;
			}
		}
	}
	return found > place->offset ? found - place->offset : 0;
}
