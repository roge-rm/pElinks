#include <windows.h>
#include <string.h>

#include "elinks.h"
#include "util/string.h"

#include "browser_text.h"
#include "compat/stdlib_extra.h"
#include "library.h"
#include "utf.h"

static int hex_digit(int value)
{
	if (value >= '0' && value <= '9')
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;
	return -1;
}

int ce_file_path(const char *url, WCHAR path[MAX_PATH])
{
	char utf8[CE_LIBRARY_URL_SIZE];
	unsigned int offset = 0;

	/* Accept only local absolute file URIs. */
	if (strncmp(url, "file:///", 8))
		return 0;
	url += 7;
	while (*url && *url != '#' && *url != '?') {
		unsigned char value = *url++;

		if (value == '%') {
			int high = hex_digit((unsigned char)url[0]);
			int low = high >= 0 ? hex_digit((unsigned char)url[1]) : -1;

			if (low < 0)
				return 0;
			value = (unsigned char)((high << 4) | low);
			url += 2;
			if (!value)
				return 0;
		}
		if (offset + 1 >= sizeof(utf8))
			return 0;
		utf8[offset++] = value == '/' ? '\\' : value;
	}
	utf8[offset] = 0;
	return ce_utf8_to_wide(utf8, path, MAX_PATH);
}

int ce_file_url(const WCHAR *path, char *url)
{
	static const char digits[] = "0123456789ABCDEF";
	char utf8[MAX_PATH * 3];
	char *out = url + 7;
	const unsigned char *scan = (const unsigned char *)utf8;

	if (*path != '\\' && *path != '/')
		return 0;
	if (!ce_wide_to_utf8(path, utf8, sizeof(utf8)))
		return 0;
	memcpy(url, "file://", 7);
	while (*scan) {
		unsigned char value = *scan++;

		if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
		    (value >= '0' && value <= '9') || value == '-' || value == '.' ||
		    value == '_' || value == '~' || value == '/' || value == '\\') {
			*out++ = value == '\\' ? '/' : value;
		} else {
			if (out > url + CE_LIBRARY_URL_SIZE - 4)
				return 0;
			*out++ = '%';
			*out++ = digits[value >> 4];
			*out++ = digits[value & 15];
		}
		if (out >= url + CE_LIBRARY_URL_SIZE)
			return 0;
	}
	*out = 0;
	return 1;
}

/* A "://" further on belongs to the path or the query. */
static int has_scheme(const char *url)
{
	const char *end = url + strcspn(url, "/?#");

	return end > url + 1 && end[-1] == ':' && end[0] == '/' && end[1] == '/';
}

enum ce_typed_result ce_typed_url(const WCHAR *typed, char *url)
{
	if (*typed == '\\' || *typed == '/')
		return ce_file_url(typed, url) ? CE_TYPED_OK : CE_TYPED_BAD_PATH;
	if (!ce_wide_to_utf8(typed, url + 7, CE_LIBRARY_URL_SIZE - 7))
		return CE_TYPED_TOO_LONG;
	if (has_scheme(url + 7))
		memmove(url, url + 7, strlen(url + 7) + 1);
	else
		memcpy(url, "http://", 7);
	return CE_TYPED_OK;
}

int ce_url_supported(const char *url)
{
	return !c_strncasecmp(url, "http://", 7) || !c_strncasecmp(url, "https://", 8) ||
		!c_strncasecmp(url, "gopher://", 9) || !c_strncasecmp(url, "gemini://", 9) ||
		!c_strncasecmp(url, "file:", 5);
}

void ce_shorten_text(const char *text, char *out, size_t capacity, size_t limit)
{
	size_t bytes = 0, units = 0;
	/* The longest start that still has room for the dots. */
	size_t kept = 0;

	while (text[bytes]) {
		size_t next = bytes + 1;

		while ((text[next] & 0xc0) == 0x80)
			++next;
		units += (unsigned char)text[bytes] >= 0xf0 ? 2 : 1;
		if (next >= capacity || units >= limit) {
			memcpy(out, text, kept);
			while (kept && out[kept - 1] == ' ')
				--kept;
			memcpy(out + kept, "...", 4);
			return;
		}
		bytes = next;
		if (bytes + 3 < capacity && units + 3 < limit)
			kept = bytes;
	}
	memcpy(out, text, bytes + 1);
}
