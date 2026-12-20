#include "http.h"
#include "reader.h"

#include <NetMgr.h>

#define HTTP_HEADER_LIMIT 4096
#define HTTP_REDIRECT_LIMIT 5
#define HTTP_TIMEOUT_SECONDS 30
#define HTTP_TOTAL_SECONDS 120

enum request_phase {
	REQUEST_OPEN,
	REQUEST_LOOKUP,
	REQUEST_SOCKET,
	REQUEST_CONNECT,
	REQUEST_SEND,
	REQUEST_RECEIVE,
	REQUEST_DONE,
	REQUEST_FAILED
};

struct parsed_url {
	const Char *host;
	const Char *host_end;
	const Char *path;
	const Char *fragment;
	UInt16 port;
};

struct palm_http {
	Char url[PALM_URL_CAPACITY];
	Char buffer[HTTP_HEADER_LIMIT + 1];
	Char *body;
	const Char *error;
	NetSocketAddrINType address;
	NetSocketRef socket;
	UInt32 started;
	UInt32 activity;
	Int32 expected;
	UInt16 ref;
	UInt16 length;
	UInt16 position;
	UInt16 header_length;
	UInt16 body_limit;
	UInt16 redirects;
	enum request_phase phase;
	Boolean opened;
	Boolean connecting;
	Boolean headers_done;
	Boolean html;
};

static Boolean digit(Char value)
{
	return value >= '0' && value <= '9';
}

static Boolean host_char(Char value)
{
	return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
	       digit(value) || value == '.' || value == '-' || value == '_';
}

