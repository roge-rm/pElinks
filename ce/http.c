#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "util/base64.h"
#include "util/memory.h"
#include "util/conv.h"
#include "browser_cookie.h"
#include "http_wire.h"

#define CONNECTION_TIMEOUT 15000UL
#define TRANSFER_TIMEOUT 30000UL
#define KEEP_ALIVE_TIMEOUT 5000UL
#define MAX_HOST 253
#define MAX_AUTH_REALM 255
#define MAX_AUTH_LENGTH 1024
#define CE_HTTP_MAX_STYLESHEET (48 * 1024)

struct ce_http_proxy {
	char host[MAX_HOST + 1];
	unsigned short port;
	unsigned long generation;
};

static struct ce_http_proxy proxy;

static struct {
	ce_socket socket;
	const struct ce_http_tls *tls;
	void *tls_context;
	char host[MAX_HOST + 1];
	unsigned short port;
	unsigned long activity;
} idle = { CE_SOCKET_INVALID, NULL, NULL, "", 0, 0 };

static struct ce_http_auth_entry {
	char host[MAX_HOST + 1];
	int protocol;
	unsigned short port;
	char realm[MAX_AUTH_REALM + 1];
	char *token;
} auth_cache[4];
static unsigned int next_auth_slot;

struct ce_http_request {
	enum ce_http_stage stage;
	enum ce_http_error error;
	int native_error;
	struct uri *uri;
	char *host;
	char *post_body;
	int post_length;
	char *content_type;
	char *auth_realm;
	char *auth_token;
	int auth_prompted;
	int auth_from_cache;
	struct ce_http_proxy proxy;
	struct ce_cookie_jar **cookies;
	int same_origin;
	int user_chosen;
	int cookies_received;
	struct ce_dns_query *query;
	unsigned long addresses[CE_DNS_ADDRESSES];
	int address_count;
	int next_address;
	ce_socket socket;
	unsigned long activity;
	int reused;
	int redirects;
	int body_limit;
	const struct ce_http_tls *tls;
	void *tls_context;
	struct string request;
	struct string tunnel;
	int sent;
	int post_sent;
	int proxy_stage;
	struct ce_http_body_sink sink;
	struct ce_http_wire wire;
	struct ce_http_response response;
};

static int host_character(unsigned char byte)
{
	return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
		(byte >= '0' && byte <= '9') || byte == '-' || byte == '.' || byte == '_';
}

static void clear_bytes(void *data, size_t length)
{
	volatile unsigned char *byte = data;

	while (length--)
		*byte++ = 0;
}

static void forget_secret(char **secret)
{
	if (*secret) {
		clear_bytes(*secret, strlen(*secret));
		mem_free(*secret);
		*secret = NULL;
	}
}

void ce_http_clear_auth(void)
{
	unsigned int index;

	for (index = 0; index < sizeof_array(auth_cache); ++index)
		forget_secret(&auth_cache[index].token);
	next_auth_slot = 0;
}

void ce_http_disconnect_idle(void)
{
	if (idle.socket == CE_SOCKET_INVALID)
		return;
	if (idle.tls_context)
		idle.tls->close(idle.tls_context);
	ce_net_close(idle.socket);
	idle.socket = CE_SOCKET_INVALID;
	idle.tls_context = NULL;
}

int ce_http_idle(unsigned long now)
{
	if (idle.socket != CE_SOCKET_INVALID && now - idle.activity >= KEEP_ALIVE_TIMEOUT)
		ce_http_disconnect_idle();
	return idle.socket != CE_SOCKET_INVALID;
}

int ce_http_set_proxy(const char *address)
{
	const char *port = address;
	size_t length = 0;
	unsigned int number = 0;

	if (address && *address) {
		while (host_character((unsigned char)*port))
			++port;
		length = port - address;
		if (!length || length > MAX_HOST)
			return 0;
		if (*port == ':') {
			while (*++port >= '0' && *port <= '9') {
				number = number * 10 + (*port - '0');
				if (number > 65535)
					return 0;
			}
			if (!number)
				return 0;
		} else {
			number = 8080;
		}
		if (*port)
			return 0;
	}
	if (proxy.port != number || strlen(proxy.host) != length ||
	    (length && c_strncasecmp(proxy.host, address, length))) {
		ce_http_disconnect_idle();
		ce_http_clear_auth();
		if (length)
			memcpy(proxy.host, address, length);
		proxy.host[length] = 0;
		proxy.port = number;
		++proxy.generation;
	}
	return 1;
}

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
	request->proxy_stage = 0;
	done_string(&request->tunnel);
}

