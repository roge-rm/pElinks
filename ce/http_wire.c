#include <limits.h>
#include <string.h>

#include "elinks.h"
#include "protocol/header.h"
#include "util/conv.h"
#include "util/memory.h"
#include "http_wire.h"
#include "http_parts.h"
#ifdef CONFIG_CE_GZIP
#include "http_gzip.h"
#endif

static int read_size(const char *text, int base, int limit, int *length)
{
	const char *start = text;
	int size = 0;

	while (*text) {
		int letter = c_toupper((unsigned char)*text);
		int digit;

		if (letter >= '0' && letter <= '9')
			digit = letter - '0';
		else if (letter >= 'A' && letter <= 'F')
			digit = letter - 'A' + 10;
		else
			break;
		if (digit >= base)
			break;
		if (size > (limit - digit) / base)
			return -1;
		size = size * base + digit;
		++text;
	}
	if (text == start)
		return 0;
	while (*text == ' ' || *text == '\t')
		++text;
	if (*text && !(base == 16 && *text == ';'))
		return 0;
	*length = size;
	return 1;
}

/* The terminator is present and the caller already checked for NUL bytes. */
static int response_status(const char *header, int length)
{
	int status = 0;
	int i;

	if (length < 14 || strncmp(header, "HTTP/1.", 7) ||
	    (header[7] != '0' && header[7] != '1') || header[8] != ' ' ||
	    (header[12] != ' ' && header[12] != '\r' && header[12] != '\n'))
		return 0;
	for (i = 9; i != 12; ++i) {
		if (header[i] < '0' || header[i] > '9')
			return 0;
		status = status * 10 + header[i] - '0';
	}
	return status >= 100 && status <= 599 ? status : 0;
}

static int connection_has_token(char *header, const char *token)
{
	size_t size = strlen(token);
	char *next;
	char *value;

	while ((value = parse_header(header, "Connection", &next)) != NULL) {
		const char *part = value;

		while (*part) {
			size_t length;

			part += strspn(part, ", \t");
			length = strcspn(part, ", \t");
			if (length == size && !c_strncasecmp(part, token, size)) {
				mem_free(value);
				return 1;
			}
			part += length;
		}
		mem_free(value);
		if (!next)
			break;
		header = next;
	}
	return 0;
}

/* Returns 1 for a length, 0 without one and -1 for an invalid or conflicting one. */
static int content_length(char *header, int *length)
{
	char *value;
	char *next = NULL;
	int found = 0;

	while ((value = parse_header(header, "Content-Length", &next)) != NULL) {
		char *part = value;

		/* A proxy can join repeated headers with commas. */
		while (part) {
			char *comma = strchr(part, ',');
			int size;
			int parsed;

			if (comma)
				*comma = 0;
			part += strspn(part, " \t");
			parsed = read_size(part, 10, INT_MAX, &size);
			if (parsed < 0)
				size = INT_MAX;
			if (!parsed || (found && size != *length)) {
				mem_free(value);
				return -1;
			}
			*length = size;
			found = 1;
			part = comma ? comma + 1 : NULL;
		}
		mem_free(value);
		header = next;
	}
	return found;
}

static int is_redirect(struct ce_http_wire *wire)
{
	char *location;

	if (wire->status != 301 && wire->status != 302 && wire->status != 303 &&
	    wire->status != 307 && wire->status != 308)
		return 0;
	location = parse_header(wire->header, "Location", NULL);
	mem_free_if(location);
	return location != NULL;
}

static enum ce_http_error read_header(struct ce_http_wire *wire)
{
	char *encoding;
	char *transfer;
	char *next = NULL;
	char *duplicate;
	int length;
	enum ce_http_error error = CE_HTTP_OK;

	wire->status = response_status(wire->header, wire->header_length);
	if (!wire->status || wire->status == 101)
		return CE_HTTP_BAD_RESPONSE;
	if (wire->status < 200) {
		if (++wire->interim_count > 8)
			return CE_HTTP_BAD_RESPONSE;
		wire->header_length = 0;
		return CE_HTTP_OK;
	}
	if (wire->tunnel || wire->status == 204 || wire->status == 205 || wire->status == 304) {
		wire->done = 1;
		return CE_HTTP_OK;
	}

