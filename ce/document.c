#include <stdlib.h>
#include <string.h>

#include "elinks.h"

#include "cache/cache.h"
#include "document/document.h"
#include "document/forms.h"
#include "document/html/renderer.h"
#include "document/plain/renderer.h"
#include "document/renderer.h"
#include "intl/charsets.h"
#include "protocol/uri.h"
#include "protocol/header.h"
#include "terminal/draw.h"
#include "util/box.h"
#include "util/string.h"

#include "browser_charset.h"
#include "browser_form.h"
#include "browser_memory.h"
#include "browser_styles.h"
#include "japanese.h"
#include "library.h"

#include "document.h"

struct ce_page {
	struct document *document;
	struct cache_entry entry;
	struct ce_form_edit *edits;
	struct ce_inline_image images[CE_PAGE_IMAGE_LIMIT];
	int image_count;
	/* What forms are sent in. */
	int charset;
#ifdef PELINKS_WINDOWS_MOBILE
	char *local_source;
	unsigned int local_length;
#endif
};

static void draw_form(struct ce_page *page, const struct el_form_control *control,
		      const struct link *link);

static char *add_inline_image(void *context, char *url, int columns, int rows)
{
	struct ce_page *page = context;
	struct ce_inline_image *image;
	protocol_T protocol = page->entry.uri->protocol;

	if (page->image_count >= CE_PAGE_IMAGE_LIMIT || strlen(url) >= CE_LIBRARY_URL_SIZE)
		return NULL;
	if (protocol == PROTOCOL_FILE) {
		if (c_strncasecmp(url, "file:///", 8))
			return NULL;
	} else if (c_strncasecmp(url, "https://", 8) &&
		   (protocol != PROTOCOL_HTTP || c_strncasecmp(url, "http://", 7))) {
		return NULL;
	}
	image = &page->images[page->image_count++];
	image->url = url;
	image->columns = columns;
	image->rows = rows;
	return (char *)image;
}

static void locate_inline_images(struct ce_page *page)
{
	struct el_box boxes[CE_PAGE_IMAGE_LIMIT];
	int counts[CE_PAGE_IMAGE_LIMIT] = { 0 };
	int row, index, retained = 0;
	struct document *document = page->document;

	if (!page->image_count)
		return;
	for (row = 0; row < document->height; ++row) {
		struct line *line = &document->data[row];
		unsigned int column;

		for (column = 0; column < line->length; ++column) {
			struct screen_char *cell = &line->ch.chars[column];

			if (!(cell->attr & SCREEN_ATTR_UNSEARCHABLE))
				continue;
			for (index = 0; index < page->image_count; ++index) {
				struct el_box *box = &boxes[index];

				if (cell->number != &page->images[index])
					continue;
				if (!counts[index]++) {
					set_box(box, column, row, 1, 1);
				} else {
					int right = int_max(box->x + box->width, column + 1);

					box->x = int_min(box->x, column);
					box->width = right - box->x;
					box->height = row - box->y + 1;
				}
				cell->number = NULL;
				break;
			}
		}
	}
	for (index = 0; index < page->image_count; ++index) {
		struct ce_inline_image *image = &page->images[index];
		const struct el_box *box = &boxes[index];

		if (counts[index] == image->columns * image->rows &&
		    box->width == image->columns && box->height == image->rows) {
			image->column = box->x;
			image->row = box->y;
			page->images[retained++] = *image;
		} else {
			free(image->url);
		}
	}
	page->image_count = retained;
}

/* Without a header the name tells text from HTML. */
static int is_text_file(const char *url)
{
	size_t length = strcspn(url, "?#");

	return length > 4 && !c_strncasecmp(url + length - 4, ".txt", 4);
}

/* The page was turned into UTF-8 to read it, but its site expects its own characters back. */
static void restore_addresses(struct document *document, enum ce_japanese japanese)
{
	struct form *form;
	int index;

	for (index = 0; index < document->nlinks; ++index) {
		struct link *link = &document->links[index];
		char *address = link->where ? ce_japanese_address(japanese, link->where) : NULL;

		if (address)
			mem_free_set(&link->where, address);
	}
	foreach (form, document->forms) {
		char *address = form->action ? ce_japanese_address(japanese, form->action) : NULL;

		if (address)
			mem_free_set(&form->action, address);
	}
}