static void discard_post(struct ce_http_request *request)
{
	if (request->post_body) {
		clear_bytes(request->post_body, request->post_length);
		mem_free(request->post_body);
		request->post_body = NULL;
	}
}

static void discard_request_line(struct ce_http_request *request)
{
	if (request->request.source)
		clear_bytes(request->request.source, request->request.length);
	done_string(&request->request);
}

static void fail(struct ce_http_request *request, enum ce_http_error error)
{
	disconnect(request);
	request->stage = CE_HTTP_FAILED;
	request->error = error;
}

static int append_host(struct string *line, const struct ce_http_request *request)
{
	const struct uri *uri = request->uri;

	return add_to_string(line, request->host) &&
		(!uri->portlen || (add_char_to_string(line, ':') &&
				  add_bytes_to_string(line, uri->port, uri->portlen)));
}

static int make_request_line(struct ce_http_request *request)
{
	static const char digits[] = "0123456789ABCDEF";
	struct uri *uri = request->uri;
	struct string *line = &request->request;
	unsigned int index;

	if (!init_string(line) || !add_to_string(line, request->post_body ? "POST " : "GET "))
		return 0;
	if (request->proxy.port && uri->protocol == PROTOCOL_HTTP &&
	    (!add_to_string(line, "http://") || !append_host(line, request)))
		return 0;
	if (!add_char_to_string(line, '/'))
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
	if (!add_to_string(line, " HTTP/1.1\r\nHost: ") || !append_host(line, request) ||
	    !add_to_string(line, "\r\nUser-Agent: pElinks\r\n"))
		return 0;
	if (request->body_limit == CE_HTTP_MAX_IMAGE) {
		if (!add_to_string(line, "Accept: image/png, image/jpeg, image/gif\r\n"
					   "Accept-Encoding: identity\r\n"))
			return 0;
	} else if (request->body_limit == CE_HTTP_MAX_STYLESHEET) {
		if (!add_to_string(line, "Accept: text/css\r\nAccept-Encoding: identity\r\n"))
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
	if (request->auth_token &&
	    (!add_to_string(line, "Authorization: Basic ") ||
	     !add_to_string(line, request->auth_token) || !add_to_string(line, "\r\n")))
		return 0;
	if (request->post_body) {
		char content_length[24];

		elinks_ulongcat(content_length, NULL, request->post_length, sizeof(content_length) - 1, 0, 10, 0);
		if (!add_to_string(line, "Content-Type: ") ||
		    !add_to_string(line, request->content_type ? request->content_type :
				   "application/x-www-form-urlencoded") ||
		    !add_to_string(line, "\r\nContent-Length: ") || !add_to_string(line, content_length) ||
		    !add_to_string(line, "\r\n"))
			return 0;
	}
	return add_to_string(line, "\r\n") != NULL;
}

static int valid_host(const struct uri *uri)
{
	unsigned int index;

	if (!uri->hostlen || uri->hostlen > MAX_HOST || uri->ipv6 || uri->userlen ||
	    uri->passwordlen || uri->post || get_uri_port(uri) <= 0)
		return 0;
	if (uri->hostlen >= 6 &&
	    !c_strncasecmp(uri->host + uri->hostlen - 6, ".onion", 6))
		return 0;
	for (index = 0; index < uri->hostlen; ++index)
		if (!host_character((unsigned char)uri->host[index]))
			return 0;
	return 1;
}

static int same_origin(const struct uri *a, const struct uri *b)
{
	return a->protocol == b->protocol && a->hostlen == b->hostlen &&
		get_uri_port(a) == get_uri_port(b) &&
		!c_strncasecmp(a->host, b->host, a->hostlen);
}

static int https_upgrade(const struct uri *from, const struct uri *to)
{
	return from->protocol == PROTOCOL_HTTP && to->protocol == PROTOCOL_HTTPS &&
		get_uri_port(from) == 80 && get_uri_port(to) == 443 && from->hostlen == to->hostlen &&
		!c_strncasecmp(from->host, to->host, to->hostlen);
}

static int reuse_connection(struct ce_http_request *request, unsigned long now)
{
	if (request->post_body || request->auth_token || !ce_http_idle(now) ||
	    request->proxy.generation != proxy.generation ||
	    idle.port != get_uri_port(request->uri) ||
	    idle.tls != (request->uri->protocol == PROTOCOL_HTTPS ? request->tls : NULL) ||
	    c_strcasecmp(idle.host, request->host))
		return 0;
	if (ce_net_poll(idle.socket, CE_NET_READABLE, &request->native_error)) {
		ce_http_disconnect_idle();
		return 0;
	}
	request->socket = idle.socket;
	request->tls_context = idle.tls_context;
	idle.socket = CE_SOCKET_INVALID;
	idle.tls_context = NULL;
	request->reused = 1;
	request->stage = CE_HTTP_SEND;
	return 1;
}

static void cache_connection(struct ce_http_request *request, unsigned long now)
{
	if (!request->wire.reusable || !request->wire.done || request->wire.status == 401 ||
	    request->socket == CE_SOCKET_INVALID || request->proxy.generation != proxy.generation)
		return;
	ce_http_disconnect_idle();
	idle.socket = request->socket;
	idle.tls = request->tls_context ? request->tls : NULL;
	idle.tls_context = request->tls_context;
	idle.port = get_uri_port(request->uri);
	strcpy(idle.host, request->host);
	idle.activity = now;
	request->socket = CE_SOCKET_INVALID;
	request->tls_context = NULL;
}

static enum ce_http_error begin_body(void *context, char *header, int status, int gzip,
				     int *limit, int *stream)
{
	struct ce_http_request *request = context;

	return request->sink.begin(request->sink.context, struri(request->uri), header, status,
				   gzip, limit, stream);
}

static enum ce_http_error write_body(void *context, const char *data, int length)
{
	struct ce_http_request *request = context;

	return request->sink.write(request->sink.context, data, length);
}

static int start_wire(struct ce_http_request *request)
{
	ce_http_wire_close(&request->wire);
	if (!ce_http_wire_start(&request->wire, request->body_limit))
		return 0;
	if (request->sink.begin) {
		request->wire.begin_body = begin_body;
		if (request->sink.write)
			request->wire.write_body = write_body;
		request->wire.body_context = request;
	}
	return 1;
}

static void start_dns(struct ce_http_request *request)
{
	const char *host = request->proxy.port ? request->proxy.host : request->host;

	request->native_error = 0;
	request->query = ce_dns_start(host, &request->native_error);
	if (!request->query) {
		fail(request, request->proxy.port ? CE_HTTP_PROXY_ERROR : CE_HTTP_LOOKUP_ERROR);
		return;
	}
	request->stage = CE_HTTP_DNS;
}

static void start_transport(struct ce_http_request *request, unsigned long now, int reuse)
{
	disconnect(request);
	discard_request_line(request);
	request->sent = 0;
	request->post_sent = 0;
	request->cookies_received = 0;
	request->next_address = 0;
	request->activity = now;
	request->native_error = 0;
	request->reused = 0;
	if (!make_request_line(request) || !start_wire(request)) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	if (!reuse || !reuse_connection(request, now))
		start_dns(request);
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
	else if (request->uri && request->post_body && !same_origin(request->uri, next) &&
		 !https_upgrade(request->uri, next))
		error = CE_HTTP_INSECURE_REDIRECT;
	else if (next->protocol == PROTOCOL_HTTPS && !request->tls)
		error = CE_HTTP_NO_TLS;
	if (error) {
		if (next)
			done_uri(next);
		fail(request, error);
		return;
	}

	if (origin && !same_origin(origin, next) &&
	    !(request->user_chosen && request->uri && https_upgrade(request->uri, next)))
		request->same_origin = 0;
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	mem_free_if(request->host);
	mem_free_set(&request->auth_realm, NULL);
	forget_secret(&request->auth_token);
	request->auth_prompted = 0;
	request->auth_from_cache = 0;
	request->uri = next;
	request->host = memacpy(next->host, next->hostlen);
	if (!request->host) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	start_transport(request, now, 1);
}

static struct ce_http_request *start_request(char *url, const struct ce_http_tls *tls,
					     unsigned long now, const char *origin, const void *body,
					     size_t body_length, const char *content_type,
					     struct ce_cookie_jar **cookies, int body_limit,
					     const struct ce_http_body_sink *sink)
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
	request->proxy = proxy;
	if (sink)
		request->sink = *sink;
	if (body) {
		if (body_length >= INT_MAX || (content_type && content_type[strcspn(content_type, "\r\n")])) {
			fail(request, body_length >= INT_MAX ? CE_HTTP_TOO_LARGE : CE_HTTP_BAD_URL);
			return request;
		}
		request->post_length = body_length;
		request->post_body = memacpy(body, body_length);
		if (content_type)
			request->content_type = stracpy(content_type);
		if (!request->post_body || (content_type && !request->content_type)) {
			fail(request, CE_HTTP_NO_MEMORY);
			return request;
		}
	}
	request->user_chosen = !origin;
	if (origin) {
		source = get_uri((char *)origin, URI_BASE);
		request->same_origin = source != NULL;
	}
	start_url(request, url, now, source);
	if (source)
		done_uri(source);
	return request;
}