	/* The body of a redirect is never decoded. */
	encoding = is_redirect(wire) ? NULL : parse_header(wire->header, "Content-Encoding", NULL);
	if (encoding && c_strcasecmp(encoding, "identity")) {
#ifdef CONFIG_CE_GZIP
		wire->gzip = !c_strcasecmp(encoding, "gzip") || !c_strcasecmp(encoding, "x-gzip");
#endif
		mem_free(encoding);
		if (!wire->gzip)
			return CE_HTTP_UNSUPPORTED_ENCODING;
	} else {
		mem_free_if(encoding);
	}

	transfer = parse_header(wire->header, "Transfer-Encoding", &next);
	duplicate = next ? parse_header(next, "Transfer-Encoding", NULL) : NULL;
	if (duplicate)
		error = CE_HTTP_BAD_RESPONSE;
	mem_free_if(duplicate);
	length = content_length(wire->header, &wire->remaining);

	if (!error && transfer && c_strcasecmp(transfer, "chunked"))
		error = CE_HTTP_UNSUPPORTED_ENCODING;
	if (!error && !transfer && length < 0)
		error = CE_HTTP_BAD_RESPONSE;
	if (!error && wire->status < 300 && wire->begin_body)
		error = wire->begin_body(wire->body_context, wire->header, wire->status,
					 wire->gzip, &wire->body_limit, &wire->streamed);
	if (!error && wire->streamed && (!wire->write_body || wire->gzip))
		error = CE_HTTP_BAD_RESPONSE;
	if (!error && wire->status == 200 && !wire->streamed && wire->body_limit == CE_HTTP_MAX_BODY)
		error = parts_open(wire);
	if (!error && !transfer && length && wire->remaining > wire->body_limit)
		error = CE_HTTP_TOO_LARGE;

	if (!error && transfer) {
		wire->framing = CE_HTTP_CHUNK_LINE;
	} else if (!error && length) {
		wire->framing = CE_HTTP_FIXED_BODY;
		wire->done = !wire->remaining;
	} else if (!error) {
		wire->framing = CE_HTTP_CLOSE_BODY;
	}
	/* Close when both are sent, as the end of the body is in doubt. */
	if (!error && !length != !transfer &&
	    !connection_has_token(wire->header, "close") &&
	    (wire->header[7] == '1' || connection_has_token(wire->header, "keep-alive")))
		wire->reusable = 1;
	mem_free_if(transfer);
	return error;
}

static enum ce_http_error read_chunk_line(struct ce_http_wire *wire, char byte)
{
	int parsed;

	if (byte != '\n') {
		if (!byte || wire->line_length >= sizeof(wire->line) - 1 ||
		    (wire->line_length && wire->line[wire->line_length - 1] == '\r'))
			return CE_HTTP_BAD_RESPONSE;
		wire->line[wire->line_length++] = byte;
		return CE_HTTP_OK;
	}
	if (!wire->line_length || wire->line[wire->line_length - 1] != '\r')
		return CE_HTTP_BAD_RESPONSE;
	wire->line[--wire->line_length] = 0;
	if (wire->framing == CE_HTTP_TRAILER) {
		wire->trailer_length += wire->line_length + 2;
		if (wire->trailer_length > CE_HTTP_MAX_HEADER)
			return CE_HTTP_TOO_LARGE;
		if (!wire->line_length)
			wire->done = 1;
	} else {
		parsed = read_size(wire->line, 16, wire->body_limit, &wire->remaining);
		if (!parsed)
			return CE_HTTP_BAD_RESPONSE;
		if (parsed < 0 || wire->remaining > wire->body_limit - wire->received)
			return CE_HTTP_TOO_LARGE;
		wire->framing = wire->remaining ? CE_HTTP_CHUNK_BODY : CE_HTTP_TRAILER;
	}
	wire->line_length = 0;
	return CE_HTTP_OK;
}

static int header_finished(const struct ce_http_wire *wire)
{
	const char *end = wire->header + wire->header_length;

	return wire->header_length >= 3 && end[-1] == '\n' &&
		(end[-2] == '\n' || (end[-2] == '\r' && end[-3] == '\n'));
}

int ce_http_wire_start(struct ce_http_wire *wire, int body_limit)
{
	wire->body_limit = body_limit;
	wire->framing = CE_HTTP_HEADER;
	wire->header_length = 0;
	wire->line_length = 0;
	wire->trailer_length = 0;
	wire->interim_count = 0;
	wire->remaining = 0;
	wire->received = 0;
	wire->status = 0;
	wire->done = 0;
	wire->gzip = 0;
	wire->tunnel = 0;
	wire->reusable = 0;
	wire->trailing = 0;
	wire->streamed = 0;
	wire->parts = NULL;
	wire->part_count = 0;
	wire->begin_body = NULL;
	wire->write_body = NULL;
	wire->body_context = NULL;
	return init_string(&wire->body) != NULL;
}

