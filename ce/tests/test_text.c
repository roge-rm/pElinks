#include <windows.h>

#include "browser_text.h"
#include "library.h"
#include "test.h"

static char url[CE_LIBRARY_URL_SIZE];

static int typed(const WCHAR *text, const char *address)
{
	return ce_typed_url(text, url) == CE_TYPED_OK && !strcmp(url, address);
}

static int shortened(const char *text, size_t capacity, size_t limit, const char *expected)
{
	char out[64];

	memset(out, '#', sizeof(out));
	ce_shorten_text(text, out, capacity, limit);
	return !strcmp(out, expected) && strlen(out) < capacity && out[capacity] == '#';
}

int main(void)
{
	static WCHAR text[CE_LIBRARY_URL_SIZE + 1];
	WCHAR path[MAX_PATH];
	int index;

	CHECK(typed(L"example.com", "http://example.com"));
	CHECK(typed(L"localhost:8080/a", "http://localhost:8080/a"));
	CHECK(typed(L"https://example.com/", "https://example.com/"));
	CHECK(typed(L"gemini://example.com/", "gemini://example.com/"));
	/* An address inside the path or the query isn't the scheme. */
	CHECK(typed(L"example.com/?u=http://b.example/", "http://example.com/?u=http://b.example/"));
	CHECK(typed(L"web.example/web/2001/http://b.example/", "http://web.example/web/2001/http://b.example/"));
	CHECK(typed(L"example.com?u=http://b.example/", "http://example.com?u=http://b.example/"));
	CHECK(typed(L"example.com#http://b.example/", "http://example.com#http://b.example/"));
	CHECK(typed(L"\\My Documents\\a#1.htm", "file:///My%20Documents/a%231.htm"));
	CHECK(ce_file_path(url, path) && !memcmp(path, L"\\My Documents\\a#1.htm", 22 * sizeof(WCHAR)));
	CHECK(typed(L"/a.htm", "file:///a.htm"));

	for (index = 0; index < CE_LIBRARY_URL_SIZE - 8; ++index)
		text[index] = 'a';
	CHECK(ce_typed_url(text, url) == CE_TYPED_OK && strlen(url) == CE_LIBRARY_URL_SIZE - 1);
	text[index] = 'a';
	CHECK(ce_typed_url(text, url) == CE_TYPED_TOO_LONG);
	text[0] = '\\';
	CHECK(ce_typed_url(text, url) == CE_TYPED_BAD_PATH);

	CHECK(!ce_file_path("file://server/a", path) && !ce_file_path("file:///a%00b", path));
	CHECK(!ce_file_path("file:///a%2", path) && !ce_file_path("http://a/", path));

	CHECK(ce_url_supported("HTTP://a/") && ce_url_supported("https://a/") && ce_url_supported("gopher://a/"));
	CHECK(ce_url_supported("gemini://a/") && ce_url_supported("file:///a"));
	CHECK(!ce_url_supported("mailto:a@b.example") && !ce_url_supported("ftp://a/") &&
	      !ce_url_supported("javascript:x") && !ce_url_supported(""));

	CHECK(shortened("", 8, 8, "") && shortened("1234567", 8, 8, "1234567"));
	CHECK(shortened("12345678", 8, 8, "1234..."));
	CHECK(shortened("123 5678", 8, 8, "123..."));
	/* Never part of a character. */
	CHECK(shortened("123\xc3\xa9" "56789", 8, 20, "123..."));
	CHECK(shortened("12\xc3\xa9" "56789", 8, 20, "12\xc3\xa9..."));
	CHECK(shortened("1\xe2\x82\xac\xe2\x82\xac\xe2\x82\xac", 9, 20, "1\xe2\x82\xac..."));
	/* A character outside the BMP takes two UTF-16 units. */
	CHECK(shortened("\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80", 40, 7, "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"));
	CHECK(shortened("\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80", 40, 6, "\xf0\x9f\x98\x80..."));
	return PASSED();
}