struct ce_page *ce_render_page(char *url, char *header, char *source, unsigned int length,
			       int width, int height, int show_images, int use_css,
			       struct ce_stylesheets *stylesheets)
{
	struct ce_page *page = calloc(1, sizeof(*page));
	struct document_options options = { 0 };
	struct string buffer;
	enum ce_japanese japanese;
	char *converted = NULL;
	char *type;
	int index;

	if (!page)
		return NULL;
	page->entry.uri = get_uri(url, URI_BASE_FRAGMENT);
	if (!page->entry.uri) {
		free(page);
		return NULL;
	}

	options.default_form_input_size = HTML_DEFAULT_INPUT_SIZE;
	options.document_width = width;
	options.box.height = height;
	options.color_mode = COLOR_MODE_16;
	options.cp = options.assume_cp = get_cp_index("UTF-8");
	/* A charset named by the header or the page takes the place of this one. */
	if (!ce_charset_is_utf8(source, length))
		options.assume_cp = get_cp_index("windows-1252");
	options.color_flags = COLOR_ENSURE_CONTRAST;
	options.margin = 1;
	options.tables = 1;
	options.use_tabindex = 1;
	options.wrap = 1;
	options.default_style.color.background = 0xffffff;
	options.default_style.color.foreground = 0x000000;
	options.default_color.link = 0x000080;
	options.default_color.vlink = 0x800080;
	options.default_color.image_link = 0x000080;
	options.framename = "";
	options.dump = 1;
	options.css_enable = use_css != 0;
	if (use_css && stylesheets) {
		options.css_import = 1;
		options.stylesheet_context = stylesheets;
		options.get_stylesheet = ce_stylesheets_get;
		ce_stylesheets_begin_render(stylesheets);
	}
	options.image_link.display_style = 2;
	options.image_link.label_maxlen = 64;
	if (show_images) {
		options.images = 1;
		options.inline_image_context = page;
		options.add_inline_image = add_inline_image;
	}
	type = header ? parse_header(header, "Content-Type", NULL) : NULL;
	if (type ? !c_strncasecmp(type, "text/plain", 10) &&
		   (!type[10] || type[10] == ';' || type[10] == ' ') : !header && is_text_file(url))
		options.plain = 1;
	free(type);

	/* ELinks has no tables for these, so it gets the page in UTF-8. */
	page->charset = ce_charset_declared(header, source, length, options.plain);
	japanese = ce_japanese_charset(page->charset);
	if (japanese) {
		converted = ce_japanese_decode(japanese, source, length, &length);
		if (!converted) {
			ce_close_page(page);
			return NULL;
		}
		source = converted;
		options.assume_cp = options.cp;
		options.hard_assume = 1;
	}

	page->document = init_document(&page->entry, &options);
	if (!page->document) {
		free(converted);
		ce_close_page(page);
		return NULL;
	}

	buffer.source = source;
	buffer.length = length;
	page->entry.head = header;
	if (options.plain)
		render_plain_document(&page->entry, page->document, &buffer);
	else
		render_html_document(&page->entry, page->document, &buffer);
	page->entry.head = NULL;
	free(converted);
	if (!japanese)
		page->charset = page->document->cp;
	/* A failed render can leave forms and links half made. */
	if (ce_heap_render_failed()) {
		ce_close_page(page);
		return NULL;
	}
	if (japanese)
		restore_addresses(page->document, japanese);
	locate_inline_images(page);
	sort_links(page->document);
	for (index = 0; index < page->document->nlinks; ++index) {
		const struct link *link = &page->document->links[index];
		const struct el_form_control *control = get_link_form_control(link);

		if (control)
			draw_form(page, control, link);
	}
	return page;
}

void ce_close_page(struct ce_page *page)
{
	int index;

	if (!page)
		return;
#ifdef PELINKS_WINDOWS_MOBILE
	free(page->local_source);
#endif
	if (page->document) {
		ce_form_reset(&page->edits, NULL);
		object_unlock(page->document);
		done_document(page->document);
	}
	for (index = 0; index < page->image_count; ++index)
		free(page->images[index].url);
	done_uri(page->entry.uri);
	free(page);
}

int ce_page_image_count(const struct ce_page *page)
{
	return page ? page->image_count : 0;
}

const struct ce_inline_image *ce_page_image(const struct ce_page *page, int index)
{
	return index >= 0 && index < ce_page_image_count(page) ? &page->images[index] : NULL;
}

const char *ce_page_title(const struct ce_page *page)
{
	return page->document->title;
}

