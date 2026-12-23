#include "elinks.h"

#include "document/forms.h"
#include "intl/charsets.h"
#include "terminal/draw.h"
#include "util/string.h"

#include "browser_charset.h"
#include "browser_form.h"
#include "document.h"
#include "japanese.h"
#include "test.h"

int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length)
{
	*data = stracpy("bytes");
	*length = 5;
	return 1;
}

static void check_decode(enum ce_japanese charset, const char *text, const char *expected)
{
	unsigned int length;
	/* A copy of the exact size, so that a read past the end is caught. */
	char *source = malloc(strlen(text) ? strlen(text) : 1);
	char *decoded;

	memcpy(source, text, strlen(text));
	decoded = ce_japanese_decode(charset, source, strlen(text), &length);
	CHECK(decoded && length == strlen(expected) && !strcmp(decoded, expected));
	free(decoded);
	free(source);
}

static void check_encode(enum ce_japanese charset, const char *text, const char *expected)
{
	char *encoded = ce_japanese_encode(charset, text);

	CHECK(encoded && !strcmp(encoded, expected));
	free(encoded);
}

/* Every pair that is a character comes back as the same character. */
static void check_all(enum ce_japanese charset, int least)
{
	int first, second, count = 0;

	for (first = 0x80; first < 0x100; ++first) {
		for (second = 0x40; second < 0x100; ++second) {
			char pair[3] = { (char)first, (char)second, 0 };
			unsigned int length;
			char *text = ce_japanese_decode(charset, pair, 2, &length);
			char *back;

			CHECK(text);
			if (!strstr(text, "\xef\xbf\xbd")) {
				back = ce_japanese_encode(charset, text);
				CHECK(back && strlen(back) <= 2);
				check_decode(charset, back, text);
				free(back);
				++count;
			}
			free(text);
		}
	}
	CHECK(count > least);
}

static struct ce_page *render(const char *header, const char *body)
{
	char *url = stracpy("http://a.example/dir/page");
	char *head = header ? stracpy(header) : NULL;
	char *source = stracpy(body);
	struct ce_page *page = ce_render_page(url, head, source, strlen(body), 40, 20, 0, 0, NULL);

	free(source);
	free(head);
	free(url);
	CHECK(page);
	return page;
}

static void check_text(const char *header, const char *body)
{
	static const unicode_val_T japanese[] = { 0x65e5, UCS_NO_CHAR, 0x672c, UCS_NO_CHAR, 0x8a9e, UCS_NO_CHAR };
	struct ce_page *page = render(header, body);
	const struct screen_char *cells;
	unsigned int length;
	int row, found = -1;

	for (row = 0; row < ce_page_height(page) && found < 0; ++row) {
		cells = ce_page_row(page, row, &length);
		for (found = 0; found < (int)length && cells[found].data != japanese[0]; ++found)
			;
		if (found == (int)length)
			found = -1;
	}
	CHECK(found >= 0 && found + 6 <= (int)length);
	for (row = 0; row < 6; ++row)
		CHECK(cells[found + row].data == japanese[row]);
	ce_close_page(page);
}

#define SJIS "\x93\xfa\x96\x7b\x8c\xea"
#define EUC "\xc6\xfc\xcb\xdc\xb8\xec"