static Boolean parse_url(const Char *url, struct parsed_url *parsed)
{
	const Char *cursor;
	UInt32 port = 0;

	if (StrLen(url) >= PALM_URL_CAPACITY || StrNCaselessCompare(url, "http://", 7))
		return false;
	parsed->host = cursor = url + 7;
	while (host_char(*cursor))
		++cursor;
	if (cursor == parsed->host || cursor - parsed->host > netDNSMaxDomainName)
		return false;
	parsed->host_end = cursor;
	parsed->port = 80;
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

Boolean palm_url_resolve(const Char *base, const Char *reference,
			 Char output[PALM_URL_CAPACITY])
{
	struct parsed_url parsed;
	const Char *prefix = base;
	const Char *cursor;
	UInt16 prefix_length = 0;
	UInt16 reference_length = StrLen(reference);
	Boolean slash = false;

	if (!StrNCaselessCompare(reference, "http://", 7)) {
		prefix_length = 0;
	} else if (!StrNCompare(reference, "//", 2)) {
		prefix = "http:";
		prefix_length = 5;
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
	normalise_path((Char *)parsed.path);
	return true;
}

static void close_socket(struct palm_http *request)
{
	Err error;

	if (request->socket >= 0) {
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
	close_network(request);
}

static void done(struct palm_http *request)
{
	request->body[request->length] = 0;
	request->phase = REQUEST_DONE;
	close_network(request);
}

struct palm_http *palm_http_start(const Char *url, const Char **error)
{
	struct palm_http *request;
	struct parsed_url parsed;

	*error = NULL;
	if (!StrNCaselessCompare(url, "https://", 8)) {
		*error = "HTTPS is unavailable on this build.";
		return NULL;
	}
	if (!parse_url(url, &parsed)) {
		*error = "Enter a valid HTTP address.";
		return NULL;
	}
	request = MemPtrNew(sizeof(*request));
	if (!request) {
		*error = "Not enough memory.";
		return NULL;
	}
	MemSet(request, sizeof(*request), 0);
	request->socket = -1;
	StrCopy(request->url, url);
	return request;
}

static void open_network(struct palm_http *request)
{
	UInt16 interface_error = 0;
	Err error;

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

static void lookup_host(struct palm_http *request)
{
	struct parsed_url parsed;
	Char host[netDNSMaxDomainName + 1];
	UInt16 length;
	NetIPAddr address;

	parse_url(request->url, &parsed);
	length = parsed.host_end - parsed.host;
	MemMove(host, parsed.host, length);
	host[length] = 0;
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
	request->address.port = NetHToNS(parsed.port);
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

	parse_url(request->url, &parsed);
	StrCopy(cursor, "GET ");
	cursor += 4;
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
	StrCopy(cursor, "\r\nUser-Agent: pElinks (Palm OS)\r\n"
			"Accept: text/html, text/plain\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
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
	prepare_get(request);
}

static void send_request(struct palm_http *request)
{
	Err error;
	Int16 sent = NetLibSend(request->ref, request->socket, request->buffer + request->position,
				request->length - request->position, 0, NULL, 0, socket_slice(), &error);

	if (sent <= 0) {
		if (sent == 0 || !waiting(error))
			fail(request, "Could not send the request.");
		return;
	}
	request->activity = TimGetTicks();
	request->position += sent;
	if (request->position == request->length) {
		request->header_length = 0;
		request->headers_done = false;
		request->length = 0;
		request->phase = REQUEST_RECEIVE;
	}
}

static Boolean equals(const Char *value, const Char *wanted, UInt16 length)
{
	return StrLen(value) == length && !StrNCaselessCompare(value, wanted, length);
}

static Char *end_line(Char *line)
{
	Char *end = StrChr(line, '\n');

	if (end && end > line && end[-1] == '\r') {
		end[-1] = 0;
		return end + 1;
	}
	return NULL;
}

static void redirect(struct palm_http *request, const Char *location)
{
	Char *url;

	if (!location || !*location || request->redirects >= HTTP_REDIRECT_LIMIT) {
		fail(request, "Too many or invalid redirects.");
		return;
	}
	if (!StrNCaselessCompare(location, "https://", 8)) {
		fail(request, "The page redirects to HTTPS.");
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
	StrCopy(request->url, url);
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
		if (amount <= PALM_PAGE_SOURCE_LIMIT)
			amount = amount * 10 + (*value - '0');
	} while (digit(*++value));
	if (*value || (*length != -1 && *length != amount))
		return false;
	*length = amount;
	return true;
}

static void allocate_body(struct palm_http *request)
{
	UInt32 free_bytes, largest_chunk;
	UInt16 size;

	/* NetLib and the page still on screen are already using this heap. */
	if (MemHeapFreeBytes(MemPtrHeapID(request), &free_bytes, &largest_chunk) != errNone) {
		fail(request, "Not enough memory.");
		return;
	}
	request->body_limit = palm_page_source_limit(free_bytes, largest_chunk);
	if (!request->body_limit) {
		fail(request, "Not enough memory.");
		return;
	}
	if (request->expected > request->body_limit) {
		fail(request, "Page exceeds memory limit.");
		return;
	}
	size = request->expected >= 0 ? request->expected : request->body_limit;
	request->body = MemPtrNew(size + 1UL);
	if (!request->body)
		fail(request, "Not enough memory.");
	else
		request->headers_done = true;
}

static void parse_headers(struct palm_http *request)
{
	Char *line = request->buffer;
	Char *next = end_line(line);
	const Char *location = NULL;
	Boolean encoding_ok = true;
	Boolean type_ok = true;
	UInt16 status;

	if (!next || StrLen(line) < 12 || StrNCompare(line, "HTTP/1.", 7) ||
	    !digit(line[7]) || line[8] != ' ' || !digit(line[9]) || !digit(line[10]) ||
	    !digit(line[11]) || (line[12] && line[12] != ' ')) {
		fail(request, "Invalid HTTP response.");
		return;
	}
	status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
	request->html = true;
	request->expected = -1;
	line = next;
	while (*line && *line != '\r') {
		Char *colon;
		Char *value;
		Char *end;
		UInt16 name_length;

		next = end_line(line);
		colon = StrChr(line, ':');
		if (!next || !colon || colon >= next || colon == line) {
			fail(request, "Invalid HTTP header.");
			return;
		}
		name_length = colon - line;
		value = colon + 1;
		while (*value == ' ' || *value == '\t')
			++value;
		end = value + StrLen(value);
		while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
			*--end = 0;
		if (name_length == 14 && !StrNCaselessCompare(line, "Content-Length", name_length)) {
			if (!content_length(value, &request->expected)) {
				fail(request, "Invalid response length.");
				return;
			}
		} else if ((name_length == 17 && !StrNCaselessCompare(line, "Transfer-Encoding", name_length)) ||
			   (name_length == 16 && !StrNCaselessCompare(line, "Content-Encoding", name_length))) {
			encoding_ok &= equals(value, "identity", 8);
		} else if (name_length == 12 && !StrNCaselessCompare(line, "Content-Type", name_length)) {
			end = StrChr(value, ';');
			if (end) {
				while (end > value && (end[-1] == ' ' || end[-1] == '\t'))
					--end;
				*end = 0;
			}
			request->html = equals(value, "text/html", 9) ||
					equals(value, "application/xhtml+xml", 21);
			type_ok &= request->html || equals(value, "text/plain", 10);
		} else if (name_length == 8 && !StrNCaselessCompare(line, "Location", name_length)) {
			location = value;
		}
		line = next;
	}
	if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
		redirect(request, location);
	} else if (status == 404) {
		fail(request, "Page not found (HTTP 404).");
	} else if (status != 200) {
		fail(request, "The server returned an HTTP error.");
	} else if (!encoding_ok) {
		fail(request, "Unsupported HTTP encoding.");
	} else if (!type_ok) {
		fail(request, "The response is not HTML or text.");
	} else {
		allocate_body(request);
	}
}

static void receive_response(struct palm_http *request)
{
	Char buffer[512];
	UInt16 consumed = 0;
	Err error;
	Int16 count = NetLibReceive(request->ref, request->socket, buffer, sizeof(buffer), 0,
				    NULL, NULL, socket_slice(), &error);

	if (count < 0 && error != netErrSocketInputShutdown) {
		if (!waiting(error))
			fail(request, "The connection was interrupted.");
		return;
	}
	if (count <= 0) {
		if (!request->headers_done || request->expected >= 0)
			fail(request, "The response ended early.");
		else
			done(request);
		return;
	}
	request->activity = TimGetTicks();
	while (!request->headers_done && consumed < count) {
		UInt16 length = request->header_length;

		if (length >= HTTP_HEADER_LIMIT) {
			fail(request, "The response headers are too large.");
			return;
		}
		if (!buffer[consumed]) {
			fail(request, "Invalid HTTP header.");
			return;
		}
		request->buffer[length++] = buffer[consumed++];
		request->header_length = length;
		if (length >= 4 && !MemCmp(request->buffer + length - 4, "\r\n\r\n", 4)) {
			request->buffer[length] = 0;
			parse_headers(request);
			if (request->phase != REQUEST_RECEIVE)
				return;
		}
	}
	if (request->headers_done) {
		UInt16 length = count - consumed;

		if (request->expected >= 0 && length > request->expected - request->length)
			length = request->expected - request->length;
		if (length > request->body_limit - request->length) {
			fail(request, "Page exceeds memory limit.");
			return;
		}
		MemMove(request->body + request->length, buffer + consumed, length);
		request->length += length;
		if (request->length == request->expected)
			done(request);
	}
}

enum palm_http_state palm_http_step(struct palm_http *request)
{
	UInt32 now = TimGetTicks();

	if (request->phase > REQUEST_OPEN && request->phase < REQUEST_DONE &&
	    (now - request->activity >= (UInt32)SysTicksPerSecond() * HTTP_TIMEOUT_SECONDS ||
	     now - request->started >= (UInt32)SysTicksPerSecond() * HTTP_TOTAL_SECONDS))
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
	case REQUEST_SEND:
		send_request(request);
		break;
	case REQUEST_RECEIVE:
		receive_response(request);
		break;
	default:
		break;
	}
	if (request->phase == REQUEST_DONE)
		return PALM_HTTP_DONE;
	if (request->phase == REQUEST_FAILED)
		return PALM_HTTP_FAILED;
	return PALM_HTTP_PENDING;
}

void palm_http_close(struct palm_http *request)
{
	if (request) {
		close_network(request);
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

UInt16 palm_http_length(const struct palm_http *request)
{
	return request->length;
}

Boolean palm_http_is_html(const struct palm_http *request)
{
	return request->html;
}

const Char *palm_http_error(const struct palm_http *request)
{
	return request->error;
}