struct ce_http_request *ce_http_start(char *url, const struct ce_http_tls *tls,
				      unsigned long now, const char *origin, const char *body,
				      struct ce_cookie_jar **cookies)
{
	return ce_http_start_body(url, tls, now, origin, body, body ? strlen(body) : 0, NULL, cookies);
}

struct ce_http_request *ce_http_start_body(char *url, const struct ce_http_tls *tls,
					   unsigned long now, const char *origin, const void *body,
					   size_t body_length, const char *content_type,
					   struct ce_cookie_jar **cookies)
{
	return ce_http_start_with_sink(url, tls, now, origin, body, body_length, content_type, cookies, NULL);
}

struct ce_http_request *ce_http_start_with_sink(char *url, const struct ce_http_tls *tls,
						unsigned long now, const char *origin, const void *body,
						size_t body_length, const char *content_type,
						struct ce_cookie_jar **cookies,
						const struct ce_http_body_sink *sink)
{
	return start_request(url, tls, now, origin, body, body_length, content_type, cookies,
			     CE_HTTP_MAX_BODY, sink);
}

struct ce_http_request *ce_http_start_image(char *url, const struct ce_http_tls *tls,
					    unsigned long now)
{
	return start_request(url, tls, now, NULL, NULL, 0, NULL, NULL, CE_HTTP_MAX_IMAGE, NULL);
}

