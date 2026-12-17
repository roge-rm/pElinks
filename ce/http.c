#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "util/memory.h"
#include "util/conv.h"
#include "browser_cookie.h"
#include "http_wire.h"

#define CONNECTION_TIMEOUT 15000UL
#define TRANSFER_TIMEOUT 30000UL

struct ce_http_request {
	enum ce_http_stage stage;
	enum ce_http_error error;
	int native_error;
	struct uri *uri;
	char *host;
	char *post_body;
	struct ce_cookie_jar **cookies;
	int same_origin;
	int cookies_received;
	struct ce_dns_query *query;
	unsigned long addresses[CE_DNS_ADDRESSES];
	int address_count;
	int next_address;
	ce_socket socket;
	unsigned long activity;
	int redirects;
	int body_limit;
	const struct ce_http_tls *tls;
	void *tls_context;
	struct string request;
	int sent;
	struct ce_http_wire wire;
	struct ce_http_response response;
};

static void disconnect(struct ce_http_request *request)
{
	ce_dns_close(request->query);
	request->query = NULL;
	if (request->tls_context) {
		request->tls->close(request->tls_context);
		request->tls_context = NULL;
	}
	ce_net_close(request->socket);
	request->socket = CE_SOCKET_INVALID;
}

static void discard_post(struct ce_http_request *request)
{
	if (request->post_body) {
		if (request->request.source)
			memset(request->request.source, 0, request->request.length);
		memset(request->post_body, 0, strlen(request->post_body));
		mem_free(request->post_body);
		request->post_body = NULL;
	}
}

static void fail(struct ce_http_request *request, enum ce_http_error error)
{
	disconnect(request);
	request->stage = CE_HTTP_FAILED;
	request->error = error;
}

static int make_request_line(struct ce_http_request *request)
{
	static const char digits[] = "0123456789ABCDEF";
	struct uri *uri = request->uri;
	struct string *line = &request->request;
	unsigned int index;

	if (!init_string(line) || !add_to_string(line, request->post_body ? "POST /" : "GET /"))
		return 0;
	for (index = 0; index < uri->datalen; ++index) {
		unsigned char byte = uri->data[index];

		if (byte < '!' || byte >= 127) {
			char escaped[3] = { '%', digits[byte >> 4], digits[byte & 15] };

			if (!add_bytes_to_string(line, escaped, sizeof(escaped)))
				return 0;
		} else if (!add_char_to_string(line, byte)) {
			return 0;
		}
	}
	if (!add_to_string(line, " HTTP/1.1\r\nHost: ") ||
	    !add_to_string(line, request->host))
		return 0;
	if (uri->portlen && (!add_char_to_string(line, ':') ||
			     !add_bytes_to_string(line, uri->port, uri->portlen)))
		return 0;
	if (!add_to_string(line, "\r\nUser-Agent: pElinks\r\nConnection: close\r\n"))
		return 0;
	if (request->body_limit == CE_HTTP_MAX_IMAGE) {
		if (!add_to_string(line, "Accept: image/png, image/jpeg, image/gif\r\n"
					   "Accept-Encoding: identity\r\n"))
			return 0;
	} else if (!add_to_string(line, "Accept: text/html, text/plain, */*\r\n"
#ifdef CONFIG_CE_GZIP
				  "Accept-Encoding: gzip\r\n")) {
#else
				  "Accept-Encoding: identity\r\n")) {
#endif
		return 0;
	}
	if (request->cookies &&
	    !ce_cookie_add_header(*request->cookies, uri, line, request->same_origin,
				  request->post_body != NULL))
		return 0;
	if (request->post_body) {
		char content_length[24];
		unsigned int length = strlen(request->post_body);

		elinks_ulongcat(content_length, NULL, length, sizeof(content_length) - 1, 0, 10, 0);
		if (!add_to_string(line, "Content-Type: application/x-www-form-urlencoded\r\n"
				   "Content-Length: ") || !add_to_string(line, content_length) ||
		    !add_to_string(line, "\r\n\r\n") ||
		    !add_bytes_to_string(line, request->post_body, length))
			return 0;
	} else if (!add_to_string(line, "\r\n")) {
		return 0;
	}
	return 1;
}

