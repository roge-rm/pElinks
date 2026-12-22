#include "elinks.h"

#include "terminal/draw.h"
#include "util/string.h"

#include "browser_charset.h"
#include "document.h"
#include "test.h"

int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length)
{
	return -1;
}

static struct ce_page *render(const char *address, const char *header, const char *body, unsigned int length)
{
	char *url = stracpy(address);
	char *head = header ? stracpy(header) : NULL;
	char *source = memacpy(body, length);
	struct ce_page *page = ce_render_page(url, head, source, length, 40, 20, 0, 0, NULL);

	free(source);
	free(head);
	free(url);
	CHECK(page);
	return page;
}

/* The first character on the page above ASCII. */
static unicode_val_T first_character(const char *header, const char *body)
{
	struct ce_page *page = render("http://a.example/", header, body, strlen(body));
	unicode_val_T found = 0;
	int row;

	for (row = 0; row < ce_page_height(page) && !found; ++row) {
		const struct screen_char *cells;
		unsigned int length, column;

		cells = ce_page_row(page, row, &length);
		for (column = 0; column < length && !found; ++column) {
			if (cells[column].data > 0x7f)
				found = cells[column].data;
		}
	}
	ce_close_page(page);
	return found;
}

static void check_tag(const char *type, const char *body, const char *tag, unsigned int offset)
{
	char header[200];
	char *source = stracpy(body);
	char made[CE_CHARSET_TAG_SIZE];

	snprintf(header, sizeof(header), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n\r\n", type);
	CHECK(ce_charset_tag(header, source, strlen(source), made) == offset || !*tag);
	CHECK(!strcmp(made, tag));
	free(source);
}

/* The live page and its saved copy show the same character. */
static void check_reopened(const char *header, const char *body, unicode_val_T character)
{
	char *head = stracpy(header);
	char *source = stracpy(body);
	char made[CE_CHARSET_TAG_SIZE], saved[400];
	unsigned int offset = ce_charset_tag(head, source, strlen(source), made);

	CHECK(*made && strlen(body) + strlen(made) < sizeof(saved));
	sprintf(saved, "%.*s%s%s", (int)offset, body, made, body + offset);
	CHECK(first_character(header, body) == character);
	CHECK(first_character(NULL, saved) == character);
	free(source);
	free(head);
}

int main(void)
{
	static const char html[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
	static const char latin2[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=iso-8859-2\r\n\r\n";
	static const char tag[] = "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=iso-8859-2\"/>";
	struct ce_page *page;
	unsigned int length;
	int index;

	CHECK(ce_charset_is_utf8("", 0) && ce_charset_is_utf8("plain", 5));
	CHECK(ce_charset_is_utf8("\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80", 9));
	for (index = 0; index < 9; ++index)
		CHECK(ce_charset_is_utf8("\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80", index));
	CHECK(!ce_charset_is_utf8("caf\xe9 x", 6) && !ce_charset_is_utf8("\x80", 1));
	CHECK(!ce_charset_is_utf8("\xc0\xaf", 2) && !ce_charset_is_utf8("\xed\xa0\x80", 3));
	CHECK(!ce_charset_is_utf8("\xf4\x90\x80\x80", 4) && !ce_charset_is_utf8("\xe2\x82x", 3));

	CHECK(first_character(html, "<p>\xc3\xa9") == 0xe9);
	CHECK(first_character(NULL, "<p>caf\xe9 au lait") == 0xe9);
	CHECK(first_character(html, "<p>\x80 5") == 0x20ac);
	/* A named charset wins either way. */
	CHECK(first_character(latin2, "<p>\xb1 x") == 0x105);
	CHECK(first_character(latin2, "<p>\xc4\x85") == 0xc4);
	CHECK(first_character(html, "<meta charset=iso-8859-2><p>\xb1 x") == 0x105);
	CHECK(first_character(html, "<meta http-equiv=Content-Type content='text/html; charset=iso-8859-2'>"
			      "<p>\xc4\x85") == 0xc4);

	/* A saved text page opens as text. */
	page = render("file:///docs/a.txt", NULL, "<b>x", 4);
	CHECK(ce_page_row(page, 0, &length) && length >= 4 && ce_page_row(page, 0, &length)[0].data == '<');
	ce_close_page(page);

	check_tag("text/html; charset=iso-8859-2", "<!DOCTYPE html><html><head><title>x", tag, 27);
	check_tag("text/html; charset=iso-8859-2", "<!-- a --><!DOCTYPE html>\n<p>x", tag, 25);
	check_tag("text/html; charset=iso-8859-2", "<p>x", tag, 0);
	check_tag("text/html; charset=iso-8859-2", "", tag, 0);
	check_tag("text/html", "<p>x", "", 0);
	check_tag("text/plain; charset=iso-8859-2", "x", "", 0);
	check_tag("text/html; charset=\"a'><b>\"", "<p>x", "", 0);
	/* The header and the page agree, also under another name. */
	check_tag("text/html; charset=iso-8859-2", "<head><meta charset=latin2>", "", 0);
	check_tag("text/html; charset=UTF-8",
		  "<head><meta http-equiv=content-type content='text/html;charset=utf-8'>", "", 0);
	check_tag("text/html; charset=unknown", "<head><meta charset=utf-8>", "", 0);
	/* They disagree. The saved copy reads the same as the live page. */
	check_tag("text/html; charset=iso-8859-2", "<html><head><meta charset=utf-8>", tag, 12);
	check_reopened(latin2, "<head><meta charset=utf-8></head><p>\xc4\x85", 0xc4);
	check_reopened(latin2, "<?xml version='1.0' encoding='utf-8'?><html><head>"
		       "<meta http-equiv=Content-Type content='text/html; charset=utf-8'></head><p>\xc4\x85", 0xc4);
	check_reopened(latin2, "<meta http-equiv=Content-Type content='text/html; charset=utf-8'><p>\xc4\x85", 0xc4);
	check_tag("text/html; charset=utf-8", "\xef\xbb\xbf<p>x", "", 0);
	return PASSED();
}
