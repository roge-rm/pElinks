#ifndef PELINKS_CE_HTTP_PARTS_H
#define PELINKS_CE_HTTP_PARTS_H

#include "page_store.h"
#include "../shared/page_filter.h"
#include "../shared/page_gzip.h"

#define CE_READER_LIMIT (8 * 1024 * 1024)
#define CE_PART_SIZE (16 * 1024)

struct ce_parts {
	struct ce_page_store *file;
	struct page_filter filter;
	void *gzip;
	int expanded, filtering, count;
	int offset[CE_READER_LIMIT / CE_PART_SIZE + 3];
	int tag, quote, name_length, form;
	char name[8];
	enum ce_http_error error;
};

static enum ce_http_error parts_open(struct ce_http_wire *wire)
{
	char *type = parse_header(wire->header, "Content-Type", NULL);
	char *disposition = parse_header(wire->header, "Content-Disposition", NULL);
	int html = type && ((!c_strncasecmp(type, "text/html", 9) && (!type[9] || type[9] == ';' || type[9] == ' ')) ||
			    (!c_strncasecmp(type, "application/xhtml+xml", 21) && (!type[21] || type[21] == ';' || type[21] == ' ')));

	mem_free_if(type);
	if (disposition) {
		if (c_strncasecmp(disposition, "inline", 6))
			html = 0;
		mem_free(disposition);
	}
	if (!html)
		return CE_HTTP_OK;
	wire->parts = mem_calloc(1, sizeof(*wire->parts));
	if (!wire->parts)
		return CE_HTTP_NO_MEMORY;
	if (wire->gzip) {
		wire->parts->gzip = mem_calloc(1, page_gzip_size());
		if (!wire->parts->gzip)
			return CE_HTTP_NO_MEMORY;
	}
	wire->body_limit = CE_READER_LIMIT;
	return CE_HTTP_OK;
}

static int parts_flush(struct ce_http_wire *wire)
{
	struct ce_parts *parts = wire->parts;
	struct string *body = &wire->body;

	if (parts->count + 1 >= sizeof(parts->offset) / sizeof(parts->offset[0])) {
		parts->error = CE_HTTP_TOO_LARGE;
		return 0;
	}
	if (!parts->file)
		parts->file = ce_store_open();
	if (!parts->file || !ce_store_write(parts->file, body->source, body->length)) {
		parts->error = CE_HTTP_FILE_ERROR;
		return 0;
	}
	parts->offset[parts->count + 1] = parts->offset[parts->count] + body->length;
	++parts->count;
	body->length = 0;
	body->source[0] = 0;
	return 1;
}

static int parts_filtered(void *context, const char *data, unsigned int size)
{
	struct ce_http_wire *wire = context;
	struct ce_parts *parts = wire->parts;
	unsigned int i, start = 0;

	/* Break after a tag or between words, never in a quoted attribute. */
	for (i = 0; i < size; ++i) {
		char c = data[i];
		int length = wire->body.length + i - start + 1;

		if (parts->quote) {
			if (c == parts->quote)
				parts->quote = 0;
		} else if (parts->tag) {
			if (parts->name_length >= 0) {
				if (pf_space(c) || c == '>') {
					parts->name[parts->name_length] = 0;
					if (!strcmp(parts->name, "form"))
						parts->form = 1;
					else if (!strcmp(parts->name, "/form"))
						parts->form = 0;
					parts->name_length = -1;
				} else if (parts->name_length < 7)
					parts->name[parts->name_length++] = pf_lower(c);
			}
			if (c == '"' || c == 39)
				parts->quote = c;
			else if (c == '>')
				parts->tag = 0;
		} else if (c == '<') {
			parts->tag = 1;
			parts->name_length = 0;
		}
		if (length > CE_HTTP_MAX_BODY) {
			parts->error = CE_HTTP_TOO_LARGE;
			return 0;
		}
		if (length >= CE_PART_SIZE && !parts->tag && !parts->form &&
		    ((c == '>' && parts->name[0] == '/') ||
		     (length >= CE_PART_SIZE + 8192 && (c == '>' || pf_space(c))))) {
			if (!add_bytes_to_string(&wire->body, data + start, i + 1 - start) || !parts_flush(wire))
				return 0;
			start = i + 1;
		}
	}
	return start == size || add_bytes_to_string(&wire->body, data + start, size - start) != NULL;
}

static int parts_expanded(void *context, const char *data, unsigned int size)
{
	struct ce_http_wire *wire = context;
	struct ce_parts *parts = wire->parts;

	if (size > CE_READER_LIMIT - parts->expanded) {
		parts->error = CE_HTTP_TOO_LARGE;
		return 0;
	}
	parts->expanded += size;
	if (parts->expanded <= 2 * CE_PART_SIZE)
		return add_bytes_to_string(&wire->body, data, size) != NULL;
	if (!parts->filtering) {
		struct string original = wire->body;
		int ok;

		if (!init_string(&wire->body)) {
			wire->body = original;
			return 0;
		}
		parts->filtering = 1;
		ok = page_filter_feed(&parts->filter, original.source, original.length, parts_filtered, wire);
		done_string(&original);
		if (!ok)
			return 0;
	}
	return page_filter_feed(&parts->filter, data, size, parts_filtered, wire);
}

static enum ce_http_error parts_feed(struct ce_http_wire *wire, const char *data, int length)
{
	struct ce_parts *parts = wire->parts;
	int ok = parts->gzip ? page_gzip_feed(parts->gzip, data, length, parts_expanded, wire) :
		parts_expanded(wire, data, length);

	return ok ? CE_HTTP_OK : parts->error ? parts->error : CE_HTTP_BAD_RESPONSE;
}

static enum ce_http_error parts_finish(struct ce_http_wire *wire)
{
	struct ce_parts *parts = wire->parts;

	if (parts->gzip && wire->received && !page_gzip_finish(parts->gzip))
		return CE_HTTP_BAD_RESPONSE;
	mem_free_if(parts->gzip);
	parts->gzip = NULL;
	if (parts->filtering && !page_filter_finish(&parts->filter, parts_filtered, wire))
		return parts->error ? parts->error : CE_HTTP_NO_MEMORY;
	if (parts->file) {
		if (wire->body.length && !parts_flush(wire))
			return parts->error;
		if (!realloc_string(&wire->body, parts->offset[1]))
			return CE_HTTP_NO_MEMORY;
		wire->body.length = parts->offset[1];
		if (!ce_store_read(parts->file, 0, wire->body.source, wire->body.length))
			return CE_HTTP_FILE_ERROR;
		wire->body.source[wire->body.length] = 0;
	}
	return CE_HTTP_OK;
}
#endif