static int valid_host(const struct uri *uri)
{
	unsigned int index;

	if (!uri->hostlen || uri->hostlen > 253 || uri->ipv6 || uri->userlen ||
	    uri->passwordlen || uri->post || get_uri_port(uri) <= 0)
		return 0;
	if (uri->hostlen >= 6 &&
	    !c_strncasecmp(uri->host + uri->hostlen - 6, ".onion", 6))
		return 0;
	for (index = 0; index < uri->hostlen; ++index) {
		unsigned char byte = uri->host[index];

		if ((byte < 'a' || byte > 'z') && (byte < 'A' || byte > 'Z') &&
		    (byte < '0' || byte > '9') && byte != '-' && byte != '.' && byte != '_')
			return 0;
	}
	return 1;
}

static int same_origin(const struct uri *a, const struct uri *b)
{
	return a->protocol == b->protocol && a->hostlen == b->hostlen &&
		get_uri_port(a) == get_uri_port(b) &&
		!c_strncasecmp(a->host, b->host, a->hostlen);
}

static void start_url(struct ce_http_request *request, char *url, unsigned long now,
		      const struct uri *origin)
{
	struct uri *next = get_translated_uri(url, NULL);
	enum ce_http_error error = CE_HTTP_OK;

	if (!next || (next->protocol != PROTOCOL_HTTP && next->protocol != PROTOCOL_HTTPS) ||
	    !valid_host(next))
		error = CE_HTTP_BAD_URL;
	else if (request->uri && request->uri->protocol == PROTOCOL_HTTPS &&
		 next->protocol == PROTOCOL_HTTP)
		error = CE_HTTP_INSECURE_REDIRECT;
	else if (request->uri && request->post_body && !same_origin(request->uri, next))
		error = CE_HTTP_INSECURE_REDIRECT;
	else if (next->protocol == PROTOCOL_HTTPS && !request->tls)
		error = CE_HTTP_NO_TLS;
	if (error) {
		if (next)
			done_uri(next);
		fail(request, error);
		return;
	}

	if (origin && !same_origin(origin, next))
		request->same_origin = 0;
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	mem_free_if(request->host);
	if (request->post_body && request->request.source)
		memset(request->request.source, 0, request->request.length);
	done_string(&request->request);
	ce_http_wire_close(&request->wire);
	request->uri = next;
	request->host = memacpy(next->host, next->hostlen);
	request->sent = 0;
	request->cookies_received = 0;
	request->next_address = 0;
	request->activity = now;
	request->native_error = 0;
	if (!request->host || !make_request_line(request) || !ce_http_wire_start(&request->wire, request->body_limit)) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	request->query = ce_dns_start(request->host, &request->native_error);
	if (!request->query) {
		fail(request, CE_HTTP_LOOKUP_ERROR);
		return;
	}
	request->stage = CE_HTTP_DNS;
}

static struct ce_http_request *start_request(char *url, const struct ce_http_tls *tls,
					     unsigned long now, const char *origin, const char *body,
					     struct ce_cookie_jar **cookies, int body_limit)
{
	struct ce_http_request *request = mem_calloc(1, sizeof(*request));
	struct uri *source = NULL;

	if (!request)
		return NULL;
	request->socket = CE_SOCKET_INVALID;
	request->tls = tls;
	request->cookies = cookies;
	request->body_limit = body_limit;
	request->same_origin = 1;
	if (body) {
		request->post_body = stracpy(body);
		if (!request->post_body) {
			ce_http_close(request);
			return NULL;
		}
	}
	if (origin && *origin)
		source = get_uri((char *)origin, URI_BASE);
	start_url(request, url, now, source);
	if (source)
		done_uri(source);
	return request;
}

