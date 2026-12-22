#include "local.h"
#include "xbel.h"

#define XML_DEPTH_LIMIT 24
#define XBEL_LIMIT 32768UL

/* Bounded XBEL parsing from the Windows CE browser. */
struct xml_name {
	const char *start;
	UInt16 length;
};

struct xml_value {
	char *text;
	UInt16 capacity;
	UInt16 length;
	int truncated;
	Boolean title;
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
	return StrLen(value) == name->length && !MemCmp(name->start, value, name->length);
}

static const Char *span_find(const Char *start, const Char *end, Char needle)
{
	for (; start < end; ++start)
		if (*start == needle)
			return start;
	return NULL;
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
	const char *semicolon = span_find(p, end, ';');
	unsigned int index;

	if (!semicolon || semicolon == p)
		return 0;
	*next = semicolon + 1;
	if (*p != '#') {
		for (index = 0; index < sizeof(entities) / sizeof(entities[0]); ++index) {
			if (StrLen(entities[index].name) == (UInt16)(semicolon - p) &&
			    !MemCmp(entities[index].name, p, semicolon - p)) {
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

static int read_utf8(const char **next, const char *end, unsigned long *value)
{
	const char *p = *next;
	unsigned char first = (unsigned char)*p++;
	UInt16 extra, i;
	unsigned long min;

	if (first < 0x80) {
		*value = first;
		*next = p;
		return 1;
	}
	if (first >= 0xc2 && first <= 0xdf) {
		*value = first & 0x1f;
		extra = 1;
		min = 0x80;
	} else if (first >= 0xe0 && first <= 0xef) {
		*value = first & 0x0f;
		extra = 2;
		min = 0x800;
	} else if (first >= 0xf0 && first <= 0xf4) {
		*value = first & 7;
		extra = 3;
		min = 0x10000;
	} else {
		return 0;
	}
	if (end - p < extra)
		return 0;
	for (i = 0; i < extra; ++i) {
		unsigned char ch = (unsigned char)*p++;

		if ((ch & 0xc0) != 0x80)
			return 0;
		*value = (*value << 6) | (ch & 0x3f);
	}
	if (*value < min || *value > 0x10ffffUL || (*value >= 0xd800 && *value <= 0xdfff))
		return 0;
	*next = p;
	return 1;
}

static UInt16 write_utf8(unsigned long code, Char out[4])
{
	if (code < 0x80) {
		out[0] = code;
		return 1;
	}
	if (code < 0x800) {
		out[0] = 0xc0 | (code >> 6);
		out[1] = 0x80 | (code & 0x3f);
		return 2;
	}
	if (code < 0x10000) {
		out[0] = 0xe0 | (code >> 12);
		out[1] = 0x80 | ((code >> 6) & 0x3f);
		out[2] = 0x80 | (code & 0x3f);
		return 3;
	}
	out[0] = 0xf0 | (code >> 18);
	out[1] = 0x80 | ((code >> 12) & 0x3f);
	out[2] = 0x80 | ((code >> 6) & 0x3f);
	out[3] = 0x80 | (code & 0x3f);
	return 4;
}

static Char title_glyph(unsigned long value)
{
	switch (value) {
	case '\t': case '\r': case '\n': return ' ';
	case 0x2013: case 0x2014: return '-';
	case 0x2018: case 0x2019: return '\'';
	case 0x201c: case 0x201d: return '"';
	case 0x2022: return '*';
	case 0x2026: return (Char)0x85;
	default: return value >= 32 && value <= 255 && value != 127 ? (Char)value : '?';
	}
}

static const Char hex_digits[] = "0123456789ABCDEF";

static void append_value(struct xml_value *out, unsigned long value)
{
	Char encoded[12], utf8[4];
	UInt16 size = 1, i;

	if (!out || out->truncated)
		return;
	if (out->title) {
		encoded[0] = title_glyph(value);
	} else if (value > 0x7f) {
		UInt16 bytes = write_utf8(value, utf8);

		size = bytes * 3;
		for (i = 0; i < bytes; ++i) {
			encoded[i * 3] = '%';
			encoded[i * 3 + 1] = hex_digits[(UInt8)utf8[i] >> 4];
			encoded[i * 3 + 2] = hex_digits[(UInt8)utf8[i] & 15];
		}
	} else {
		encoded[0] = (Char)value;
	}
	if (size >= out->capacity - out->length) {
		out->truncated = 1;
		return;
	}
	MemMove(out->text + out->length, encoded, size);
	out->length += size;
	out->text[out->length] = 0;
}

static int read_value(const char *p, const char *end, struct xml_value *out, int cdata)
{
	while (p < end) {
		unsigned long value;

		if (!cdata && *p == '&') {
			++p;
			if (!read_entity(&p, end, &value))
				return 0;
		} else if (!read_utf8(&p, end, &value) ||
			   (value < 32 && !space((char)value)) || value == 0xfffe || value == 0xffff) {
			return 0;
		}
		append_value(out, value);
	}
	return 1;
}

static int read_attributes(const char **next, struct xml_value *url, int *empty)
{
	const char *p = *next;
	int seen_url = 0;

	while (*p && *p != '>' && StrNCompare(p, "/>", 2)) {
		struct xml_name attribute;
		const char *end;
		char quote;
		int href;

		if (!space(*p))
			return 0;
		p = xml_skip_space(p);
		if (*p == '>' || !StrNCompare(p, "/>", 2))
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
		end = StrChr(p, quote);
		href = url && name_is(&attribute, "href");
		if (!end || span_find(p, end, '<') || (href && seen_url) ||
		    !read_value(p, end, href ? url : NULL, 0))
			return 0;
		seen_url |= href;
		p = end + 1;
	}
	*empty = !StrNCompare(p, "/>", 2);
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

struct import_batch {
	struct palm_bookmark *entries;
	UInt16 count;
	UInt16 capacity;
	UInt16 skipped;
};

static Boolean valid_url(const Char *url)
{
	const UInt8 *scan = (const UInt8 *)url;
	const Char *destination;

	if (!StrNCaselessCompare(url, "http://", 7))
		destination = url + 7;
	else if (!StrNCaselessCompare(url, "https://", 8) || !StrNCaselessCompare(url, "file:///", 8))
		destination = url + 8;
	else if (!StrNCaselessCompare(url, "gopher://", 9) || !StrNCaselessCompare(url, "gemini://", 9))
		destination = url + 9;
	else
		return false;
	if (!*destination || *destination == '/' || *destination == '#' || *destination == '?')
		return false;
	for (; *scan; ++scan)
		if (*scan <= ' ' || *scan == 127 || *scan == '\\')
			return false;
	return true;
}

static void import_bookmark(struct import_batch *batch, const struct xml_value *url,
			    const struct xml_value *title)
{
	UInt16 index;
	struct palm_bookmark *record;

	for (index = 0; index < batch->count; ++index)
		if (!url->truncated && !StrCompare(batch->entries[index].url, url->text))
			return;
	if (url->truncated || !valid_url(url->text) || batch->count >= batch->capacity) {
		++batch->skipped;
		return;
	}
	record = &batch->entries[batch->count++];
	StrCopy(record->url, url->text);
	StrCopy(record->title, title->text);
}

static int parse_xbel(const char *p, struct import_batch *batch)
{
	struct xml_name nesting[XML_DEPTH_LIMIT];
	char url_text[PALM_URL_CAPACITY], title_text[PALM_BOOKMARK_TITLE_SIZE];
	struct xml_value url = { url_text, sizeof(url_text), 0, 0, false };
	struct xml_value title = { title_text, sizeof(title_text), 0, 0, true };
	int depth = 0, bookmark = 0, title_depth = 0;
	int root_seen = 0, doctype_seen = 0;

	if (!StrNCompare(p, "\xef\xbb\xbf", 3))
		p += 3;
	while (*p) {
		const char *end;
		struct xml_name name;
		int empty;
		int opening_bookmark;

		if (*p != '<') {
			end = StrChr(p, '<');
			if (!end)
				end = p + StrLen(p);
			if ((!depth && xml_skip_space(p) != end) ||
			    (depth && !read_value(p, end, title_depth == depth ? &title : NULL, 0)))
				return 0;
			p = end;
			continue;
		}
		if (!StrNCompare(p, "<!--", 4) || !StrNCompare(p, "<?", 2)) {
			int comment = p[1] == '!';
			end = StrStr(p + (comment ? 4 : 2), comment ? "-->" : "?>");
			if (!end)
				return 0;
			p = end + (comment ? 3 : 2);
			continue;
		}
		if (!StrNCompare(p, "<!DOCTYPE", 9)) {
			if (root_seen || doctype_seen)
				return 0;
			p = skip_doctype(p + 9);
			if (!p)
				return 0;
			doctype_seen = 1;
			continue;
		}
		if (!StrNCompare(p, "<![CDATA[", 9)) {
			end = StrStr(p + 9, "]]>");
			if (!depth || !end ||
			    !read_value(p + 9, end, title_depth == depth ? &title : NULL, 1))
				return 0;
			p = end + 3;
			continue;
		}
		if (p[1] == '/') {
			p += 2;
			if (!depth || !read_name(&p, &name) || name.length != nesting[depth - 1].length ||
			    MemCmp(name.start, nesting[depth - 1].start, name.length))
				return 0;
			p = xml_skip_space(p);
			if (*p++ != '>')
				return 0;
			if (title_depth == depth)
				title_depth = 0;
			if (bookmark == depth) {
				import_bookmark(batch, &url, &title);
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
				import_bookmark(batch, &url, &title);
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


Boolean palm_xbel_import(const Char *path, struct palm_bookmark *entries, UInt16 capacity,
			 UInt16 *count, UInt16 *added, UInt16 *skipped, const Char **error)
{
	struct import_batch batch;
	Char *data;
	UInt16 size, original = *count;
	Boolean valid;

	*added = *skipped = 0;
	if (capacity == 0 || original > capacity || capacity > 64) {
		*error = "Invalid bookmark list.";
		return false;
	}
	batch.entries = MemPtrNew((UInt32)capacity * sizeof(*entries));
	if (!batch.entries) {
		*error = "Not enough memory.";
		return false;
	}
	if (!palm_local_read_xbel(path, &data, &size, error)) {
		MemPtrFree(batch.entries);
		return false;
	}
	MemMove(batch.entries, entries, (UInt32)original * sizeof(*entries));
	batch.count = original;
	batch.capacity = capacity;
	batch.skipped = 0;
	valid = !span_find(data, data + size, '\0') && parse_xbel(data, &batch);
	MemPtrFree(data);
	if (valid) {
		*added = batch.count - original;
		*skipped = batch.skipped;
		MemMove(entries + original, batch.entries + original, (UInt32)*added * sizeof(*entries));
		*count = batch.count;
	} else {
		*error = "Invalid XBEL document.";
	}
	MemPtrFree(batch.entries);
	return valid;
}

static const Char *xml_escape(UInt8 value)
{
	switch (value) {
	case '&': return "&amp;";
	case '<': return "&lt;";
	case '>': return "&gt;";
	case '"': return "&quot;";
	case '\r': return "&#13;";
	case '\n': return "&#10;";
	case '\t': return "&#9;";
	default: return NULL;
	}
}

static UInt16 escaped_byte(Char *out, UInt8 value, Boolean title)
{
	const Char *escape = xml_escape(value);
	UInt16 size;

	if (escape) {
		size = StrLen(escape);
		if (out)
			MemMove(out, escape, size);
		return size;
	}
	if (value < 32 || value == 127)
		return 0;
	if (value >= 128) {
		if (title) {
			Char utf8[4];

			size = write_utf8(value == 0x85 ? 0x2026 : value, utf8);
			if (out)
				MemMove(out, utf8, size);
			return size;
		}
		if (out) {
			out[0] = '%';
			out[1] = hex_digits[value >> 4];
			out[2] = hex_digits[value & 15];
		}
		return 3;
	}
	if (out)
		*out = (Char)value;
	return 1;
}

static UInt32 escape_text(Char *out, const Char *text, Boolean title)
{
	UInt32 size = 0;

	for (; *text; ++text)
		size += escaped_byte(out ? out + size : NULL, (UInt8)*text, title);
	return size;
}

Boolean palm_xbel_export(const Char *path, const struct palm_bookmark *entries, UInt16 count,
			 const Char **error)
{
	static const Char start[] = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<xbel version=\"1.0\">\n";
	static const Char finish[] = "</xbel>\n";
	static const Char href[] = "  <bookmark href=\"";
	static const Char title[] = "\"><title>";
	static const Char close[] = "</title></bookmark>\n";
	UInt32 size = sizeof(start) - 1 + sizeof(finish) - 1;
	UInt16 index;
	Char *out, *data;
	Boolean saved;

	for (index = 0; index < count; ++index)
		size += sizeof(href) - 1 + sizeof(title) - 1 + sizeof(close) - 1 +
			escape_text(NULL, entries[index].url, false) + escape_text(NULL, entries[index].title, true);
	if (size > XBEL_LIMIT) {
		*error = "The bookmark file is too large.";
		return false;
	}
	data = MemPtrNew(size);
	if (!data) {
		*error = "Not enough memory.";
		return false;
	}
	MemMove(data, start, sizeof(start) - 1);
	out = data + sizeof(start) - 1;
	for (index = 0; index < count; ++index) {
		MemMove(out, href, sizeof(href) - 1);
		out += sizeof(href) - 1;
		out += escape_text(out, entries[index].url, false);
		MemMove(out, title, sizeof(title) - 1);
		out += sizeof(title) - 1;
		out += escape_text(out, entries[index].title, true);
		MemMove(out, close, sizeof(close) - 1);
		out += sizeof(close) - 1;
	}
	MemMove(out, finish, sizeof(finish) - 1);
	saved = palm_local_write(path, data, (UInt16)size, error);
	MemPtrFree(data);
	return saved;
}
