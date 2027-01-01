#include "http.h"
#include "article.h"
#include "gopher.h"
#include "gzip.h"
#include "download.h"
#include "cookie.h"
#include "reader.h"
#include "pollen.h"
#include "local.h"
#ifdef PALM_OS5
#include "arm_tls.h"
#include "gemini.h"
#endif
#include "transport.h"

#include <NetMgr.h>

#define HTTP_HEADER_LIMIT 4096
#define HTTP_HEADERS_TOTAL 32768UL
#define HTTP_REDIRECT_LIMIT 5
#define HTTP_TIMEOUT_SECONDS 30
#define HTTP_TOTAL_SECONDS 1800UL
#define DOWNLOAD_LIMIT (16UL * 1024 * 1024)
#define MULTIPART_LIMIT (128UL * 1024)
#define MULTIPART_TYPE_LIMIT 102
#define BASIC_LIMIT 176

enum request_phase {
	REQUEST_OPEN,
	REQUEST_LOOKUP,
	REQUEST_SOCKET,
	REQUEST_CONNECT,
	REQUEST_PROXY,
	REQUEST_SECURE,
	REQUEST_SEND,
	REQUEST_RECEIVE,
	REQUEST_DOWNLOAD,
	REQUEST_AUTH,
	REQUEST_INPUT,
	REQUEST_DONE,
	REQUEST_FAILED
};

enum chunk_phase {
	CHUNK_SIZE,
	CHUNK_DATA,
	CHUNK_DATA_CR,
	CHUNK_DATA_LF,
	CHUNK_TRAILER
};

struct parsed_url {
	const Char *host;
	const Char *host_end;
	const Char *path;
	const Char *fragment;
	UInt16 port;
	Boolean secure;
	Boolean gopher;
	Boolean gemini;
};

/* What the header lines read so far have said about the response. */
struct response_headers {
	UInt32 total;
	UInt16 status;
	Char *location;
	Char filename[128];
	Boolean encoding_bad;
	Boolean type_ok;
	Boolean transfer_seen;
	Boolean encoding_seen;
	Boolean attachment;
	Boolean basic_challenge;
	Boolean long_line;
};

struct palm_http {
	Char url[PALM_URL_CAPACITY];
	Char buffer[HTTP_HEADER_LIMIT + 1];
	Char *body;
	Char *post;
	Char *basic;
	UInt32 post_length;
	Char content_type[MULTIPART_TYPE_LIMIT];
	const Char *error;
	NetSocketAddrINType address;
	NetSocketRef socket;
	const struct palm_secure_ops *secure_ops;
	void *secure;
	enum palm_http_asset asset;
	UInt32 started;
	UInt32 activity;
	Int32 expected;
	UInt16 ref;
	UInt16 length;
	UInt32 position;
	UInt16 header_length;
	UInt16 body_limit;
	UInt16 redirects;
	enum request_phase phase;
	Boolean opened;
	Boolean connecting;
	struct response_headers headers;
	Boolean headers_done;
	Boolean incomplete;
	Boolean low_memory;
	Boolean html;
	Boolean chunked;
	Boolean gzip;
	Boolean identity_only;
	Boolean proxy;
	Boolean proxy_connect;
	Boolean form_post;
	Boolean user_chosen;
	Boolean same_origin;
	Boolean private_query;
	Boolean basic_used;
	Boolean basic_retry;
	Char gopher_type;
#ifdef PALM_OS5
	Boolean gemtext;
	Boolean gemini_request;
	Boolean secret;
#endif
	enum chunk_phase chunk_phase;
	UInt32 chunk_remaining;
	UInt16 chunk_line;
	UInt16 trailer_total;
	UInt16 deferred;
	UInt32 downloaded;
	struct palm_download *download;
	struct article *article;
	const Char *saved;
};

static Boolean use_pollen;
static Boolean reader_mode, pollen_raw;

void palm_http_pollen_raw(Boolean enabled)
{
	pollen_raw = enabled;
}

void palm_http_reader(Boolean enabled)
{
	reader_mode = enabled;
}

struct article *palm_http_take_article(struct palm_http *request)
{
	struct article *a = request->article;

	request->article = NULL;
	return a;
}

Boolean palm_http_is_article(const struct palm_http *request)
{
	return request->article != NULL;
}

Boolean palm_http_select_part(struct palm_http *request, UInt16 part)
{
	UInt16 length;
	Char *source = article_read(request->article, part, &length);

	if (!source)
		return false;
	MemPtrFree(request->body);
	request->body = source;
	request->length = length;
	return true;
}

static Char proxy_host[netDNSMaxDomainName + 1];
static UInt16 proxy_port;
static struct basic_session {
	Char url[PALM_URL_CAPACITY];
	Char token[BASIC_LIMIT];
	Boolean encrypted;
} *basic_session;

void palm_http_use_pollen(Boolean enabled)
{
	use_pollen = enabled;
}

static Boolean file_url(const Char *url)
{
	return !StrNCaselessCompare(url, "file:///", 8);
}

static Boolean gopher_url(const Char *url)
{
	return !StrNCaselessCompare(url, "gopher://", 9);
}

static Boolean gemini_url(const Char *url)
{
	return !StrNCaselessCompare(url, "gemini://", 9);
}

static Boolean digit(Char value)
{
	return value >= '0' && value <= '9';
}

static Boolean host_char(Char value)
{
	return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
	       digit(value) || value == '.' || value == '-' || value == '_';
}

/* Trim an address and encode the spaces inside it. */
static Boolean clean_url(const Char *text, Char output[PALM_URL_CAPACITY])
{
	const Char *end;
	UInt16 length = 0;

	while (*text && (UInt8)*text <= ' ')
		++text;
	end = text + StrLen(text);
	while (end > text && (UInt8)end[-1] <= ' ')
		--end;
	for (; text < end; ++text) {
		if (length + (*text == ' ' ? 3 : 1) >= PALM_URL_CAPACITY)
			return false;
		if (*text == ' ') {
			MemMove(output + length, "%20", 3);
			length += 3;
		} else {
			output[length++] = *text;
		}
	}
	output[length] = 0;
	return true;
}

static Boolean parse_url(const Char *url, struct parsed_url *parsed)
{
	const Char *cursor;
	UInt32 port = 0;

	if (StrLen(url) >= PALM_URL_CAPACITY)
		return false;
	parsed->secure = !StrNCaselessCompare(url, "https://", 8);
	parsed->gopher = gopher_url(url);
	parsed->gemini = gemini_url(url);
	if (!parsed->secure && !parsed->gopher && !parsed->gemini &&
	    StrNCaselessCompare(url, "http://", 7))
		return false;
	parsed->host = cursor = url + (parsed->gopher || parsed->gemini ? 9 : parsed->secure ? 8 : 7);
	while (host_char(*cursor))
		++cursor;
	if (cursor == parsed->host || cursor - parsed->host > netDNSMaxDomainName)
		return false;
	parsed->host_end = cursor;
	parsed->port = parsed->gopher ? 70 : parsed->gemini ? 1965 : parsed->secure ? 443 : 80;
	if (*cursor == ':') {
		++cursor;
		while (digit(*cursor)) {
			port = port * 10 + (*cursor++ - '0');
			if (port > 65535)
				return false;
		}
		if (!port)
			return false;
		parsed->port = (UInt16)port;
	}
	if (*cursor && *cursor != '/' && *cursor != '?' && *cursor != '#')
		return false;
	parsed->path = cursor;
	parsed->fragment = NULL;
	for (; *cursor; ++cursor) {
		if ((UInt8)*cursor <= ' ' || (UInt8)*cursor == 127 || *cursor == '\\')
			return false;
		if (*cursor == '#' && !parsed->fragment)
			parsed->fragment = cursor;
	}
	if (!parsed->fragment)
		parsed->fragment = cursor;
	return true;
}

/* Remove dot segments from the path in place, keeping the query and fragment. */
Boolean palm_http_set_proxy(const Char *address)
{
	Char url[PALM_URL_CAPACITY];
	struct parsed_url parsed;
	UInt16 length;

	if (!*address) {
		proxy_host[0] = 0;
		proxy_port = 0;
		return true;
	}
	if (StrLen(address) >= sizeof(url) - 7)
		return false;
	StrCopy(url, "http://");
	StrCat(url, address);
	if (!parse_url(url, &parsed) || *parsed.path)
		return false;
	length = parsed.host_end - parsed.host;
	MemMove(proxy_host, parsed.host, length);
	proxy_host[length] = 0;
	proxy_port = parsed.host_end == parsed.path ? 8080 : parsed.port;
	return true;
}

