#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "intl/charsets.h"
#include "util/string.h"

#include "browser_save.h"
#include "browser_xbel.h"
#include "library.h"
#include "utf.h"

#define XBEL_LIMIT (256 * 1024)
#define XML_DEPTH_LIMIT 24

static const WCHAR xbel_filter[] = L"XBEL files\0*.xbel;*.xml\0All files\0*.*\0";
static const WCHAR import_title[] = L"Import Bookmarks";
static const WCHAR export_title[] = L"Export Bookmarks";

struct xml_name {
	const char *start;
	size_t length;
};

struct xml_value {
	char *text;
	size_t capacity;
	size_t length;
	int truncated;
};

static int space(char value)
{
	return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

static const char *xml_skip_space(const char *p)
{
	while (space(*p))
		++p;
	return p;
}

static int name_char(unsigned char ch)
{
	return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
		ch == '_' || ch == ':' || ch >= 128;
}

static int read_name(const char **next, struct xml_name *name)
{
	const char *p = *next;

	if (!name_char(*p))
		return 0;
	name->start = p++;
	while (name_char(*p) || (*p >= '0' && *p <= '9') || *p == '.' || *p == '-')
		++p;
	name->length = p - name->start;
	*next = p;
	return 1;
}

static int name_is(const struct xml_name *name, const char *value)
{
	return strlen(value) == name->length && !memcmp(name->start, value, name->length);
}

static int read_entity(const char **next, const char *end, unsigned long *value)
{
	static const struct {
		const char *name;
		unsigned long value;
	} entities[] = {
		{ "amp", '&' }, { "apos", '\'' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }
	};
	const char *p = *next;
	const char *semicolon = memchr(p, ';', end - p);
	unsigned int index;

	if (!semicolon || semicolon == p)
		return 0;
	*next = semicolon + 1;
	if (*p != '#') {
		for (index = 0; index < sizeof(entities) / sizeof(entities[0]); ++index) {
			if (strlen(entities[index].name) == (size_t)(semicolon - p) &&
			    !memcmp(entities[index].name, p, semicolon - p)) {
				*value = entities[index].value;
				return 1;
			}
		}
		return 0;
	}
	{
		int base = 10;

		++p;
		if (*p == 'x') {
			base = 16;
			++p;
		}
		if (p == semicolon)
			return 0;
		*value = 0;
		for (; p < semicolon; ++p) {
			int digit;

			if (*p >= '0' && *p <= '9')
				digit = *p - '0';
			else if (*p >= 'a' && *p <= 'f')
				digit = *p - 'a' + 10;
			else if (*p >= 'A' && *p <= 'F')
				digit = *p - 'A' + 10;
			else
				return 0;
			if (digit >= base || *value > (0x10ffffUL - digit) / base)
				return 0;
			*value = *value * base + digit;
		}
	}
	return (*value == 9 || *value == 10 || *value == 13 ||
		(*value >= 32 && *value != 0xfffe && *value != 0xffff &&
		 (*value < 0xd800 || *value > 0xdfff)));
}

static void append_value(struct xml_value *out, unsigned long value, int entity)
{
	char byte = (char)value;
	const char *encoded;
	size_t size;

	if (!out || out->truncated)
		return;
	encoded = entity && value >= 0x80 ? encode_utf8(value) : &byte;
	size = encoded == &byte ? 1 : strlen(encoded);
	if (size >= out->capacity - out->length) {
		out->truncated = 1;
		/* Drop the start of a character whose last bytes do not fit. */
		if (!entity && (value & 0xc0) == 0x80) {
			while (out->length && (out->text[out->length - 1] & 0xc0) == 0x80)
				--out->length;
			if (out->length && (unsigned char)out->text[out->length - 1] >= 0xc0)
				--out->length;
			out->text[out->length] = 0;
		}
		return;
	}
	memcpy(out->text + out->length, encoded, size);
	out->length += size;
	out->text[out->length] = 0;
}

static int read_value(const char *p, const char *end, struct xml_value *out, int cdata)
{
	while (p < end) {
		unsigned long value = (unsigned char)*p++;
		int entity = !cdata && value == '&';

		if (entity) {
			if (!read_entity(&p, end, &value))
				return 0;
		} else if (value < 32 && !space((char)value)) {
			return 0;
		}
		append_value(out, value, entity);
	}
	return 1;
}

static int read_attributes(const char **next, struct xml_value *url, int *empty)
{
	const char *p = *next;
	int seen_url = 0;

	while (*p && *p != '>' && strncmp(p, "/>", 2)) {
		struct xml_name attribute;
		const char *end;
		char quote;
		int href;

		if (!space(*p))
			return 0;
		p = xml_skip_space(p);
		if (*p == '>' || !strncmp(p, "/>", 2))
			break;
		if (!read_name(&p, &attribute))
			return 0;
		p = xml_skip_space(p);
		if (*p != '=')
			return 0;
		p = xml_skip_space(p + 1);
		quote = *p++;
		if (quote != '"' && quote != '\'')
			return 0;
		end = strchr(p, quote);
		href = url && name_is(&attribute, "href");
		if (!end || memchr(p, '<', end - p) || (href && seen_url) ||
		    !read_value(p, end, href ? url : NULL, 0))
			return 0;
		seen_url |= href;
		p = end + 1;
	}
	*empty = !strncmp(p, "/>", 2);
	if (*empty)
		++p;
	*next = p + 1;
	return *p == '>';
}

static const char *skip_doctype(const char *p)
{
	struct xml_name name;
	char quote = 0;
	int brackets = 0;

	if (!space(*p))
		return NULL;
	p = xml_skip_space(p);
	if (!read_name(&p, &name) || !name_is(&name, "xbel"))
		return NULL;
	/* Declarations have no effect on entity or file resolution. */
	for (; *p; ++p) {
		if (quote) {
			if (quote == *p)
				quote = 0;
		} else if (*p == '\'' || *p == '"') {
			quote = *p;
		} else if (*p == '[') {
			++brackets;
		} else if (*p == ']') {
			if (!brackets--)
				return NULL;
		} else if (*p == '>' && !brackets) {
			return p + 1;
		}
	}
	return NULL;
}

struct import_stats {
	unsigned int added;
	unsigned int full;
	unsigned int skipped;
};

static int valid_url(const char *url)
{
	return !c_strncasecmp(url, "http://", 7) || !c_strncasecmp(url, "https://", 8) ||
		!c_strncasecmp(url, "gopher://", 9) || !c_strncasecmp(url, "gemini://", 9) ||
		!c_strncasecmp(url, "file:///", 8);
}

static void import_bookmark(struct ce_library_import *batch, struct import_stats *stats,
			    const struct xml_value *url, const struct xml_value *title)
{
	WCHAR checked[CE_LIBRARY_URL_SIZE];
	int result;

	if (url->truncated || !valid_url(url->text) ||
	    !ce_utf8_to_wide(url->text, checked, CE_LIBRARY_URL_SIZE)) {
		++stats->skipped;
		return;
	}
	result = ce_library_import_add(batch, url->text,
		ce_utf8_to_wide(title->text, checked, CE_LIBRARY_URL_SIZE) ? title->text : "");
	if (result == 1)
		++stats->added;
	else if (result < 0)
		++stats->full;
}

static int parse_xbel(const char *p, struct ce_library_import *batch, struct import_stats *stats)
{
	struct xml_name nesting[XML_DEPTH_LIMIT];
	char url_text[CE_LIBRARY_URL_SIZE], title_text[CE_LIBRARY_TITLE_SIZE];
	struct xml_value url = { url_text, sizeof(url_text), 0, 0 };
	struct xml_value title = { title_text, sizeof(title_text), 0, 0 };
	int depth = 0, bookmark = 0, title_depth = 0;
	int root_seen = 0, doctype_seen = 0;

	if (!strncmp(p, "\xef\xbb\xbf", 3))
		p += 3;
	while (*p) {
		const char *end;
		struct xml_name name;
		int empty;
		int opening_bookmark;

		if (*p != '<') {
			end = strchr(p, '<');
			if (!end)
				end = p + strlen(p);
			if ((!depth && xml_skip_space(p) != end) ||
			    (depth && !read_value(p, end, title_depth == depth ? &title : NULL, 0)))
				return 0;
			p = end;
			continue;
		}
		if (!strncmp(p, "<!--", 4) || !strncmp(p, "<?", 2)) {
			int comment = p[1] == '!';
			end = strstr(p + (comment ? 4 : 2), comment ? "-->" : "?>");
			if (!end)
				return 0;
			p = end + (comment ? 3 : 2);
			continue;
		}
		if (!strncmp(p, "<!DOCTYPE", 9)) {
			if (root_seen || doctype_seen)
				return 0;
			p = skip_doctype(p + 9);
			if (!p)
				return 0;
			doctype_seen = 1;
			continue;
		}
		if (!strncmp(p, "<![CDATA[", 9)) {
			end = strstr(p + 9, "]]>");
			if (!depth || !end ||
			    !read_value(p + 9, end, title_depth == depth ? &title : NULL, 1))
				return 0;
			p = end + 3;
			continue;
		}
		if (p[1] == '/') {
			p += 2;
			if (!depth || !read_name(&p, &name) || name.length != nesting[depth - 1].length ||
			    memcmp(name.start, nesting[depth - 1].start, name.length))
				return 0;
			p = xml_skip_space(p);
			if (*p++ != '>')
				return 0;
			if (title_depth == depth)
				title_depth = 0;
			if (bookmark == depth) {
				import_bookmark(batch, stats, &url, &title);
				bookmark = 0;
			}
			--depth;
			continue;
		}
		++p;
		if (!read_name(&p, &name) || depth == XML_DEPTH_LIMIT)
			return 0;
		if (!depth) {
			if (root_seen || !name_is(&name, "xbel"))
				return 0;
			root_seen = 1;
		}
		opening_bookmark = !bookmark && depth &&
			(name_is(&nesting[depth - 1], "xbel") || name_is(&nesting[depth - 1], "folder")) &&
			name_is(&name, "bookmark");
		if (opening_bookmark) {
			url.length = title.length = 0;
			url.truncated = title.truncated = 0;
			url.text[0] = title.text[0] = 0;
		}
		if (!read_attributes(&p, opening_bookmark ? &url : NULL, &empty))
			return 0;
		if (empty) {
			if (opening_bookmark)
				import_bookmark(batch, stats, &url, &title);
			continue;
		}
		nesting[depth++] = name;
		if (opening_bookmark)
			bookmark = depth;
		if (bookmark && depth == bookmark + 1 && name_is(&name, "title"))
			title_depth = depth;
	}
	return root_seen && !depth;
}

static char *read_xbel(const WCHAR *path)
{
	HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
				 FILE_ATTRIBUTE_NORMAL, NULL);
	char *data = NULL;
	DWORD length, read;

	if (file == INVALID_HANDLE_VALUE)
		return NULL;
	length = GetFileSize(file, NULL);
	if (length <= XBEL_LIMIT)
		data = malloc(length + 1);
	if (data) {
		if (!ReadFile(file, data, length, &read, NULL) || read != length ||
		    memchr(data, 0, length)) {
			free(data);
			data = NULL;
		} else {
			data[length] = 0;
		}
	}
	CloseHandle(file);
	return data;
}

