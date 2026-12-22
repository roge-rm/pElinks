#include "../browser_save.c"
#include "test.h"

static int holds(const WCHAR *path, const char *text)
{
	struct fake_file *file = fake_find(path);

	return file && file->size == strlen(text) && !memcmp(file->data, text, file->size);
}

int main(void)
{
	static const WCHAR path[] = L"\\Card\\page.zip";
	static const WCHAR temporary[] = L"\\Card\\page.zip.~pl00";

	fake_choice = path;
	CHECK(ce_browser_save(NULL, "page.zip", "one", 3, "", 0) == 1);
	CHECK(holds(path, "one") && !fake_message[0]);
	CHECK(ce_browser_save(NULL, "page.zip", "two", 3, "", 0) == 1);
	CHECK(holds(path, "two") && !fake_find(temporary));

	CHECK(ce_browser_save(NULL, "page.zip", "<p>x", 4, "<tag/>", 3) == 1);
	CHECK(holds(path, "<p><tag/>x"));
	CHECK(ce_browser_save(NULL, "page.zip", "two", 3, "", 0) == 1);

	/* The old file moves away and back, and the new data keeps its temporary name. */
	fake_renames = 1;
	CHECK(ce_browser_save(NULL, "page.zip", "three", 5, "", 0) == 1);
	CHECK(holds(temporary, "three") && strstr(fake_message, "page.zip.~pl00."));
	fake_reset();
	fake_renames = 0;
	CHECK(ce_browser_save(NULL, "page.zip", "four", 4, "", 0) == 1);
	CHECK(holds(temporary, "four") && !strstr(fake_message, "Card"));

	fake_reset();
	fake_disk_space = 2;
	CHECK(ce_browser_save(NULL, "page.zip", "five", 4, "", 0) == -1);
	CHECK(!fake_find(temporary) && !fake_find(path));
	return PASSED();
}
