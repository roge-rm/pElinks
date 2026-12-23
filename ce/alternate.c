#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "intl/charsets.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "util/snprintf.h"
#include "util/string.h"

#include "alternate.h"
#include "japanese.h"
#include "library.h"

#define ALT_HOST_LIMIT 253
#define ALT_LINE_LIMIT 1024
#define ALT_BODY_LIMIT (256 * 1024)
#define ALT_HTML_LIMIT (512 * 1024)
#define ALT_CONNECT_TIMEOUT 12000UL
#define ALT_TRANSFER_TIMEOUT 30000UL
#define GEMINI_META_LIMIT 1024
#define GEMINI_REDIRECT_LIMIT 5

struct ce_alternate_request {
	struct uri *uri;
	struct ce_dns_query *query;
	unsigned long addresses[CE_DNS_ADDRESSES];
	int address_count;
	int next_address;
	char host[ALT_HOST_LIMIT + 1];
	unsigned short port;
	ce_socket socket;
	const struct ce_http_tls *tls;
	void *tls_context;
	unsigned long activity;
	enum ce_http_stage stage;
	enum ce_http_error error;
	int native_error;

	struct string line;
	int sent;
	struct string body;
	char status_line[GEMINI_META_LIMIT + 6];
	int status_length;
	int gemini_status;
	int private_input;
	int redirects;
	char *redirect;
	const char *prompt;
	const char *message;
	char gopher_type;

	struct ce_http_response response;
	char header[GEMINI_META_LIMIT + 48];
};