struct ce_http_request *ce_http_start_stylesheet(char *url, const struct ce_http_tls *tls,
						 unsigned long now)
{
	return start_request(url, tls, now, NULL, NULL, 0, NULL, NULL, CE_HTTP_MAX_STYLESHEET, NULL);
}

static void start_tls(struct ce_http_request *request)
{
	/* The CE TLS backend holds one open context. */
	if (idle.tls_context)
		ce_http_disconnect_idle();
	request->tls_context = request->tls->open(request->socket, request->host,
						  get_uri_port(request->uri), &request->native_error);
	if (!request->tls_context) {
		fail(request, CE_HTTP_TLS_ERROR);
		return;
	}
	request->stage = CE_HTTP_TLS;
}

static int make_tunnel_request(struct ce_http_request *request)
{
	struct string *line = &request->tunnel;
	char port[8];

	elinks_ulongcat(port, NULL, get_uri_port(request->uri), sizeof(port) - 1, 0, 10, 0);
	return init_string(line) && add_to_string(line, "CONNECT ") &&
		add_to_string(line, request->host) && add_char_to_string(line, ':') &&
		add_to_string(line, port) && add_to_string(line, " HTTP/1.1\r\nHost: ") &&
		add_to_string(line, request->host) && add_char_to_string(line, ':') &&
		add_to_string(line, port) && add_to_string(line, "\r\n\r\n");
}

static void connected(struct ce_http_request *request, unsigned long now)
{
	request->activity = now;
	if (request->uri->protocol == PROTOCOL_HTTPS) {
		if (!request->proxy.port) {
			start_tls(request);
			return;
		}
		if (!make_tunnel_request(request)) {
			fail(request, CE_HTTP_NO_MEMORY);
			return;
		}
		request->proxy_stage = 1;
		request->wire.tunnel = 1;
	}
	request->stage = CE_HTTP_SEND;
}

