#include "elinks.h"

#include "util/string.h"
#include "terminal/draw.h"

#include "browser_place.h"
#include "document.h"
#include "test.h"

int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length)
{
	return -1;
}

static struct ce_page *render(const char *body, int width)
{
	char *url = stracpy("http://a.example/");
	char *source = stracpy(body);
	struct ce_page *page = ce_render_page(url, NULL, source, strlen(body), width, 20, 0, 0, NULL);

	free(source);
	free(url);
	CHECK(page);
	return page;
}

static int row_has(const struct ce_page *page, int row, const char *text)
{
	unsigned int length, column, index;
	const struct screen_char *cells = ce_page_row(page, row, &length);

	for (column = 0; column + strlen(text) <= length; ++column) {
		for (index = 0; text[index] && cells[column + index].data == (unsigned char)text[index]; ++index)
			;
		if (!text[index])
			return 1;
	}
	return 0;
}

static int row_of(const struct ce_page *page, const char *text)
{
	int row;

	for (row = 0; row < ce_page_height(page); ++row)
		if (row_has(page, row, text))
			return row;
	CHECK(0);
	return -1;
}

/* Every row is found again in the same layout, and after a turn in the other one. */
static void check_page(const char *body)
{
	struct ce_page *narrow = render(body, 38), *wide = render(body, 52);
	int row;

	for (row = 0; row < ce_page_height(narrow); ++row) {
		struct ce_place place;

		ce_place_mark(narrow, row, &place);
		CHECK(ce_place_find(narrow, &place) == row);
	}
	for (row = 0; row < ce_page_height(wide); ++row) {
		struct ce_place place;

		ce_place_mark(wide, row, &place);
		CHECK(ce_place_find(wide, &place) == row);
	}
	ce_close_page(narrow);
	ce_close_page(wide);
}

static void check_text(const char *body, const char *text)
{
	struct ce_page *narrow = render(body, 38), *wide = render(body, 52);
	struct ce_place place;

	ce_place_mark(narrow, row_of(narrow, text), &place);
	CHECK(row_has(wide, ce_place_find(wide, &place), text));
	ce_place_mark(wide, row_of(wide, text), &place);
	CHECK(row_has(narrow, ce_place_find(narrow, &place), text));
	ce_close_page(narrow);
	ce_close_page(wide);
}

int main(void)
{
	static char prose[30000], table[30000];
	struct ce_page *page;
	struct ce_place place;
	char name[20];
	int index;

	strcpy(prose, "<h1>Title</h1>");
	strcpy(table, "<table border=1>");
	for (index = 0; index < 60; ++index) {
		sprintf(prose + strlen(prose), "<p>Paragraph W%02d has the same words as all the others so that only its "
			"number tells it apart from them.<ul><li>Reply<li>Share</ul><hr>", index);
		sprintf(table + strlen(table), "<tr><td>W%02d<td>These words wrap at another place in the other "
			"width of the screen<td>And so do these</tr>", index);
	}
	strcat(table, "</table>");
	check_page(prose);
	check_page(table);
	check_page("");
	check_page("<p>x<br><br><br><br><br>");
	for (index = 0; index < 60; ++index) {
		sprintf(name, "W%02d", index);
		check_text(prose, name);
		check_text(table, name);
	}
	/* The top stays the top. */
	page = render(prose, 38);
	ce_place_mark(page, 0, &place);
	ce_close_page(page);
	page = render("<p>Other text", 52);
	CHECK(ce_place_find(page, &place) == 0);
	/* The text is gone. */
	ce_place_mark(page, 0, &place);
	place.page_top = 0;
	place.before = 5000;
	CHECK(ce_place_find(page, &place) >= 0 && ce_place_find(page, &place) < ce_page_height(page));
	ce_close_page(page);
	return PASSED();
}