static void normalise_path(Char *path)
{
	Char *from;
	Char *to;

	if (*path != '/')
		return;
	from = to = path + 1;
	while (*from && *from != '?' && *from != '#') {
		Char *segment = from;
		Int16 length;

		while (*from && *from != '/' && *from != '?' && *from != '#')
			++from;
		length = from - segment;
		if (length == 2 && segment[0] == '.' && segment[1] == '.') {
			if (to > path + 1) {
				--to;
				while (to > path + 1 && to[-1] != '/')
					--to;
			}
		} else if (length != 1 || segment[0] != '.') {
			MemMove(to, segment, length);
			to += length;
			if (*from == '/')
				*to++ = '/';
		}
		if (*from == '/')
			++from;
	}
	MemMove(to, from, StrLen(from) + 1);
}

static Boolean resolve(const Char *base, const Char *reference, Char output[PALM_URL_CAPACITY])
{
	struct parsed_url parsed;
	const Char *prefix = base;
	const Char *cursor;
	UInt16 prefix_length = 0;
	UInt16 reference_length = StrLen(reference);
	Boolean slash = false;

	if (file_url(reference))
		return file_url(base) && palm_local_resolve(base, reference, output);
	if (file_url(base) && StrNCaselessCompare(reference, "http://", 7) &&
	    StrNCaselessCompare(reference, "https://", 8) && !gopher_url(reference) && !gemini_url(reference))
		return palm_local_resolve(base, reference, output);
	if (!StrNCaselessCompare(reference, "http://", 7) ||
	    !StrNCaselessCompare(reference, "https://", 8) || gopher_url(reference) || gemini_url(reference)) {
		prefix_length = 0;
	} else if (!StrNCompare(reference, "//", 2)) {
		if (!parse_url(base, &parsed))
			return false;
		prefix_length = parsed.gopher || parsed.gemini ? 7 : parsed.secure ? 6 : 5;
	} else {
		if (!parse_url(base, &parsed))
			return false;
		cursor = parsed.path;
		if (!*reference || *reference == '#') {
			cursor = parsed.fragment;
		} else if (*reference != '/') {
			if (*reference == '?') {
				while (*cursor && *cursor != '?' && *cursor != '#')
					++cursor;
			} else {
				const Char *part;

				for (part = reference; *part && *part != '/' && *part != '?' &&
				     *part != '#'; ++part)
					if (*part == ':')
						return false;
				for (part = cursor; *part && *part != '?' && *part != '#'; ++part)
					if (*part == '/')
						cursor = part + 1;
				slash = cursor == parsed.path;
			}
		}
		prefix_length = cursor - base;
	}
	if ((UInt32)prefix_length + slash + reference_length >= PALM_URL_CAPACITY)
		return false;
	if (prefix_length)
		MemMove(output, prefix, prefix_length);
	if (slash)
		output[prefix_length++] = '/';
	MemMove(output + prefix_length, reference, reference_length + 1);
	if (!parse_url(output, &parsed))
		return false;
	if (!parsed.gopher)
		normalise_path((Char *)parsed.path);
	return true;
}

Boolean palm_url_resolve(const Char *base, const Char *reference,
			 Char output[PALM_URL_CAPACITY])
{
	Char *clean = MemPtrNew(PALM_URL_CAPACITY);
	Boolean resolved;

	if (!clean)
		return false;
	resolved = clean_url(reference, clean) && resolve(base, clean, output);
	MemPtrFree(clean);
	return resolved;
}

static void close_socket(struct palm_http *request)
{
	Err error;

	if (request->secure) {
		request->secure_ops->close(request->secure);
		request->secure = NULL;
	}
	if (request->socket >= 0) {
		NetSocketLingerType linger;

		/* Palm OS 5 has 16 TCP connections, and a normal close keeps one for over a minute. */
		linger.onOff = 1;
		linger.time = 0;
		NetLibSocketOptionSet(request->ref, request->socket, netSocketOptLevelSocket,
				      netSocketOptSockLinger, &linger, sizeof(linger), 1, &error);
		NetLibSocketClose(request->ref, request->socket, 1, &error);
		request->socket = -1;
	}
}

static void close_network(struct palm_http *request)
{
	close_socket(request);
	if (request->opened) {
		NetLibClose(request->ref, false);
		request->opened = false;
	}
}

static void fail(struct palm_http *request, const Char *message)
{
	request->error = message;
	request->phase = REQUEST_FAILED;
	article_close(palm_http_take_article(request));
	close_network(request);
	if (request->download) {
		palm_download_close(request->download);
		request->download = NULL;
	}
}

/* A page over the largest size fails no matter how much memory is free. */
static void fail_memory(struct palm_http *request, const Char *message)
{
	request->low_memory = request->expected <= (Int32)PALM_PAGE_SOURCE_LIMIT &&
			      request->body_limit < PALM_PAGE_SOURCE_LIMIT;
	fail(request, message);
}

static UInt16 body_limit(const struct palm_http *request)
{
	UInt32 free_bytes, largest_chunk;
	UInt16 limit;

	if (MemHeapFreeBytes(MemPtrHeapID(request), &free_bytes, &largest_chunk) != errNone)
		return 0;
	limit = palm_page_source_limit(free_bytes, largest_chunk);
	if (request->asset == PALM_HTTP_STYLESHEET && limit > 12 * 1024)
		limit = 12 * 1024;
	if (request->asset == PALM_HTTP_IMAGE && limit > 32768U)
		limit = 32768U;
	return limit;
}

/* Give unused space back so a converted page has room beside this one. */
static void shrink_body(struct palm_http *request)
{
	if (request->body)
		MemPtrResize(request->body, request->length + 1UL);
}

static const Char *http_error(const struct palm_http *request)
{
	return request->headers.status == 404 ? "Page not found (HTTP 404)." :
	       "The server returned an HTTP error.";
}

/* Switch without repeating a request, including a form submission. */
static Boolean start_article(struct palm_http *request)
{
	const Char *error;

	request->article = article_open(request->gzip, &error);
	if (!request->article) {
		request->low_memory = !StrCompare(error, "Not enough memory.");
		fail(request, error);
		return false;
	}
	request->downloaded = request->length;
	if (request->length && !article_write(request->article, request->body, request->length, &error)) {
		fail(request, error);
		return false;
	}
	if (request->body)
		MemPtrFree(request->body);
	request->body = NULL;
	request->length = 0;
	request->headers_done = true;
	return true;
}

static Boolean article_allowed(const struct palm_http *request)
{
	return request->asset == PALM_HTTP_PAGE && request->html && request->headers.status == 200;
}

static void done(struct palm_http *request)
{
	close_network(request);
	shrink_body(request);
	if (!request->article && !request->download && request->gzip && article_allowed(request) &&
	    palm_gunzip_size(request->body, request->length) > body_limit(request) &&
	    !start_article(request))
		return;
	if (request->article) {
		const Char *error;

		if (!article_finish(request->article, &error)) {
			fail(request, error);
			return;
		}
		request->body = article_read(request->article, 0, &request->length);
		if (!request->body) {
			fail(request, "Cannot read saved page.");
			return;
		}
	} else if (request->download) {
		const Char *message = NULL;

		if (!palm_download_finish(request->download, &message)) {
			fail(request, message);
			return;
		}
		palm_download_close(request->download);
		request->download = NULL;
		request->saved = message ? message : "Download saved.";
	} else if (request->gzip && request->length) {
		UInt16 size;
		UInt16 limit = body_limit(request);
		Char *expanded = palm_gunzip(request->body, request->length, limit, &size);

		if (!expanded) {
			UInt32 needed = palm_gunzip_size(request->body, request->length);

			request->low_memory = needed > limit && needed <= PALM_PAGE_SOURCE_LIMIT;
			fail(request, request->incomplete ? "The response ended early." :
			     "Invalid or oversized compressed response.");
			return;
		}
		MemPtrFree(request->body);
		request->body = expanded;
		request->length = size;
	} else {
		request->body[request->length] = 0;
	}
	if (request->headers.status >= 400 && !request->length) {
		fail(request, http_error(request));
		return;
	}
	if (request->private_query) {
		Char *query = StrChr(request->url, '?');

		if (query)
			MemSet(query, StrLen(query), 0);
	}
	request->phase = REQUEST_DONE;
}

static struct palm_http *start_request(const Char *url, enum palm_http_asset asset,
				       const Char **error, Boolean *low_memory)
{
	struct palm_http *request;
	struct parsed_url parsed;

	*error = NULL;
	*low_memory = false;
	request = MemPtrNew(sizeof(*request));
	if (!request) {
		*low_memory = true;
		*error = "Not enough memory.";
		return NULL;
	}
	MemSet(request, sizeof(*request), 0);
	request->socket = -1;
	request->asset = asset;
	if (!clean_url(url, request->url)) {
		*error = "Address is too long.";
	} else if (!file_url(request->url)) {
		if (!parse_url(request->url, &parsed))
			*error = "Enter a valid web address.";
		else if (asset != PALM_HTTP_PAGE && (parsed.gopher || parsed.gemini))
			*error = "Unsupported resource address.";
#ifndef PALM_OS5
		else if (parsed.gemini)
			*error = "Gemini needs the Palm OS 5 build.";
		else if (parsed.secure && !use_pollen)
			*error = "Choose Pollen in HTTPS settings.";
#endif
	}
	if (*error) {
		palm_http_close(request);
		return NULL;
	}
	return request;
}