static void connect_next(struct ce_http_request *request, unsigned long now)
{
	ce_net_close(request->socket);
	request->socket = CE_SOCKET_INVALID;
	while (request->next_address < request->address_count) {
		unsigned short port = request->proxy.port ? request->proxy.port : get_uri_port(request->uri);
		enum ce_net_state state = ce_net_connect(
			request->addresses[request->next_address++], port,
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
	fail(request, request->proxy.port ? CE_HTTP_PROXY_ERROR : CE_HTTP_CONNECT_ERROR);
}

static int retry_idle_connection(struct ce_http_request *request, unsigned long now)
{
	if (!request->reused || request->post_body || request->wire.header_length || request->wire.interim_count)
		return 0;
	start_transport(request, now, 0);
	return 1;
}

static void write_request(struct ce_http_request *request, unsigned long now)
{
	struct string *line = request->proxy_stage ? &request->tunnel : &request->request;
	const char *data;
	int length;
	int count;
	int sending_body = request->sent == line->length;

	if (sending_body) {
		data = request->post_body + request->post_sent;
		length = request->post_length - request->post_sent;
	} else {
		data = line->source + request->sent;
		length = line->length - request->sent;
	}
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
		if (!retry_idle_connection(request, now))
			fail(request, request->proxy_stage ? CE_HTTP_PROXY_ERROR :
			     request->tls_context ? CE_HTTP_TLS_ERROR : CE_HTTP_IO_ERROR);
		return;
	}
	if (sending_body)
		request->post_sent += count;
	else
		request->sent += count;
	request->activity = now;
	if (request->sent == line->length &&
	    (request->proxy_stage || !request->post_body || request->post_sent == request->post_length))
		request->stage = CE_HTTP_RECEIVE;
}

static void finish_response(struct ce_http_request *request, unsigned long now)
{
	cache_connection(request, now);
	disconnect(request);
	discard_post(request);
	discard_request_line(request);
	forget_secret(&request->auth_token);
	request->response.url = struri(request->uri);
	request->response.status = request->wire.status;
	request->response.part_count = request->wire.part_count;
	request->response.header = request->wire.header;
	request->response.streamed = request->wire.streamed;
	request->response.body = request->wire.streamed ? NULL : request->wire.body.source;
	request->response.length = request->wire.streamed ? request->wire.received : request->wire.body.length;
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
		cache_connection(request, now);
		if (status == 301 || status == 302 || status == 303)
			discard_post(request);
		start_url(request, url, now, request->uri);
		mem_free(url);
	}
	return 1;
}

static char *realm_value(const char *value, const char *end)
{
	char realm[MAX_AUTH_REALM + 1];
	int length = 0;

	while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
		--end;
	if (value == end)
		return NULL;
	if (*value != '"') {
		if (end - value > MAX_AUTH_REALM || value + strcspn(value, " \t,") < end)
			return NULL;
		return memacpy(value, end - value);
	}
	++value;
	while (value < end && *value != '"') {
		if (*value == '\\')
			++value;
		if (value == end || length == MAX_AUTH_REALM)
			return NULL;
		realm[length++] = *value++;
	}
	return value == end - 1 && *value == '"' ? memacpy(realm, length) : NULL;
}

static char *basic_realm(const char *value)
{
	int basic = 0;

	while (*(value += strspn(value, " ,\t"))) {
		size_t length = strcspn(value, "= ,\t");
		const char *param = value + length;
		const char *end;
		int quoted = 0;

		param += strspn(param, " \t");
		if (*param != '=') {
			basic = length == 5 && !c_strncasecmp(value, "Basic", length);
			value = param;
			continue;
		}
		++param;
		param += strspn(param, " \t");
		for (end = param; *end && (*end != ',' || quoted); ++end) {
			if (*end == '"')
				quoted = !quoted;
			else if (quoted && *end == '\\' && end[1])
				++end;
		}
		if (basic && !quoted && length == 5 && !c_strncasecmp(value, "realm", length))
			return realm_value(param, end);
		value = end;
	}
	return NULL;
}

static char *auth_challenge(char *header)
{
	char *challenge;
	char *next;

	while ((challenge = parse_header(header, "WWW-Authenticate", &next)) != NULL) {
		char *realm = basic_realm(challenge);

		mem_free(challenge);
		if (realm || !next)
			return realm;
		header = next;
	}
	return NULL;
}

static struct ce_http_auth_entry *find_auth(const struct ce_http_request *request)
{
	unsigned int index;

	for (index = 0; index < sizeof_array(auth_cache); ++index) {
		struct ce_http_auth_entry *entry = &auth_cache[index];

		if (entry->token && entry->protocol == request->uri->protocol &&
		    entry->port == get_uri_port(request->uri) && !c_strcasecmp(entry->host, request->host) &&
		    !strcmp(entry->realm, request->auth_realm))
			return entry;
	}
	return NULL;
}

