#include "../browser_xbel.c"
#include "test.h"

static char title[CE_LIBRARY_TITLE_SIZE];

int ce_library_import_add(struct ce_library_import *batch, const char *url, const char *text)
{
	strcpy(title, text);
	return 1;
}

static void import(int letters, const char *character, int kept)
{
	char document[1024], expected[256];
	struct import_stats stats = { 0 };
	int i;

	strcpy(document, "<xbel><bookmark href=\"http://a/\"><title>");
	memset(expected, 'x', letters);
	expected[letters] = 0;
	strcat(document, expected);
	for (i = 0; i < 3; ++i)
		strcat(document, character);
	strcat(document, "</title></bookmark></xbel>");
	CHECK(parse_xbel(document, NULL, &stats) && stats.added == 1);
	CHECK((int)strlen(title) == kept && !memcmp(title, expected, letters));
}

int main(void)
{
	int letters;

	/* 127 bytes fit. */
	import(10, "\xe2\x82\xac", 19);
	for (letters = 118; letters <= 127; ++letters) {
		import(letters, "\xe2\x82\xac", letters + (127 - letters) / 3 * 3);
		import(letters, "\xf0\x9f\x98\x80", letters + (127 - letters) / 4 * 4);
	}
	import(126, "&#233;", 126);
	import(125, "&#233;", 127);
	import(127, "z", 127);
	return PASSED();
}