struct palm_http *palm_http_start_asset(const Char *url, enum palm_http_asset asset,
					const Char **error)
{
	Boolean low_memory;

	return start_request(url, asset, error, &low_memory);
}

struct palm_http *palm_http_start(const Char *url, const Char **error, Boolean *low_memory)
{
	return start_request(url, PALM_HTTP_PAGE, error, low_memory);
}

struct palm_http *palm_http_start_post(const Char *url, Char *body, UInt32 length, const Char **error)
{
	struct palm_http *request;
	struct parsed_url parsed;

	if (!parse_url(url, &parsed) || parsed.gemini || parsed.gopher || length > PALM_POST_LIMIT) {
		*error = "Unsupported form submission.";
		return NULL;
	}
	request = palm_http_start_asset(url, PALM_HTTP_PAGE, error);
	if (!request)
		return NULL;
	request->post = body;
	request->post_length = length;
	request->form_post = true;
	StrCopy(request->content_type, "application/x-www-form-urlencoded");
	return request;
}

struct palm_http *palm_http_start_multipart(const Char *url, Char *body, UInt32 length,
					  const Char *content_type, const Char **error)
{
	static const Char prefix[] = "multipart/form-data; boundary=";
	struct palm_http *request;
	struct parsed_url parsed;
	const Char *scan;
	UInt16 type_length = StrLen(content_type);

	*error = "Unsupported multipart form submission.";
	if (!body || !length || length > MULTIPART_LIMIT ||
	    type_length <= sizeof(prefix) - 1 || type_length >= MULTIPART_TYPE_LIMIT ||
	    StrNCompare(content_type, prefix, sizeof(prefix) - 1) ||
	    !parse_url(url, &parsed) || parsed.gemini || parsed.gopher)
		return NULL;
	for (scan = content_type + sizeof(prefix) - 1; *scan; ++scan)
		if (!host_char(*scan))
			return NULL;
	request = palm_http_start_asset(url, PALM_HTTP_PAGE, error);
	if (!request)
		return NULL;
	request->post = body;
	request->post_length = length;
	request->form_post = true;
	StrCopy(request->content_type, content_type);
	return request;
}

static void discard_post(struct palm_http *request)
{
	if (request->post) {
		MemSet(request->post, request->post_length, 0);
		MemPtrFree(request->post);
		request->post = NULL;
		request->post_length = 0;
	}
}

static Boolean same_origin(const Char *first, const Char *second)
{
	struct parsed_url a, b;
	UInt16 length;

	if (!parse_url(first, &a) || !parse_url(second, &b) || a.gopher || b.gopher ||
	    a.gemini || b.gemini || a.secure != b.secure || a.port != b.port)
		return false;
	length = a.host_end - a.host;
	return length == b.host_end - b.host && !StrNCaselessCompare(a.host, b.host, length);
}

void palm_http_set_origin(struct palm_http *request, const Char *url)
{
	request->user_chosen = !url;
	request->same_origin = !url || same_origin(request->url, url);
}

void palm_http_clear_auth(void)
{
	if (basic_session) {
		MemSet(basic_session, sizeof(*basic_session), 0);
		MemPtrFree(basic_session);
		basic_session = NULL;
	}
}

static void discard_headers(struct palm_http *request)
{
	if (request->headers.location)
		MemPtrFree(request->headers.location);
	MemSet(&request->headers, sizeof(request->headers), 0);
}

static void discard_basic(struct palm_http *request)
{
	if (request->basic) {
		MemSet(request->basic, BASIC_LIMIT, 0);
		MemPtrFree(request->basic);
		request->basic = NULL;
	}
}

void palm_http_auth_host(const struct palm_http *request, Char host[PALM_URL_CAPACITY])
{
	struct parsed_url parsed;
	UInt16 length;

	host[0] = 0;
	if (parse_url(request->url, &parsed)) {
		length = parsed.path - parsed.host;
		MemMove(host, parsed.host, length);
		host[length] = 0;
	}
}

Boolean palm_http_auth_encrypted(const struct palm_http *request)
{
	struct parsed_url parsed;

	return parse_url(request->url, &parsed) && parsed.secure &&
	       (!use_pollen || palm_pollen_port() == PALM_POLLEN_PAIRED_PORT);
}

Boolean palm_http_authorize(struct palm_http *request, const Char *user, const Char *password)
{
	static const Char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	UInt8 plain[128];
	UInt16 user_length = StrLen(user), password_length = StrLen(password), used, i;
	Char *out;

	if (request->phase != REQUEST_AUTH || !user_length || StrChr(user, ':') ||
	    (UInt32)user_length + password_length + 1 > sizeof(plain))
		return false;
	request->basic = MemPtrNew(BASIC_LIMIT);
	if (!request->basic)
		return false;
	MemMove(plain, user, user_length);
	plain[user_length] = ':';
	MemMove(plain + user_length + 1, password, password_length);
	used = user_length + password_length + 1;
	out = request->basic;
	for (i = 0; i < used; i += 3) {
		UInt8 a = plain[i], b = i + 1 < used ? plain[i + 1] : 0, c = i + 2 < used ? plain[i + 2] : 0;

		*out++ = alphabet[a >> 2];
		*out++ = alphabet[((a & 3) << 4) | (b >> 4)];
		*out++ = i + 1 < used ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
		*out++ = i + 2 < used ? alphabet[c & 63] : '=';
	}
	*out = 0;
	MemSet(plain, sizeof(plain), 0);
	request->basic_retry = true;
	request->phase = REQUEST_OPEN;
	return true;
}

void palm_http_private_query(struct palm_http *request)
{
	request->private_query = true;
}

static Boolean basic_path_safe(const struct parsed_url *parsed)
{
	const Char *start = parsed->path;
	const Char *pos;

	for (pos = start; pos < parsed->fragment && *pos != '?'; ++pos) {
		if (*pos == '%' || *pos == ';' || (*pos == '/' && pos[1] == '/'))
			return false;
		if (*pos == '.' && (pos == start || pos[-1] == '/')) {
			const Char *end = pos + 1;

			if (*end == '.')
				++end;
			if (end == parsed->fragment || *end == '/' || *end == '?')
				return false;
		}
	}
	return true;
}

static const Char *basic_for_request(const struct palm_http *request, const struct parsed_url *parsed)
{
	struct parsed_url cached;
	UInt16 length;

	if (request->basic)
		return request->basic;
	if (!basic_session || !basic_path_safe(parsed) ||
	    !same_origin(basic_session->url, request->url) ||
	    (basic_session->encrypted && !palm_http_auth_encrypted(request)) ||
	    !parse_url(basic_session->url, &cached))
		return NULL;
	length = cached.fragment - cached.path;
	if (length == 1 && *cached.path == '/' && *parsed->path != '/')
		return basic_session->token;
	if (length <= parsed->fragment - parsed->path && !StrNCompare(parsed->path, cached.path, length))
		return basic_session->token;
	return NULL;
}

static void keep_basic(const struct palm_http *request, const struct parsed_url *parsed)
{
	const Char *path = parsed->path, *end = path;
	UInt16 length;

	if (!request->basic || !basic_path_safe(parsed))
		return;
	while (path < parsed->fragment && *path != '?') {
		if (*path++ == '/')
			end = path;
	}
	if (!basic_session)
		basic_session = MemPtrNew(sizeof(*basic_session));
	if (!basic_session)
		return;
	length = end - request->url;
	MemMove(basic_session->url, request->url, length);
	if (end == parsed->path)
		basic_session->url[length++] = '/';
	basic_session->url[length] = 0;
	MemSet(basic_session->token, sizeof(basic_session->token), 0);
	StrCopy(basic_session->token, request->basic);
	basic_session->encrypted = palm_http_auth_encrypted(request);
}

static void allocate_body(struct palm_http *request);

static void finish_gopher(struct palm_http *request)
{
	Char *markup;
	UInt32 free_bytes, largest_chunk;
	UInt16 limit;

	close_network(request);
	shrink_body(request);

	if (request->gopher_type != 'h') {
		if (MemHeapFreeBytes(MemPtrHeapID(request), &free_bytes, &largest_chunk) != errNone) {
			fail(request, "Not enough memory.");
			return;
		}
		limit = palm_page_source_limit(free_bytes, largest_chunk);
		markup = palm_gopher_markup(request->gopher_type, request->body, &request->length, limit);
		if (!markup) {
			fail_memory(request, "Gopher page exceeds memory limit.");
			return;
		}
		if (request->body)
			MemPtrFree(request->body);
		request->body = markup;
	}
	request->html = true;
	done(request);
}