enum ce_http_error ce_http_wire_read(struct ce_http_wire *wire, const char *data, int length)
{
	enum ce_http_error error = CE_HTTP_OK;

	while (length && !wire->done && !error) {
		int count = 1;

		switch (wire->framing) {
		case CE_HTTP_HEADER:
			if (!*data)
				return CE_HTTP_BAD_RESPONSE;
			if (wire->header_length == CE_HTTP_MAX_HEADER)
				return CE_HTTP_TOO_LARGE;
			wire->header[wire->header_length++] = *data;
			if (header_finished(wire)) {
				wire->header[wire->header_length] = 0;
				error = read_header(wire);
			}
			break;
		case CE_HTTP_CHUNK_LINE:
		case CE_HTTP_TRAILER:
			error = read_chunk_line(wire, *data);
			break;
		case CE_HTTP_CHUNK_END:
			if (*data != (wire->remaining == 2 ? '\r' : '\n'))
				return CE_HTTP_BAD_RESPONSE;
			if (!--wire->remaining)
				wire->framing = CE_HTTP_CHUNK_LINE;
			break;
		case CE_HTTP_FIXED_BODY:
		case CE_HTTP_CHUNK_BODY:
		case CE_HTTP_CLOSE_BODY:
			count = wire->framing == CE_HTTP_CLOSE_BODY || length < wire->remaining
				? length : wire->remaining;
			if (count > wire->body_limit - wire->received)
				return CE_HTTP_TOO_LARGE;
			if (wire->streamed) {
				error = wire->write_body(wire->body_context, data, count);
				if (error)
					return error;
			} else if (wire->parts) {
				error = parts_feed(wire, data, count);
				if (error)
					return error;
			} else if (!add_bytes_to_string(&wire->body, data, count)) {
				return CE_HTTP_NO_MEMORY;
			}
			wire->received += count;
			if (wire->framing != CE_HTTP_CLOSE_BODY && !(wire->remaining -= count)) {
				if (wire->framing == CE_HTTP_FIXED_BODY) {
					wire->done = 1;
				} else {
					wire->framing = CE_HTTP_CHUNK_END;
					wire->remaining = 2;
				}
			}
			break;
		}
		data += count;
		length -= count;
	}
	if (wire->done && length) {
		wire->trailing = 1;
		wire->reusable = 0;
	}
	return error;
}

enum ce_http_error ce_http_wire_end(struct ce_http_wire *wire)
{
	if (!wire->done && wire->framing != CE_HTTP_CLOSE_BODY)
		return CE_HTTP_BAD_RESPONSE;
	wire->done = 1;
	return CE_HTTP_OK;
}

enum ce_http_error ce_http_wire_decode(struct ce_http_wire *wire)
{
	if (wire->parts) {
		enum ce_http_error error = parts_finish(wire);
		wire->part_count = wire->parts->count;
		return error;
	}
#ifdef CONFIG_CE_GZIP
	/* An empty reply has no gzip header or trailer. */
	if (wire->gzip && wire->body.length) {
		char *decoded;
		int length;
		enum ce_http_error error = ce_http_gunzip(wire->body.source, wire->body.length,
							 wire->body_limit, &decoded, &length);

		if (error)
			return error;
		mem_free(wire->body.source);
		wire->body.source = decoded;
		wire->body.length = length;
	}
#else
	(void)wire;
#endif
	return CE_HTTP_OK;
}

char *ce_http_wire_part(struct ce_http_wire *wire, int index, int *length)
{
	struct ce_parts *parts = wire->parts;
	char *data;

	if (index < 0 || index >= wire->part_count)
		return NULL;
	*length = parts->offset[index + 1] - parts->offset[index];
	data = mem_alloc(*length + 1);
	if (!data)
		return NULL;
	if (!ce_store_read(parts->file, parts->offset[index], data, *length)) {
		mem_free(data);
		return NULL;
	}
	data[*length] = 0;
	return data;
}

void ce_http_wire_close(struct ce_http_wire *wire)
{
	if (wire->parts) {
		mem_free_if(wire->parts->gzip);
		ce_store_close(wire->parts->file);
		mem_free(wire->parts);
		wire->parts = NULL;
	}
	done_string(&wire->body);
}
