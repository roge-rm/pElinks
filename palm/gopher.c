#include "gopher.h"
#include "http.h"

static const Char gopher_types[] = "017h4569gIps;d";

static Int16 hex_digit(Char byte)
{
	if (byte >= '0' && byte <= '9')
		return byte - '0';
	if (byte >= 'a' && byte <= 'f')
		return byte - 'a' + 10;
	if (byte >= 'A' && byte <= 'F')
		return byte - 'A' + 10;
	return -1;
}

Boolean palm_gopher_request(const Char *path, const Char *end, Char *out, UInt16 *length,
			   Char *type)
{
	Char *start = out;
	Boolean query = false;
	Boolean form_query = false;

	*type = '1';
	if (path < end && *path == '/' && ++path < end)
		*type = *path++;
	if (!StrChr(gopher_types, *type) || !*type)
		return false;
	while (path < end) {
		UInt8 byte = *path++;

		if (byte == '%' && end - path >= 2) {
			Int16 high = hex_digit(path[0]);
			Int16 low = hex_digit(path[1]);

			if (high < 0 || low < 0)
				return false;
			byte = high * 16 + low;
			path += 2;
		} else if (byte == '%') {
			return false;
		} else if (byte == '?' && *type == '7' && end - path >= 2 &&
			   path[0] == 'q' && path[1] == '=') {
			path += 2;
			byte = '\t';
			form_query = true;
		} else if (byte == '+' && form_query) {
			byte = ' ';
		}
		if (byte == '\t' && *type == '7' && !query)
			query = true;
		else if (byte < ' ' || byte == 127)
			return false;
		*out++ = byte;
	}
	if (*type == '7' && !query) {
		*length = 0;
		return true;
	}
	*out++ = '\r';
	*out++ = '\n';
	*length = out - start;
	return true;
}

struct markup {
	Char *output;
	UInt32 used;
	UInt16 limit;
};

static void append(struct markup *markup, const Char *text, UInt16 length)
{
	if (markup->output && markup->used + length <= markup->limit)
		MemMove(markup->output + markup->used, text, length);
	markup->used += length;
}

static void literal(struct markup *markup, const Char *text)
{
	append(markup, text, StrLen(text));
}

static void escape(struct markup *markup, const Char *start, const Char *end)
{
	for (; start < end; ++start) {
		switch (*start) {
		case '&': literal(markup, "&amp;"); break;
		case '<': literal(markup, "&lt;"); break;
		case '>': literal(markup, "&gt;"); break;
		case '"': literal(markup, "&quot;"); break;
		case 0: literal(markup, " "); break;
		default: append(markup, start, 1); break;
		}
	}
}

static const Char *find_byte(const Char *start, const Char *end, Char byte)
{
	while (start < end && *start != byte)
		++start;
	return start;
}

static Boolean address_ok(const Char *host, const Char *tab, const Char *port_end)
{
	const Char *pos;
	UInt32 port = 0;

	if (host == tab || tab + 1 == port_end)
		return false;
	for (pos = host; pos < tab; ++pos)
		if (!((*pos >= 'a' && *pos <= 'z') || (*pos >= 'A' && *pos <= 'Z') ||
		      (*pos >= '0' && *pos <= '9') || *pos == '.' || *pos == '-'))
			return false;
	for (pos = tab + 1; pos < port_end; ++pos) {
		if (*pos < '0' || *pos > '9')
			return false;
		port = port * 10 + *pos - '0';
		if (port > 65535)
			return false;
	}
	return port != 0;
}

static void selector_url(struct markup *markup, const Char *start, const Char *end)
{
	static const Char hex[] = "0123456789ABCDEF";

	for (; start < end; ++start) {
		UInt8 byte = *start;
		Char encoded[3] = { '%', 0, 0 };

		if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
		    (byte >= '0' && byte <= '9') || (byte && StrChr("/-._~", byte))) {
			append(markup, start, 1);
		} else {
			encoded[1] = hex[byte >> 4];
			encoded[2] = hex[byte & 15];
			append(markup, encoded, sizeof(encoded));
		}
	}
}

static void menu_line(struct markup *markup, const Char *line, const Char *end)
{
	const Char *label = line + 1;
	const Char *label_end = find_byte(label, end, '\t');
	const Char *selector = label_end < end ? label_end + 1 : end;
	const Char *host_tab = find_byte(selector, end, '\t');
	const Char *host = host_tab < end ? host_tab + 1 : end;
	const Char *port_tab = find_byte(host, end, '\t');
	const Char *port_end = find_byte(port_tab < end ? port_tab + 1 : end, end, '\t');
	Boolean web = *line == 'h' && host_tab - selector > 4 &&
		      !StrNCaselessCompare(selector, "URL:", 4);
	Boolean link = false;

	if (web && ((host_tab - selector >= 11 && !StrNCaselessCompare(selector + 4, "http://", 7)) ||
		    (host_tab - selector >= 12 && !StrNCaselessCompare(selector + 4, "https://", 8)))) {
		literal(markup, "<a href=\"");
		escape(markup, selector + 4, host_tab);
		link = true;
	} else if (*line && StrChr(gopher_types, *line) && port_tab < end &&
		   address_ok(host, port_tab, port_end)) {
		literal(markup, "<a href=\"gopher://");
		append(markup, host, port_tab - host);
		literal(markup, ":");
		append(markup, port_tab + 1, port_end - port_tab - 1);
		literal(markup, "/");
		append(markup, line, 1);
		selector_url(markup, selector, host_tab);
		link = true;
	}
	if (link)
		literal(markup, "\">");
	escape(markup, label, label_end);
	if (link)
		literal(markup, "</a>");
	literal(markup, "<br>\n");
}

static void render(struct markup *markup, Char type, const Char *body, UInt16 length)
{
	const Char *end = body + length;

	if (type == '7' && !length) {
		literal(markup, "<form method=\"get\" action=\"\"><input name=\"q\">"
				"<input type=\"submit\" value=\"Search Gopher\"></form>");
		return;
	}
	if (type == '0')
		literal(markup, "<pre>");
	while (body < end && markup->used <= markup->limit) {
		const Char *next = find_byte(body, end, '\n');
		const Char *line_end = next;

		if (line_end > body && line_end[-1] == '\r')
			--line_end;
		if (line_end == body + 1 && *body == '.')
			break;
		if (type == '0') {
			if (line_end - body >= 2 && body[0] == '.' && body[1] == '.')
				++body;
			escape(markup, body, line_end);
			literal(markup, "\n");
		} else if (line_end > body) {
			menu_line(markup, body, line_end);
		}
		body = next < end ? next + 1 : end;
	}
	if (type == '0')
		literal(markup, "</pre>");
}

Char *palm_gopher_markup(Char type, const Char *body, UInt16 *length, UInt16 limit)
{
	struct markup markup;
	Char *output;

	MemSet(&markup, sizeof(markup), 0);
	markup.limit = limit;
	render(&markup, type, body, *length);
	if (markup.used > limit)
		return NULL;
	output = MemPtrNew(markup.used + 1);
	if (!output)
		return NULL;
	markup.output = output;
	markup.used = 0;
	render(&markup, type, body, *length);
	output[markup.used] = 0;
	*length = markup.used;
	return output;
}