static void open_network(struct palm_http *request)
{
	UInt16 interface_error = 0;
	Err error;

	if (gopher_url(request->url)) {
		struct parsed_url parsed;

		parse_url(request->url, &parsed);
		if (!palm_gopher_request(parsed.path, parsed.fragment, request->buffer,
					 &request->length, &request->gopher_type)) {
			fail(request, "Unsupported Gopher address.");
			return;
		}
		if (!request->length) {
			finish_gopher(request);
			return;
		}
	}

	if (file_url(request->url)) {
		const Char *message;

		if (palm_local_read(request->url, request->asset, &request->body,
				    &request->length, &request->html, &message))
			request->phase = REQUEST_DONE;
		else {
			request->low_memory = request->length && request->length <= PALM_PAGE_SOURCE_LIMIT;
			fail(request, message);
		}
		return;
	}
	if (SysLibFind("Net.lib", &request->ref) != errNone) {
		fail(request, "NetLib is unavailable.");
		return;
	}
	/* Palm OS handles dialling and its Cancel button. */
	error = NetLibOpen(request->ref, &interface_error);
	request->opened = error == errNone || error == netErrAlreadyOpen;
	if (!request->opened || interface_error) {
		if (error == netErrUserCancel || interface_error == netErrUserCancel)
			fail(request, "Connection cancelled.");
		else
			fail(request, "Check the Network preferences.");
		return;
	}
	request->started = request->activity = TimGetTicks();
	request->phase = REQUEST_LOOKUP;
}

static void copy_host(const struct parsed_url *parsed, Char *host)
{
	UInt16 length = parsed->host_end - parsed->host;

	MemMove(host, parsed->host, length);
	host[length] = 0;
}

static Boolean pollen_proxy(void)
{
	return proxy_port == 8080 && !StrCompare(proxy_host, PALM_POLLEN_HOST);
}

static void lookup_host(struct palm_http *request)
{
	struct parsed_url parsed;
	Char host[netDNSMaxDomainName + 1];
	UInt16 port;
	NetIPAddr address;

	parse_url(request->url, &parsed);
	port = parsed.port;
	copy_host(&parsed, host);
	request->secure_ops = NULL;
	request->proxy = *proxy_host && !parsed.gopher && !parsed.gemini;
	/* Pollen serves /go locally and handles HTTPS separately from its HTTP proxy. */
	if (pollen_proxy() && (parsed.secure || !StrCompare(host, PALM_POLLEN_HOST)))
		request->proxy = false;
	request->proxy_connect = false;
	if (parsed.gemini) {
#ifdef PALM_OS5
		request->secure_ops = &palm_arm_gemini_ops;
#else
		fail(request, "Gemini needs the Palm OS 5 build.");
		return;
#endif
	} else if (parsed.secure) {
		if (use_pollen) {
			if (request->proxy) {
				fail(request, "Pollen HTTPS needs a direct connection.");
				return;
			}
			request->secure_ops = &palm_pollen_ops;
			StrCopy(host, PALM_POLLEN_HOST);
			port = palm_pollen_port();
		} else {
#ifdef PALM_OS5
			request->secure_ops = &palm_arm_ops;
#else
			fail(request, "Choose Pollen in HTTPS settings.");
			return;
#endif
		}
	}
	if (request->proxy) {
		StrCopy(host, proxy_host);
		port = proxy_port;
	}
	address = NetLibAddrAToIN(request->ref, host);
	if (address == (NetIPAddr)-1) {
		NetHostInfoBufType *buffer = MemPtrNew(sizeof(*buffer));
		NetHostInfoPtr result;
		Err error;

		if (!buffer) {
			fail(request, "Not enough memory.");
			return;
		}
		result = NetLibGetHostByName(request->ref, host, buffer, 3L * SysTicksPerSecond(), &error);
		if (result && result->addrLen == sizeof(address) && result->addrListP && result->addrListP[0])
			MemMove(&address, result->addrListP[0], sizeof(address));
		MemPtrFree(buffer);
		if (address == (NetIPAddr)-1) {
			fail(request, "Could not find the host.");
			return;
		}
	}
	request->address.family = netSocketAddrINET;
	request->address.port = NetHToNS(port);
	request->address.addr = address;
	request->phase = REQUEST_SOCKET;
}

static void open_socket(struct palm_http *request)
{
	UInt8 enabled = 1;
	Err error;

	request->socket = NetLibSocketOpen(request->ref, netSocketAddrINET, netSocketTypeStream,
					   0, 1, &error);
	if (request->socket < 0 ||
	    NetLibSocketOptionSet(request->ref, request->socket, netSocketOptLevelSocket,
				  netSocketOptSockNonBlocking, &enabled, sizeof(enabled), 1, &error) < 0) {
		fail(request, "Could not open a socket.");
		return;
	}
	request->connecting = false;
	request->phase = REQUEST_CONNECT;
}

static void prepare_get(struct palm_http *request)
{
	struct parsed_url parsed;
	Char *cursor = request->buffer;
	UInt16 length;
	const Char *basic;

	parse_url(request->url, &parsed);
	request->gzip = false;
	if (parsed.gopher) {
		if (!palm_gopher_request(parsed.path, parsed.fragment, request->buffer,
					 &request->length, &request->gopher_type)) {
			fail(request, "Unsupported Gopher address.");
			return;
		}
		if (!request->length) {
			finish_gopher(request);
			return;
		}
		request->position = 0;
		request->phase = REQUEST_SEND;
		return;
	}
	request->gopher_type = 0;
#ifdef PALM_OS5
	request->gemini_request = parsed.gemini;
	request->gemtext = false;
	if (request->gemini_request) {
		length = parsed.fragment - request->url;
		MemMove(cursor, request->url, length);
		MemMove(cursor + length, "\r\n", 2);
		request->length = length + 2;
		request->position = 0;
		request->phase = REQUEST_SEND;
		return;
	}
#endif
	if (request->post) {
		StrCopy(cursor, "POST ");
		cursor += 5;
	} else {
		StrCopy(cursor, "GET ");
		cursor += 4;
	}
	if (request->proxy && !parsed.secure) {
		length = parsed.path - request->url;
		MemMove(cursor, request->url, length);
		cursor += length;
	}
	if (*parsed.path != '/')
		*cursor++ = '/';
	length = parsed.fragment - parsed.path;
	MemMove(cursor, parsed.path, length);
	cursor += length;
	StrCopy(cursor, " HTTP/1.0\r\nHost: ");
	cursor += StrLen(cursor);
	length = parsed.path - parsed.host;
	MemMove(cursor, parsed.host, length);
	cursor += length;
	StrCopy(cursor, "\r\nUser-Agent: pElinks (Palm OS)\r\nAccept: ");
	cursor += StrLen(cursor);
	switch (request->asset) {
	case PALM_HTTP_IMAGE: StrCopy(cursor, "image/jpeg, image/png, image/gif"); break;
	case PALM_HTTP_STYLESHEET: StrCopy(cursor, "text/css"); break;
	default: StrCopy(cursor, "text/html, text/plain"); break;
	}
	cursor += StrLen(cursor);
	if (request->identity_only || request->asset == PALM_HTTP_IMAGE || request->post)
		StrCopy(cursor, "\r\nAccept-Encoding: identity\r\nConnection: close\r\n");
	else
		StrCopy(cursor, "\r\nAccept-Encoding: gzip, identity\r\nConnection: close\r\n");
	cursor += StrLen(cursor);
	if (request->proxy && pollen_raw && pollen_proxy() && !parsed.secure) {
		StrCopy(cursor, "X-Pollen: raw\r\n");
		cursor += StrLen(cursor);
	}
	request->basic_used = false;
	if (request->asset == PALM_HTTP_PAGE) {
		basic = basic_for_request(request, &parsed);
		if (basic) {
			StrCopy(cursor, "Authorization: Basic ");
			cursor += StrLen(cursor);
			StrCopy(cursor, basic);
			cursor += StrLen(cursor);
			StrCopy(cursor, "\r\n");
			cursor += 2;
			request->basic_used = true;
		}
		cursor += palm_cookie_header(cursor, sizeof(request->buffer) - (cursor - request->buffer) - (MULTIPART_TYPE_LIMIT + 48),
					     parsed.host, parsed.host_end - parsed.host, parsed.path,
					     parsed.fragment - parsed.path, palm_http_auth_encrypted(request),
					     request->same_origin, request->post != NULL,
					     palm_cookie_now());
	}
	if (request->post) {
		StrPrintF(cursor, "Content-Type: %s\r\nContent-Length: %lu\r\n",
			  request->content_type, (unsigned long)request->post_length);
		cursor += StrLen(cursor);
	}
	StrCopy(cursor, "\r\n");
	request->length = cursor + StrLen(cursor) - request->buffer;
	request->position = 0;
	request->phase = REQUEST_SEND;
}

