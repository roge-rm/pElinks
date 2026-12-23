#include "test.h"
#include "../local.h"
#include "../reader.h"
#include "../reader_multipart.h"
#include "../xbel.h"

#define LIMIT 16

static Char document[32768];
static UInt32 upload_size;

Boolean palm_local_read_xbel(const Char *path, Char **body, UInt16 *length, const Char **error)
{
	(void)path, (void)error;
	*length = strlen(document);
	*body = MemPtrNew(*length + 1);
	strcpy(*body, document);
	return true;
}

Boolean palm_local_write(const Char *path, const void *body, UInt16 length, const Char **error)
{
	(void)path, (void)error;
	memcpy(document, body, length);
	document[length] = 0;
	return true;
}

Boolean palm_local_read_upload(const Char *path, void *destination, UInt32 capacity, UInt32 *length,
			       const Char **error)
{
	(void)path;
	if (upload_size > capacity) {
		*error = "Too large.";
		return false;
	}
	*length = upload_size;
	if (destination)
		memset(destination, 'u', upload_size);
	return true;
}

static void add_url(const Char *url)
{
	sprintf(document + strlen(document), "<bookmark href=\"%s\"><title>Page</title></bookmark>", url);
}

static void import(void)
{
	static struct palm_bookmark entries[LIMIT];
	Char url[1024];
	UInt16 count = 1, added, skipped;
	const Char *error;
	int i;

	strcpy(entries[0].url, "http://example.com/0");
	strcpy(entries[0].title, "Mine");
	strcpy(document, "<xbel version=\"1.0\">");
	/* The first is a repeat, and 15 of the other 24 fit. */
	for (i = 0; i < 25; ++i) {
		sprintf(url, "http://example.com/%d", i);
		add_url(url);
	}
	add_url("mailto:someone@example.com");
	memset(url, 'a', sizeof(url) - 1);
	url[sizeof(url) - 1] = 0;
	memcpy(url, "http://", 7);
	add_url(url);
	strcat(document, "</xbel>");
	CHECK(palm_xbel_import("", entries, LIMIT, &count, &added, &skipped, &error));
	CHECK(count == LIMIT && added == 15 && skipped == 9 + 2);
	CHECK(!strcmp(entries[0].title, "Mine") && !strcmp(entries[15].url, "http://example.com/15"));
	/* Importing the same file again adds nothing. */
	CHECK(palm_xbel_import("", entries, LIMIT, &count, &added, &skipped, &error));
	CHECK(count == LIMIT && !added && skipped == 9 + 2);
	/* A broken file changes nothing. */
	count = 1;
	strcpy(document, "<xbel><bookmark href=\"http://example.com/x\"/>");
	CHECK(!palm_xbel_import("", entries, LIMIT, &count, &added, &skipped, &error) && count == 1);
	count = LIMIT;
	CHECK(palm_xbel_export("", entries, LIMIT, &error));
	count = 0;
	CHECK(palm_xbel_import("", entries, LIMIT, &count, &added, &skipped, &error));
	CHECK(count == LIMIT && added == LIMIT && !skipped);
	CHECK(!stub_used);
}

/* A form over 64 KB needs a large block, and one with no room gives an error. */
static void upload(void)
{
	static const Char source[] = "<form action=/up method=post enctype=multipart/form-data>"
		"<input type=file name=f><input name=t value=v></form>";
	unsigned char widths[256];
	Char type[PALM_MULTIPART_TYPE_SIZE], *body;
	const Char *error;
	struct palm_page *page;
	UInt32 length, heap = stub_heap;

	memset(widths, 5, sizeof(widths));
	page = palm_page_render(source, strlen(source), widths, NULL, 160, 1, 0, NULL);
	CHECK(palm_page_control_file(page, 0, "/photo.jpg"));
	for (upload_size = 60000; upload_size <= 120000; upload_size += 1500) {
		CHECK(palm_form_multipart(page, 2, &body, &length, type, &error));
		CHECK(length > upload_size && body[length - 1] == '\n');
		MemPtrFree(body);
		CHECK(!stub_used);
	}
	stub_heap = 70000;
	CHECK(!palm_form_multipart(page, 2, &body, &length, type, &error) && !body);
	CHECK(!strcmp(error, "Not enough memory to send this form."));
	stub_heap = heap;
	upload_size = 140000;
	CHECK(!palm_form_multipart(page, 2, &body, &length, type, &error) && !body && !stub_used);
	palm_page_free(page);
}

/* A long hidden value is in the body whole, or the form isn't sent. */
static void long_value(void)
{
	static Char source[10000];
	Char *write = source + sprintf(source, "<form action=/up method=post enctype=multipart/form-data>"
				       "<input type=hidden name=h value=\"");
	const Char *value = write, *error;
	unsigned char widths[256];
	Char type[PALM_MULTIPART_TYPE_SIZE], *body;
	struct palm_page *page;
	UInt32 length, heap = stub_heap;
	int i;

	for (i = 0; i < 8000; ++i)
		*write++ = 'a' + i % 23;
	strcpy(write, "\"></form>");
	memset(widths, 5, sizeof(widths));
	page = palm_page_render(source, strlen(source), widths, NULL, 160, 1, 0, NULL);
	CHECK(palm_form_multipart(page, 1, &body, &length, type, &error));
	body[length - 1] = 0;
	CHECK(strstr(body, "name=\"h\"\r\n\r\n") && !strncmp(strstr(body, "\r\n\r\n") + 4, value, 8000));
	CHECK(!strncmp(strstr(body, "\r\n\r\n") + 8004, "\r\n--pElinks", 11));
	MemPtrFree(body);
	stub_heap = 8000;
	CHECK(!palm_form_multipart(page, 1, &body, &length, type, &error) && !body && !stub_used);
	CHECK(!strcmp(error, "Not enough memory to send this form."));
	stub_heap = heap;
	palm_page_free(page);
}

int main(void)
{
	import();
	upload();
	long_value();
	puts("local: ok");
	return 0;
}
