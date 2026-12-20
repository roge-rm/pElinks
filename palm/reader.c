#include <stdlib.h>
#include <string.h>

#include "reader.h"
#include "reader_css.h"

#ifdef __palmos__
#include "reader_image.h"
#endif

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

#define SHEET_LIMIT 16
#define EXTERNAL_SHEET_LIMIT 4
#define EXTERNAL_SHEET_SIZE 12288U
#define ELEMENT_LIMIT 40
#define IMAGE_LIMIT 6
#define CELL_BOLD 128
#define CELL_LINK 127
#define FORM_LIMIT 8
#define CONTROL_LIMIT 40
#define CHOICE_LIMIT 28
#define CONTROL_ENABLED 1
#define CONTROL_MARKED 2
#define CONTROL_DEFAULT 4
#define CONTROL_READONLY 8
#define CONTROL_REQUIRED 16
#define CONTROL_OVERRIDE 32
#define CONTROL_NO_VALIDATE 64

struct form_record {
	unsigned short action;
	unsigned char post;
	unsigned char unsupported;
	unsigned char submit;
	unsigned char password;
	unsigned char multipart;
	unsigned char no_validate;
};

struct form_control {
	char *edit;
	unsigned short name;
	unsigned short value;
	unsigned short marker;
	unsigned char form;
	unsigned char type;
	unsigned char flags;
	unsigned char first_choice;
	unsigned char choice_count;
	unsigned char choice;
	unsigned char default_choice;
};

struct form_choice {
	unsigned short name;
	unsigned short value;
};

struct page_forms {
	struct form_record forms[FORM_LIMIT];
	struct form_control controls[CONTROL_LIMIT];
	struct form_choice choices[CHOICE_LIMIT];
	unsigned char form_count;
	unsigned char control_count;
	unsigned char choice_count;
};

struct sheet {
	struct palm_slice source;
	char *owned;
	unsigned int external;
};

struct palm_sheets {
	struct sheet sheets[SHEET_LIMIT];
	char *urls[EXTERNAL_SHEET_LIMIT];
	unsigned int count;
	unsigned int external;
};

struct page_image {
	unsigned short url;
	unsigned short row;
	unsigned short rows;
	unsigned char link;
	void *bitmap;
};

struct element {
	struct palm_slice name;
	struct palm_css_style style;
	unsigned char hidden;
};

struct link {
	unsigned short target;
	unsigned short control;
};

struct anchor {
	unsigned short name;
	unsigned short row;
};

struct palm_page {
	char *text;
	unsigned char *cells;
	char *source;
	unsigned int source_length;
	struct page_forms *forms;
	unsigned short lines[LINE_LIMIT + 1];
	struct link links[LINK_LIMIT];
	struct anchor anchors[ANCHOR_LIMIT];
	struct page_image images[IMAGE_LIMIT];
	char strings[STRING_LIMIT];
	char title[TITLE_LIMIT];
	unsigned int capacity;
	unsigned int used;
	unsigned int strings_used;
	int line_count;
	int link_count;
	int anchor_count;
	unsigned int image_count;
	int truncated;
};

struct flow {
	struct palm_page *page;
	const unsigned char *glyph_widths;
	const unsigned char *bold_widths;
	const struct palm_css *css;
	struct element elements[ELEMENT_LIMIT];
	unsigned int depth;
	unsigned int overflow;
	unsigned int options;
	unsigned int table_depth;
	unsigned int pixels;
	unsigned int used_pixels;
	int width;
	int link;
	int space;
	int paragraph;
	int preformatted;
	int bold;
	int hidden;
	int form;
	unsigned int fieldset_depth;
	unsigned int disabled_fieldset;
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

static int equal(struct palm_slice value, const char *word)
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
	struct palm_slice name;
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

static unsigned int char_width(const struct flow *flow, unsigned char c, int bold)
{
	return bold ? flow->bold_widths[c] : flow->glyph_widths[c];
}

static void put(struct flow *flow, char c)
{
	unsigned int pixels = char_width(flow, c, flow->bold);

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
				flow->used_pixels -= char_width(flow, flow->line[i], flow->cells[i] & CELL_BOLD);
			flow->width -= split;
			memmove(flow->line, flow->line + split, flow->width);
			memmove(flow->cells, flow->cells + split, flow->width);
		}
	}
	flow->line[flow->width] = c;
	flow->cells[flow->width++] = flow->link | (flow->bold ? CELL_BOLD : 0);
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

static int utf8(unsigned long code, char *bytes)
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

static unsigned short save_string_full(struct palm_page *page, struct palm_slice value, int trim,
				       int line_breaks)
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

		if ((code < 32 && (!line_breaks || (code != '\r' && code != '\n' && code != '\t'))) ||
		    code == 127)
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

static unsigned short save_string(struct palm_page *page, struct palm_slice value, int trim)
{
	return save_string_full(page, value, trim, 0);
}

static int new_link(struct palm_page *page, struct palm_slice target)
{
	unsigned short href;
	struct link *link;

	if (page->link_count >= LINK_LIMIT)
		return 0;
	href = save_string(page, target, 1);
	if (!href)
		return 0;
	link = &page->links[page->link_count++];
	link->target = href;
	link->control = 0;
	return page->link_count;
}

static void anchor(struct flow *flow, struct palm_slice id)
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

static struct palm_slice attribute(const char *position, const char *end, const char *key)
{
	struct palm_slice name, value;

