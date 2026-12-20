#include <stdlib.h>
#include <string.h>

#include "reader.h"

#define LINE_LIMIT 2048
#define COLUMN_LIMIT 256
#define LINK_LIMIT 96
#define ANCHOR_LIMIT 96
#define STRING_LIMIT 6144
#define TITLE_LIMIT 64
#define TARGET_LIMIT 512
#define PAGE_BUFFER_LIMIT 61440UL
#define HEAP_HEADROOM 8192UL
#define CHUNK_HEADROOM 64UL

struct slice {
	const char *start;
	unsigned int length;
};

struct link {
	unsigned short target;
	unsigned short field;
};

struct anchor {
	unsigned short name;
	unsigned short row;
};

struct palm_page {
	char *text;
	unsigned char *cells;
	unsigned short lines[LINE_LIMIT + 1];
	struct link links[LINK_LIMIT];
	struct anchor anchors[ANCHOR_LIMIT];
	char strings[STRING_LIMIT];
	char title[TITLE_LIMIT];
	unsigned int capacity;
	unsigned int used;
	unsigned int strings_used;
	int line_count;
	int link_count;
	int anchor_count;
	int truncated;
};

struct flow {
	struct palm_page *page;
	const unsigned char *glyph_widths;
	unsigned int pixels;
	unsigned int used_pixels;
	int width;
	int link;
	int space;
	int paragraph;
	int preformatted;
	int form;
	struct slice action;
	char line[COLUMN_LIMIT];
	unsigned char cells[COLUMN_LIMIT];
};