static void remember_auth(const struct ce_http_request *request)
{
	struct ce_http_auth_entry *entry;
	char *token = stracpy(request->auth_token);

	if (!token)
		return;
	entry = find_auth(request);
	if (!entry) {
		entry = &auth_cache[next_auth_slot];
		next_auth_slot = (next_auth_slot + 1) % sizeof_array(auth_cache);
	}
	forget_secret(&entry->token);
	entry->token = token;
	entry->protocol = request->uri->protocol;
	entry->port = get_uri_port(request->uri);
	strcpy(entry->host, request->host);
	strcpy(entry->realm, request->auth_realm);
}

static int check_auth(struct ce_http_request *request, unsigned long now)
{
	struct ce_http_auth_entry *entry;

	if (request->wire.status != 401) {
		if (request->auth_token && !request->auth_from_cache && request->wire.status < 400 &&
		    request->proxy.generation == proxy.generation)
			remember_auth(request);
		return 0;
	}
	if (request->auth_from_cache) {
		entry = find_auth(request);
		if (entry)
			forget_secret(&entry->token);
	}
	forget_secret(&request->auth_token);
	if (request->body_limit != CE_HTTP_MAX_BODY || request->auth_prompted)
		return 0;
	mem_free_set(&request->auth_realm, auth_challenge(request->wire.header));
	if (!request->auth_realm)
		return 0;
	entry = find_auth(request);
	if (entry && !request->auth_from_cache && request->proxy.generation == proxy.generation) {
		request->auth_token = stracpy(entry->token);
		if (!request->auth_token) {
			fail(request, CE_HTTP_NO_MEMORY);
		} else {
			request->auth_from_cache = 1;
			start_transport(request, now, 0);
		}
	} else {
		request->auth_prompted = 1;
		request->stage = CE_HTTP_AUTH;
	}
	return 1;
}

const char *ce_http_auth_host(const struct ce_http_request *request)
{
	return request->host;
}

int ce_http_auth_encrypted(const struct ce_http_request *request)
{
	return request->uri->protocol == PROTOCOL_HTTPS;
}

static int valid_auth_text(const char *value)
{
	const unsigned char *byte = (const unsigned char *)value;

	for (; *byte; ++byte)
		if (*byte < 0x20 || *byte == 0x7f)
			return 0;
	return 1;
}

void ce_http_authenticate(struct ce_http_request *request, const char *user,
			  const char *password, unsigned long now)
{
	unsigned char pair[MAX_AUTH_LENGTH + 1];
	size_t user_length;
	size_t password_length;

	if (request->stage != CE_HTTP_AUTH)
		return;
	if (!user || !password) {
		request->stage = CE_HTTP_RECEIVE;
		request->activity = now;
		return;
	}
	user_length = strlen(user);
	password_length = strlen(password);
	if (user_length >= MAX_AUTH_LENGTH || password_length >= MAX_AUTH_LENGTH - user_length ||
	    strchr(user, ':') || !valid_auth_text(user) || !valid_auth_text(password)) {
		request->stage = CE_HTTP_RECEIVE;
		request->activity = now;
		return;
	}
	memcpy(pair, user, user_length);
	pair[user_length] = ':';
	memcpy(pair + user_length + 1, password, password_length);
	request->auth_token = (char *)base64_encode_bin(pair, user_length + password_length + 1, NULL);
	clear_bytes(pair, sizeof(pair));
	if (!request->auth_token) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	request->auth_from_cache = 0;
	start_transport(request, now, 0);
}

static void finish_body(struct ce_http_request *request, unsigned long now)
{
	enum ce_http_error error = ce_http_wire_decode(&request->wire);

	if (error)
		fail(request, error);
	else
		finish_response(request, now);
}

/* Keeps a page that has no length to check against. Other replies need all their data. */
static int accept_cut_off(struct ce_http_request *request)
{
	const struct ce_http_wire *wire = &request->wire;

	if (request->proxy_stage || wire->framing != CE_HTTP_CLOSE_BODY || wire->streamed ||
	    !wire->body.length || request->body_limit != CE_HTTP_MAX_BODY)
		return 0;
	if (ce_http_wire_decode(&request->wire))
		return 0;
	request->response.incomplete = 1;
	return 1;
}

