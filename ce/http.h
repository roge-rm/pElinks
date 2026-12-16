#ifndef PELINKS_CE_HTTP_H
#define PELINKS_CE_HTTP_H

#include "net.h"

#define CE_HTTP_AGAIN (-2)
#define CE_HTTP_MAX_IMAGE (256 * 1024)

struct ce_http_request;
struct ce_cookie_jar;

/* The TLS stream borrows its socket until close; it verifies host and chain. */
struct ce_http_tls {
	void *(*open)(ce_socket socket, const char *host, unsigned short port, int *error);
	enum ce_net_state (*handshake)(void *context, int *error);
	int (*read)(void *context, void *data, int length, int *error);
	int (*write)(void *context, const void *data, int length, int *error);
	void (*close)(void *context);
};

enum ce_http_stage {
	CE_HTTP_DNS,
	CE_HTTP_CONNECT,
	CE_HTTP_TLS,
	CE_HTTP_SEND,
	CE_HTTP_RECEIVE,
	CE_HTTP_COMPLETE,
	CE_HTTP_FAILED
};

enum ce_http_error {
	CE_HTTP_OK,
	CE_HTTP_BAD_URL,
	CE_HTTP_NO_TLS,
	CE_HTTP_INSECURE_REDIRECT,
	CE_HTTP_TOO_MANY_REDIRECTS,
	CE_HTTP_LOOKUP_ERROR,
	CE_HTTP_CONNECT_ERROR,
	CE_HTTP_TLS_ERROR,
	CE_HTTP_IO_ERROR,
	CE_HTTP_TIMEOUT,
	CE_HTTP_BAD_RESPONSE,
	CE_HTTP_UNSUPPORTED_ENCODING,
	CE_HTTP_TOO_LARGE,
	CE_HTTP_NO_MEMORY
};

struct ce_http_response {
	const char *url;
	char *header;
	char *body;
	int length;
	int status;
};

/* Step from the window's timer. Closing a pending request cancels it. */
struct ce_http_request *ce_http_start(char *url, const struct ce_http_tls *tls,
				      unsigned long now, const char *origin, const char *body,
				      struct ce_cookie_jar **cookies);
struct ce_http_request *ce_http_start_image(char *url, const struct ce_http_tls *tls,
					    unsigned long now);
enum ce_http_stage ce_http_step(struct ce_http_request *request, unsigned long now);
unsigned long ce_http_received(const struct ce_http_request *request);
enum ce_http_error ce_http_error(const struct ce_http_request *request, int *native_error);
const struct ce_http_response *ce_http_response(const struct ce_http_request *request);
void ce_http_close(struct ce_http_request *request);

#endif