static int space(unsigned char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

static unsigned char fold(unsigned char c)
{
	return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int equal(struct slice value, const char *word)
{
	unsigned int i = 0;

	while (i < value.length && word[i] && fold(value.start[i]) == word[i])
		++i;
	return i == value.length && !word[i];
}

static int digit(unsigned char c, unsigned int base)
{
	int value;

	c = fold(c);
	if (c >= '0' && c <= '9')
		value = c - '0';
	else if (c >= 'a' && c <= 'f')
		value = c - 'a' + 10;
	else
		return -1;
	return (unsigned int)value < base ? value : -1;
}

static unsigned long entity(const char **position, const char *end)
{
	static const struct {
		char name[7];
		unsigned short code;
	} entities[] = {
		{ "amp", '&' }, { "apos", '\'' }, { "gt", '>' }, { "lt", '<' },
		{ "quot", '"' }, { "nbsp", 160 }, { "copy", 169 }, { "reg", 174 },
		{ "mdash", 0x2014 }, { "ndash", 0x2013 }, { "lsquo", 0x2018 },
		{ "rsquo", 0x2019 }, { "ldquo", 0x201c }, { "rdquo", 0x201d },
		{ "hellip", 0x2026 }, { "middot", 183 }, { "times", 215 }
	};
	const char *start = *position + 1;
	const char *stop = start;
	struct slice name;
	unsigned int index;

	while (stop < end && !space(*stop) && *stop != ';' && *stop != '<' &&
	       *stop != '&' && stop - start < 16)
		++stop;
	if (stop == end || *stop != ';')
		return '&';
	name.start = start;
	name.length = stop - start;
	if (start < stop && *start == '#') {
		unsigned long code = 0;
		unsigned int base = 10;

		++start;
		if (start < stop && fold(*start) == 'x') {
			++start;
			base = 16;
		}
		if (start == stop)
			return '&';
		while (start < stop) {
			int value = digit(*start++, base);

			if (value < 0 || code > 0x10ffffUL)
				return '&';
			code = code * base + value;
		}
		*position = stop + 1;
		return code <= 0x10ffffUL ? code : '?';
	}
	for (index = 0; index < sizeof(entities) / sizeof(entities[0]); ++index) {
		if (equal(name, entities[index].name)) {
			*position = stop + 1;
			return entities[index].code;
		}
	}
	return '&';
}

static unsigned long character(const char **position, const char *end, int html)
{
	const char *start = *position;
	unsigned char first = *start;
	unsigned long code;
	unsigned long minimum;
	int extra, i;

	if (first == '&' && html) {
		code = entity(position, end);
		if (*position != start)
			return code;
	}
	*position = start + 1;
	if (first >= 0xc2 && first <= 0xdf) {
		code = first & 0x1f;
		minimum = 0x80;
		extra = 1;
	} else if (first >= 0xe0 && first <= 0xef) {
		code = first & 0x0f;
		minimum = 0x800;
		extra = 2;
	} else if (first >= 0xf0 && first <= 0xf4) {
		code = first & 7;
		minimum = 0x10000;
		extra = 3;
	} else {
		return first;
	}
	if (end - start <= extra)
		return first;
	for (i = 1; i <= extra; ++i) {
		unsigned char next = start[i];

		if ((next & 0xc0) != 0x80)
			return first;
		code = (code << 6) | (next & 0x3f);
	}
	if (code < minimum || code > 0x10ffffUL || (code >= 0xd800 && code <= 0xdfff))
		return first;
	*position += extra;
	return code;
}

static unsigned char glyph(unsigned long code)
{
	switch (code) {
	case 0x2013: case 0x2014: return '-';
	case 0x2018: case 0x2019: return '\'';
	case 0x201c: case 0x201d: return '"';
	case 0x2022: return '*';
	case 0x2026: return 0x85;
	case 0x2212: return '-';
	default:
		return code >= 32 && code <= 255 && code != 127 ? code : '?';
	}
}

static void append_line(struct flow *flow, unsigned int count)
{
	struct palm_page *page = flow->page;

	if (page->line_count >= LINE_LIMIT || page->used + count + 1 > page->capacity) {
		page->truncated = 1;
		return;
	}
	memcpy(page->text + page->used, flow->line, count);
	memcpy(page->cells + page->used, flow->cells, count);
	page->text[page->used + count] = 0;
	page->used += count + 1;
	page->lines[++page->line_count] = page->used;
}

static void paragraph(struct flow *flow, int blank)
{
	if (flow->width)
		append_line(flow, flow->width);
	flow->width = 0;
	flow->used_pixels = 0;
	flow->space = 0;
	if (blank)
		flow->paragraph = 1;
}

static void new_line(struct flow *flow)
{
	append_line(flow, flow->width);
	flow->width = 0;
	flow->used_pixels = 0;
	flow->space = 0;
	flow->paragraph = 0;
}

static unsigned int char_width(const struct flow *flow, unsigned char c)
{
	return flow->glyph_widths[c];
}

static void put(struct flow *flow, char c)
{
	unsigned int pixels = char_width(flow, c);

	if (flow->paragraph) {
		if (flow->page->line_count)
			append_line(flow, 0);
		flow->paragraph = 0;
	}
	while (flow->width && (flow->width == COLUMN_LIMIT ||
			       flow->used_pixels + pixels > flow->pixels)) {
		int split = flow->width;

		if (!flow->preformatted && c != ' ') {
			while (split > 0 && flow->line[split - 1] != ' ')
				--split;
		}
		if (!split || split == flow->width) {
			new_line(flow);
			if (c == ' ' && !flow->preformatted)
				return;
		} else {
			int i;

			append_line(flow, split - 1);
			for (i = 0; i < split; ++i)
				flow->used_pixels -= char_width(flow, flow->line[i]);
			flow->width -= split;
			memmove(flow->line, flow->line + split, flow->width);
			memmove(flow->cells, flow->cells + split, flow->width);
		}
	}
	flow->line[flow->width] = c;
	flow->cells[flow->width++] = flow->link;
	flow->used_pixels += pixels;
}

static void put_text(struct flow *flow, unsigned long code)
{
	if (flow->preformatted) {
		if (code == '\n') {
			new_line(flow);
		} else if (code == '\t') {
			int n = 4 - flow->width % 4;

			while (n--)
				put(flow, ' ');
		} else if (code != '\r') {
			put(flow, code == 160 ? ' ' : glyph(code));
		}
	} else if (code == 160 || (code <= 127 && space(code))) {
		flow->space = flow->width != 0;
	} else {
		if (flow->space)
			put(flow, ' ');
		flow->space = 0;
		put(flow, glyph(code));
	}
}

static int utf8(unsigned long code, char bytes[4])
{
	if (code < 0x80) {
		bytes[0] = code;
		return 1;
	}
	if (code < 0x800) {
		bytes[0] = 0xc0 | (code >> 6);
		bytes[1] = 0x80 | (code & 0x3f);
		return 2;
	}
	if (code < 0x10000) {
		bytes[0] = 0xe0 | (code >> 12);
		bytes[1] = 0x80 | ((code >> 6) & 0x3f);
		bytes[2] = 0x80 | (code & 0x3f);
		return 3;
	}
	bytes[0] = 0xf0 | (code >> 18);
	bytes[1] = 0x80 | ((code >> 12) & 0x3f);
	bytes[2] = 0x80 | ((code >> 6) & 0x3f);
	bytes[3] = 0x80 | (code & 0x3f);
	return 4;
}

static unsigned short save_string(struct palm_page *page, struct slice value, int trim)
{
	unsigned int offset = page->strings_used;
	unsigned int used = offset;
	const char *start = value.start;
	const char *end;

	if (!start || value.length >= TARGET_LIMIT)
		return 0;
	if (trim) {
		while (value.length && space(*start)) {
			++start;
			--value.length;
		}
		while (value.length && space(start[value.length - 1]))
			--value.length;
	}
	end = start + value.length;
	while (start < end) {
		char bytes[4];
		unsigned long code = character(&start, end, 1);
		int count;

		if (code < 32 || code == 127)
			return 0;
		count = utf8(code, bytes);
		if (used + count >= STRING_LIMIT || used + count - offset >= TARGET_LIMIT)
			return 0;
		memcpy(page->strings + used, bytes, count);
		used += count;
	}
	if (used >= STRING_LIMIT)
		return 0;
	page->strings[used] = 0;
	page->strings_used = used + 1;
	return offset;
}

static int new_link(struct palm_page *page, struct slice target, struct slice field)
{
	unsigned int used = page->strings_used;
	unsigned short href, name = 0;
	struct link *link;

	if (page->link_count >= LINK_LIMIT)
		return 0;
	href = save_string(page, target, 1);
	if (!href)
		return 0;
	if (field.start) {
		name = save_string(page, field, 0);
		if (!name) {
			page->strings_used = used;
			return 0;
		}
	}
	link = &page->links[page->link_count++];
	link->target = href;
	link->field = name;
	return page->link_count;
}

static void anchor(struct flow *flow, struct slice id)
{
	struct palm_page *page = flow->page;
	struct anchor *entry;
	unsigned short name;

	if (!id.length || page->anchor_count >= ANCHOR_LIMIT)
		return;
	name = save_string(page, id, 0);
	if (!name)
		return;
	entry = &page->anchors[page->anchor_count++];
	entry->name = name;
	entry->row = page->line_count + (flow->paragraph && page->line_count ? 1 : 0);
}

static int name_character(unsigned char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	       (c >= '0' && c <= '9') || c == '_' || c == '-' || c == ':';
}

static struct slice attribute(const char *position, const char *end, const char *key)
{
	struct slice name, value;

	while (position < end) {
		while (position < end && !name_character(*position))
			++position;
		name.start = position;
		while (position < end && name_character(*position))
			++position;
		name.length = position - name.start;
		while (position < end && space(*position))
			++position;
		if (position == end || *position != '=')
			continue;
		++position;
		while (position < end && space(*position))
			++position;
		if (position < end && (*position == '"' || *position == '\'')) {
			int quote = *position++;

			value.start = position;
			while (position < end && *position != quote)
				++position;
			value.length = position - value.start;
			if (position < end)
				++position;
		} else {
			value.start = position;
			while (position < end && !space(*position))
				++position;
			value.length = position - value.start;
		}
		if (equal(name, key))
			return value;
	}
	value.start = NULL;
	value.length = 0;
	return value;
}

static const char *tag_end(const char *start, const char *end)
{
	int quote = 0;

	while (start < end) {
		int c = *start;

		if (quote) {
			if (c == quote)
				quote = 0;
		} else if (c == '"' || c == '\'') {
			quote = c;
		} else if (c == '>') {
			return start;
		}
		++start;
	}
	return NULL;
}

static const char *element_end(const char *pos, const char *end, struct slice name)
{
	while (pos < end) {
		unsigned int size = end - pos;
		unsigned int i;

		if (size >= name.length + 3 && pos[0] == '<' && pos[1] == '/') {
			for (i = 0; i < name.length && fold(pos[i + 2]) == fold(name.start[i]); ++i)
				;
			if (i == name.length && (pos[i + 2] == '>' || space(pos[i + 2])))
				return pos;
		}
		++pos;
	}
	return end;
}

static void title(struct palm_page *page, const char *start, const char *end)
{
	unsigned int length = 0;
	int pending = 0;

	while (start < end && length < TITLE_LIMIT - 1) {
		unsigned long code = character(&start, end, 1);

		if (code == 160 || (code <= 127 && space(code))) {
			pending = length != 0;
		} else {
			if (pending && length < TITLE_LIMIT - 2)
				page->title[length++] = ' ';
			page->title[length++] = glyph(code);
			pending = 0;
		}
	}
	page->title[length] = 0;
}

static int heading(struct slice name)
{
	return name.length == 2 && fold(name.start[0]) == 'h' &&
	       name.start[1] >= '1' && name.start[1] <= '6';
}

static void input(struct flow *flow, const char *attrs, const char *end)
{
	static const char label[] = "[Search]";
	struct slice type = attribute(attrs, end, "type");
	struct slice field = attribute(attrs, end, "name");
	int link, previous = flow->link;
	unsigned int i;

	if (flow->form != 1 || !field.length ||
	    (type.length && !equal(type, "text") && !equal(type, "search")))
		return;
	link = new_link(flow->page, flow->action, field);
	if (!link)
		return;
	flow->form = 2;
	paragraph(flow, 0);
	flow->link = link;
	for (i = 0; i < sizeof(label) - 1; ++i)
		put(flow, label[i]);
	flow->link = previous;
	paragraph(flow, 0);
}

/* Return NULL when the less-than sign should appear as text. */
static const char *tag(struct flow *flow, const char *start, const char *end)
{
	struct palm_page *page = flow->page;
	struct slice name, id;
	struct slice none = { NULL, 0 };
	const char *position = start + 1;
	const char *stop;
	const char *next;
	int closing = 0;

	if (end - position >= 3 && !memcmp(position, "!--", 3)) {
		position += 3;
		while (end - position >= 3) {
			if (!memcmp(position, "-->", 3))
				return position + 3;
			++position;
		}
		return end;
	}
	if (position < end && *position == '/') {
		closing = 1;
		++position;
	}
	name.start = position;
	while (position < end && name_character(*position))
		++position;
	name.length = position - name.start;
	if (!name.length && (position == end || (*position != '!' && *position != '?')))
		return NULL;
	stop = tag_end(position, end);
	if (!stop)
		return NULL;
	next = stop + 1;
	if (!closing && (equal(name, "script") || equal(name, "style") ||
			 equal(name, "title") || equal(name, "template") ||
			 equal(name, "button") || equal(name, "textarea") ||
			 equal(name, "select"))) {
		const char *close = element_end(next, end, name);

		if (equal(name, "title"))
			title(page, next, close);
		return close;
	}

	if (equal(name, "p") || heading(name) || equal(name, "blockquote") ||
	    equal(name, "pre") || equal(name, "hr") || equal(name, "form"))
		paragraph(flow, 1);
	else if (equal(name, "div") || equal(name, "section") || equal(name, "ol") ||
		 equal(name, "ul") || equal(name, "li") || equal(name, "tr"))
		paragraph(flow, 0);
	else if (equal(name, "br"))
		new_line(flow);
	else if (equal(name, "td") || equal(name, "th"))
		flow->space = flow->width != 0;

	if (equal(name, "pre"))
		flow->preformatted = !closing;
	if (!closing) {
		id = attribute(position, stop, "id");
		if (!id.length && equal(name, "a"))
			id = attribute(position, stop, "name");
		anchor(flow, id);
	}
	if (equal(name, "a")) {
		flow->link = closing ? 0 : new_link(page, attribute(position, stop, "href"), none);
	} else if (!closing && equal(name, "li")) {
		put(flow, '*');
		put(flow, ' ');
	} else if (equal(name, "form")) {
		struct slice method = attribute(position, stop, "method");

		flow->form = !closing && (!method.length || equal(method, "get"));
		flow->action = attribute(position, stop, "action");
		if (!flow->action.start)
			flow->action.start = "";
	} else if (!closing && equal(name, "input")) {
		input(flow, position, stop);
	}
	return next;
}

static unsigned long page_buffer_size(unsigned long source_size)
{
	unsigned long size = source_size + source_size / 3 + 256;

	return size < PAGE_BUFFER_LIMIT ? size : PAGE_BUFFER_LIMIT;
}

unsigned int palm_page_source_limit(unsigned long free_bytes, unsigned long largest_chunk)
{
	unsigned int low = 0, high = PALM_PAGE_SOURCE_LIMIT;

	if (free_bytes <= HEAP_HEADROOM + sizeof(struct palm_page) ||
	    largest_chunk <= CHUNK_HEADROOM + sizeof(struct palm_page))
		return 0;
	free_bytes -= HEAP_HEADROOM + sizeof(struct palm_page);
	largest_chunk -= CHUNK_HEADROOM;
	while (low < high) {
		unsigned int length = low + (high - low + 1) / 2;
		unsigned long buffer_size = page_buffer_size(length);

		if (buffer_size <= largest_chunk && length + 1UL + 2 * buffer_size <= free_bytes)
			low = length;
		else
			high = length - 1;
	}
	return low;
}

struct palm_page *palm_page_render_width(const char *source, unsigned int length,
					 const unsigned char *widths, unsigned int pixels, int is_html)
{
	struct palm_page *page;
	struct flow flow = { 0 };
	const char *end, *position = source;

	if (!source || length > PALM_PAGE_SOURCE_LIMIT || !widths || !pixels)
		return NULL;
	page = calloc(1, sizeof(*page));
	if (!page)
		return NULL;
	page->capacity = page_buffer_size(length);
	page->text = malloc(page->capacity);
	page->cells = malloc(page->capacity);
	if (!page->text || !page->cells) {
		palm_page_free(page);
		return NULL;
	}
	page->strings_used = 1;
	flow.page = page;
	flow.glyph_widths = widths;
	flow.pixels = pixels;
	flow.preformatted = !is_html;
	end = source + length;
	while (position < end && !page->truncated) {
		if (is_html && *position == '<') {
			const char *next = tag(&flow, position, end);

			if (next) {
				position = next;
				continue;
			}
		}
		put_text(&flow, character(&position, end, is_html));
	}
	if (!page->truncated && flow.width)
		append_line(&flow, flow.width);
	return page;
}

void palm_page_free(struct palm_page *page)
{
	if (page) {
		free(page->cells);
		free(page->text);
		free(page);
	}
}

const char *palm_page_title(const struct palm_page *page)
{
	return page->title;
}

int palm_page_lines(const struct palm_page *page)
{
	return page->line_count;
}

const char *palm_page_line(const struct palm_page *page, int row, int *length)
{
	if (row < 0 || row >= page->line_count) {
		*length = 0;
		return NULL;
	}
	*length = page->lines[row + 1] - page->lines[row] - 1;
	return page->text + page->lines[row];
}

const char *palm_page_link(const struct palm_page *page, int row, int column,
			   const char **field)
{
	int index, length;
	const struct link *link;

	*field = NULL;
	if (!palm_page_line(page, row, &length) || column < 0 || column >= length)
		return NULL;
	index = page->cells[page->lines[row] + column];
	if (!index)
		return NULL;
	link = &page->links[index - 1];
	if (link->field)
		*field = page->strings + link->field;
	return page->strings + link->target;
}

static int fragment_is(const char *encoded, const char *name)
{
	while (*encoded && *name) {
		int c = (unsigned char)*encoded++;

		if (c == '%' && encoded[0] && encoded[1]) {
			int high = digit(encoded[0], 16);
			int low = digit(encoded[1], 16);

			if (high >= 0 && low >= 0) {
				c = high * 16 + low;
				encoded += 2;
			}
		}
		if (c != (unsigned char)*name++)
			return 0;
	}
	return !*encoded && !*name;
}

int palm_page_anchor(const struct palm_page *page, const char *fragment)
{
	int i;

	if (!fragment || !*fragment)
		return 0;
	for (i = 0; i < page->anchor_count; ++i) {
		const struct anchor *entry = &page->anchors[i];

		if (fragment_is(fragment, page->strings + entry->name))
			return entry->row < page->line_count ? entry->row : page->line_count - 1;
	}
	return -1;
}

int palm_page_truncated(const struct palm_page *page)
{
	return page->truncated;
}