static Boolean waiting(Err error)
{
	return error == netErrWouldBlock || error == netErrTimeout;
}

static Int32 socket_slice(void)
{
	Int32 ticks = SysTicksPerSecond() / 10;

	return ticks > 0 ? ticks : 1;
}

static void finish_connect(struct palm_http *request)
{
	if (request->secure_ops) {
		struct parsed_url parsed;
		Char host[netDNSMaxDomainName + 1];
		const Char *message = "Could not start HTTPS.";

		parse_url(request->url, &parsed);
		copy_host(&parsed, host);
		request->secure = request->secure_ops->open(request->ref, request->socket,
							   host, parsed.port, &message,
							   &request->low_memory);
		if (!request->secure) {
			fail(request, message);
			return;
		}
		request->activity = TimGetTicks();
		request->phase = REQUEST_SECURE;
		return;
	}
	prepare_get(request);
}

static void prepare_proxy_connect(struct palm_http *request)
{
	struct parsed_url parsed;
	Char host[netDNSMaxDomainName + 1];

	parse_url(request->url, &parsed);
	copy_host(&parsed, host);
	StrPrintF(request->buffer, "CONNECT %s:%u HTTP/1.1\r\nHost: %s:%u\r\n\r\n",
		  host, parsed.port, host, parsed.port);
	request->length = StrLen(request->buffer);
	request->position = 0;
	request->proxy_connect = true;
	request->phase = REQUEST_SEND;
}

static void connect_socket(struct palm_http *request)
{
	Err error = errNone;
	Int16 result;
	UInt8 nonblocking = 0;

	if (request->connecting) {
		NetFDSetType readable = 0;
		NetFDSetType writable = 0;
		NetFDSetType exceptions = 0;

		netFDSet(request->socket, &writable);
		netFDSet(request->socket, &exceptions);
		result = NetLibSelect(request->ref, request->socket + 1, &readable, &writable,
				      &exceptions, socket_slice(), &error);
		if (!result || (result < 0 && waiting(error)))
			return;
		if (result < 0 || !netFDIsSet(request->socket, &writable)) {
			fail(request, "Could not connect to the host.");
			return;
		}
	}
	result = NetLibSocketConnect(request->ref, request->socket,
				     (NetSocketAddrType *)&request->address,
				     sizeof(request->address), socket_slice(), &error);
	if (result < 0 && (waiting(error) || error == netErrSocketBusy ||
			   error == netErrAlreadyInProgress) && request->socket < netFDSetSize) {
		request->connecting = true;
		return;
	}
	if ((result < 0 && error != netErrSocketAlreadyConnected) ||
	    NetLibSocketOptionSet(request->ref, request->socket, netSocketOptLevelSocket,
				  netSocketOptSockNonBlocking, &nonblocking, sizeof(nonblocking),
				  socket_slice(), &error) < 0) {
		fail(request, "Could not connect to the host.");
		return;
	}
	if (request->proxy && request->secure_ops)
		prepare_proxy_connect(request);
	else
		finish_connect(request);
}

static void secure_step(struct palm_http *request)
{
	Int16 result = request->secure_ops->step(request->secure);

	if (result < 0)
		fail(request, request->secure_ops->error(request->secure));
	else if (result > 0) {
		request->activity = TimGetTicks();
		prepare_get(request);
	}
}

static void send_request(struct palm_http *request)
{
	const Char *buffer;
	UInt16 length;
	UInt32 post_length = request->proxy_connect ? 0 : request->post_length;
	Int16 sent;
	Err error;

	if (post_length && request->position >= request->length) {
		UInt32 offset = request->position - request->length;
		UInt32 remaining = post_length - offset;

		buffer = request->post + offset;
		length = remaining > 512 ? 512 : (UInt16)remaining;
	} else {
		buffer = request->buffer + request->position;
		length = request->length - request->position;
	}
	if (request->secure) {
		sent = request->secure_ops->write(request->secure, buffer, length);
		if (sent == PALM_IO_PENDING)
			return;
		if (sent <= 0) {
			fail(request, request->secure_ops->error(request->secure));
			return;
		}
	} else {
		sent = NetLibSend(request->ref, request->socket, buffer, length,
				  0, NULL, 0, socket_slice(), &error);
		if (sent <= 0) {
			if (!sent || !waiting(error))
				fail(request, "Could not send the request.");
			return;
		}
	}
	request->activity = TimGetTicks();
	request->position += sent;
	if (request->position == request->length + post_length) {
		if (post_length)
			request->started = request->activity;
		if (request->basic_used || request->private_query)
			MemSet(request->buffer, request->length, 0);
		request->header_length = 0;
		request->headers_done = false;
		discard_headers(request);
		request->headers.type_ok = request->asset == PALM_HTTP_PAGE;
		request->chunk_phase = CHUNK_SIZE;
		request->chunk_line = request->trailer_total = 0;
		request->length = 0;
		if (request->proxy_connect) {
			request->phase = REQUEST_PROXY;
			return;
		}
		request->phase = REQUEST_RECEIVE;
		if (request->gopher_type) {
			request->expected = -1;
			request->chunked = false;
			if (StrChr("017h", request->gopher_type)) {
				allocate_body(request);
			} else {
				request->deferred = 0;
				request->phase = REQUEST_DOWNLOAD;
			}
		}
	}
}

static void receive_proxy(struct palm_http *request)
{
	Char *buffer = request->buffer;
	UInt16 length = request->header_length;
	Err error;
	Int16 count;

	/* Read only the CONNECT headers before handing the socket to TLS. */
	count = NetLibReceive(request->ref, request->socket, buffer + length, 1, 0,
			      NULL, NULL, socket_slice(), &error);
	if (count < 0 && waiting(error))
		return;
	if (count <= 0 || !buffer[length]) {
		fail(request, "The proxy closed the tunnel.");
		return;
	}
	request->activity = TimGetTicks();
	request->header_length = ++length;
	if (length >= 4 && !MemCmp(buffer + length - 4, "\r\n\r\n", 4)) {
		if (length < 16 || StrNCompare(buffer, "HTTP/1.", 7) || !digit(buffer[7]) ||
		    buffer[8] != ' ' || (StrNCompare(buffer + 9, "200", 3) || (buffer[12] != ' ' && buffer[12] != '\r'))) {
			fail(request, "The proxy refused the HTTPS tunnel.");
			return;
		}
		request->proxy_connect = false;
		finish_connect(request);
	} else if (length >= HTTP_HEADER_LIMIT) {
		fail(request, "The proxy response headers are too large.");
	}
}

static Boolean equals(const Char *value, const Char *wanted, UInt16 length)
{
	return StrLen(value) == length && !StrNCaselessCompare(value, wanted, length);
}

#ifdef PALM_OS5
static Boolean same_capsule(const Char *first, const Char *second)
{
	struct parsed_url a, b;
	UInt16 length;

	if (!parse_url(first, &a) || !parse_url(second, &b) || !a.gemini || !b.gemini || a.port != b.port)
		return false;
	length = a.host_end - a.host;
	return length == b.host_end - b.host && !StrNCaselessCompare(a.host, b.host, length);
}

/* A server can repeat the private input in the address it redirects to. */
static Boolean same_query(const Char *first, const Char *second)
{
	struct parsed_url a, b;
	const Char *left = StrChr(first, '?'), *right = StrChr(second, '?');

	if (!left || !right || !parse_url(first, &a) || !parse_url(second, &b) ||
	    left >= a.fragment || right >= b.fragment)
		return false;
	return a.fragment - left == b.fragment - right && !MemCmp(left, right, a.fragment - left);
}
#endif