void ce_browser_xbel_import(HWND owner, struct ce_library *library)
{
	WCHAR path[MAX_PATH], message[144];
	struct ce_library_import *batch;
	struct import_stats stats = { 0 };
	char *data;
	int valid, saved;

	if (!ce_browser_open_file(owner, import_title, xbel_filter, path))
		return;
	data = read_xbel(path);
	if (!data) {
		MessageBox(owner, L"Could not read the XBEL file (256 KiB limit).", import_title, MB_OK);
		return;
	}
	batch = ce_library_import_begin(library);
	valid = batch && parse_xbel(data, batch, &stats);
	saved = batch && ce_library_import_end(batch, valid);
	free(data);
	if (!batch || !saved) {
		MessageBox(owner, L"Could not save the imported bookmarks.", import_title, MB_OK);
	} else if (!valid) {
		MessageBox(owner, L"The file is not a supported XBEL document.", import_title, MB_OK);
	} else {
		wsprintf(message, L"Added %u. Skipped %u unsupported entries. %u did not fit.",
			 stats.added, stats.skipped, stats.full);
		MessageBox(owner, message, import_title, MB_OK);
	}
}

static char *escape_xml(char *out, const char *text)
{
	for (; *text; ++text) {
		const char *entity = NULL;
		size_t length;

		switch (*text) {
		case '&': entity = "&amp;"; break;
		case '<': entity = "&lt;"; break;
		case '>': entity = "&gt;"; break;
		case '"': entity = "&quot;"; break;
		case '\r': entity = "&#13;"; break;
		case '\n': entity = "&#10;"; break;
		case '\t': entity = "&#9;"; break;
		}
		if (entity) {
			length = strlen(entity);
			memcpy(out, entity, length);
			out += length;
		} else if ((unsigned char)*text >= 32) {
			*out++ = *text;
		}
	}
	return out;
}