const struct screen_char *ce_page_row(const struct ce_page *page, int row, unsigned int *length)
{
	struct line *line;

	if (row < 0 || row >= page->document->height) {
		*length = 0;
		return NULL;
	}
	line = &page->document->data[row];
	*length = line->length;
	return line->ch.chars;
}

int ce_page_has_form_edits(const struct ce_page *page)
{
	return page->edits != NULL;
}

int ce_page_height(const struct ce_page *page)
{
	return page->document->height;
}

int ce_page_fragment(const struct ce_page *page)
{
	struct uri *uri = page->entry.uri;
	struct string fragment;
	int row = 0;

	if (!uri->fragmentlen || !init_string(&fragment))
		return 0;
	if (add_uri_to_string(&fragment, uri, URI_FRAGMENT)) {
		decode_uri_string(&fragment);
		if (fragment.length > 1)
			row = find_tag(page->document, fragment.source + 1, fragment.length - 1);
	}
	done_string(&fragment);
	return row;
}

int ce_page_set_fragment(struct ce_page *page, char *url)
{
	struct uri *uri = get_uri(url, URI_BASE_FRAGMENT);

	if (!uri)
		return -1;
	done_uri(page->entry.uri);
	page->entry.uri = uri;
	return ce_page_fragment(page);
}

int ce_page_link_count(const struct ce_page *page)
{
	return page->document->nlinks;
}

static const struct link *page_link(const struct ce_page *page, int index)
{
	if (index < 0 || index >= ce_page_link_count(page))
		return NULL;
	return &page->document->links[index];
}

int ce_page_link_bounds(const struct ce_page *page, int index, struct el_box *bounds)
{
	const struct link *link = page_link(page, index);
	int left, right, top, bottom, i;

	if (!link || !link->npoints)
		return 0;
	left = right = link->points[0].x;
	top = bottom = link->points[0].y;
	for (i = 1; i < link->npoints; ++i) {
		int x = link->points[i].x;
		int y = link->points[i].y;

		left = int_min(left, x);
		right = int_max(right, x);
		top = int_min(top, y);
		bottom = int_max(bottom, y);
	}
	set_box(bounds, left, top, right - left + 1, bottom - top + 1);
	return 1;
}

int ce_page_link_row(const struct ce_page *page, int index)
{
	const struct link *link = page_link(page, index);

	return link && link->npoints ? link->points[0].y : -1;
}

int ce_page_link_has_cell(const struct ce_page *page, int index, int column, int row)
{
	const struct link *link = page_link(page, index);
	int i;

	if (!link)
		return 0;
	for (i = 0; i < link->npoints; i++) {
		if (link->points[i].x == column && link->points[i].y == row)
			return 1;
	}
	return 0;
}

int ce_page_link_at(const struct ce_page *page, int column, int row)
{
	int index;

	for (index = 0; index < ce_page_link_count(page); index++) {
		if (ce_page_link_has_cell(page, index, column, row))
			return index;
	}
	return -1;
}

const char *ce_page_link(const struct ce_page *page, int index)
{
	const struct link *link = page_link(page, index);

	return !link || link_is_form(link) ? NULL : link->where;
}

const struct el_form_control *ce_page_form_control(const struct ce_page *page, int index)
{
	const struct link *link = page_link(page, index);

	return link ? get_link_form_control(link) : NULL;
}

char *ce_page_form_text(const struct ce_page *page, const struct el_form_control *control)
{
	const char *text = ce_form_text_edited(page->edits, control);
	struct conv_table *table;

	if (text)
		return stracpy(text);
	text = control->default_value ? control->default_value : "";
	table = get_translation_table(page->document->cp, get_cp_index("UTF-8"));
	return convert_string(table, text, strlen(text), -1, CSM_FORM, NULL, NULL, NULL);
}

int ce_page_form_state(const struct ce_page *page, const struct el_form_control *control)
{
	return ce_form_state(page->edits, control);
}

static void form_glyph(struct document *document, const struct point *point, unicode_val_T value)
{
	if (point->y >= 0 && point->y < document->height && point->x >= 0 &&
	    (unsigned int)point->x < document->data[point->y].length)
		document->data[point->y].ch.chars[point->x].data = value;
}