static int host_char(unsigned char value)
{
	return (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z') ||
		(value >= '0' && value <= '9') || value == '-' || value == '.';
}

static int valid_host(const char *host, int length)
{
	int index;

	if (length <= 0 || length > ALT_HOST_LIMIT ||
	    (length >= 6 && !c_strncasecmp(host + length - 6, ".onion", 6)))
		return 0;
	for (index = 0; index < length; ++index)
		if (!host_char((unsigned char)host[index]))
			return 0;
	return 1;
}

static int hex_digit(unsigned char value)
{
	if (value >= '0' && value <= '9')
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;
	return -1;
}

static int add_encoded(struct string *output, const char *data, int length, int keep_slashes)
{
	static const char hex[] = "0123456789ABCDEF";
	int index;

	for (index = 0; index < length; ++index) {
		unsigned char ch = (unsigned char)data[index];

		if (host_char(ch) || ch == '_' || ch == '~' || (keep_slashes && ch == '/')) {
			if (!add_char_to_string(output, ch))
				return 0;
		} else {
			char escaped[3];

			escaped[0] = '%';
			escaped[1] = hex[ch >> 4];
			escaped[2] = hex[ch & 15];
			if (!add_bytes_to_string(output, escaped, sizeof(escaped)))
				return 0;
		}
	}
	return 1;
}

static int gopher_type_supported(char type)
{
	return type && strchr("017h4569gIps;d", type) != NULL;
}

static int gopher_request(struct ce_alternate_request *request)
{
	const struct uri *uri = request->uri;
	unsigned int offset;
	int search = 0;

	request->gopher_type = uri->datalen ? uri->data[0] : '1';
	if (!gopher_type_supported(request->gopher_type))
		return 0;
	for (offset = 1; offset < uri->datalen; ++offset) {
		unsigned char ch = (unsigned char)uri->data[offset];

		if (ch == '%') {
			int first, second;

			if (offset + 2 >= uri->datalen)
				return 0;
			first = hex_digit(uri->data[offset + 1]);
			second = hex_digit(uri->data[offset + 2]);
			if (first < 0 || second < 0)
				return 0;
			ch = (first << 4) | second;
			offset += 2;
		}
		if (ch == '\t') {
			if (request->gopher_type != '7' || search)
				return 0;
			search = 1;
		} else if (ch == '\r' || ch == '\n' || !ch) {
			return 0;
		}
		if (!add_char_to_string(&request->line, ch))
			return 0;
	}
	if (request->gopher_type == '7' && !search)
		request->prompt = "Search Gopher";
	return 1;
}

static int gemini_request(struct ce_alternate_request *request)
{
	const struct uri *uri = request->uri;
	int length = strcspn(struri(uri), "#");
	int index;

	if (length > ALT_LINE_LIMIT)
		return 0;
	for (index = 0; index < length; ++index) {
		unsigned char ch = struri(uri)[index];

		if (ch <= ' ' || ch >= 127 || ch == '\\')
			return 0;
		if (ch == '%' &&
		    (index + 2 >= length || hex_digit(struri(uri)[index + 1]) < 0 ||
		     hex_digit(struri(uri)[index + 2]) < 0))
			return 0;
	}
	return add_bytes_to_string(&request->line, "gemini", 6) &&
		add_bytes_to_string(&request->line, struri(uri) + 6, length - 6);
}

static void disconnect(struct ce_alternate_request *request)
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

static void fail(struct ce_alternate_request *request, enum ce_http_error error)
{
	disconnect(request);
	request->stage = CE_HTTP_FAILED;
	request->error = error;
}

static void discard_line(struct ce_alternate_request *request)
{
	if (request->line.source)
		memset(request->line.source, 0, request->line.length);
	done_string(&request->line);
}

static void start_url(struct ce_alternate_request *request, char *url, unsigned long now)
{
	struct uri *uri = NULL;
	int parsed;

	if (strlen(url) <= ALT_LINE_LIMIT &&
	    !strchr(url, '\r') && !strchr(url, '\n') && !strchr(url, '\t'))
		uri = get_translated_uri(url, NULL);
	if (!uri || (uri->protocol != PROTOCOL_GOPHER && uri->protocol != PROTOCOL_GEMINI) ||
	    uri->protocollen != 6 || uri->ipv6 || uri->user || uri->password || uri->post ||
	    !valid_host(uri->host, uri->hostlen) || get_uri_port(uri) <= 0 ||
	    get_uri_port(uri) > 65535) {
		if (uri)
			done_uri(uri);
		fail(request, CE_HTTP_BAD_URL);
		return;
	}
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	request->uri = uri;
	memcpy(request->host, uri->host, uri->hostlen);
	request->host[uri->hostlen] = 0;
	request->port = get_uri_port(uri);
	request->status_length = request->gemini_status = 0;
	request->sent = request->next_address = request->native_error = 0;
	request->prompt = request->message = NULL;
	request->activity = now;
	discard_line(request);
	if (!init_string(&request->line)) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	if (uri->protocol == PROTOCOL_GEMINI) {
		if (!request->tls) {
			fail(request, CE_HTTP_NO_TLS);
			return;
		}
		parsed = gemini_request(request);
	} else {
		parsed = gopher_request(request);
	}
	if (!parsed) {
		fail(request, CE_HTTP_BAD_URL);
		return;
	}
	if (request->prompt) {
		request->stage = CE_HTTP_AUTH;
		return;
	}
	if (!add_to_string(&request->line, "\r\n")) {
		fail(request, CE_HTTP_NO_MEMORY);
		return;
	}
	request->query = ce_dns_start(request->host, &request->native_error);
	if (!request->query)
		fail(request, CE_HTTP_LOOKUP_ERROR);
	else
		request->stage = CE_HTTP_DNS;
}

static void connected(struct ce_alternate_request *request, unsigned long now)
{
	request->activity = now;
	if (request->uri->protocol == PROTOCOL_GOPHER) {
		request->stage = CE_HTTP_SEND;
		return;
	}
	ce_http_disconnect_idle();
	request->tls_context = request->tls->open(request->socket, request->host,
						  request->port, &request->native_error);
	if (!request->tls_context)
		fail(request, CE_HTTP_TLS_ERROR);
	else
		request->stage = CE_HTTP_TLS;
}

static void connect_next(struct ce_alternate_request *request, unsigned long now)
{
	ce_net_close(request->socket);
	request->socket = CE_SOCKET_INVALID;
	while (request->next_address < request->address_count) {
		enum ce_net_state state = ce_net_connect(request->addresses[request->next_address++],
					request->port, &request->socket, &request->native_error);

		if (state == CE_NET_READY) {
			connected(request, now);
			return;
		}
		if (state == CE_NET_PENDING) {
			request->stage = CE_HTTP_CONNECT;
			request->activity = now;
			return;
		}
	}
	fail(request, CE_HTTP_CONNECT_ERROR);
}

static void write_request(struct ce_alternate_request *request, unsigned long now)
{
	const char *data = request->line.source + request->sent;
	int length = request->line.length - request->sent;
	int sent;

	if (request->tls_context) {
		sent = request->tls->write(request->tls_context, data, length, &request->native_error);
	} else {
		sent = ce_net_write(request->socket, data, length, &request->native_error);
		if (sent < 0 && ce_net_would_block(request->native_error))
			sent = CE_HTTP_AGAIN;
	}
	if (sent == CE_HTTP_AGAIN)
		return;
	if (sent <= 0) {
		fail(request, CE_HTTP_IO_ERROR);
		return;
	}
	request->activity = now;
	request->sent += sent;
	if (request->sent == request->line.length) {
		discard_line(request);
		request->stage = CE_HTTP_RECEIVE;
	}
}

static int append_html(struct string *out, const char *value)
{
	size_t length = strlen(value);

	return length <= (size_t)(ALT_HTML_LIMIT - out->length) &&
		add_bytes_to_string(out, value, length);
}

static int html_escape(struct string *out, const char *text, int length)
{
	const char *end = text + length;
	const char *start = text;

	for (; text < end; ++text) {
		const char *escaped;

		switch (*text) {
		case '&': escaped = "&amp;"; break;
		case '<': escaped = "&lt;"; break;
		case '>': escaped = "&gt;"; break;
		case '"': escaped = "&quot;"; break;
		case '\0': escaped = "&#xfffd;"; break;
		default: continue;
		}
		if (text - start > ALT_HTML_LIMIT - out->length ||
		    !add_bytes_to_string(out, start, text - start) || !append_html(out, escaped))
			return 0;
		start = text + 1;
	}
	return end - start <= ALT_HTML_LIMIT - out->length &&
		add_bytes_to_string(out, start, end - start);
}

static int html_link(struct string *out, const char *url, const char *label, int length)
{
	return append_html(out, "<a href=\"") && html_escape(out, url, strlen(url)) &&
		append_html(out, "\">") && html_escape(out, label, length) &&
		append_html(out, "</a><br>\n");
}

static int web_url(const char *url)
{
	return !c_strncasecmp(url, "https://", 8) || !c_strncasecmp(url, "http://", 7);
}

static int browse_url(const char *url)
{
	return web_url(url) || !c_strncasecmp(url, "gemini://", 9) ||
		!c_strncasecmp(url, "gopher://", 9);
}

static const char *line_end(const char *line, const char *end, const char **next)
{
	const char *newline = memchr(line, '\n', end - line);
	const char *stop = newline ? newline : end;

	*next = newline ? newline + 1 : end;
	if (stop > line && stop[-1] == '\r')
		--stop;
	return stop;
}

static const char *skip_blanks(const char *text, const char *end)
{
	while (text < end && (*text == ' ' || *text == '\t'))
		++text;
	return text;
}

static int gemtext_link(struct string *out, struct uri *base, const char *text, const char *end)
{
	const char *link = skip_blanks(text, end);
	const char *label = link;
	char *relative, *url;
	int length, result;

	while (label < end && *label != ' ' && *label != '\t')
		++label;
	if (label == link || label - link >= CE_LIBRARY_URL_SIZE || memchr(link, 0, label - link))
		return html_escape(out, text, end - text) && append_html(out, "<br>\n");
	relative = memacpy(link, label - link);
	if (!relative)
		return 0;
	url = join_urls(base, relative);
	label = skip_blanks(label, end);
	length = label < end ? (int)(end - label) : (int)strlen(relative);
	if (url && browse_url(url) && strlen(url) < CE_LIBRARY_URL_SIZE) {
		result = html_link(out, url, label < end ? label : relative, length);
	} else {
		result = html_escape(out, label < end ? label : relative, length) &&
			append_html(out, "<br>\n");
	}
	free(url);
	free(relative);
	return result;
}

static int render_gemtext(struct string *out, struct uri *base, const char *text, int length)
{
	static const char *headings[] = { "<h1>", "<h2>", "<h3>" };
	static const char *heading_ends[] = { "</h1>\n", "</h2>\n", "</h3>\n" };
	const char *end = text + length;
	int preformatted = 0;

	if (length >= 3 && !memcmp(text, "\xef\xbb\xbf", 3))
		text += 3;
	for (; text < end;) {
		const char *next, *stop = line_end(text, end, &next);
		int size = stop - text;

		if (size >= 3 && !memcmp(text, "\x60\x60\x60", 3)) {
			preformatted = !preformatted;
			if (!append_html(out, preformatted ? "<pre>\n" : "</pre>\n"))
				return 0;
		} else if (preformatted) {
			if (!html_escape(out, text, size) || !append_html(out, "\n"))
				return 0;
		} else if (size >= 2 && text[0] == '=' && text[1] == '>') {
			if (!gemtext_link(out, base, text + 2, stop))
				return 0;
		} else if (size && text[0] == '#') {
			int depth = 1;
			const char *label;

			while (depth < size && depth < 3 && text[depth] == '#')
				++depth;
			label = skip_blanks(text + depth, stop);
			if (!append_html(out, headings[depth - 1]) ||
			    !html_escape(out, label, stop - label) ||
			    !append_html(out, heading_ends[depth - 1]))
				return 0;
		} else if (size >= 2 && text[0] == '*' && text[1] == ' ') {
			if (!append_html(out, "&#8226; ") || !html_escape(out, text + 2, size - 2) ||
			    !append_html(out, "<br>\n"))
				return 0;
		} else if (size && text[0] == '>') {
			const char *quote = skip_blanks(text + 1, stop);

			if (!append_html(out, "<blockquote>") || !html_escape(out, quote, stop - quote) ||
			    !append_html(out, "</blockquote>\n"))
				return 0;
		} else if (!html_escape(out, text, size) || !append_html(out, "<br>\n")) {
			return 0;
		}
		text = next;
	}
	return !preformatted || append_html(out, "</pre>\n");
}

static int gopher_port(const char *start, const char *end)
{
	int number = 0;

	for (; start < end; ++start) {
		if (*start < '0' || *start > '9')
			return 0;
		number = number * 10 + *start - '0';
		if (number > 65535)
			return 0;
	}
	return number;
}

static int gopher_menu_line(struct string *out, const char *line, const char *end)
{
	const char *label = line + 1;
	const char *label_end = memchr(label, '\t', end - label);
	struct string url;
	int success = 1;

	if (!label_end)
		label_end = end;
	if (!init_string(&url))
		return 0;
	if (label_end < end && gopher_type_supported(*line)) {
		const char *selector = label_end + 1;
		const char *host = memchr(selector, '\t', end - selector);

		if (host && *line == 'h' && host - selector > 4 && !c_strncasecmp(selector, "URL:", 4)) {
			int length = host - selector - 4;

			if (length < CE_LIBRARY_URL_SIZE && !memchr(selector + 4, 0, length) &&
			    web_url(selector + 4))
				success = add_bytes_to_string(&url, selector + 4, length) != NULL;
		} else if (host) {
			const char *port = memchr(host + 1, '\t', end - host - 1);

			if (port && valid_host(host + 1, port - host - 1)) {
				const char *port_end = memchr(port + 1, '\t', end - port - 1);
				int number = gopher_port(port + 1, port_end ? port_end : end);

				if (number && !memchr(selector, 0, host - selector)) {
					success = add_to_string(&url, "gopher://") &&
						add_bytes_to_string(&url, host + 1, port - host - 1);
					if (success && number != 70) {
						char value[8];

						snprintf(value, sizeof(value), ":%d", number);
						success = add_to_string(&url, value) != NULL;
					}
					success = success && add_char_to_string(&url, '/') &&
						add_char_to_string(&url, *line) &&
						add_encoded(&url, selector, host - selector, 1);
				}
			}
		}
	}
	if (success) {
		if (url.length && url.length < CE_LIBRARY_URL_SIZE)
			success = html_link(out, url.source, label, label_end - label);
		else
			success = html_escape(out, label, label_end - label) && append_html(out, "<br>\n");
	}
	done_string(&url);
	return success;
}

static int render_gopher_menu(struct string *out, const char *text, int length)
{
	const char *end = text + length;

	for (; text < end;) {
		const char *next, *stop = line_end(text, end, &next);

		if (stop == text + 1 && text[0] == '.')
			break;
		if (stop > text) {
			if (!gopher_menu_line(out, text, stop))
				return 0;
		} else if (!append_html(out, "<br>\n")) {
			return 0;
		}
		text = next;
	}
	return 1;
}

static void finish_gopher_text(struct string *body)
{
	char *output = body->source;
	const char *text = body->source, *end = text + body->length;

	for (; text < end;) {
		const char *next, *stop = line_end(text, end, &next);

		if (stop == text + 1 && text[0] == '.')
			break;
		if (stop - text > 1 && text[0] == '.' && text[1] == '.')
			++text;
		memmove(output, text, next - text);
		output += next - text;
		text = next;
	}
	*output = 0;
	body->length = output - body->source;
}

static int type_is(const char *value, const char *type)
{
	size_t length = strlen(type);

	return !c_strncasecmp(value, type, length) &&
		(!value[length] || value[length] == ';' || value[length] == ' ');
}

static void convert_response(struct ce_alternate_request *request, int gemtext)
{
	struct string html;
	struct uri *base = request->uri;
	const char *text = request->body.source;
	int length = request->body.length;
	char *converted = NULL;
	int success;

	/* Gemtext defaults to UTF-8. An explicit charset applies to the source. */
	if (gemtext) {
		int charset = -1, utf8 = get_cp_index("UTF-8");
		char *name = NULL;

		if (parse_header_param(request->status_line + 3, "charset", &name, 0) == HEADER_PARAM_OUT_OF_MEMORY) {
			fail(request, CE_HTTP_NO_MEMORY);
			return;
		}
		if (name) {
			charset = get_cp_index(name);
			free(name);
			if (charset < 0) {
				fail(request, CE_HTTP_UNSUPPORTED_ENCODING);
				return;
			}
		}
		if (charset >= 0 && charset != utf8) {
			enum ce_japanese japanese = ce_japanese_charset(charset);

			if (japanese) {
				unsigned int size = 0;

				converted = ce_japanese_decode(japanese, text, length, &size);
				length = size;
			} else {
				converted = convert_string(get_translation_table(charset, utf8), text, length,
							   utf8, CSM_NONE, &length, NULL, NULL);
			}
			if (!converted) {
				fail(request, CE_HTTP_NO_MEMORY);
				return;
			}
			text = converted;
		}
		if (request->private_input) {
			const char *address = struri(request->uri);
			char *without_query = memacpy(address, strcspn(address, "?#"));

			base = without_query ? get_uri(without_query, URI_NONE) : NULL;
			free(without_query);
			if (!base) {
				free(converted);
				fail(request, CE_HTTP_NO_MEMORY);
				return;
			}
		}
	}
	memset(&html, 0, sizeof(html));
	success = init_string(&html) && append_html(&html, "<html><head><title>") &&
		html_escape(&html, request->host, strlen(request->host)) &&
		append_html(&html, "</title></head><body>\n") &&
		(gemtext ? render_gemtext(&html, base, text, length) :
		 render_gopher_menu(&html, text, length)) &&
		append_html(&html, "</body></html>\n");
	if (gemtext && request->private_input)
		done_uri(base);
	free(converted);
	if (!success) {
		done_string(&html);
		fail(request, CE_HTTP_TOO_LARGE);
		return;
	}
	done_string(&request->body);
	request->body = html;
}

static void finish_response(struct ce_alternate_request *request)
{
	const char *type = "application/octet-stream";
	int gemini = request->uri->protocol == PROTOCOL_GEMINI;

	if (gemini && request->gemini_status / 10 != 2) {
		fail(request, CE_HTTP_BAD_RESPONSE);
		return;
	}
	if (gemini && type_is(request->status_line + 3, "text/gemini")) {
		type = "text/html; charset=UTF-8";
		convert_response(request, 1);
	} else if (!gemini && (request->gopher_type == '1' || request->gopher_type == '7')) {
		type = "text/html; charset=UTF-8";
		convert_response(request, 0);
	} else if (!gemini && request->gopher_type == '0') {
		type = "text/plain; charset=UTF-8";
		finish_gopher_text(&request->body);
	} else if (gemini && type_is(request->status_line + 3, "text/plain")) {
		type = request->status_line + 3;
	}
	if (request->stage == CE_HTTP_FAILED)
		return;
	snprintf(request->header, sizeof(request->header), "HTTP/1.0 200 OK\r\nContent-Type: %s\r\n\r\n", type);
	request->response.url = struri(request->uri);
	request->response.header = request->header;
	request->response.body = request->body.source;
	request->response.length = request->body.length;
	request->response.status = 200;
	disconnect(request);
	request->stage = CE_HTTP_COMPLETE;
}

static int gemini_meta_valid(char *text)
{
	const char *end = text + strlen(text);

	while (text < end) {
		unicode_val_T value = utf8_to_unicode(&text, end);

		if (value == UCS_NO_CHAR || value < ' ' || (value >= 0x7f && value <= 0x9f) ||
		    (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
			return 0;
	}
	return 1;
}

static void gemini_redirect(struct ce_alternate_request *request, const char *meta, unsigned long now)
{
	char *url;

	if (request->redirects == GEMINI_REDIRECT_LIMIT) {
		fail(request, CE_HTTP_TOO_MANY_REDIRECTS);
		return;
	}
	url = join_urls(request->uri, meta);
	if (!url || strlen(url) >= CE_LIBRARY_URL_SIZE) {
		free(url);
		fail(request, CE_HTTP_BAD_URL);
		return;
	}
	++request->redirects;
	if (!c_strncasecmp(url, "gemini://", 9)) {
		start_url(request, url, now);
		free(url);
	} else if (web_url(url)) {
		disconnect(request);
		request->redirect = url;
		request->stage = CE_HTTP_AUTH;
	} else {
		free(url);
		fail(request, CE_HTTP_INSECURE_REDIRECT);
	}
}

static void gemini_header(struct ce_alternate_request *request, unsigned long now)
{
	char *line = request->status_line, *meta;
	int group;

	if (request->status_length < 4 || line[0] < '1' || line[0] > '6' ||
	    line[1] < '0' || line[1] > '9' ||
	    (request->status_length > 4 && line[2] != ' ')) {
		fail(request, CE_HTTP_BAD_RESPONSE);
		return;
	}
	line[request->status_length - 2] = 0;
	meta = request->status_length > 4 ? line + 3 : line + 2;
	group = line[0] - '0';
	if (!gemini_meta_valid(meta) || (group < 4 && !*meta)) {
		fail(request, CE_HTTP_BAD_RESPONSE);
		return;
	}
	request->gemini_status = group * 10 + line[1] - '0';
	switch (group) {
	case 1:
		disconnect(request);
		request->prompt = meta;
		request->stage = CE_HTTP_AUTH;
		break;
	case 2:
		if (!strchr(meta, '/'))
			fail(request, CE_HTTP_BAD_RESPONSE);
		break;
	case 3:
		gemini_redirect(request, meta, now);
		break;
	default:
		request->message = *meta ? meta : group == 4 ? "Temporary Gemini failure." :
			group == 5 ? "The Gemini server refused the request." :
			"This Gemini page requires a client certificate.";
		fail(request, CE_HTTP_BAD_RESPONSE);
		break;
	}
}

/* Gemini gives no length, so only text is kept when the end is in doubt. */
static int accept_cut_off(const struct ce_alternate_request *request)
{
	const char *type = request->status_line + 3;

	return request->gemini_status / 10 == 2 && request->body.length &&
		(type_is(type, "text/gemini") || type_is(type, "text/plain"));
}

static void read_response(struct ce_alternate_request *request, unsigned long now)
{
	char buffer[2048];
	int size, offset = 0;

	if (request->tls_context) {
		size = request->tls->read(request->tls_context, buffer, sizeof(buffer), &request->native_error);
	} else {
		size = ce_net_read(request->socket, buffer, sizeof(buffer), &request->native_error);
		if (size < 0 && ce_net_would_block(request->native_error))
			size = CE_HTTP_AGAIN;
	}
	if (size == CE_HTTP_AGAIN)
		return;
	if (size == CE_HTTP_CUT_OFF && accept_cut_off(request)) {
		request->response.incomplete = 1;
		finish_response(request);
		return;
	}
	if (size < 0) {
		fail(request, size == CE_HTTP_CUT_OFF ? CE_HTTP_TLS_ERROR : CE_HTTP_IO_ERROR);
		return;
	}
	if (!size) {
		finish_response(request);
		return;
	}
	request->activity = now;
	if (request->uri->protocol == PROTOCOL_GEMINI && !request->gemini_status) {
		while (offset < size) {
			char value = buffer[offset++];
			char previous = request->status_length ?
				request->status_line[request->status_length - 1] : 0;

			if (request->status_length >= GEMINI_META_LIMIT + 5 || !value ||
			    (value == '\n' && previous != '\r') || (previous == '\r' && value != '\n')) {
				fail(request, CE_HTTP_BAD_RESPONSE);
				return;
			}
			request->status_line[request->status_length++] = value;
			if (value == '\n') {
				gemini_header(request, now);
				if (request->stage != CE_HTTP_RECEIVE)
					return;
				break;
			}
		}
	}
	if (size - offset > ALT_BODY_LIMIT - request->body.length)
		fail(request, CE_HTTP_TOO_LARGE);
	else if (!add_bytes_to_string(&request->body, buffer + offset, size - offset))
		fail(request, CE_HTTP_NO_MEMORY);
}

struct ce_alternate_request *ce_alternate_start(char *url, const struct ce_http_tls *tls,
					       unsigned long now)
{
	struct ce_alternate_request *request = calloc(1, sizeof(*request));

	if (!request)
		return NULL;
	request->socket = CE_SOCKET_INVALID;
	request->tls = tls;
	if (!init_string(&request->body))
		fail(request, CE_HTTP_NO_MEMORY);
	else
		start_url(request, url, now);
	return request;
}

void ce_alternate_set_private(struct ce_alternate_request *request)
{
	request->private_input = 1;
}

void ce_alternate_retry(struct ce_alternate_request *request, unsigned long now)
{
	request->error = CE_HTTP_OK;
	start_url(request, struri(request->uri), now);
}

enum ce_http_stage ce_alternate_step(struct ce_alternate_request *request, unsigned long now)
{
	enum ce_net_state state;
	unsigned long elapsed = now - request->activity;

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
		} else if (elapsed >= ALT_CONNECT_TIMEOUT) {
			fail(request, CE_HTTP_TIMEOUT);
		}
		break;
	case CE_HTTP_CONNECT:
		state = ce_net_connect_result(request->socket, &request->native_error);
		if (state == CE_NET_READY)
			connected(request, now);
		else if (state == CE_NET_FAILED || elapsed >= ALT_CONNECT_TIMEOUT)
			connect_next(request, now);
		break;
	case CE_HTTP_TLS:
		state = request->tls->handshake(request->tls_context, &request->native_error);
		if (state == CE_NET_READY) {
			request->stage = CE_HTTP_SEND;
			request->activity = now;
		} else if (state == CE_NET_FAILED) {
			fail(request, CE_HTTP_TLS_ERROR);
		} else if (elapsed >= ALT_TRANSFER_TIMEOUT) {
			fail(request, CE_HTTP_TIMEOUT);
		}
		break;
	case CE_HTTP_SEND:
	case CE_HTTP_RECEIVE:
		if (elapsed >= ALT_TRANSFER_TIMEOUT)
			fail(request, CE_HTTP_TIMEOUT);
		else if (request->stage == CE_HTTP_SEND)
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

void ce_alternate_resumed(struct ce_alternate_request *request, unsigned long now)
{
	request->activity = now;
}

enum ce_http_error ce_alternate_error(const struct ce_alternate_request *request, int *native_error)
{
	if (native_error)
		*native_error = request->native_error;
	return request->error;
}

const char *ce_alternate_message(const struct ce_alternate_request *request)
{
	return request->message;
}

const struct ce_http_response *ce_alternate_response(const struct ce_alternate_request *request)
{
	return request->stage == CE_HTTP_COMPLETE ? &request->response : NULL;
}

const char *ce_alternate_input(const struct ce_alternate_request *request, int *secret)
{
	*secret = request->gemini_status == 11;
	return request->prompt;
}

const char *ce_alternate_redirect(const struct ce_alternate_request *request)
{
	return request->redirect;
}

int ce_alternate_query(const struct ce_alternate_request *request, const char *utf8,
		       char *url, unsigned int capacity)
{
	const char *base = struri(request->uri);
	int gemini = request->uri->protocol == PROTOCOL_GEMINI;
	size_t length = strcspn(base, gemini ? "?#" : "#");
	struct string result;
	int success;

	if (!request->prompt || !init_string(&result))
		return 0;
	success = add_bytes_to_string(&result, base, length) &&
		add_to_string(&result, gemini ? "?" : "%09") &&
		add_encoded(&result, utf8, strlen(utf8), 0) &&
		(unsigned int)result.length < capacity && result.length <= ALT_LINE_LIMIT;
	if (success)
		memcpy(url, result.source, result.length + 1);
	memset(result.source, 0, result.length);
	done_string(&result);
	return success;
}

void ce_alternate_close(struct ce_alternate_request *request)
{
	if (!request)
		return;
	disconnect(request);
	if (request->uri)
		done_uri(request->uri);
	discard_line(request);
	done_string(&request->body);
	free(request->redirect);
	free(request);
}