static void redirect(struct palm_http *request, const Char *location, UInt16 status)
{
	Char *url;

	if (!location || !*location || request->redirects >= HTTP_REDIRECT_LIMIT) {
		fail(request, "Too many or invalid redirects.");
		return;
	}
	url = MemPtrNew(PALM_URL_CAPACITY);
	if (!url) {
		fail(request, "Not enough memory.");
		return;
	}
	if (!palm_url_resolve(request->url, location, url)) {
		MemPtrFree(url);
		fail(request, "Unsupported redirect address.");
		return;
	}
	if (!StrNCaselessCompare(request->url, "https://", 8) &&
	    StrNCaselessCompare(url, "https://", 8)) {
		MemPtrFree(url);
		fail(request, "The server redirects from HTTPS to HTTP.");
		return;
	}
	if (request->asset != PALM_HTTP_PAGE && (gopher_url(url) || gemini_url(url))) {
		MemPtrFree(url);
		fail(request, "Unsupported redirect address.");
		return;
	}
	if (request->post) {
		if (status == 301 || status == 302 || status == 303) {
			discard_post(request);
			request->form_post = false;
		} else if (!same_origin(request->url, url)) {
			MemPtrFree(url);
			fail(request, "The form redirects to a different site.");
			return;
		}
	}
#ifdef PALM_OS5
	if (request->private_query) {
		if (!same_capsule(request->url, url)) {
			MemSet(url, PALM_URL_CAPACITY, 0);
			MemPtrFree(url);
			fail(request, "Private Gemini input redirects outside its capsule.");
			return;
		}
		request->private_query = same_query(request->url, url);
		MemSet(request->url, sizeof(request->url), 0);
	}
#endif
	discard_basic(request);
	request->basic_retry = false;
	request->same_origin = request->user_chosen ||
			       (request->same_origin && same_origin(request->url, url));
	StrCopy(request->url, url);
	MemSet(url, PALM_URL_CAPACITY, 0);
	MemPtrFree(url);
	close_socket(request);
	++request->redirects;
	request->phase = REQUEST_LOOKUP;
}

static Boolean content_length(const Char *value, Int32 *length)
{
	Int32 amount = 0;

	if (!digit(*value))
		return false;
	do {
		if (amount > (0x7fffffffL - (*value - '0')) / 10)
			return false;
		amount = amount * 10 + (*value - '0');
	} while (digit(*++value));
	if (*value || (*length != -1 && *length != amount))
		return false;
	*length = amount;
	return true;
}

static void allocate_body(struct palm_http *request)
{
	UInt16 size;

	request->body_limit = body_limit(request);
	if (!request->body_limit) {
		fail_memory(request, "Not enough memory.");
		return;
	}
	if (request->expected > request->body_limit) {
		fail_memory(request, "Page exceeds memory limit.");
		return;
	}
	size = request->expected >= 0 ? request->expected : request->body_limit;
	request->body = MemPtrNew(size + 1UL);
	if (!request->body)
		fail_memory(request, "Not enough memory.");
	else
		request->headers_done = true;
}

static Boolean header_is(const Char *line, UInt16 length, const Char *name)
{
	return StrLen(name) == length && !StrNCaselessCompare(line, name, length);
}

static void parse_status(struct palm_http *request)
{
	const Char *line = request->buffer;

	if (StrLen(line) < 12 || StrNCompare(line, "HTTP/1.", 7) ||
	    !digit(line[7]) || line[8] != ' ' || !digit(line[9]) || !digit(line[10]) ||
	    !digit(line[11]) || (line[12] && line[12] != ' ')) {
		fail(request, "Invalid HTTP response.");
		return;
	}
	request->headers.status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
	if (request->headers.status < 100) {
		fail(request, "Invalid HTTP response.");
		return;
	}
	request->html = true;
	request->expected = -1;
	request->chunked = false;
}

static void keep_location(struct palm_http *request, const Char *value)
{
	struct response_headers *headers = &request->headers;

	if (headers->location)
		MemPtrFree(headers->location);
	headers->location = NULL;
	if (headers->status < 300 || headers->status >= 400 || headers->long_line)
		return;
	headers->location = MemPtrNew(StrLen(value) + 1);
	if (headers->location)
		StrCopy(headers->location, value);
	else
		fail(request, "Not enough memory.");
}

static void parse_content_type(struct palm_http *request, Char *value)
{
	struct response_headers *headers = &request->headers;
	Char *end = StrChr(value, ';');

	if (end) {
		while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
			--end;
		*end = 0;
	}
	request->html = equals(value, "text/html", 9) || equals(value, "application/xhtml+xml", 21);
	if (request->asset == PALM_HTTP_IMAGE)
		headers->type_ok = equals(value, "image/jpeg", 10) ||
				   equals(value, "image/png", 9) || equals(value, "image/gif", 9);
	else if (request->asset == PALM_HTTP_STYLESHEET)
		headers->type_ok = equals(value, "text/css", 8);
	else
		headers->type_ok &= request->html || equals(value, "text/plain", 10);
}

static void receive_cookie(const struct palm_http *request, const Char *value)
{
	struct parsed_url parsed;

	parse_url(request->url, &parsed);
	palm_cookie_receive(parsed.host, parsed.host_end - parsed.host, parsed.path,
			    parsed.fragment - parsed.path, palm_http_auth_encrypted(request),
			    value, palm_cookie_now());
}

static void attachment_name(struct response_headers *headers, const Char *value)
{
	const Char *end;

	while ((value = StrChr(value, ';')) != NULL) {
		++value;
		while (*value == ' ' || *value == '\t')
			++value;
		if (StrNCaselessCompare(value, "filename=", 9))
			continue;
		value += 9;
		if (*value == '"') {
			end = StrChr(++value, '"');
			if (!end)
				return;
		} else {
			end = StrChr(value, ';');
			if (!end)
				end = value + StrLen(value);
		}
		if (end > value && end - value < sizeof(headers->filename)) {
			MemMove(headers->filename, value, end - value);
			headers->filename[end - value] = 0;
		}
		return;
	}
}

/* A line over the buffer size is cut short, so only use it where the start is enough. */
static void parse_header_line(struct palm_http *request)
{
	struct response_headers *headers = &request->headers;
	Char *line = request->buffer;
	Char *colon = StrChr(line, ':');
	Char *value, *end;
	UInt16 length;

	if (!colon || colon == line) {
		fail(request, "Invalid HTTP header.");
		return;
	}
	length = colon - line;
	value = colon + 1;
	while (*value == ' ' || *value == '\t')
		++value;
	end = value + StrLen(value);
	while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
		*--end = 0;
	if (header_is(line, length, "Content-Length")) {
		if (headers->long_line || !content_length(value, &request->expected))
			fail(request, "Invalid response length.");
	} else if (header_is(line, length, "Transfer-Encoding")) {
		request->chunked = equals(value, "chunked", 7);
		headers->encoding_bad |= headers->long_line || headers->transfer_seen ||
					 (!request->chunked && !equals(value, "identity", 8));
		headers->transfer_seen = true;
	} else if (header_is(line, length, "Content-Encoding")) {
		request->gzip = equals(value, "gzip", 4);
		headers->encoding_bad |= headers->long_line || headers->encoding_seen ||
					 (!request->gzip && !equals(value, "identity", 8));
		headers->encoding_seen = true;
	} else if (header_is(line, length, "Content-Type")) {
		parse_content_type(request, value);
	} else if (header_is(line, length, "WWW-Authenticate")) {
		headers->basic_challenge |= !StrNCaselessCompare(value, "Basic", 5) &&
					    (!value[5] || value[5] == ' ' || value[5] == '\t');
	} else if (header_is(line, length, "Set-Cookie")) {
		if (request->asset == PALM_HTTP_PAGE && !headers->long_line)
			receive_cookie(request, value);
	} else if (header_is(line, length, "Content-Disposition")) {
		headers->attachment |= !StrNCaselessCompare(value, "attachment", 10) &&
				       (!value[10] || value[10] == ';' || value[10] == ' ');
		if (headers->attachment && !headers->long_line)
			attachment_name(headers, value);
	} else if (header_is(line, length, "Location")) {
		keep_location(request, value);
	}
}

static void finish_headers(struct palm_http *request)
{
	struct response_headers *headers = &request->headers;
	UInt16 status = headers->status;
	Boolean page = request->asset == PALM_HTTP_PAGE;
	Boolean was_post = request->post != NULL;
	Boolean redirects = status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
	Boolean sign_in = status == 401 && headers->basic_challenge && page;
	Boolean encoding_ok = !headers->encoding_bad && (!request->chunked || request->expected < 0);

	if (status >= 200 && status < 400) {
		struct parsed_url parsed;

		parse_url(request->url, &parsed);
		keep_basic(request, &parsed);
	}
	if (!redirects && !sign_in) {
		discard_post(request);
		discard_basic(request);
	}
	if (sign_in) {
		if (request->basic_used)
			palm_http_clear_auth();
		if (request->basic_retry) {
			fail(request, "The server rejected the sign-in.");
		} else {
			close_network(request);
			request->phase = REQUEST_AUTH;
		}
	} else if (redirects) {
		redirect(request, headers->location, status);
	} else if (status != 200 && (status < 400 || status >= 600 || !page || !encoding_ok ||
				     !headers->type_ok || headers->attachment)) {
		fail(request, http_error(request));
	} else if (!encoding_ok) {
		fail(request, "Unsupported HTTP encoding.");
	} else if ((!headers->type_ok || headers->attachment) && page) {
		if (request->gzip) {
			if (request->identity_only || was_post) {
				fail(request, "Compressed download is unavailable.");
			} else {
				request->identity_only = true;
				close_socket(request);
				request->phase = REQUEST_LOOKUP;
			}
		} else if (request->expected > (Int32)DOWNLOAD_LIMIT) {
			fail(request, "Download exceeds 16 MiB.");
		} else {
			request->phase = REQUEST_DOWNLOAD;
		}
	} else if (!headers->type_ok) {
		fail(request, "Unsupported content type.");
	} else if (article_allowed(request) && request->expected != 0 &&
		   (reader_mode || request->expected > (Int32)body_limit(request) ||
		    (request->gzip && request->expected >= 24576))) {
		if (request->expected > (Int32)DOWNLOAD_LIMIT)
			fail(request, "Page exceeds 16 MiB.");
		else
			start_article(request);
	} else {
		allocate_body(request);
	}
}

