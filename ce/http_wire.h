#ifndef PELINKS_CE_HTTP_WIRE_H
#define PELINKS_CE_HTTP_WIRE_H

#include "http.h"
#include "util/string.h"

#define CE_HTTP_MAX_HEADER (16 * 1024)
#define CE_HTTP_MAX_BODY (512 * 1024)

enum ce_http_framing {
	CE_HTTP_HEADER,
	CE_HTTP_FIXED_BODY,
	CE_HTTP_CLOSE_BODY,
	CE_HTTP_CHUNK_LINE,
	CE_HTTP_CHUNK_BODY,
	CE_HTTP_CHUNK_END,
	CE_HTTP_TRAILER
};

struct ce_http_wire {
	struct string body;
	struct ce_parts *parts;
	int part_count;
	enum ce_http_framing framing;
	char header[CE_HTTP_MAX_HEADER + 1];
	char line[256];
	int header_length;
	int line_length;
	int trailer_length;
	int interim_count;
	int remaining;
	int body_limit;
	int received;
	int status;
	int done;
	int gzip;
	int tunnel;
	int reusable;
	int trailing;
	int streamed;
	enum ce_http_error (*begin_body)(void *, char *, int, int, int *, int *);
	enum ce_http_error (*write_body)(void *, const char *, int);
	void *body_context;
};

char *ce_http_wire_part(struct ce_http_wire *wire, int index, int *length);
int ce_http_wire_start(struct ce_http_wire *wire, int body_limit);
enum ce_http_error ce_http_wire_read(struct ce_http_wire *wire, const char *data, int length);
enum ce_http_error ce_http_wire_end(struct ce_http_wire *wire);
enum ce_http_error ce_http_wire_decode(struct ce_http_wire *wire);
void ce_http_wire_close(struct ce_http_wire *wire);

#endif
