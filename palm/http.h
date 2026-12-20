#ifndef PELINKS_PALM_HTTP_H
#define PELINKS_PALM_HTTP_H

#include <PalmOS.h>

#define PALM_URL_CAPACITY 512
#define PALM_HTTP_BODY_LIMIT 16384

struct palm_http;

enum palm_http_state {
	PALM_HTTP_PENDING,
	PALM_HTTP_DONE,
	PALM_HTTP_FAILED
};

/* The output buffer must not overlap either input. */
Boolean palm_url_resolve(const Char *base, const Char *reference,
			 Char output[PALM_URL_CAPACITY]);

struct palm_http *palm_http_start(const Char *url, const Char **error);
enum palm_http_state palm_http_step(struct palm_http *request);
void palm_http_close(struct palm_http *request);

const Char *palm_http_url(const struct palm_http *request);
const Char *palm_http_body(const struct palm_http *request);
UInt16 palm_http_length(const struct palm_http *request);
Boolean palm_http_is_html(const struct palm_http *request);
const Char *palm_http_error(const struct palm_http *request);

#endif
