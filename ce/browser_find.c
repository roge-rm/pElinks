#include <windows.h>

#include "elinks.h"
#include "terminal/draw.h"

#include "browser_find.h"
#include "document.h"

#define SEARCH_LIMIT 128

static unicode_val_T fold(unicode_val_T value)
{
	WCHAR letter;

	if (value == NBSP_CHAR || value == UCS_NO_BREAK_SPACE)
		return ' ';
	if (value < 128)
		return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
	if (value > 0xffff)
		return value;
	letter = (WCHAR)value;
	CharLowerBuff(&letter, 1);
	return letter;
}

static int prepare_query(const WCHAR *query, unicode_val_T *search)
{
	int count = 0;

	while (*query && count < SEARCH_LIMIT) {
		unicode_val_T value = *query++;

		if (value >= 0xd800 && value <= 0xdbff && *query >= 0xdc00 && *query <= 0xdfff)
			value = 0x10000 + ((value - 0xd800) << 10) + (*query++ - 0xdc00);
		search[count++] = fold(value);
	}
	return *query ? 0 : count;
}

static int match_at(const struct screen_char *cells, unsigned int length, unsigned int column,
		     const unicode_val_T *search, int count)
{
	unsigned int index = column;
	int matched = 0;

	for (; index < length && matched < count; ++index) {
		const struct screen_char *cell = &cells[index];

		if (cell->data == UCS_NO_CHAR)
			continue;
		if (cell->attr & (SCREEN_ATTR_FRAME | SCREEN_ATTR_UNSEARCHABLE) ||
		    fold(cell->data) != search[matched])
			return 0;
		++matched;
	}
	if (matched != count)
		return 0;
	if (index < length && cells[index].data == UCS_NO_CHAR)
		++index;
	return index - column;
}

int ce_browser_find(const struct ce_page *page, const WCHAR *query,
		     const struct ce_match *previous, struct ce_match *result)
{
	unicode_val_T search[SEARCH_LIMIT];
	int count = prepare_query(query, search);
	int height;
	int start_row;
	int start_column;
	int row;

	if (!page || !count)
		return 0;
	height = ce_page_height(page);
	if (!height)
		return 0;
	start_row = previous && previous->row >= 0 && previous->row < height ? previous->row : 0;
	start_column = previous && previous->row == start_row ? previous->column + 1 : 0;
	row = start_row;
	do {
		unsigned int length;
		const struct screen_char *cells = ce_page_row(page, row, &length);
		unsigned int column = row == start_row ? start_column : 0;

		for (; column < length; ++column) {
			int width;

			if (cells[column].data == UCS_NO_CHAR)
				continue;
			width = match_at(cells, length, column, search, count);
			if (width) {
				result->row = row;
				result->column = column;
				result->width = width;
				return 1;
			}
		}
		if (++row == height)
			row = 0;
		if (row == start_row && start_column > 0) {
			start_column = 0;
			continue;
		}
		if (row == start_row)
			break;
	} while (1);
	return 0;
}