struct ce_http_request *ce_http_start(char *url, const struct ce_http_tls *tls,
				      unsigned long now, const char *origin, const char *body,
				      struct ce_cookie_jar **cookies)
{
	return start_request(url, tls, now, origin, body, cookies, CE_HTTP_MAX_BODY);
}

struct ce_http_request *ce_http_start_image(char *url, const struct ce_http_tls *tls,
					    unsigned long now)
{
	return start_request(url, tls, now, NULL, NULL, NULL, CE_HTTP_MAX_IMAGE);
}

static void connected(struct ce_http_request *request, unsigned long now)
{
	request->activity = now;
	if (request->uri->protocol == PROTOCOL_HTTPS) {
		request->tls_context = request->tls->open(request->socket, request->host,
							  get_uri_port(request->uri),
							  &request->native_error);
		if (!request->tls_context) {
			fail(request, CE_HTTP_TLS_ERROR);
			return;
		}
		request->stage = CE_HTTP_TLS;
	} else {
		request->stage = CE_HTTP_SEND;
	}
}

static void connect_next(struct ce_http_request *request, unsigned long now)
{
	ce_net_close(request->socket);
	request->socket = CE_SOCKET_INVALID;
	while (request->next_address < request->address_count) {
		enum ce_net_state state = ce_net_connect(
			request->addresses[request->next_address++], get_uri_port(request->uri),
			&request->socket, &request->native_error);

		if (state == CE_NET_PENDING) {
			request->stage = CE_HTTP_CONNECT;
			request->activity = now;
			return;
		}
		if (state == CE_NET_READY) {
			connected(request, now);
			return;
		}
	}
	fail(request, CE_HTTP_CONNECT_ERROR);
}

static void write_request(struct ce_http_request *request, unsigned long now)
{
	const char *data = request->request.source + request->sent;
	int length = request->request.length - request->sent;
	int count;

	if (request->tls_context) {
		count = request->tls->write(request->tls_context, data, length, &request->native_error);
	} else {
		count = ce_net_write(request->socket, data, length, &request->native_error);
		if (count < 0 && ce_net_would_block(request->native_error))
			count = CE_HTTP_AGAIN;
	}
	if (count == CE_HTTP_AGAIN)
		return;
	if (count <= 0) {
		fail(request, request->tls_context ? CE_HTTP_TLS_ERROR : CE_HTTP_IO_ERROR);
		return;
	}
	request->sent += count;
	request->activity = now;
	if (request->sent == request->request.length)
		request->stage = CE_HTTP_RECEIVE;
}

static void finish_response(struct ce_http_request *request)
{
	disconnect(request);
	discard_post(request);
	done_string(&request->request);
	request->response.url = struri(request->uri);
	request->response.status = request->wire.status;
	request->response.header = request->wire.header;
	request->response.body = request->wire.body.source;
	request->response.length = request->wire.body.length;
	request->stage = CE_HTTP_COMPLETE;
}

static int follow_redirect(struct ce_http_request *request, unsigned long now)
{
	int status = request->wire.status;
	char *location;
	char *url;

	if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308)
		return 0;
	location = parse_header(request->wire.header, "Location", NULL);
	if (!location)
		return 0;
	if (request->redirects == MAX_REDIRECTS) {
		mem_free(location);
		fail(request, CE_HTTP_TOO_MANY_REDIRECTS);
		return 1;
	}

	url = join_urls(request->uri, location);
	mem_free(location);
	if (!url) {
		fail(request, CE_HTTP_BAD_URL);
	} else {
		++request->redirects;
		if (status == 301 || status == 302 || status == 303)
			discard_post(request);
		start_url(request, url, now, request->uri);
		mem_free(url);
	}
	return 1;
}

