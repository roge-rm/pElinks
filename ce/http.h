#ifndef PELINKS_CE_HTTP_H
#define PELINKS_CE_HTTP_H

#include <stddef.h>

#include "net.h"

#define CE_HTTP_AGAIN (-2)
/* The connection closed without the TLS goodbye, so data may be missing. */
#define CE_HTTP_CUT_OFF (-3)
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
	CE_HTTP_FAILED,
	CE_HTTP_AUTH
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
	CE_HTTP_NO_MEMORY,
	CE_HTTP_PROXY_ERROR,
	CE_HTTP_CANCELLED,
	CE_HTTP_FILE_ERROR
};

struct ce_http_response {
	const char *url;
	char *header;
	char *body;
	int length;
	int status;
	int streamed;
	int part, part_count;
	/* The reply gave no length and was cut off. */
	int incomplete;
};

struct ce_http_body_sink {
	void *context;
	enum ce_http_error (*begin)(void *context, const char *url, char *header,
				    int status, int gzip, int *limit, int *stream);
	enum ce_http_error (*write)(void *context, const char *data, int length);
};

/* A NULL origin is an address the user chose. SameSite=Strict cookies go with it.
 * Step from the window's timer. Closing a pending request cancels it. */
struct ce_http_request *ce_http_start(char *url, const struct ce_http_tls *tls,
				      unsigned long now, const char *origin, const char *body,
				      struct ce_cookie_jar **cookies);
struct ce_http_request *ce_http_start_body(char *url, const struct ce_http_tls *tls,
					   unsigned long now, const char *origin, const void *body,
					   size_t body_length, const char *content_type,
					   struct ce_cookie_jar **cookies);
struct ce_http_request *ce_http_start_with_sink(char *url, const struct ce_http_tls *tls,
						unsigned long now, const char *origin, const void *body,
						size_t body_length, const char *content_type,
						struct ce_cookie_jar **cookies,
						const struct ce_http_body_sink *sink);
struct ce_http_request *ce_http_start_image(char *url, const struct ce_http_tls *tls,
					    unsigned long now);
struct ce_http_request *ce_http_start_stylesheet(char *url, const struct ce_http_tls *tls,
						 unsigned long now);
enum ce_http_stage ce_http_step(struct ce_http_request *request, unsigned long now);
/* The time before this doesn't count towards a timeout. */
void ce_http_resumed(struct ce_http_request *request, unsigned long now);
unsigned long ce_http_received(const struct ce_http_request *request);
enum ce_http_error ce_http_error(const struct ce_http_request *request, int *native_error);
const struct ce_http_response *ce_http_response(const struct ce_http_request *request);
char *ce_http_part(struct ce_http_request *request, int index, int *length);
void ce_http_use_part(struct ce_http_request *request, int index, char *data, int length);
void ce_http_close(struct ce_http_request *request);

/* Empty selects a direct connection. Changes apply to new requests. */
int ce_http_set_proxy(const char *address);
int ce_http_idle(unsigned long now);
void ce_http_disconnect_idle(void);

/* A NULL user or password declines the challenge and displays the response. */
const char *ce_http_auth_host(const struct ce_http_request *request);
int ce_http_auth_encrypted(const struct ce_http_request *request);
void ce_http_authenticate(struct ce_http_request *request, const char *user,
			  const char *password, unsigned long now);
void ce_http_clear_auth(void);

#endif