static void finish_tunnel(struct ce_http_request *request)
{
	if (request->wire.status < 200 || request->wire.status >= 300 || request->wire.trailing) {
		fail(request, CE_HTTP_PROXY_ERROR);
		return;
	}
	request->proxy_stage = 0;
	request->sent = 0;
	done_string(&request->tunnel);
	if (!start_wire(request)) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	start_tls(request);
}

static void read_response(struct ce_http_request *request, unsigned long now)
{
	char data[4096];
	enum ce_http_error error;
	int count;

	if (request->wire.done) {
		finish_body(request, now);
		return;
	}
	if (request->tls_context) {
		count = request->tls->read(request->tls_context, data, sizeof(data), &request->native_error);
	} else {
		count = ce_net_read(request->socket, data, sizeof(data), &request->native_error);
		if (count < 0 && ce_net_would_block(request->native_error))
			count = CE_HTTP_AGAIN;
	}
	if (count == CE_HTTP_AGAIN)
		return;
	if (count <= 0 && retry_idle_connection(request, now))
		return;
	if (count == CE_HTTP_CUT_OFF && accept_cut_off(request)) {
		finish_response(request, now);
		return;
	}
	if (count < 0) {
		fail(request, request->proxy_stage ? CE_HTTP_PROXY_ERROR :
		     request->tls_context ? CE_HTTP_TLS_ERROR : CE_HTTP_IO_ERROR);
		return;
	}
	request->activity = now;
	error = count ? ce_http_wire_read(&request->wire, data, count)
	      : ce_http_wire_end(&request->wire);
	if (!count && error == CE_HTTP_BAD_RESPONSE)
		error = CE_HTTP_IO_ERROR;
	if (error) {
		fail(request, request->proxy_stage ? CE_HTTP_PROXY_ERROR : error);
		return;
	}
	if (request->proxy_stage) {
		if (request->wire.done)
			finish_tunnel(request);
		return;
	}
	if (request->wire.status >= 200 && !request->cookies_received) {
		if (request->proxy.port && request->uri->protocol == PROTOCOL_HTTP && request->wire.status == 407) {
			fail(request, CE_HTTP_PROXY_ERROR);
			return;
		}
		request->cookies_received = 1;
		if (request->cookies)
			ce_cookie_receive(request->cookies, request->uri, request->wire.header);
		if (check_auth(request, now) || follow_redirect(request, now))
			return;
	}
	if (request->wire.done)
		finish_body(request, now);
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
			fail(request, request->proxy.port ? CE_HTTP_PROXY_ERROR : CE_HTTP_LOOKUP_ERROR);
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
		if (now - request->activity >= TRANSFER_TIMEOUT) {
			if (!retry_idle_connection(request, now))
				fail(request, CE_HTTP_TIMEOUT);
		} else if (request->stage == CE_HTTP_SEND)
			write_request(request, now);
		else
			read_response(request, now);
		break;
	case CE_HTTP_COMPLETE:
	case CE_HTTP_FAILED:
	case CE_HTTP_AUTH:
		break;
	}
	return request->stage;
}

enum ce_http_error ce_http_error(const struct ce_http_request *request, int *native_error)
{
	*native_error = request->native_error;
	return request->error;
}

void ce_http_resumed(struct ce_http_request *request, unsigned long now)
{
	request->activity = now;
}

unsigned long ce_http_received(const struct ce_http_request *request)
{
	return request->wire.received;
}

const struct ce_http_response *ce_http_response(const struct ce_http_request *request)
{
	return request->stage == CE_HTTP_COMPLETE ? &request->response : NULL;
}

char *ce_http_part(struct ce_http_request *request, int index, int *length)
{
	return ce_http_wire_part(&request->wire, index, length);
}

void ce_http_use_part(struct ce_http_request *request, int index, char *data, int length)
{
	mem_free(request->wire.body.source);
	request->wire.body.source = request->response.body = data;
	request->wire.body.length = request->response.length = length;
	request->response.part = index;
}

void ce_http_close(struct ce_http_request *request)
{
	if (!request)
		return;
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	mem_free_if(request->host);
	mem_free_if(request->content_type);
	mem_free_if(request->auth_realm);
	forget_secret(&request->auth_token);
	discard_post(request);
	discard_request_line(request);
	ce_http_wire_close(&request->wire);
	mem_free(request);
}