void ce_browser_xbel_export(HWND owner, const struct ce_library *library)
{
	static const char start[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<xbel version=\"1.0\">\n";
	static const char finish[] = "</xbel>\n";
	static const char entry[] = "  <bookmark href=\"";
	static const char title[] = "\"><title>";
	static const char close[] = "</title></bookmark>\n";
	unsigned int count = ce_library_count(library), index;
	size_t capacity = sizeof(start) + sizeof(finish) + count * (sizeof(entry) + sizeof(title) +
		sizeof(close) + 6 * (CE_LIBRARY_URL_SIZE + CE_LIBRARY_TITLE_SIZE));
	char *data = malloc(capacity);
	char *out = data;
	int saved = -1;

	if (data) {
		memcpy(out, start, sizeof(start) - 1);
		out += sizeof(start) - 1;
		for (index = 0; index < count; ++index) {
			memcpy(out, entry, sizeof(entry) - 1);
			out = escape_xml(out + sizeof(entry) - 1, ce_library_url(library, index));
			memcpy(out, title, sizeof(title) - 1);
			out = escape_xml(out + sizeof(title) - 1, ce_library_title(library, index));
			memcpy(out, close, sizeof(close) - 1);
			out += sizeof(close) - 1;
		}
		memcpy(out, finish, sizeof(finish) - 1);
		out += sizeof(finish) - 1;
		saved = ce_browser_save_named(owner, export_title, xbel_filter,
					      "bookmarks.xbel", data, out - data);
		free(data);
	}
	if (saved < 0)
		MessageBox(owner, L"Could not export the bookmarks.", export_title, MB_OK);
}