static void draw_form(struct ce_page *page, const struct el_form_control *control,
		      const struct link *link)
{
	const char *text;
	char *owned = NULL;
	char *cursor;
	const char *end;
	int from = 0;
	int to = link->npoints;
	int index;

	switch (control->type) {
	case FC_CHECKBOX:
	case FC_RADIO:
		if (to > 1)
			form_glyph(page->document, link->points + 1,
				   ce_page_form_state(page, control) ? 'X' : ' ');
		return;
	case FC_SELECT: {
		int state = ce_page_form_state(page, control);

		text = state >= 0 && state < control->nvalues ? control->labels[state] : NULL;
		if (!text)
			text = "";
		from = 2;
		to -= 2;
		break;
	}
	case FC_TEXT:
	case FC_TEXTAREA:
	case FC_PASSWORD:
		owned = ce_page_form_text(page, control);
		text = owned ? owned : "";
		break;
	case FC_FILE:
		text = ce_form_text_edited(page->edits, control);
		text = text ? ce_form_file_name(text) : "Choose file...";
		break;
	default:
		return;
	}
	cursor = (char *)text;
	end = cursor + strlen(cursor);
	for (index = from; index < to; ++index) {
		unicode_val_T glyph = '_';

		if (cursor < end && (control->type != FC_TEXTAREA ||
				    (*cursor != '\r' && *cursor != '\n'))) {
			glyph = utf8_to_unicode(&cursor, end);
			if (glyph == '\r' || glyph == '\n' || glyph == '\t')
				glyph = ' ';
			if (control->type == FC_PASSWORD)
				glyph = '*';
		}
		if (control->type == FC_TEXTAREA && index + 1 < to &&
		    link->points[index + 1].y != link->points[index].y) {
			if (cursor < end && *cursor == '\r')
				++cursor;
			if (cursor < end && *cursor == '\n')
				++cursor;
		}
		form_glyph(page->document, link->points + index, glyph);
		/* A double-width character takes the next cell too. */
		if (unicode_to_cell(glyph) == 2 && index + 1 < to &&
		    link->points[index + 1].y == link->points[index].y) {
			++index;
			form_glyph(page->document, link->points + index, UCS_NO_CHAR);
		}
	}
	free(owned);
}

static void redraw_form(struct ce_page *page, const struct form *form)
{
	int index;

	for (index = 0; index < ce_page_link_count(page); ++index) {
		const struct el_form_control *control = ce_page_form_control(page, index);

		if (control && control->form == form)
			draw_form(page, control, page_link(page, index));
	}
}

int ce_page_form_set_text(struct ce_page *page, const struct el_form_control *control, const char *value)
{
	if (!ce_form_set_text(&page->edits, control, value))
		return 0;
	redraw_form(page, control->form);
	return 1;
}

int ce_page_form_set_state(struct ce_page *page, const struct el_form_control *control, int state)
{
	if (!ce_form_set_state(&page->edits, control, state))
		return 0;
	redraw_form(page, control->form);
	return 1;
}

void ce_page_form_reset(struct ce_page *page, const struct el_form_control *control)
{
	if (control->form) {
		ce_form_reset(&page->edits, control->form);
		redraw_form(page, control->form);
	}
}

int ce_page_form_submit(const struct ce_page *page, const struct el_form_control *control,
			struct ce_form_submission *submission)
{
	return ce_form_submit(page->edits, control, page->charset, submission);
}

int ce_page_render_width(const struct ce_page *page)
{
	return page->document->options.document_width;
}

#ifdef PELINKS_WINDOWS_MOBILE
void ce_page_take_local_source(struct ce_page *page, char *source, unsigned int length)
{
	free(page->local_source);
	page->local_source = source;
	page->local_length = length;
}

char *ce_page_local_source(const struct ce_page *page, unsigned int *length)
{
	*length = page->local_length;
	return page->local_source;
}

void ce_page_move_local_source(struct ce_page *page, struct ce_page *previous)
{
	page->local_source = previous->local_source;
	page->local_length = previous->local_length;
	previous->local_source = NULL;
}

int ce_page_copy_form_state(struct ce_page *page, const struct ce_page *previous, int *edit_link)
{
	const struct el_form_control *active = ce_page_form_control(previous, *edit_link);
	int link;

	if (!ce_form_copy_edits(&page->edits, previous->edits, page->document))
		return 0;

	for (link = 0; link < ce_page_link_count(page); ++link) {
		const struct el_form_control *control = ce_page_form_control(page, link);

		if (!control)
			continue;
		if (active && ce_form_same_control(control, active))
			*edit_link = link;
		if (page->edits)
			draw_form(page, control, page_link(page, link));
	}
	return !active || ce_form_same_control(ce_page_form_control(page, *edit_link), active);
}
#endif