/* Add one byte to the current header line and handle the line when it ends. */
static void receive_header_byte(struct palm_http *request, Char byte)
{
	UInt16 length = request->header_length;

	if (++request->headers.total > HTTP_HEADERS_TOTAL) {
		fail(request, "The response headers are too large.");
		return;
	}
	if (!byte) {
		fail(request, "Invalid HTTP header.");
		return;
	}
	if (byte != '\n') {
		/* The last byte of a long line is still needed to find its end. */
		if (length == HTTP_HEADER_LIMIT) {
			request->headers.long_line = true;
			--length;
		}
		request->buffer[length++] = byte;
		request->header_length = length;
		return;
	}
	if (!length || request->buffer[length - 1] != '\r') {
		fail(request, "Invalid HTTP header.");
		return;
	}
	request->buffer[length - 1] = 0;
	request->header_length = 0;
	if (!request->headers.status)
		parse_status(request);
	else if (length == 1)
		finish_headers(request);
	else
		parse_header_line(request);
	request->headers.long_line = false;
}

#ifdef PALM_OS5
static void parse_gemini_header(struct palm_http *request)
{
	Char *meta, *suffix;
	UInt16 code, group;

	if (!palm_gemini_status(request->buffer, request->header_length, &code, &meta)) {
		fail(request, "Invalid Gemini response.");
		return;
	}
	group = code / 10;
	switch (group) {
	case 1:
		request->secret = code == 11;
		close_network(request);
		request->phase = REQUEST_INPUT;
		break;
	case 2:
		suffix = StrChr(meta, ';');
		if (suffix)
			*suffix = 0;
		request->gemtext = equals(meta, "text/gemini", 11);
		request->html = request->gemtext || equals(meta, "text/html", 9);
		request->expected = -1;
		request->chunked = false;
		if (request->html || equals(meta, "text/plain", 10))
			allocate_body(request);
		else
			request->phase = REQUEST_DOWNLOAD;
		break;
	case 3:
		if (StrStr(meta, "://") && !gemini_url(meta)) {
			fail(request, "Unsupported Gemini redirect.");
			break;
		}
		redirect(request, meta, code);
		break;
	case 4: fail(request, "Temporary Gemini error."); break;
	case 5: fail(request, "The Gemini server refused the request."); break;
	default: fail(request, "The Gemini server requires a client certificate."); break;
	}
}

static void receive_gemini_byte(struct palm_http *request, Char byte)
{
	UInt16 length = request->header_length;

	if (!byte) {
		fail(request, "Invalid Gemini response.");
		return;
	}
	if (length == 1029) {
		fail(request, "The Gemini response header is too large.");
		return;
	}
	request->buffer[length++] = byte;
	request->header_length = length;
	if (byte == '\n') {
		request->buffer[length] = 0;
		parse_gemini_header(request);
	}
}

static void finish_gemini(struct palm_http *request)
{
	Char *html;
	UInt32 free_bytes, largest_chunk;
	UInt16 limit, length;

	if (!request->gemtext) {
		done(request);
		return;
	}
	close_network(request);
	shrink_body(request);
	if (MemHeapFreeBytes(MemPtrHeapID(request), &free_bytes, &largest_chunk) != errNone) {
		fail(request, "Not enough memory.");
		return;
	}
	limit = palm_page_source_limit(free_bytes, largest_chunk);
	html = palm_gemtext_to_html(request->body, request->length, limit, &length);
	if (!html) {
		fail_memory(request, "Gemini page exceeds memory limit.");
		return;
	}
	MemPtrFree(request->body);
	request->body = html;
	request->length = length;
	done(request);
}
#endif

static Int16 hex_value(Char value)
{
	if (digit(value))
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;
	return -1;
}

static UInt32 response_length(const struct palm_http *request)
{
	return request->download || request->article ? request->downloaded : request->length;
}

static UInt32 response_room(const struct palm_http *request)
{
	if (request->download || request->article)
		return DOWNLOAD_LIMIT - request->downloaded;
	return request->body_limit - request->length;
}

static Boolean store_body(struct palm_http *request, const Char *bytes, UInt16 length)
{
	const Char *message;

	if (!request->download && !request->article && article_allowed(request) &&
	    (length > response_room(request) ||
	     (request->gzip && (UInt32)request->length + length > 24576UL)) &&
	    !start_article(request))
		return false;
	if (length > response_room(request)) {
		if (request->download)
			fail(request, "Download exceeds 16 MiB.");
		else
			fail_memory(request, "Page exceeds memory limit.");
		return false;
	}
	if (request->article) {
		if (!article_write(request->article, bytes, length, &message)) {
			fail(request, message);
			return false;
		}
		request->downloaded += length;
	} else if (request->download) {
		if (length && !palm_download_write(request->download, bytes, length, &message)) {
			fail(request, message);
			return false;
		}
		request->downloaded += length;
	} else {
		MemMove(request->body + request->length, bytes, length);
		request->length += length;
	}
	return true;
}

static Boolean chunk_size(struct palm_http *request)
{
	const Char *line = request->buffer;
	UInt32 size = 0;
	Int16 value = hex_value(*line);

	if (value < 0)
		return false;
	do {
		size = size * 16 + value;
		if (!request->download && !request->article && article_allowed(request) &&
		    size > response_room(request) && !start_article(request))
			return false;
		if (size > response_room(request)) {
			if (request->download)
				fail(request, "Download exceeds 16 MiB.");
			else
				fail_memory(request, "Page exceeds memory limit.");
			return false;
		}
		value = hex_value(*++line);
	} while (value >= 0);
	if (*line && *line != ';')
		return false;
	request->chunk_remaining = size;
	request->chunk_phase = size ? CHUNK_DATA : CHUNK_TRAILER;
	return true;
}

static void receive_chunks(struct palm_http *request, const Char *data, UInt16 length)
{
	UInt16 count;
	Char byte;

	while (length && request->phase == REQUEST_RECEIVE) {
		if (request->chunk_phase == CHUNK_DATA) {
			count = length < request->chunk_remaining ? length : request->chunk_remaining;
			if (!store_body(request, data, count))
				return;
			request->chunk_remaining -= count;
			data += count;
			length -= count;
			if (!request->chunk_remaining)
				request->chunk_phase = CHUNK_DATA_CR;
			continue;
		}
		byte = *data++;
		--length;
		switch (request->chunk_phase) {
		case CHUNK_DATA_CR:
			if (byte != '\r')
				goto invalid;
			request->chunk_phase = CHUNK_DATA_LF;
			break;
		case CHUNK_DATA_LF:
			if (byte != '\n')
				goto invalid;
			request->chunk_phase = CHUNK_SIZE;
			break;
		default:
			if (request->chunk_phase == CHUNK_TRAILER &&
			    ++request->trailer_total > HTTP_HEADER_LIMIT)
				goto invalid;
			if (byte == '\n') {
				if (!request->chunk_line || request->buffer[request->chunk_line - 1] != '\r')
					goto invalid;
				request->buffer[request->chunk_line - 1] = 0;
				if (request->chunk_phase == CHUNK_TRAILER) {
					if (request->chunk_line == 1)
						done(request);
				} else if (!chunk_size(request) && request->phase == REQUEST_RECEIVE) {
					goto invalid;
				}
				request->chunk_line = 0;
			} else {
				if (!byte || request->chunk_line >= HTTP_HEADER_LIMIT ||
				    (request->chunk_line && request->buffer[request->chunk_line - 1] == '\r'))
					goto invalid;
				request->buffer[request->chunk_line++] = byte;
			}
			break;
		}
	}
	return;

invalid:
	fail(request, "Invalid chunked response.");
}

static void receive_body(struct palm_http *request, const Char *buffer, UInt16 length)
{
	if (request->chunked) {
		receive_chunks(request, buffer, length);
		return;
	}
	if (request->expected >= 0) {
		UInt32 remaining = (UInt32)request->expected - response_length(request);

		if (length > remaining)
			length = remaining;
	}
	if (store_body(request, buffer, length) && request->expected >= 0 &&
	    response_length(request) == (UInt32)request->expected)
		done(request);
}