static void read_response(struct ce_http_request *request, unsigned long now)
{
	char data[4096];
	enum ce_http_error error;
	int count;

	if (request->tls_context) {
		count = request->tls->read(request->tls_context, data, sizeof(data), &request->native_error);
	} else {
		count = ce_net_read(request->socket, data, sizeof(data), &request->native_error);
		if (count < 0 && ce_net_would_block(request->native_error))
			count = CE_HTTP_AGAIN;
	}
	if (count == CE_HTTP_AGAIN)
		return;
	if (count < 0) {
		fail(request, request->tls_context ? CE_HTTP_TLS_ERROR : CE_HTTP_IO_ERROR);
		return;
	}
	request->activity = now;
	error = count ? ce_http_wire_read(&request->wire, data, count)
	      : ce_http_wire_end(&request->wire);
	if (!count && error == CE_HTTP_BAD_RESPONSE)
		error = CE_HTTP_IO_ERROR;
	if (error) {
		fail(request, error);
		return;
	}
	if (request->wire.status >= 200 && !request->cookies_received) {
		request->cookies_received = 1;
		if (request->cookies)
			ce_cookie_receive(request->cookies, request->uri, request->wire.header);
		if (follow_redirect(request, now))
			return;
	}
	if (request->wire.done) {
		error = ce_http_wire_decode(&request->wire);
		if (error)
			fail(request, error);
		else
			finish_response(request);
	}
}

enum ce_http_stage ce_http_step(struct ce_http_request *request, unsigned long now)
{
	enum ce_net_state state;

	switch (request->stage) {
	case CE_HTTP_DNS:
		state = ce_dns_result(request->query, request->addresses, &request->address_count,
				      &request->native_error);
		if (state == CE_NET_READY) {
			ce_dns_close(request->query);
			request->query = NULL;
			connect_next(request, now);
		} else if (state == CE_NET_FAILED) {
			fail(request, CE_HTTP_LOOKUP_ERROR);
		} else if (now - request->activity >= CONNECTION_TIMEOUT) {
			fail(request, CE_HTTP_TIMEOUT);
		}
		break;
	case CE_HTTP_CONNECT:
		state = ce_net_connect_result(request->socket, &request->native_error);
		if (state == CE_NET_READY)
			connected(request, now);
		else if (state == CE_NET_FAILED || now - request->activity >= CONNECTION_TIMEOUT)
			connect_next(request, now);
		break;
	case CE_HTTP_TLS:
		state = request->tls->handshake(request->tls_context, &request->native_error);
		if (state == CE_NET_READY) {
			request->stage = CE_HTTP_SEND;
			request->activity = now;
		} else if (state == CE_NET_FAILED) {
			fail(request, CE_HTTP_TLS_ERROR);
		} else if (now - request->activity >= TRANSFER_TIMEOUT) {
			fail(request, CE_HTTP_TIMEOUT);
		}
		break;
	case CE_HTTP_SEND:
	case CE_HTTP_RECEIVE:
		if (now - request->activity >= TRANSFER_TIMEOUT)
			fail(request, CE_HTTP_TIMEOUT);
		else if (request->stage == CE_HTTP_SEND)
			write_request(request, now);
		else
			read_response(request, now);
		break;
	case CE_HTTP_COMPLETE:
	case CE_HTTP_FAILED:
		break;
	}
	return request->stage;
}

enum ce_http_error ce_http_error(const struct ce_http_request *request, int *native_error)
{
	*native_error = request->native_error;
	return request->error;
}

unsigned long ce_http_received(const struct ce_http_request *request)
{
	return request->wire.body.length;
}

const struct ce_http_response *ce_http_response(const struct ce_http_request *request)
{
	return request->stage == CE_HTTP_COMPLETE ? &request->response : NULL;
}

void ce_http_close(struct ce_http_request *request)
{
	if (!request)
		return;
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	mem_free_if(request->host);
	discard_post(request);
	done_string(&request->request);
	ce_http_wire_close(&request->wire);
	mem_free(request);
}