static void test_pages(void)
{
	static const char *const names[] = {
		"shift_jis", "Shift-JIS", "sjis", "x-sjis", "windows-31j", "cp932", "MS_Kanji"
	};
	static const char plain[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
	static const char latin[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=iso-8859-1\r\n\r\n";
	char text[400], made[CE_CHARSET_TAG_SIZE];
	unsigned int index, offset;
	struct ce_page *page;

	for (index = 0; index < sizeof_array(names); ++index) {
		sprintf(text, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=%s\r\n\r\n", names[index]);
		check_text(text, "<p>" SJIS);
		check_text(text, "<meta charset=utf-8><p>" SJIS);
		/* The saved copy has the header's charset. */
		offset = ce_charset_tag(text, "<title>" SJIS "</title><p>" SJIS,
					strlen("<title>" SJIS "</title><p>" SJIS), made);
		CHECK(!offset && *made);
		strcat(made, "<title>" SJIS "</title><p>" SJIS);
		check_text(NULL, made);
		sprintf(text, "<title>" SJIS "</title><meta http-equiv=Content-Type content='text/html; charset=%s'><p>"
			SJIS, names[index]);
		check_text(NULL, text);
		check_text(plain, text);
		ce_charset_tag((char *)plain, text, strlen(text), made);
		CHECK(!*made);
	}
	check_text(NULL, "<meta charset=shift_jis><p>" SJIS);
	check_text(NULL, "<meta charset=euc-jp><p>" EUC);
	check_text("HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=Shift_JIS\r\n\r\n", SJIS);
	page = render(NULL, "<meta charset=sjis><title>" SJIS "</title><p>x");
	CHECK(!strcmp(ce_page_title(page), "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"));
	ce_close_page(page);

	/* The header wins. */
	page = render(latin, "<meta charset=shift_jis><p>\xe9");
	CHECK(ce_page_row(page, ce_page_height(page) - 1, &index) &&
	      ce_page_row(page, ce_page_height(page) - 1, &index)[index - 1].data == 0xe9);
	ce_close_page(page);
}

static const struct el_form_control *control(const struct ce_page *page, const char *name)
{
	int link;

	for (link = 0; link < ce_page_link_count(page); ++link) {
		const struct el_form_control *item = ce_page_form_control(page, link);

		if (item && item->name && !strcmp(item->name, name))
			return item;
	}
	CHECK(0);
	return NULL;
}

static void check_form(const char *body, const char *url, const char *sent)
{
	struct ce_page *page = render(NULL, body);
	struct ce_form_submission result;

	CHECK(ce_page_form_set_text(page, control(page, "b"), "\xe8\xa1\xa8\xe2\x82\xac"));
	CHECK(ce_page_form_submit(page, control(page, "go"), &result));
	if (url)
		CHECK(!strcmp(result.url, url));
	if (sent)
		CHECK(strstr(result.body, sent));
	ce_form_submission_free(&result);
	ce_close_page(page);
}

static void test_forms(void)
{
	/* The second byte of U+8868 is a backslash. The euro isn't in the set. */
	check_form("<meta charset=shift_jis><form action=/s><input type=hidden name='\x95\x5c' value='" SJIS "'>"
		   "<input name=b><input type=submit name=go value=Go></form>",
		   "http://a.example/s?%95%5C=%93%FA%96%7B%8C%EA&b=%95%5C%26%238364%3B&go=Go", NULL);
	check_form("<meta charset=euc-jp><form action=/s><input type=hidden name=a value='" EUC "'>"
		   "<input name=b><input type=submit name=go value=Go></form>",
		   "http://a.example/s?a=%C6%FC%CB%DC%B8%EC&b=%C9%BD%26%238364%3B&go=Go", NULL);
	check_form("<meta charset=shift_jis><form method=post action=/s enctype=multipart/form-data>"
		   "<input type=hidden name='\x95\x5c' value='\x95\x5c'><input name=b>"
		   "<input type=submit name=go value=Go></form>",
		   NULL, "name=\"\x95\x5c\"\r\n\r\n\x95\x5c\r\n");
}

static void test_upload(void)
{
	struct ce_page *page = render(NULL, "<meta charset=shift_jis><form method=post action=/s "
				      "enctype=multipart/form-data><input type=file name=b>"
				      "<input type=submit name=go value=Go></form>");
	struct ce_form_submission result;

	CHECK(ce_page_form_set_text(page, control(page, "b"), "\\docs\\\xe8\xa1\xa8.txt"));
	CHECK(ce_page_form_submit(page, control(page, "go"), &result));
	CHECK(strstr(result.body, "name=\"b\"; filename=\"\x95\x5c.txt\"\r\n"));
	CHECK(strstr(result.body, "\r\n\r\nbytes\r\n"));
	ce_form_submission_free(&result);
	ce_close_page(page);
}

static void check_address(enum ce_japanese charset, const char *address, const char *expected)
{
	char *changed = ce_japanese_address(charset, address);

	CHECK(expected ? changed && !strcmp(changed, expected) : !changed);
	mem_free_if(changed);
}

static void test_addresses(void)
{
	check_address(CE_SHIFT_JIS, "http://t/s?q=\xe6\x97\xa5\xe6\x9c\xac&n=1#\xe6\x97\xa5",
		      "http://t/s?q=%93%FA%96%7B&n=1#\xe6\x97\xa5");
	check_address(CE_EUC_JP, "http://t/\xe6\x97\xa5?a=\xe6\x97\xa5", "http://t/\xe6\x97\xa5?a=%C6%FC");
	/* The second byte of this one is a backslash. */
	check_address(CE_SHIFT_JIS, "/?\xe8\xa1\xa8", "/?%95%5C");
	check_address(CE_SHIFT_JIS, "/?\xc3\xa9", "/?%26%23%32%33%33%3B");
	check_address(CE_SHIFT_JIS, "http://t/\xe6\x97\xa5#?\xe6\x97\xa5", NULL);
	check_address(CE_SHIFT_JIS, "http://t/s?q=%93%FA", NULL);
	check_address(CE_SHIFT_JIS, "", NULL);
}

static void test_links(void)
{
	struct ce_page *page = render(NULL, "<meta charset=shift_jis><a href='http://t.example/s?q=\x93\xfa\x96\x7b'>x</a> "
					    "<a href='http://t.example/p?q=1'>y</a>");

	CHECK(ce_page_link_count(page) == 2 &&
	      !strcmp(ce_page_link(page, 0), "http://t.example/s?q=%93%FA%96%7B") &&
	      !strcmp(ce_page_link(page, 1), "http://t.example/p?q=1"));
	ce_close_page(page);
	page = render(NULL, "<meta charset=utf-8><a href='http://t.example/s?q=\xe6\x97\xa5'>x</a>");
	CHECK(!strcmp(ce_page_link(page, 0), "http://t.example/s?q=\xe6\x97\xa5"));
	ce_close_page(page);
}

int main(void)
{
	check_decode(CE_SHIFT_JIS, "", "");
	check_decode(CE_SHIFT_JIS, "a\\~" SJIS "b", "a\\~\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e" "b");
	/* Half-width katakana, a circled digit and an IBM kanji. */
	check_decode(CE_SHIFT_JIS, "\xb1\xdf\x87\x40\xfa\x5c", "\xef\xbd\xb1\xef\xbe\x9f\xe2\x91\xa0\xe7\xba\x8a");
	/* Bad and cut-off bytes. The tag after one stays. */
	check_decode(CE_SHIFT_JIS, "\x80\xa0\xff", "\xef\xbf\xbd\xef\xbf\xbd\xef\xbf\xbd");
	check_decode(CE_SHIFT_JIS, "\x93<b>", "\xef\xbf\xbd<b>");
	check_decode(CE_SHIFT_JIS, "\x85\x40", "\xef\xbf\xbd@");
	check_decode(CE_SHIFT_JIS, "x\x93", "x\xef\xbf\xbd");
	check_decode(CE_EUC_JP, EUC "\x8e\xb1x", "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xef\xbd\xb1x");
	check_decode(CE_EUC_JP, "\x8f\xb0\xa1x\xc6<\x8e", "\xef\xbf\xbdx\xef\xbf\xbd<\xef\xbf\xbd");
	check_encode(CE_SHIFT_JIS, "\xe6\x97\xa5\xef\xbd\xb1\xe2\x91\xa0\xe7\xba\x8a", "\x93\xfa\xb1\x87\x40\xfa\x5c");
	check_encode(CE_EUC_JP, "\xe6\x97\xa5\xef\xbd\xb1", "\xc6\xfc\x8e\xb1");
	check_encode(CE_SHIFT_JIS, "\xc3\xa9\xf0\x9f\x98\x80", "&#233;&#128512;");
	check_all(CE_SHIFT_JIS, 9000);
	check_all(CE_EUC_JP, 7000);
	test_addresses();
	test_links();
	test_pages();
	test_forms();
	test_upload();
	return PASSED();
}