Boolean palm_http_download(struct palm_http *request, const Char *path, const Char **error)
{
	Char deferred[512];

	*error = "No download is waiting.";
	if (request->phase != REQUEST_DOWNLOAD)
		return false;
	request->download = palm_download_open(path, error);
	if (!request->download)
		return false;
	request->phase = REQUEST_RECEIVE;
	request->headers_done = true;
	request->started = request->activity = TimGetTicks();
	MemMove(deferred, request->buffer, request->deferred);
	receive_body(request, deferred, request->deferred);
	return true;
}

/* Use just the last URL component. Escaped path separators are not filenames. */
Boolean palm_http_download_path(const struct palm_http *request, Char *path)
{
	const Char *p = StrStr(request->url, "://"), *start = NULL;
	UInt16 length = 1;
	Int16 hi, lo;

	StrCopy(path, "/download.dat");
	if (!p)
		return false;
	p += 3;
	while (*p && *p != '?' && *p != '#') {
		if (*p++ == '/')
			start = p;
	}
	if (*request->headers.filename) {
		start = request->headers.filename;
		p = start + StrLen(start);
	}
	if (!start || start == p)
		return false;
	while (start < p) {
		UInt8 c = *start++;

		if (!*request->headers.filename && c == '%' && p - start >= 2 &&
		    (hi = hex_value(start[0])) >= 0 && (lo = hex_value(start[1])) >= 0) {
			c = hi * 16 + lo;
			start += 2;
		}
		if (c < 32 || c == 127 || StrChr("/\\:*?\"<>|", c) || (length == 1 && c == ' ')) {
			StrCopy(path, "/download.dat");
			return false;
		}
		path[length++] = c;
	}
	path[length] = 0;
	if (path[length - 1] == '.' || path[length - 1] == ' ') {
		StrCopy(path, "/download.dat");
		return false;
	}
	return length > 5 && (!StrNCaselessCompare(path + length - 4, ".prc", 4) ||
			      !StrNCaselessCompare(path + length - 4, ".pdb", 4));
}

const Char *palm_http_saved(const struct palm_http *request)
{
	return request->saved;
}

UInt32 palm_http_downloaded(const struct palm_http *request)
{
	return request->downloaded;
}

static void receive_gopher(struct palm_http *request, const Char *buffer, UInt16 length)
{
	UInt16 offset;

	if (length > request->body_limit - request->length) {
		fail_memory(request, "Page exceeds memory limit.");
		return;
	}
	offset = request->length > 3 ? request->length - 3 : 0;
	MemMove(request->body + request->length, buffer, length);
	request->length += length;
	if (request->gopher_type == 'h')
		return;
	for (; offset + 2 < request->length; ++offset)
		if ((!offset || request->body[offset - 1] == '\n') &&
		    !MemCmp(request->body + offset, ".\r\n", 3)) {
			request->length = offset;
			finish_gopher(request);
			return;
		}
}

static void receive_response(struct palm_http *request)
{
	Char buffer[512];
	UInt16 consumed = 0;
	Boolean truncated = false;
	Err error;
	Int16 count;

	if (request->secure) {
		count = request->secure_ops->read(request->secure, buffer, sizeof(buffer));
		if (count == PALM_IO_PENDING)
			return;
		/* Without a length, only the server's close can show that the page is whole. */
		truncated = count == PALM_IO_TRUNCATED && request->headers_done && !request->download &&
			    request->asset == PALM_HTTP_PAGE;
		if (count < 0 && !truncated) {
			fail(request, request->secure_ops->error(request->secure));
			return;
		}
	} else {
		count = NetLibReceive(request->ref, request->socket, buffer, sizeof(buffer), 0,
				      NULL, NULL, socket_slice(), &error);
		if (count < 0 && error != netErrSocketInputShutdown) {
			if (!waiting(error))
				fail(request, "The connection was interrupted.");
			return;
		}
	}
	if (count <= 0) {
		request->incomplete = truncated;
		if (request->gopher_type && !request->download)
			finish_gopher(request);
		else if (!request->headers_done || request->expected >= 0 || request->chunked)
			fail(request, "The response ended early.");
		else if (truncated && !response_length(request))
			fail(request, "The response ended early.");
#ifdef PALM_OS5
		else if (request->gemini_request)
			finish_gemini(request);
#endif
		else
			done(request);
		return;
	}
	request->activity = TimGetTicks();
	if (request->gopher_type && !request->download) {
		receive_gopher(request, buffer, count);
		return;
	}
	while (!request->headers_done && consumed < count) {
		Char byte = buffer[consumed++];

#ifdef PALM_OS5
		if (request->gemini_request)
			receive_gemini_byte(request, byte);
		else
#endif
			receive_header_byte(request, byte);
		if (request->phase == REQUEST_DOWNLOAD) {
			request->deferred = count - consumed;
			MemMove(request->buffer, buffer + consumed, request->deferred);
			return;
		}
		if (request->phase != REQUEST_RECEIVE)
			return;
	}
	if (request->headers_done)
		receive_body(request, buffer + consumed, count - consumed);
}

enum palm_http_state palm_http_step(struct palm_http *request)
{
	UInt32 now = TimGetTicks();
	UInt32 inactivity = request->phase == REQUEST_SECURE ? 70 : HTTP_TIMEOUT_SECONDS;

	if (request->phase > REQUEST_OPEN && request->phase < REQUEST_DOWNLOAD &&
	    (now - request->activity >= (UInt32)SysTicksPerSecond() * inactivity ||
	     (!request->download && !request->post &&
	      now - request->started >= (UInt32)SysTicksPerSecond() * HTTP_TOTAL_SECONDS)))
		fail(request, "The server did not respond in time.");
	switch (request->phase) {
	case REQUEST_OPEN:
		open_network(request);
		break;
	case REQUEST_LOOKUP:
		lookup_host(request);
		break;
	case REQUEST_SOCKET:
		open_socket(request);
		break;
	case REQUEST_CONNECT:
		connect_socket(request);
		break;
	case REQUEST_PROXY:
		receive_proxy(request);
		break;
	case REQUEST_SECURE:
		secure_step(request);
		break;
	case REQUEST_SEND:
		send_request(request);
		break;
	case REQUEST_RECEIVE:
		receive_response(request);
		break;
	default:
		break;
	}
	if (request->phase == REQUEST_INPUT)
		return PALM_HTTP_INPUT;
	if (request->phase == REQUEST_AUTH)
		return PALM_HTTP_AUTH;
	if (request->phase == REQUEST_DOWNLOAD)
		return PALM_HTTP_DOWNLOAD;
	if (request->phase == REQUEST_DONE)
		return PALM_HTTP_DONE;
	if (request->phase == REQUEST_FAILED)
		return PALM_HTTP_FAILED;
	return PALM_HTTP_PENDING;
}

Boolean palm_http_can_retry(const struct palm_http *request)
{
	return request->phase == REQUEST_FAILED && request->low_memory &&
	       request->asset == PALM_HTTP_PAGE && !request->form_post;
}

void palm_http_retry(struct palm_http *request)
{
	close_network(request);
	discard_headers(request);
	if (request->body)
		MemPtrFree(request->body);
	request->body = NULL;
	request->low_memory = request->incomplete = request->headers_done = false;
	request->error = NULL;
	request->phase = REQUEST_OPEN;
}

UInt32 palm_http_activity(const struct palm_http *request)
{
	return request->activity;
}

void palm_http_close(struct palm_http *request)
{
	if (request) {
		close_network(request);
		discard_post(request);
		discard_basic(request);
		discard_headers(request);
		if (request->basic_used || request->private_query) {
			MemSet(request->buffer, sizeof(request->buffer), 0);
			MemSet(request->url, sizeof(request->url), 0);
		}
		article_close(request->article);
		if (request->download)
			palm_download_close(request->download);
		if (request->body)
			MemPtrFree(request->body);
		MemPtrFree(request);
	}
}

const Char *palm_http_url(const struct palm_http *request)
{
	return request->url;
}

const Char *palm_http_body(const struct palm_http *request)
{
	return request->body;
}

#ifdef PALM_OS5
const Char *palm_http_gemini_input(const struct palm_http *request, Boolean *secret)
{
	*secret = request->secret;
	return request->buffer + 3;
}
#endif

Char *palm_http_take_body(struct palm_http *request)
{
	Char *body = request->body;

	request->body = NULL;
	return body;
}

UInt16 palm_http_length(const struct palm_http *request)
{
	return request->length;
}

Boolean palm_http_incomplete(const struct palm_http *request)
{
	return request->incomplete;
}

Boolean palm_http_is_html(const struct palm_http *request)
{
	return request->html;
}

const Char *palm_http_error(const struct palm_http *request)
{
	return request->error;
}