	while (position < end) {
		while (position < end && !name_character(*position))
			++position;
		name.start = position;
		while (position < end && name_character(*position))
			++position;
		name.length = position - name.start;
		while (position < end && space(*position))
			++position;
		if (position == end || *position != '=') {
			if (equal(name, key)) {
				value.start = position;
				value.length = 0;
				return value;
			}
			continue;
		}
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

static const char *element_end(const char *pos, const char *end, struct palm_slice name)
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

static int heading(struct palm_slice name)
{
	return name.length == 2 && fold(name.start[0]) == 'h' &&
	       name.start[1] >= '1' && name.start[1] <= '6';
}

static struct palm_slice literal(const char *text)
{
	struct palm_slice value;

	value.start = text;
	value.length = strlen(text);
	return value;
}

static void erase_edit(struct form_control *control)
{
	if (control->edit) {
		if (control->type == PALM_FORM_PASSWORD) {
			volatile char *text = control->edit;

			while (*text)
				*text++ = 0;
		}
		free(control->edit);
		control->edit = NULL;
	}
}

static void mark_control(struct palm_page *page, struct form_control *control, int marked)
{
	control->flags &= ~CONTROL_MARKED;
	if (marked)
		control->flags |= CONTROL_MARKED;
	if (control->marker < page->used)
		page->text[control->marker] = marked ? 'x' : ' ';
}

static void mark_radio(struct palm_page *page, struct form_control *control, int initial)
{
	struct page_forms *forms = page->forms;
	unsigned int i;

	for (i = 0; i < forms->control_count; ++i) {
		struct form_control *item = &forms->controls[i];

		if (item != control && item->type == PALM_FORM_RADIO && item->form == control->form &&
		    !strcmp(page->strings + item->name, page->strings + control->name)) {
			mark_control(page, item, 0);
			if (initial)
				item->flags &= ~CONTROL_DEFAULT;
		}
	}
	mark_control(page, control, 1);
	if (initial)
		control->flags |= CONTROL_DEFAULT;
}

static void start_form(struct flow *flow, const char *attrs, const char *end)
{
	struct palm_page *page = flow->page;
	struct form_record *form;
	struct palm_slice action = attribute(attrs, end, "action");
	struct palm_slice method = attribute(attrs, end, "method");
	struct palm_slice encoding = attribute(attrs, end, "enctype");

	if (flow->form)
		return;
	if (!page->forms)
		page->forms = calloc(1, sizeof(*page->forms));
	if (!page->forms || page->forms->form_count >= FORM_LIMIT)
		return;
	if (!action.start)
		action = literal("");
	form = &page->forms->forms[page->forms->form_count];
	form->action = save_string(page, action, 1);
	if (!form->action)
		return;
	form->post = equal(method, "post");
	form->multipart = form->post && equal(encoding, "multipart/form-data");
	form->no_validate = attribute(attrs, end, "novalidate").start != NULL;
	form->unsupported = equal(method, "dialog") || (form->post && !form->multipart &&
		encoding.length && !equal(encoding, "application/x-www-form-urlencoded"));
	flow->form = ++page->forms->form_count;
}

static struct form_control *add_control(struct flow *flow, enum palm_form_kind type,
					struct palm_slice name, struct palm_slice value,
					unsigned int flags)
{
	struct palm_page *page = flow->page;
	struct page_forms *forms = page->forms;
	struct form_control *control;
	unsigned int used = page->strings_used;

	if (!flow->form || forms->control_count >= CONTROL_LIMIT) {
		if (flow->form)
			forms->forms[flow->form - 1].unsupported = 1;
		return NULL;
	}
	control = &forms->controls[forms->control_count];
	memset(control, 0, sizeof(*control));
	if (name.length)
		control->name = save_string(page, name, 0);
	if (value.length)
		control->value = save_string_full(page, value, 0, 1);
	if ((name.length && !control->name) || (value.length && !control->value)) {
		page->strings_used = used;
		forms->forms[flow->form - 1].unsupported = 1;
		return NULL;
	}
	control->form = flow->form;
	control->type = type;
	control->flags = flags;
	if (flags & CONTROL_DEFAULT)
		control->flags |= CONTROL_MARKED;
	control->marker = 0xffffU;
	++forms->control_count;
	if (type == PALM_FORM_RADIO && (flags & CONTROL_DEFAULT) && control->name)
		mark_radio(page, control, 1);
	if (type == PALM_FORM_PASSWORD && (flags & CONTROL_ENABLED))
		forms->forms[flow->form - 1].password = 1;
	return control;
}

static void show_control(struct flow *flow, struct form_control *control, struct palm_slice label)
{
	struct palm_page *page = flow->page;
	const char *position, *end;
	int old_link = flow->link;
	unsigned int count = 0;

	if (!control || control->type == PALM_FORM_HIDDEN || flow->hidden)
		return;
	paragraph(flow, 0);
	flow->link = 0;
	if ((control->flags & CONTROL_ENABLED) && !(control->flags & CONTROL_READONLY) &&
	    page->link_count < LINK_LIMIT) {
		struct link *link = &page->links[page->link_count++];

		link->target = page->forms->forms[control->form - 1].action;
		link->control = control - page->forms->controls + 1;
		flow->link = page->link_count;
	}
	put(flow, '[');
	if (control->type == PALM_FORM_CHECK || control->type == PALM_FORM_RADIO) {
		control->marker = page->used + flow->width;
		put(flow, control->flags & CONTROL_MARKED ? 'x' : ' ');
		if (label.length)
			put(flow, ' ');
	}
	position = label.start;
	end = position + label.length;
	while (position < end && count++ < 30)
		put_text(flow, character(&position, end, 1));
	put(flow, ']');
	flow->link = old_link;
	paragraph(flow, 0);
}

static unsigned int control_flags(struct flow *flow, const char *attrs, const char *end)
{
	unsigned int flags = 0;

	if (!flow->disabled_fieldset && !attribute(attrs, end, "disabled").start)
		flags |= CONTROL_ENABLED;
	if (attribute(attrs, end, "checked").start)
		flags |= CONTROL_DEFAULT;
	if (attribute(attrs, end, "required").start)
		flags |= CONTROL_REQUIRED;
	if (attribute(attrs, end, "formaction").start || attribute(attrs, end, "formmethod").start ||
	    attribute(attrs, end, "formenctype").start)
		flags |= CONTROL_OVERRIDE;
	if (attribute(attrs, end, "formnovalidate").start)
		flags |= CONTROL_NO_VALIDATE;
	return flags;
}

static void input(struct flow *flow, const char *attrs, const char *end)
{
	struct palm_slice type, name, value, label;
	enum palm_form_kind kind = PALM_FORM_TEXT;
	struct form_control *control;
	unsigned int flags;

	if (!flow->form || attribute(attrs, end, "form").start)
		return;
	type = attribute(attrs, end, "type");
	name = attribute(attrs, end, "name");
	value = attribute(attrs, end, "value");
	label = attribute(attrs, end, "placeholder");
	flags = control_flags(flow, attrs, end);
	if (equal(type, "submit") || equal(type, "reset")) {
		kind = equal(type, "reset") ? PALM_FORM_RESET : PALM_FORM_SUBMIT;
		if (kind == PALM_FORM_SUBMIT)
			flow->page->forms->forms[flow->form - 1].submit = 1;
		label = value.length ? value : literal(kind == PALM_FORM_RESET ? "Reset" : "Submit");
	} else if (equal(type, "file")) {
		struct form_record *form = &flow->page->forms->forms[flow->form - 1];

		if (!form->multipart || attribute(attrs, end, "multiple").start) {
			if (flags & CONTROL_ENABLED)
				form->unsupported = 1;
			return;
		}
		kind = PALM_FORM_FILE;
		value = literal("");
		label = literal("Choose file");
	} else if (equal(type, "image")) {
		if (flags & CONTROL_ENABLED)
			flow->page->forms->forms[flow->form - 1].unsupported = 1;
		return;
	} else if (equal(type, "button")) {
		return;
	} else {
		if (equal(type, "hidden"))
			kind = PALM_FORM_HIDDEN;
		else if (equal(type, "password"))
			kind = PALM_FORM_PASSWORD;
		else if (equal(type, "checkbox"))
			kind = PALM_FORM_CHECK;
		else if (equal(type, "radio"))
			kind = PALM_FORM_RADIO;
		if ((kind == PALM_FORM_CHECK || kind == PALM_FORM_RADIO) && !value.start)
			value = literal("on");
		if (kind == PALM_FORM_PASSWORD)
			label = literal("Password");
		else if (!label.length)
			label = name.length ? name : literal("Text");
		if ((kind == PALM_FORM_TEXT || kind == PALM_FORM_PASSWORD) &&
		    attribute(attrs, end, "readonly").start)
			flags |= CONTROL_READONLY;
	}
	control = add_control(flow, kind, name, value, flags);
	show_control(flow, control, label);
}

static void finish_form(struct flow *flow)
{
	if (flow->form) {
		struct form_record *form = &flow->page->forms->forms[flow->form - 1];

		if (!form->submit) {
			struct form_control *submit = add_control(flow, PALM_FORM_SUBMIT,
								literal(""), literal(""), CONTROL_ENABLED);

			show_control(flow, submit, literal("Submit"));
		}
	}
	flow->form = 0;
	flow->fieldset_depth = 0;
	flow->disabled_fieldset = 0;
}

static void text_control(struct flow *flow, struct palm_slice kind, const char *attrs,
			 const char *end, const char *start, const char *close)
{
	struct palm_slice name = attribute(attrs, end, "name");
	struct palm_slice value, label;
	struct form_control *control;
	unsigned int flags = control_flags(flow, attrs, end);
	enum palm_form_kind type = PALM_FORM_TEXTAREA;

	if (attribute(attrs, end, "form").start)
		return;
	if (equal(kind, "button")) {
		struct palm_slice button = attribute(attrs, end, "type");
		const char *stop = start;

		if (equal(button, "button"))
			return;
		type = equal(button, "reset") ? PALM_FORM_RESET : PALM_FORM_SUBMIT;
		if (type == PALM_FORM_SUBMIT)
			flow->page->forms->forms[flow->form - 1].submit = 1;
		value = attribute(attrs, end, "value");
		while (stop < close && *stop != '<')
			++stop;
		label.start = start;
		label.length = stop - start;
		if (!label.length)
			label = literal(type == PALM_FORM_RESET ? "Reset" : "Submit");
	} else {
		if (start < close && *start == '\r')
			++start;
		if (start < close && *start == '\n')
			++start;
		value.start = start;
		value.length = close - start;
		label = name.length ? name : literal("Text");
		if (attribute(attrs, end, "readonly").start)
			flags |= CONTROL_READONLY;
	}
	control = add_control(flow, type, name, value, flags);
	show_control(flow, control, label);
}

static void select_control(struct flow *flow, const char *attrs, const char *end,
			   const char *pos, const char *close)
{
	struct palm_page *page = flow->page;
	struct palm_slice name = attribute(attrs, end, "name");
	struct form_control *control;
	unsigned int flags = control_flags(flow, attrs, end);

	if (attribute(attrs, end, "form").start)
		return;
	if (attribute(attrs, end, "multiple").start) {
		if (flags & CONTROL_ENABLED)
			page->forms->forms[flow->form - 1].unsupported = 1;
		return;
	}
	control = add_control(flow, PALM_FORM_SELECT, name, literal(""), flags);
	if (!control)
		return;
	control->first_choice = page->forms->choice_count;
	while (pos < close) {
		struct palm_slice tag_name, value, label;
		struct form_choice *choice;
		const char *stop, *text;
		unsigned int used = page->strings_used;

		if (*pos++ != '<')
			continue;
		tag_name.start = pos;
		while (pos < close && name_character(*pos))
			++pos;
		tag_name.length = pos - tag_name.start;
		stop = tag_end(pos, close);
		if (!stop)
			break;
		if (!equal(tag_name, "option") || attribute(pos, stop, "disabled").start) {
			pos = stop + 1;
			continue;
		}
		if (control->choice_count >= PALM_FORM_CHOICE_LIMIT || page->forms->choice_count >= CHOICE_LIMIT) {
			page->forms->forms[flow->form - 1].unsupported = 1;
			break;
		}
		text = stop + 1;
		while (text < close && *text != '<')
			++text;
		label = attribute(pos, stop, "label");
		if (!label.length) {
			label.start = stop + 1;
			label.length = text - label.start;
		}
		value = attribute(pos, stop, "value");
		choice = &page->forms->choices[page->forms->choice_count];
		choice->name = save_string(page, label, 1);
		choice->value = value.start ? save_string(page, value, 0) : choice->name;
		if (!choice->name || !choice->value) {
			page->strings_used = used;
			page->forms->forms[flow->form - 1].unsupported = 1;
			break;
		}
		++page->forms->choice_count;
		++control->choice_count;
		if (attribute(pos, stop, "selected").start) {
			control->choice = control->default_choice = control->choice_count - 1;
		}
		pos = text;
	}
	show_control(flow, control, name.length ? name : literal("Choose"));
}

static int void_element(struct palm_slice name)
{
	return equal(name, "img") || equal(name, "br") || equal(name, "hr") ||
	       equal(name, "input") || equal(name, "link") || equal(name, "meta") ||
	       equal(name, "base") || equal(name, "area") || equal(name, "col") ||
	       equal(name, "source") || equal(name, "wbr") || equal(name, "param") ||
	       equal(name, "embed") || equal(name, "track");
}

static int same_name(struct palm_slice left, struct palm_slice right)
{
	unsigned int i;

	if (left.length != right.length)
		return 0;
	for (i = 0; i < left.length; ++i)
		if (fold(left.start[i]) != fold(right.start[i]))
			return 0;
	return 1;
}

static struct element styled_element(struct flow *flow, struct palm_slice name,
				     const char *attrs, const char *end)
{
	struct element element;

	memset(&element, 0, sizeof(element));
	element.name = name;
	element.style.bold = flow->bold || heading(name) || equal(name, "b") || equal(name, "strong");
	element.style.preserve_space = flow->preformatted || equal(name, "pre");
	palm_css_apply(flow->css, name, attribute(attrs, end, "id"),
		       attribute(attrs, end, "class"), attribute(attrs, end, "style"),
		       &element.style);
	element.hidden = flow->hidden || element.style.display == PALM_CSS_NONE;
	return element;
}

static void restore_style(struct flow *flow)
{
	const struct element *parent = flow->depth ? &flow->elements[flow->depth - 1] : NULL;

	flow->bold = parent && parent->style.bold;
	flow->preformatted = parent && parent->style.preserve_space;
	flow->hidden = parent && parent->hidden;
}

static struct element close_style(struct flow *flow, struct palm_slice name)
{
	struct element element;
	unsigned int depth = flow->depth;

	memset(&element, 0, sizeof(element));
	element.hidden = flow->hidden;
	if (flow->overflow) {
		--flow->overflow;
		return element;
	}
	while (depth) {
		--depth;
		if (same_name(flow->elements[depth].name, name)) {
			element = flow->elements[depth];
			break;
		}
	}
	if (element.name.length) {
		flow->depth = depth;
		restore_style(flow);
	}
	return element;
}

static void image(struct flow *flow, const char *attrs, const char *end)
{
	struct palm_page *page = flow->page;
	struct palm_slice alt = attribute(attrs, end, "alt");
	struct palm_slice src = attribute(attrs, end, "src");
	struct page_image *entry;
	unsigned short source = 0;
	const char *position, *stop;

	if ((flow->options & PALM_READER_IMAGES) && page->image_count < IMAGE_LIMIT &&
	    !flow->preformatted && !flow->table_depth && !attribute(attrs, end, "usemap").length)
		source = save_string(page, src, 1);
	if (!alt.length && src.length) {
		alt.start = "[Image]";
		alt.length = 7;
	}
	if (alt.length) {
		position = alt.start;
		stop = position + alt.length;
		while (position < stop)
			put_text(flow, character(&position, stop, 1));
	}
	if (!source)
		return;
	paragraph(flow, 0);
	entry = &page->images[page->image_count++];
	entry->url = source;
	entry->row = page->line_count;
	entry->link = flow->link;
}

/* Return NULL when the less-than sign should appear as text. */
static const char *tag(struct flow *flow, const char *start, const char *end)
{
	struct palm_page *page = flow->page;
	struct palm_slice name, id;
	const char *position = start + 1;
	const char *stop;
	const char *next;
	struct element styled = { { NULL, 0 }, { 0, 0, 0 }, 0 };
	int css = flow->options & PALM_READER_STYLES;
	int temporary_style = 0;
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
	if (!closing && (equal(name, "button") || equal(name, "textarea") || equal(name, "select"))) {
		const char *close = element_end(next, end, name);

		if (flow->form) {
			int hidden = flow->hidden;

			if (css)
				flow->hidden = styled_element(flow, name, position, stop).hidden;
			if (equal(name, "select"))
				select_control(flow, position, stop, next, close);
			else
				text_control(flow, name, position, stop, next, close);
			flow->hidden = hidden;
		}
		return close;
	}
	if (!closing && (equal(name, "script") || equal(name, "style") ||
			 equal(name, "title") || equal(name, "template"))) {
		const char *close = element_end(next, end, name);

		if (equal(name, "title"))
			title(page, next, close);
		return close;
	}

	if (equal(name, "fieldset")) {
		if (!closing) {
			++flow->fieldset_depth;
			if (!flow->disabled_fieldset && attribute(position, stop, "disabled").start)
				flow->disabled_fieldset = flow->fieldset_depth;
		} else if (flow->fieldset_depth) {
			if (flow->fieldset_depth == flow->disabled_fieldset)
				flow->disabled_fieldset = 0;
			--flow->fieldset_depth;
		}
	}
	if (css && name.length) {
		if (closing) {
			styled = close_style(flow, name);
		} else {
			styled = styled_element(flow, name, position, stop);
			temporary_style = void_element(name) || stop[-1] == '/';
			if (!temporary_style) {
				if (flow->depth < ELEMENT_LIMIT)
					flow->elements[flow->depth++] = styled;
				else
					++flow->overflow;
			}
			if (styled.hidden) {
				if (!temporary_style)
					flow->hidden = 1;
				if (flow->form && equal(name, "input")) {
					int hidden = flow->hidden;

					flow->hidden = 1;
					input(flow, position, stop);
					flow->hidden = hidden;
				}
				return next;
			}
			flow->bold = styled.style.bold;
			flow->preformatted = styled.style.preserve_space;
		}
		if (styled.hidden) {
			if (equal(name, "form")) {
				int hidden = flow->hidden;

				flow->hidden = 1;
				finish_form(flow);
				flow->hidden = hidden;
			}
			return next;
		}
	}
	if (styled.style.display == PALM_CSS_BLOCK)
		paragraph(flow, 0);
	else if (styled.style.display != PALM_CSS_INLINE &&
		 (equal(name, "p") || heading(name) || equal(name, "blockquote") ||
		  equal(name, "pre") || equal(name, "hr") || equal(name, "form")))
		paragraph(flow, 1);
	else if (styled.style.display != PALM_CSS_INLINE &&
		 (equal(name, "div") || equal(name, "section") || equal(name, "ol") ||
		  equal(name, "ul") || equal(name, "li") || equal(name, "tr")))
		paragraph(flow, 0);
	else if (equal(name, "br"))
		new_line(flow);
	else if (equal(name, "td") || equal(name, "th"))
		flow->space = flow->width != 0;

	if (!css && equal(name, "pre"))
		flow->preformatted = !closing;
	if (equal(name, "table")) {
		if (!closing)
			++flow->table_depth;
		else if (flow->table_depth)
			--flow->table_depth;
	}
	if (!closing) {
		id = attribute(position, stop, "id");
		if (!id.length && equal(name, "a"))
			id = attribute(position, stop, "name");
		anchor(flow, id);
	}
	if (equal(name, "a")) {
		flow->link = closing ? 0 : new_link(page, attribute(position, stop, "href"));
	} else if (!closing && equal(name, "li")) {
		put(flow, '*');
		put(flow, ' ');
	} else if (equal(name, "form")) {
		if (closing)
			finish_form(flow);
		else
			start_form(flow, position, stop);
	} else if (!closing && equal(name, "input")) {
		input(flow, position, stop);
	} else if (!closing && equal(name, "img")) {
		image(flow, position, stop);
	}
	if (temporary_style)
		restore_style(flow);
	return next;
}

static char *sheet_url(struct palm_slice value)
{
	char buffer[TARGET_LIMIT];
	const char *position = value.start;
	const char *end;
	unsigned int length = 0;
	char *result;

	if (!value.length)
		return NULL;
	end = position + value.length;
	while (position < end && space(*position))
		++position;
	while (end > position && space(end[-1]))
		--end;
	while (position < end) {
		unsigned long code = character(&position, end, 1);
		char bytes[4];
		int count;

		if (code < 32 || code == 127)
			return NULL;
		count = utf8(code, bytes);
		if (length + count >= sizeof(buffer))
			return NULL;
		memcpy(buffer + length, bytes, count);
		length += count;
	}
	if (!length)
		return NULL;
	result = malloc(length + 1);
	if (result) {
		memcpy(result, buffer, length);
		result[length] = 0;
	}
	return result;
}

struct palm_sheets *palm_sheets_collect(const char *source, unsigned int length, unsigned int options)
{
	struct palm_sheets *sheets;
	const char *end = source + length;
	const char *pos = source;

	if (!(options & PALM_READER_STYLES) || !length)
		return NULL;
	sheets = calloc(1, sizeof(*sheets));
	if (!sheets)
		return NULL;
	while (pos < end && sheets->count < SHEET_LIMIT) {
		struct palm_slice name;
		const char *attrs, *stop;
		struct sheet *sheet = &sheets->sheets[sheets->count];

		if (*pos++ != '<')
			continue;
		if (end - pos >= 3 && !memcmp(pos, "!--", 3)) {
			pos += 3;
			while (end - pos >= 3 && memcmp(pos, "-->", 3))
				++pos;
			pos = end - pos >= 3 ? pos + 3 : end;
			continue;
		}
		name.start = pos;
		while (pos < end && name_character(*pos))
			++pos;
		name.length = pos - name.start;
		if (!name.length)
			continue;
		attrs = pos;
		stop = tag_end(pos, end);
		if (!stop)
			break;
		pos = stop + 1;
		if (equal(name, "style") || equal(name, "script") || equal(name, "textarea") ||
		    equal(name, "template") || equal(name, "title")) {
			const char *close = element_end(pos, end, name);

			if (equal(name, "style")) {
				struct palm_slice type = attribute(attrs, stop, "type");
				struct palm_slice media = attribute(attrs, stop, "media");

				if ((!type.length || equal(type, "text/css")) &&
				    (!media.length || equal(media, "all") || equal(media, "screen") ||
				     equal(media, "handheld"))) {
					sheet->source.start = pos;
					sheet->source.length = close - pos;
					++sheets->count;
				}
			}
			pos = close;
		} else if ((options & PALM_READER_EXTERNAL) && sheets->external < EXTERNAL_SHEET_LIMIT &&
			   equal(name, "link") && equal(attribute(attrs, stop, "rel"), "stylesheet")) {
			struct palm_slice media = attribute(attrs, stop, "media");
			char *url;

			if (media.length && !equal(media, "all") && !equal(media, "screen") &&
			    !equal(media, "handheld"))
				continue;
			url = sheet_url(attribute(attrs, stop, "href"));
			if (url) {
				sheets->urls[sheets->external++] = url;
				sheet->external = sheets->external;
				++sheets->count;
			}
		}
	}
	return sheets;
}

const char *palm_sheets_url(const struct palm_sheets *sheets, unsigned int index)
{
	return sheets && index < sheets->external ? sheets->urls[index] : NULL;
}

void palm_sheets_store(struct palm_sheets *sheets, unsigned int index,
		       const char *source, unsigned int length)
{
	unsigned int i;

	if (!sheets || !source || !length || length > EXTERNAL_SHEET_SIZE)
		return;
	for (i = 0; i < sheets->count; ++i) {
		struct sheet *sheet = &sheets->sheets[i];
		char *copy;

		if (sheet->external != index + 1)
			continue;
		copy = malloc(length);
		if (!copy)
			return;
		memcpy(copy, source, length);
		free(sheet->owned);
		sheet->owned = copy;
		sheet->source.start = copy;
		sheet->source.length = length;
		return;
	}
}

void palm_sheets_free(struct palm_sheets *sheets)
{
	unsigned int i;

	if (!sheets)
		return;
	for (i = 0; i < sheets->count; ++i)
		free(sheets->sheets[i].owned);
	for (i = 0; i < sheets->external; ++i)
		free(sheets->urls[i]);
	free(sheets);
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
	return palm_page_render(source, length, widths, widths, pixels, is_html, 0, NULL);
}

struct palm_page *palm_page_render(const char *source, unsigned int length,
				   const unsigned char *widths, const unsigned char *bold_widths,
				   unsigned int pixels, int is_html, unsigned int options,
				   const struct palm_sheets *sheets)
{
	struct palm_page *page;
	struct flow flow = { 0 };
	struct palm_css *css = NULL;
	const char *end, *position = source;
	unsigned int i;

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
	if (sheets && sheets->count) {
		css = palm_css_create();
		for (i = 0; i < sheets->count; ++i)
			palm_css_parse(css, sheets->sheets[i].source);
	}
	page->strings_used = 1;
	flow.page = page;
	flow.glyph_widths = widths;
	flow.bold_widths = bold_widths ? bold_widths : widths;
	flow.pixels = pixels;
	flow.preformatted = !is_html;
	flow.options = options;
	flow.css = css;
	end = source + length;
	while (position < end && !page->truncated) {
		if (is_html && *position == '<') {
			const char *next = tag(&flow, position, end);

			if (next) {
				position = next;
				continue;
			}
		}
		if (flow.hidden)
			++position;
		else
			put_text(&flow, character(&position, end, is_html));
	}
	if (!page->truncated && flow.form)
		finish_form(&flow);
	if (!page->truncated && flow.width)
		append_line(&flow, flow.width);
	palm_css_free(css);
	return page;
}

const char *palm_page_image_url(const struct palm_page *page, unsigned int index)
{
	return page && index < page->image_count ? page->strings + page->images[index].url : NULL;
}

static const struct page_image *image_at(const struct palm_page *page, int row)
{
	unsigned int i;

	for (i = 0; i < page->image_count; ++i) {
		const struct page_image *image = &page->images[i];

		if (row >= image->row && row < image->row + image->rows)
			return image;
	}
	return NULL;
}

void *palm_page_image_at(const struct palm_page *page, int row, int *part)
{
	const struct page_image *image = image_at(page, row);

	if (!image)
		return NULL;
	*part = row - image->row;
	return image->bitmap;
}

int palm_page_attach_image(struct palm_page *page, unsigned int index, void *image, unsigned int rows,
			   int *first_row)
{
	struct page_image *entry;
	unsigned int row, i;

	if (index >= page->image_count || !image || !rows ||
	    rows > LINE_LIMIT - (unsigned int)page->line_count)
		return 0;
	entry = &page->images[index];
	if (entry->bitmap || entry->row > page->line_count)
		return 0;
	row = entry->row;
	*first_row = row;
	memmove(page->lines + row + rows, page->lines + row,
		(page->line_count - row + 1) * sizeof(page->lines[0]));
	for (i = row; i < row + rows; ++i)
		page->lines[i] = page->lines[row + rows];
	for (i = 0; i < (unsigned int)page->anchor_count; ++i)
		if (page->anchors[i].row >= row)
			page->anchors[i].row += rows;
	for (i = 0; i < page->image_count; ++i)
		if (i != index && (page->images[i].row > row ||
		    (page->images[i].row == row && i > index)))
			page->images[i].row += rows;
	page->line_count += rows;
	entry->rows = rows;
	entry->bitmap = image;
	return 1;
}

void palm_page_set_source(struct palm_page *page, char *source, unsigned int length)
{
	page->source = source;
	page->source_length = length;
}

const char *palm_page_source(const struct palm_page *page, unsigned int *length)
{
	*length = page ? page->source_length : 0;
	return page ? page->source : NULL;
}

void palm_page_free(struct palm_page *page)
{
	if (page) {
		unsigned int i;

		for (i = 0; i < page->image_count; ++i) {
			void *bitmap = page->images[i].bitmap;

#ifdef __palmos__
			if (bitmap)
				palm_reader_bitmap_free(bitmap);
#else
			free(bitmap);
#endif
		}
		if (page->forms) {
			for (i = 0; i < page->forms->control_count; ++i)
				erase_edit(&page->forms->controls[i]);
			free(page->forms);
		}
		free(page->source);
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
	if (page->lines[row] == page->lines[row + 1]) {
		*length = 0;
		return "";
	}
	*length = page->lines[row + 1] - page->lines[row] - 1;
	return page->text + page->lines[row];
}

static const struct link *page_link(const struct palm_page *page, int row, int column)
{
	int index, length;
	const struct page_image *image = image_at(page, row);

	if (image && column == 0)
		index = image->link;
	else if (palm_page_line(page, row, &length) && column >= 0 && column < length)
		index = page->cells[page->lines[row] + column] & CELL_LINK;
	else
		return NULL;
	return index ? &page->links[index - 1] : NULL;
}

const char *palm_page_link(const struct palm_page *page, int row, int column,
			   const char **field)
{
	const struct link *link = page_link(page, row, column);

	*field = NULL;
	if (link && link->control) {
		const struct form_control *item = &page->forms->controls[link->control - 1];

		if (item->type == PALM_FORM_TEXT && item->name)
			*field = page->strings + item->name;
	}
	return link ? page->strings + link->target : NULL;
}

int palm_page_control(const struct palm_page *page, int row, int column)
{
	const struct link *link = page_link(page, row, column);

	return link && link->control ? link->control - 1 : -1;
}

enum palm_form_kind palm_page_control_kind(const struct palm_page *page, int control)
{
	return page->forms->controls[control].type;
}

int palm_page_control_checked(const struct palm_page *page, int control)
{
	return (page->forms->controls[control].flags & CONTROL_MARKED) != 0;
}

void palm_page_control_toggle(struct palm_page *page, int control)
{
	struct form_control *item = &page->forms->controls[control];

	if (item->type == PALM_FORM_RADIO)
		mark_radio(page, item, 0);
	else
		mark_control(page, item, !(item->flags & CONTROL_MARKED));
}

static const char *control_value(const struct palm_page *page, const struct form_control *control)
{
	if (control->edit)
		return control->edit;
	if (control->type == PALM_FORM_SELECT && control->choice_count)
		return page->strings + page->forms->choices[control->first_choice + control->choice].value;
	return page->strings + control->value;
}

static void field_glyphs(const char *value, char *text, unsigned int capacity)
{
	const char *end = value + strlen(value);

	while (value < end && capacity > 1) {
		unsigned long code = character(&value, end, 0);

		*text++ = code == '\r' || code == '\n' || code == '\t' ? code : glyph(code);
		--capacity;
	}
	if (capacity)
		*text = 0;
}

void palm_page_control_text(const struct palm_page *page, int control, char *text, unsigned int capacity)
{
	field_glyphs(control_value(page, &page->forms->controls[control]), text, capacity);
}

unsigned int palm_form_glyph_utf8(unsigned char letter, char output[3])
{
	static const unsigned short windows_latin[] = {
		0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021,
		0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f,
		0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
		0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178
	};
	unsigned long code = letter;

	if (letter >= 0x80 && letter < 0xa0)
		code = windows_latin[letter - 0x80];
	return utf8(code, output);
}

int palm_page_control_edit(struct palm_page *page, int control, const char *text)
{
	struct form_control *item = &page->forms->controls[control];
	char *encoded, *write;
	unsigned int length = strlen(text);

	if (length > PALM_FORM_EDIT_LIMIT || (item->flags & CONTROL_READONLY))
		return 0;
	encoded = malloc(length * 3 + 1);
	if (!encoded)
		return 0;
	write = encoded;
	while (*text)
		write += palm_form_glyph_utf8(*text++, write);
	*write = 0;
	erase_edit(item);
	item->edit = encoded;
	return 1;
}

int palm_page_control_file(struct palm_page *page, int control, const char *path)
{
	struct form_control *item = &page->forms->controls[control];
	unsigned int length = strlen(path);
	char *copy;

	if (item->type != PALM_FORM_FILE || length >= TARGET_LIMIT)
		return 0;
	if (!length) {
		erase_edit(item);
		return 1;
	}
	copy = malloc(length + 1);
	if (!copy)
		return 0;
	memcpy(copy, path, length + 1);
	erase_edit(item);
	item->edit = copy;
	return 1;
}

const char *palm_page_control_path(const struct palm_page *page, int control)
{
	const struct form_control *item = &page->forms->controls[control];

	return item->edit ? item->edit : "";
}

int palm_page_control_choices(const struct palm_page *page, int control)
{
	return page->forms->controls[control].choice_count;
}

int palm_page_control_selection(const struct palm_page *page, int control)
{
	return page->forms->controls[control].choice;
}

void palm_page_control_option(const struct palm_page *page, int control, int choice,
			      char *text, unsigned int capacity)
{
	const struct form_control *item = &page->forms->controls[control];

	if (choice >= 0 && choice < item->choice_count)
		field_glyphs(page->strings + page->forms->choices[item->first_choice + choice].name, text, capacity);
	else if (capacity)
		*text = 0;
}

void palm_page_control_select(struct palm_page *page, int control, int choice)
{
	struct form_control *item = &page->forms->controls[control];

	if (choice >= 0 && choice < item->choice_count)
		item->choice = choice;
}

void palm_page_form_reset(struct palm_page *page, int control)
{
	struct page_forms *forms = page->forms;
	unsigned int form = forms->controls[control].form;
	unsigned int i;

	for (i = 0; i < forms->control_count; ++i) {
		struct form_control *item = &forms->controls[i];

		if (item->form == form) {
			erase_edit(item);
			mark_control(page, item, (item->flags & CONTROL_DEFAULT) != 0);
			item->choice = item->default_choice;
		}
	}
}

const char *palm_page_form_action(const struct palm_page *page, int control,
				 int *post, int *password, int *multipart)
{
	const struct form_control *submit = &page->forms->controls[control];
	const struct form_record *form = &page->forms->forms[submit->form - 1];

	*post = form->post;
	*password = form->password;
	*multipart = form->multipart;
	return form->unsupported || (submit->flags & CONTROL_OVERRIDE) ? NULL : page->strings + form->action;
}

static int form_byte(char **out, const char *end, char value)
{
	if (*out >= end)
		return 0;
	*(*out)++ = value;
	return 1;
}

static int form_escape(char **out, const char *end, const char *value)
{
	static const char hex[] = "0123456789ABCDEF";

	while (*value) {
		unsigned char c = *value++;

		if (c == ' ') {
			if (!form_byte(out, end, '+'))
				return 0;
		} else if (c == '\r' || c == '\n') {
			if (c == '\r' && *value == '\n')
				++value;
			if (end - *out < 6)
				return 0;
			memcpy(*out, "%0D%0A", 6);
			*out += 6;
		} else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || digit(c, 10) >= 0 ||
			   c == '*' || c == '-' || c == '.' || c == '_') {
			if (!form_byte(out, end, c))
				return 0;
		} else {
			if (end - *out < 3)
				return 0;
			*(*out)++ = '%';
			*(*out)++ = hex[c >> 4];
			*(*out)++ = hex[c & 15];
		}
	}
	return 1;
}

static int radio_marked(const struct palm_page *page, const struct form_control *control)
{
	const struct page_forms *forms = page->forms;
	unsigned int i;

	for (i = 0; i < forms->control_count; ++i) {
		const struct form_control *item = &forms->controls[i];

		if (item->form == control->form && item->type == PALM_FORM_RADIO &&
		    (item->flags & (CONTROL_ENABLED | CONTROL_MARKED)) == (CONTROL_ENABLED | CONTROL_MARKED) &&
		    !strcmp(page->strings + item->name, page->strings + control->name))
			return 1;
	}
	return 0;
}

static int form_control_included(const struct form_control *item, const struct form_control *submit)
{
	return item->form == submit->form && (item->flags & CONTROL_ENABLED) &&
	       item->type != PALM_FORM_RESET && (item->type != PALM_FORM_SUBMIT || item == submit);
}

int palm_page_form_valid(const struct palm_page *page, int control)
{
	const struct page_forms *forms = page->forms;
	const struct form_control *submit = &forms->controls[control];
	unsigned int i;

	if (forms->forms[submit->form - 1].no_validate || (submit->flags & CONTROL_NO_VALIDATE))
		return 1;
	for (i = 0; i < forms->control_count; ++i) {
		const struct form_control *item = &forms->controls[i];

		if (!form_control_included(item, submit) || !(item->flags & CONTROL_REQUIRED) ||
		    (item->flags & CONTROL_READONLY) || item->type == PALM_FORM_HIDDEN ||
		    item->type == PALM_FORM_SUBMIT)
			continue;
		if (item->type == PALM_FORM_RADIO) {
			if (!radio_marked(page, item))
				return 0;
		} else if (item->type == PALM_FORM_CHECK) {
			if (!(item->flags & CONTROL_MARKED))
				return 0;
		} else if (!*control_value(page, item)) {
			return 0;
		}
	}
	return 1;
}

int palm_page_form_field(const struct palm_page *page, int control, unsigned int *cursor,
			 const char **name, const char **value, int *file)
{
	const struct page_forms *forms = page->forms;
	const struct form_control *submit = &forms->controls[control];

	while (*cursor < forms->control_count) {
		const struct form_control *item = &forms->controls[(*cursor)++];

		if (!form_control_included(item, submit) || !item->name ||
		    ((item->type == PALM_FORM_CHECK || item->type == PALM_FORM_RADIO) &&
		     !(item->flags & CONTROL_MARKED)) || (item->type == PALM_FORM_SELECT && !item->choice_count))
			continue;
		*name = page->strings + item->name;
		*value = control_value(page, item);
		*file = item->type == PALM_FORM_FILE;
		return 1;
	}
	return 0;
}

int palm_page_form_encode(const struct palm_page *page, int control, char *out, unsigned int capacity)
{
	const char *end, *name, *value;
	char *write = out;
	unsigned int cursor = 0;
	int file;

	if (!capacity)
		return 0;
	if (!palm_page_form_valid(page, control))
		return -1;
	end = out + capacity - 1;
	while (palm_page_form_field(page, control, &cursor, &name, &value, &file)) {
		if (file || (write != out && !form_byte(&write, end, '&')) ||
		    !form_escape(&write, end, name) || !form_byte(&write, end, '=') ||
		    !form_escape(&write, end, value))
			return 0;
	}
	*write = 0;
	return 1;
}

int palm_page_bold(const struct palm_page *page, int row, int column)
{
	int length;

	return palm_page_line(page, row, &length) && column >= 0 && column < length &&
	       (page->cells[page->lines[row] + column] & CELL_BOLD);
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
