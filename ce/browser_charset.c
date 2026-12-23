#include <stdlib.h>
#include <string.h>

#include "elinks.h"

#include "document/document.h"
#include "document/html/parser/parse.h"
#include "document/html/parser.h"
#include "document/renderer.h"
#include "intl/charsets.h"
#include "protocol/header.h"
#include "util/snprintf.h"
#include "util/string.h"

#include "browser_charset.h"
#include "compat/stdlib_extra.h"

int ce_charset_is_utf8(const char *text, unsigned int length)
{
	const unsigned char *scan = (const unsigned char *)text;
	const unsigned char *end = scan + length;

	while (scan < end) {
		unsigned char first = *scan++;
		unsigned char low = 0x80, high = 0xbf;
		int left;

		if (first < 0x80)
			continue;
		if (first < 0xc2 || first > 0xf4)
			return 0;
		left = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
		/* The second byte rules out overlong forms, surrogates and values past U+10FFFF. */
		switch (first) {
		case 0xe0: low = 0xa0; break;
		case 0xed: high = 0x9f; break;
		case 0xf0: low = 0x90; break;
		case 0xf4: high = 0x8f; break;
		}
		for (; left && scan < end; --left, ++scan) {
			if (*scan < low || *scan > high)
				return 0;
			low = 0x80;
			high = 0xbf;
		}
	}
	return 1;
}

/* Returns the charset named in a Content-Type value or NULL. */
static char *type_charset(char *type)
{
	char *charset = NULL;

	parse_header_param(type, "charset", &charset, 0);
	return charset;
}

int ce_charset_declared(char *header, char *source, unsigned int length, int text)
{
	struct string head;
	enum cp_status status = CP_STATUS_ASSUMED;
	int utf8 = get_cp_index("UTF-8");
	int declared = -1;

	if (!init_string(&head))
		return -1;
	if (header)
		add_to_string(&head, header);
	if (!text)
		scan_http_equiv(source, source + length, &head, NULL, utf8);
	get_convert_table(head.source, utf8, utf8, &declared, &status, 0);
	done_string(&head);
	return status == CP_STATUS_ASSUMED ? -1 : declared;
}

/* Returns 1 if the page needs a tag to be read in this charset without its header. */
static int needs_tag(char *body, unsigned int length, const char *charset)
{
	int wanted = get_cp_index(charset);
	int declared;

	/* A byte order mark says enough. */
	if (length >= 3 && !memcmp(body, "\xef\xbb\xbf", 3))
		return 0;
	if (length >= 2 && (!memcmp(body, "\xff\xfe", 2) || !memcmp(body, "\xfe\xff", 2)))
		return 0;
	declared = ce_charset_declared(NULL, body, length, 0);
	/* The page's own charset is used if the header's isn't known. */
	return declared < 0 || (wanted >= 0 && declared != wanted);
}

/* After the head tag if there is one, and never ahead of a doctype. */
static unsigned int tag_offset(char *body, unsigned int length)
{
	char *end = body + length;
	char *scan = body;
	char *place = body;

	for (;;) {
		char *name, *next;
		int size;

		while (scan < end && (*scan == ' ' || (*scan >= '\t' && *scan <= '\r')))
			++scan;
		if (scan + 2 > end || *scan != '<')
			break;
		if (scan[1] == '!' || scan[1] == '?') {
			int comment = scan[1] == '!' && scan + 2 < end && scan[2] == '-';

			next = skip_comment(scan, end);
			if (!comment)
				place = next;
			scan = next;
			continue;
		}
		if (parse_element(scan, end, &name, &size, NULL, &next))
			break;
		if (!c_strlcasecmp(name, size, "HEAD", 4)) {
			place = next;
			break;
		}
		if (c_strlcasecmp(name, size, "HTML", 4))
			break;
		scan = place = next;
	}
	return place - body;
}

unsigned int ce_charset_tag(char *header, char *body, unsigned int length,
			    char tag[CE_CHARSET_TAG_SIZE])
{
	static const char allowed[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.:+";
	char *type = header ? parse_header(header, "Content-Type", NULL) : NULL;
	char *charset = NULL;
	unsigned int offset = 0;

	tag[0] = 0;
	if (type && (!c_strncasecmp(type, "text/html", 9) ||
		     !c_strncasecmp(type, "application/xhtml+xml", 21)))
		charset = type_charset(type);
	if (charset && *charset && strlen(charset) < 40 && !charset[strspn(charset, allowed)] &&
	    needs_tag(body, length, charset)) {
		/* The short form would lose to a later tag of this form. */
		snprintf(tag, CE_CHARSET_TAG_SIZE,
			 "<meta http-equiv=\"Content-Type\" content=\"text/html; charset=%s\"/>", charset);
		offset = tag_offset(body, length);
	}
	free(charset);
	free(type);
	return offset;
}
