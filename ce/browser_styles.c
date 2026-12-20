#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "util/string.h"

#include "browser_styles.h"
#include "http.h"
#include "library.h"

#define STYLESHEET_LIMIT 4
#define STYLESHEET_PARSE_BUDGET (192 * 1024)

struct ce_stylesheet {
	char *url;
	char *source;
	struct uri *base;
	int length;
};

struct ce_stylesheets {
	struct ce_stylesheet sheets[STYLESHEET_LIMIT];
	struct ce_http_request *request;
	int count;
	int next;
	int secure;
	int parse_remaining;
};

struct ce_stylesheets *ce_stylesheets_create(const char *page_url)
{
	struct ce_stylesheets *stylesheets;
	int secure = !c_strncasecmp(page_url, "https://", 8);

	if (!secure && c_strncasecmp(page_url, "http://", 7))
		return NULL;
	stylesheets = calloc(1, sizeof(*stylesheets));
	if (stylesheets)
		stylesheets->secure = secure;
	return stylesheets;
}

void ce_stylesheets_cancel(struct ce_stylesheets *stylesheets)
{
	if (stylesheets && stylesheets->request) {
		ce_http_close(stylesheets->request);
		stylesheets->request = NULL;
	}
}

void ce_stylesheets_stop(struct ce_stylesheets *stylesheets)
{
	if (stylesheets) {
		ce_stylesheets_cancel(stylesheets);
		stylesheets->next = stylesheets->count;
	}
}

void ce_stylesheets_close(struct ce_stylesheets *stylesheets)
{
	int i;

	if (!stylesheets)
		return;
	ce_stylesheets_cancel(stylesheets);
	for (i = 0; i < stylesheets->count; ++i) {
		struct ce_stylesheet *sheet = &stylesheets->sheets[i];

		free(sheet->url);
		free(sheet->source);
		if (sheet->base)
			done_uri(sheet->base);
	}
	free(stylesheets);
}

void ce_stylesheets_begin_render(struct ce_stylesheets *stylesheets)
{
	stylesheets->parse_remaining = STYLESHEET_PARSE_BUDGET;
}

char *ce_stylesheets_get(void *context, struct uri *uri, int *length, struct uri **base)
{
	struct ce_stylesheets *stylesheets = context;
	char *url;
	int i;

	if ((uri->protocol != PROTOCOL_HTTPS &&
	     (stylesheets->secure || uri->protocol != PROTOCOL_HTTP)) ||
	    uri->userlen || uri->passwordlen)
		return NULL;
	url = get_uri_string(uri, URI_BASE);
	if (!url)
		return NULL;
	for (i = 0; i < stylesheets->count; ++i) {
		struct ce_stylesheet *sheet = &stylesheets->sheets[i];

		if (!strcmp(sheet->url, url)) {
			free(url);
			if (!sheet->source || sheet->length > stylesheets->parse_remaining)
				return NULL;
			stylesheets->parse_remaining -= sheet->length;
			*length = sheet->length;
			*base = sheet->base;
			return sheet->source;
		}
	}
	if (i < STYLESHEET_LIMIT && strlen(url) < CE_LIBRARY_URL_SIZE)
		stylesheets->sheets[stylesheets->count++].url = url;
	else
		free(url);
	return NULL;
}

int ce_stylesheets_pending(const struct ce_stylesheets *stylesheets)
{
	return stylesheets && stylesheets->next < stylesheets->count;
}

static int retain_stylesheet(struct ce_stylesheet *sheet, const struct ce_http_response *response)
{
	char *type;
	int is_css;
	char *source;
	char *url;
	struct uri *base;

	if (response->status != 200 || response->length <= 0)
		return 0;
	type = parse_header(response->header, "Content-Type", NULL);
	is_css = type && !c_strncasecmp(type, "text/css", 8) &&
		(!type[8] || type[8] == ';' || type[8] == ' ' || type[8] == '\t');
	free(type);
	if (!is_css)
		return 0;
	url = stracpy(response->url);
	if (!url)
		return 0;
	base = get_uri(url, URI_BASE);
	free(url);
	if (!base)
		return 0;
	source = malloc(response->length + 1);
	if (!source) {
		done_uri(base);
		return 0;
	}
	memcpy(source, response->body, response->length);
	source[response->length] = 0;
	sheet->source = source;
	sheet->base = base;
	sheet->length = response->length;
	return 1;
}

int ce_stylesheets_step(struct ce_stylesheets *stylesheets, const struct ce_http_tls *tls,
			unsigned long now)
{
	struct ce_stylesheet *sheet;
	enum ce_http_stage stage;
	int loaded = 0;

	if (!ce_stylesheets_pending(stylesheets))
		return 0;
	sheet = &stylesheets->sheets[stylesheets->next];
	if (!stylesheets->request) {
		stylesheets->request = ce_http_start_stylesheet(sheet->url, tls, now);
		if (!stylesheets->request)
			++stylesheets->next;
		return 0;
	}
	stage = ce_http_step(stylesheets->request, now);
	if (stage == CE_HTTP_COMPLETE)
		loaded = retain_stylesheet(sheet, ce_http_response(stylesheets->request));
	else if (stage != CE_HTTP_FAILED)
		return 0;
	ce_stylesheets_cancel(stylesheets);
	++stylesheets->next;
	return loaded;
}
