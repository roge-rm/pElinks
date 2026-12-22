#include <windows.h>

#include "browser_history.h"
#include "test.h"

#define PAGE "http://a.example/p"

int main(void)
{
	static struct ce_history history;
	static struct ce_location location = { PAGE "#a" };

	/* A link in the page scrolls, and the page's own address loads. */
	CHECK(ce_history_in_page(PAGE, PAGE "#a", NAV_OPEN, 0, 0, 0));
	CHECK(ce_history_in_page(PAGE "#a", PAGE "#a", NAV_OPEN, 0, 0, 0));
	CHECK(!ce_history_in_page(PAGE, PAGE, NAV_OPEN, 0, 0, 0));
	CHECK(!ce_history_in_page(PAGE, "http://a.example/other#a", NAV_OPEN, 0, 0, 0));
	/* Back and Forward inside the page, and out of it. */
	CHECK(ce_history_in_page(PAGE "#b", PAGE "#a", 2, 3, 2, 4));
	CHECK(!ce_history_in_page(PAGE "#b", PAGE "#a", 1, 3, 2, 4));
	/* Reload always loads, also once the history was cleared. */
	CHECK(!ce_history_in_page(PAGE "#a", PAGE "#a", 3, 3, 2, 4));
	CHECK(!ce_history_in_page(PAGE "#a", PAGE "#a", NAV_RELOAD, 0, 0, 0));
	CHECK(!ce_history_in_page(PAGE "#a", PAGE "#a", NAV_RELAYOUT, 0, 0, 0));
	ce_history_visit(&history, &location, NAV_RELOAD);
	CHECK(history.count == 1 && history.selected == 0 && !ce_history_at(&history, NAV_RELOAD));
	return PASSED();
}
