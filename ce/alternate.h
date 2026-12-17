#ifndef PELINKS_CE_ALTERNATE_H
#define PELINKS_CE_ALTERNATE_H

#include "http.h"

struct ce_alternate_request;

struct ce_alternate_request *ce_alternate_start(char *url, const struct ce_http_tls *tls,
					       unsigned long now);
void ce_alternate_set_private(struct ce_alternate_request *request);
enum ce_http_stage ce_alternate_step(struct ce_alternate_request *request, unsigned long now);
enum ce_http_error ce_alternate_error(const struct ce_alternate_request *request, int *native_error);
const char *ce_alternate_message(const struct ce_alternate_request *request);
const struct ce_http_response *ce_alternate_response(const struct ce_alternate_request *request);
void ce_alternate_close(struct ce_alternate_request *request);

/* CE_HTTP_AUTH pauses at a prompt or a redirect to a web address. */
const char *ce_alternate_input(const struct ce_alternate_request *request, int *secret);
const char *ce_alternate_redirect(const struct ce_alternate_request *request);
int ce_alternate_query(const struct ce_alternate_request *request, const char *utf8,
		       char *url, unsigned int capacity);

#endif
