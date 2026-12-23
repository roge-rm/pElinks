#include "test.h"
#include "../http.h"
#include "../cookie.h"
#include "../gemini.h"
#include "../gzip.h"
#include "../pollen.h"
#include "../reader.h"
#include "../resources.h"

#define OK "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n"

static Char big[70000];

static enum palm_http_state finish(struct palm_http *request)
{
	enum palm_http_state state;
	int steps = 0;

	CHECK(request);
	while ((state = palm_http_step(request)) == PALM_HTTP_PENDING)
		CHECK(++steps < 2000);
	return state;
}

static struct palm_http *start_asset(const Char *url, enum palm_http_asset asset)
{
	const Char *error;
	struct palm_http *request = palm_http_start_asset(url, asset, &error);

	CHECK(request && !error);
	palm_http_set_origin(request, NULL);
	return request;
}

static struct palm_http *start(const Char *url)
{
	return start_asset(url, PALM_HTTP_PAGE);
}

static struct palm_http *one(const Char *url, const Char *data, long length, enum stub_end end,
			     enum palm_http_state wanted)
{
	struct palm_http *request = start(url);
	enum palm_http_state state;

	stub_reset();
	stub_reply(data, length, end);
	state = finish(request);
	if (state != wanted)
		printf("%s: state %d, %s\n", url, state, palm_http_error(request) ? palm_http_error(request) : "");
	CHECK(state == wanted);
	return request;
}

static void fails(const Char *url, const Char *data, enum stub_end end, const Char *error)
{
	struct palm_http *request = one(url, data, -1, end, PALM_HTTP_FAILED);

	if (strcmp(palm_http_error(request), error))
		printf("%s\n", palm_http_error(request));
	CHECK(!strcmp(palm_http_error(request), error));
	palm_http_close(request);
}

static void shows(const Char *url, const Char *data, long length, enum stub_end end, const Char *body,
		  Boolean incomplete)
{
	struct palm_http *request = one(url, data, length, end, PALM_HTTP_DONE);

	CHECK(palm_http_length(request) == strlen(body) && !strcmp(palm_http_body(request), body));
	CHECK(palm_http_incomplete(request) == incomplete);
	palm_http_close(request);
}

static void resolves(const Char *base, const Char *reference, const Char *wanted)
{
	Char output[PALM_URL_CAPACITY];
	Boolean ok = palm_url_resolve(base, reference, output);

	if (ok != !!wanted || (ok && strcmp(output, wanted)))
		printf("%s + %s = %s\n", base, reference, ok ? output : "(none)");
	CHECK(ok == !!wanted && (!ok || !strcmp(output, wanted)));
}

static void urls(void)
{
	static const Char base[] = "http://a.com/dir/page?q#f";
	Char longest[PALM_URL_CAPACITY + 4];
	const Char *error;
	Boolean low_memory;
	struct palm_http *request;

	resolves(base, "x", "http://a.com/dir/x");
	resolves(base, "../x", "http://a.com/x");
	resolves(base, "/x/./y", "http://a.com/x/y");
	resolves(base, "?n", "http://a.com/dir/page?n");
	resolves(base, "", "http://a.com/dir/page?q");
	resolves(base, "#g", "http://a.com/dir/page?q#g");
	resolves(base, "//b.com", "http://b.com");
	resolves(base, " \r\n x y.html\t", "http://a.com/dir/x%20y.html");
	resolves(base, "  http://b.com/a b?c d  ", "http://b.com/a%20b?c%20d");
	resolves(base, "a\tb", NULL);
	resolves(base, "http://b c.com/", NULL);
	resolves(base, "javascript:x", NULL);
	resolves(base, "file:///x", NULL);
	resolves("gemini://g.com/a/b", "c d", "gemini://g.com/a/c%20d");

	/* Encoding must not run past the end of the address. */
	memset(longest, 'a', sizeof(longest));
	memcpy(longest, "http://a.com/", 13);
	longest[PALM_URL_CAPACITY - 1] = 0;
	resolves(base, longest, longest);
	longest[100] = ' ';
	resolves(base, longest, NULL);
	CHECK(!palm_http_start(longest, &error, &low_memory) && !strcmp(error, "Address is too long."));
	request = palm_http_start("  http://a.com/a b ", &error, &low_memory);
	CHECK(request && !strcmp(palm_http_url(request), "http://a.com/a%20b"));
	palm_http_close(request);
	CHECK(!palm_http_start("http://a b/", &error, &low_memory) && *error && !low_memory);
}

static void headers(void)
{
	struct palm_http *request;
	Char *out;
	int i;

	/* 20 KB of headers that aren't used, one of them longer than the buffer. */
	strcpy(big, "HTTP/1.1 200 OK\r\nX-Long: ");
	out = big + strlen(big);
	memset(out, 'x', 9000);
	strcpy(out + 9000, "\r\n");
	out += 9002;
	for (i = 0; i < 110; ++i)
		out += sprintf(out, "X-Header-%d: %090d\r\n", i, i);
	strcpy(out, "Content-Type: text/plain; charset=utf-8\r\nSet-Cookie: late=1\r\nContent-Length: 5\r\n\r\nhelloextra");
	request = one("http://h.com/", big, -1, END_WAIT, PALM_HTTP_DONE);
	CHECK(!strcmp(palm_http_body(request), "hello") && !palm_http_is_html(request));
	palm_http_close(request);
	shows("http://h.com/", OK "\r\nx", -1, END_CLEAN, "x", false);
	CHECK(strstr(stub_sent[0], "Cookie: late=1\r\n"));

	for (i = 0; i < 300; ++i)
		out += sprintf(out, "X-Header-%d: %090d\r\n", i, i);
	fails("http://h.com/", big, END_WAIT, "The response headers are too large.");

	/* A header that decides where the body ends can't be cut short. */
	strcpy(big, "HTTP/1.1 200 OK\r\nContent-Length: 5");
	out = big + strlen(big);
	memset(out, ' ', 5000);
	strcpy(out + 5000, "7\r\n\r\nhello");
	fails("http://h.com/", big, END_WAIT, "Invalid response length.");
	memcpy(big, "HTTP/1.1 200 OK\r\nSet-Cookie: cut=1", 34);
	out = big + 34;
	memset(out, 'x', 5000);
	strcpy(out + 5000, "; Secure\r\n\r\nhello");
	shows("http://h.com/", big, -1, END_CLEAN, "hello", false);
	shows("http://h.com/", OK "\r\nx", -1, END_CLEAN, "x", false);
	CHECK(!strstr(stub_sent[0], "cut="));

	fails("http://h.com/", "HTTP/1.1 200 OK\r\nbroken\r\n\r\n", END_CLEAN, "Invalid HTTP header.");
	fails("http://h.com/", "HTTP/1.1 200 OK\nA: b\n\n", END_CLEAN, "Invalid HTTP header.");
	fails("http://h.com/", "HTTP/1.1 000 OK\r\n\r\n", END_CLEAN, "Invalid HTTP response.");
	fails("http://h.com/", "HTTP/1.1 200 OK\r\nA: b\r\n", END_CLEAN, "The response ended early.");
	fails("http://h.com/", OK "Content-Length: 5\r\n\r\nhell", END_CLEAN, "The response ended early.");
	fails("http://h.com/", OK "Content-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n", END_CLEAN,
	      "Unsupported HTTP encoding.");
	shows("http://h.com/", OK "Transfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2;x=y\r\nde\r\n0\r\nT: x\r\n\r\n",
	      -1, END_WAIT, "abcde", false);
	palm_cookie_close();
}

static void errors(void)
{
	struct palm_http *request;

	shows("http://e.com/", "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n\r\ngone", -1, END_WAIT, "gone", false);
	shows("http://e.com/", "HTTP/1.1 503 Busy\r\n\r\nbusy", -1, END_CLEAN, "busy", false);
	fails("http://e.com/", "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", END_WAIT,
	      "Page not found (HTTP 404).");
	fails("http://e.com/", "HTTP/1.1 500 Oops\r\nContent-Type: image/png\r\n\r\nx", END_CLEAN,
	      "The server returned an HTTP error.");
	fails("http://e.com/", "HTTP/1.1 204 None\r\n\r\n", END_CLEAN, "The server returned an HTTP error.");

	request = start_asset("http://e.com/a.css", PALM_HTTP_STYLESHEET);
	stub_reset();
	stub_reply("HTTP/1.1 404 Not Found\r\nContent-Type: text/css\r\n\r\nx", -1, END_CLEAN);
	CHECK(finish(request) == PALM_HTTP_FAILED);
	palm_http_close(request);

	/* Sign-in still comes before the page the server sent with it. */
	request = start("http://e.com/");
	stub_reset();
	stub_reply("HTTP/1.1 401 No\r\nWWW-Authenticate: Basic realm=\"x\"\r\n\r\nsign in", -1, END_CLEAN);
	stub_reply(OK "\r\nin", -1, END_CLEAN);
	CHECK(finish(request) == PALM_HTTP_AUTH);
	CHECK(palm_http_authorize(request, "user", "pass"));
	CHECK(finish(request) == PALM_HTTP_DONE && !strcmp(palm_http_body(request), "in"));
	CHECK(strstr(stub_sent[1], "Authorization: Basic dXNlcjpwYXNz\r\n"));
	palm_http_close(request);
	palm_http_clear_auth();
	shows("http://e.com/", "HTTP/1.1 401 No\r\nWWW-Authenticate: Digest x\r\n\r\nno", -1, END_CLEAN, "no", false);
}

static struct palm_http *redirected(const Char *from, const Char *status, const Char *to,
				    enum palm_http_asset asset, enum palm_http_state wanted)
{
	static Char reply[1024];
	struct palm_http *request = start_asset(from, asset);
	enum palm_http_state state;

	sprintf(reply, "HTTP/1.1 %s\r\nLocation: %s\r\nSet-Cookie: r=1\r\n\r\n", status, to);
	stub_reset();
	stub_reply(reply, -1, END_CLEAN);
	stub_reply(OK "\r\nthere", -1, END_CLEAN);
	state = finish(request);
	if (state != wanted)
		printf("%s to %s: %d %s\n", from, to, state, palm_http_error(request) ? palm_http_error(request) : "");
	CHECK(state == wanted);
	return request;
}

static void redirects(void)
{
	struct palm_http *request;
	int i;

	request = redirected("http://a.com/x", "302 Found", " /new page ", PALM_HTTP_PAGE, PALM_HTTP_DONE);
	CHECK(!strcmp(palm_http_url(request), "http://a.com/new%20page"));
	CHECK(strstr(stub_sent[1], "GET /new%20page HTTP") && strstr(stub_sent[1], "Cookie: r=1"));
	palm_http_close(request);
	request = redirected("http://a.com/x", "301 Moved", "http://b.com/", PALM_HTTP_PAGE, PALM_HTTP_DONE);
	CHECK(!strcmp(stub_hosts[1], "b.com") && !strstr(stub_sent[1], "Cookie:"));
	palm_http_close(request);
	request = redirected("https://a.com/x", "301 Moved", "http://a.com/", PALM_HTTP_PAGE, PALM_HTTP_FAILED);
	CHECK(stub_connections == 1);
	palm_http_close(request);
	palm_http_close(redirected("https://a.com/", "301 Moved", "gemini://a.com/", PALM_HTTP_PAGE, PALM_HTTP_FAILED));
	palm_http_close(redirected("http://a.com/", "301 Moved", "file:///x", PALM_HTTP_PAGE, PALM_HTTP_FAILED));
	palm_http_close(redirected("http://a.com/", "301 Moved", "gemini://a.com/", PALM_HTTP_IMAGE, PALM_HTTP_FAILED));
	CHECK(stub_connections == 1);
	palm_http_close(redirected("http://a.com/", "301 Moved", "gemini://a.com/", PALM_HTTP_STYLESHEET, PALM_HTTP_FAILED));
	CHECK(stub_connections == 1);
	fails("http://a.com/", "HTTP/1.1 302 Found\r\n\r\n", END_CLEAN, "Too many or invalid redirects.");

	request = start("http://a.com/");
	stub_reset();
	for (i = 0; i < 7; ++i)
		stub_reply("HTTP/1.1 302 Found\r\nLocation: /\r\n\r\n", -1, END_CLEAN);
	CHECK(finish(request) == PALM_HTTP_FAILED && stub_connections == 6);
	palm_http_close(request);
	palm_cookie_close();
}

static void cookies(void)
{
	struct palm_http *request;
	const Char *error;

	/* Pairing with Pollen encrypts the link, Plain IR doesn't. */
	stub_pollen_port = PALM_POLLEN_PAIRED_PORT;
	palm_http_use_pollen(true);
	shows("https://c.com/", OK "Set-Cookie: s=1; Secure\r\nSet-Cookie: t=1; SameSite=Strict\r\n\r\nx", -1,
	      END_CLEAN, "x", false);
	shows("https://c.com/", OK "\r\nx", -1, END_CLEAN, "x", false);
	CHECK(strstr(stub_sent[0], "Cookie: s=1; t=1\r\n"));
	stub_pollen_port = PALM_POLLEN_PORT;
	shows("https://c.com/", OK "Set-Cookie: u=1; Secure\r\nSet-Cookie: s=2\r\n\r\nx", -1, END_CLEAN, "x", false);
	CHECK(strstr(stub_sent[0], "Cookie: t=1\r\n"));
	palm_http_use_pollen(false);
	shows("https://c.com/", OK "\r\nx", -1, END_CLEAN, "x", false);
	CHECK(strstr(stub_sent[0], "Cookie: s=1; t=1\r\n"));

	request = palm_http_start_asset("https://c.com/", PALM_HTTP_PAGE, &error);
	palm_http_set_origin(request, "https://other.com/");
	stub_reset();
	stub_reply(OK "\r\nx", -1, END_CLEAN);
	CHECK(finish(request) == PALM_HTTP_DONE && strstr(stub_sent[0], "Cookie: s=1\r\n"));
	palm_http_close(request);
	palm_cookie_close();
}

/* Open an address after it has set a strict cookie, and say if the cookie reached the last page. */
static Boolean strict(const Char *origin, const Char *from, const Char *to, const Char *last)
{
	static Char replies[2][256];
	const Char *error;
	struct palm_http *request;
	Boolean sent;

	palm_cookie_close();
	shows(last ? last : to, OK "Set-Cookie: t=1; SameSite=Strict\r\n\r\nx", -1, END_CLEAN, "x", false);
	request = palm_http_start_asset(from, PALM_HTTP_PAGE, &error);
	palm_http_set_origin(request, origin);
	stub_reset();
	sprintf(replies[0], "HTTP/1.1 301 Moved\r\nLocation: %s\r\n\r\n", to);
	stub_reply(replies[0], -1, END_CLEAN);
	if (last) {
		sprintf(replies[1], "HTTP/1.1 302 Found\r\nLocation: %s\r\n\r\n", last);
		stub_reply(replies[1], -1, END_CLEAN);
	}
	stub_reply(OK "\r\nx", -1, END_CLEAN);
	CHECK(finish(request) == PALM_HTTP_DONE);
	sent = strstr(stub_sent[stub_connections - 1], "Cookie: t=1\r\n") != NULL;
	palm_http_close(request);
	palm_cookie_close();
	return sent;
}

static void strict_redirects(void)
{
	CHECK(strict(NULL, "http://a.com/", "https://a.com/", NULL));
	CHECK(strict(NULL, "http://a.com/", "http://www.a.com/", NULL));
	CHECK(strict(NULL, "http://a.com/", "https://a.com/", "https://www.a.com/"));
	CHECK(strict("http://a.com/page", "http://a.com/", "/home", "http://a.com/last"));
	CHECK(!strict("http://b.com/", "http://a.com/", "https://a.com/", NULL));
	CHECK(!strict("http://b.com/", "http://a.com/", "/home", "http://a.com/last"));
	CHECK(!strict("http://b.com/", "http://b.com/go", "http://a.com/", NULL));
	CHECK(!strict("http://b.com/", "http://b.com/go", "http://a.com/", "http://a.com/last"));
}

static struct palm_http *post(const Char *url)
{
	const Char *error;
	Char *body = MemPtrNew(4);
	struct palm_http *request;

	strcpy(body, "a=1");
	request = palm_http_start_post(url, body, 3, &error);
	CHECK(request);
	palm_http_set_origin(request, url);
	return request;
}

/* The first replies come with too little memory, and the last one with enough. */
static void short_of_memory(struct palm_http *request, const Char *redirect, long length, Boolean again)
{
	UInt32 heap = stub_heap;
	int sent = redirect ? 2 : 1;

	strcpy(big, OK);
	if (length)
		sprintf(big + strlen(big), "Content-Length: %ld\r\n", length);
	strcat(big, "\r\n");
	length = strlen(big) + 30000;
	memset(big + strlen(big), 'm', 30000);
	stub_reset();
	if (redirect)
		stub_reply(redirect, -1, END_CLEAN);
	stub_reply(big, length, END_CLEAN);
	stub_reply(big, length, END_CLEAN);
	stub_heap = stub_used + 50000;
	CHECK(finish(request) == PALM_HTTP_FAILED && stub_connections == sent);
	CHECK(palm_http_can_retry(request) == again && *palm_http_error(request));
	stub_heap = heap;
	if (again) {
		palm_http_retry(request);
		CHECK(!palm_http_can_retry(request) && finish(request) == PALM_HTTP_DONE);
		CHECK(palm_http_length(request) == 30000 && !palm_http_error(request));
		CHECK(stub_connections == sent + 1 && !strncmp(stub_sent[sent], "GET ", 4));
	}
	palm_http_close(request);
}

static void retries(void)
{
	static const Char found[] = "HTTP/1.1 302 Found\r\nLocation: /done\r\n\r\n";
	static const Char kept[] = "HTTP/1.1 307 Keep\r\nLocation: /done\r\n\r\n";
	const Char *error;
	Boolean low_memory;
	struct palm_http *request;
	UInt32 heap = stub_heap;
	int posted;

	short_of_memory(start("http://a.com/"), NULL, 30000, true);
	short_of_memory(start("http://a.com/"), NULL, 0, true);
	short_of_memory(start("http://a.com/"), found, 30000, true);
	/* A form is never sent twice, or sent again as a plain address. */
	short_of_memory(post("http://a.com/"), NULL, 30000, false);
	short_of_memory(post("http://a.com/"), NULL, 0, false);
	short_of_memory(post("http://a.com/"), kept, 30000, false);
	short_of_memory(post("http://a.com/"), found, 30000, true);

	for (posted = 0; posted < 2; ++posted) {
		request = posted ? post("https://a.com/") : start("https://a.com/");
		stub_reset();
		stub_reply(OK "\r\nx", -1, END_CLEAN);
		stub_reply(OK "\r\nx", -1, END_CLEAN);
		stub_secure_size = stub_heap;
		CHECK(finish(request) == PALM_HTTP_FAILED && !*stub_sent[0]);
		CHECK(!strcmp(palm_http_error(request), "Not enough memory for TLS."));
		CHECK(palm_http_can_retry(request) == !posted);
		stub_secure_size = 0;
		if (!posted) {
			palm_http_retry(request);
			CHECK(finish(request) == PALM_HTTP_DONE);
		}
		palm_http_close(request);
	}
	stub_heap = stub_used + 100;
	CHECK(!palm_http_start("http://a.com/", &error, &low_memory) && low_memory && *error);
	stub_heap = heap;
	/* More memory can't help these. */
	request = one("http://a.com/", OK "Content-Length: 60000\r\n\r\n", -1, END_CLEAN, PALM_HTTP_FAILED);
	CHECK(!palm_http_can_retry(request));
	palm_http_close(request);
	request = one("http://a.com/", "bad", -1, END_CLEAN, PALM_HTTP_FAILED);
	CHECK(!palm_http_can_retry(request));
	palm_http_close(request);
}

/* A long form goes out whole and once, with its length. */
static void long_posts(void)
{
	static const UInt32 sizes[] = { 0, 511, 512, 4096, 4097, 24000, PALM_POST_LIMIT };
	const Char *error, *sent;
	struct palm_http *request;
	UInt32 heap = stub_heap, i, j;
	Char header[40], *body;

	for (i = 0; i < 2 * sizeof(sizes) / sizeof(sizes[0]); ++i) {
		UInt32 size = sizes[i / 2];

		body = MemPtrNew(size + 1);
		for (j = 0; j < size; ++j)
			body[j] = 'a' + j % 23;
		body[size] = 0;
		request = palm_http_start_post(i % 2 ? "https://a.com/f" : "http://a.com/f", body, size, &error);
		CHECK(request);
		stub_reset();
		stub_reply(OK "\r\nx", -1, END_CLEAN);
		CHECK(finish(request) == PALM_HTTP_DONE && stub_connections == 1);
		sprintf(header, "\r\nContent-Length: %u\r\n", (unsigned int)size);
		CHECK(!strncmp(stub_sent[0], "POST /f ", 8) && strstr(stub_sent[0], header));
		sent = strstr(stub_sent[0], "\r\n\r\n") + 4;
		CHECK(strlen(sent) == size);
		for (j = 0; j < size; ++j)
			CHECK(sent[j] == 'a' + (int)(j % 23));
		palm_http_close(request);
		CHECK(!stub_used);
	}
	/* The body stays with the caller when the request can't start. */
	body = MemPtrNew(9000);
	stub_heap = stub_used + 100;
	CHECK(!palm_http_start_post("http://a.com/", body, 8999, &error) && *error);
	stub_heap = heap;
	CHECK(!palm_http_start_post("http://a.com/", body, PALM_POST_LIMIT + 1, &error) && *error);
	MemPtrFree(body);
	CHECK(!stub_used);
}

static const Char packed[] = "\x1f\x8b\x08\0\0\0\0\0\0\3\xcb\x48\xcd\xc9\xc9\x07\0\x86\xa6\x10\x36\5\0\0\0";
static const Char packed_empty[] = "\x1f\x8b\x08\0\0\0\0\0\0\3\3\0\0\0\0\0\0\0\0\0";

static long gzip_reply(const Char *body, long length)
{
	int start = sprintf(big, "%sContent-Encoding: gzip\r\n\r\n", OK);

	memcpy(big + start, body, length);
	return start + length;
}

static void compression(void)
{
	static const unsigned char widths[256] = { 0 };
	struct palm_page *page;
	UInt32 heap = stub_heap;
	int start;

	shows("http://z.com/", big, gzip_reply(packed, sizeof(packed) - 1), END_CLEAN, "hello", false);
	shows("http://z.com/", big, gzip_reply(packed_empty, sizeof(packed_empty) - 1), END_CLEAN, "", false);
	shows("http://z.com/", big, gzip_reply("", 0), END_CLEAN, "", false);
	shows("http://z.com/", OK "Content-Encoding: gzip\r\nContent-Length: 0\r\n\r\n", -1, END_WAIT, "", false);
	page = palm_page_render("", 0, widths, widths, 150, 1, 0, NULL);
	CHECK(page);
	palm_page_free(page);
	palm_http_close(one("http://z.com/", big, gzip_reply(packed, sizeof(packed) - 4), END_CLEAN, PALM_HTTP_FAILED));

	/* The unused part of the first buffer has to be free for the converted page. */
	stub_heap = 70000;
	start = sprintf(big, "20 text/gemini\r\n");
	memset(big + start, 'g', 9000);
	big[start + 9000] = 0;
	palm_http_close(one("gemini://z.com/", big, -1, END_CLEAN, PALM_HTTP_DONE));
	start = 0;
	while (start < 4000)
		start += sprintf(big + start, "0Item\t/item\tz.com\t70\r\n");
	palm_http_close(one("gopher://z.com/", big, -1, END_CLEAN, PALM_HTTP_DONE));
	stub_heap = heap;
}

static void closes(void)
{
	struct palm_http *request;
	const Char *error;

	shows("https://t.com/", OK "\r\nwhole", -1, END_CLEAN, "whole", false);
	CHECK(stub_aborts == 1);
	fails("http://t.com/", OK "Content-Length: 6\r\n\r\nshort", END_CLEAN, "The response ended early.");
	CHECK(stub_aborts == 1);
	shows("https://t.com/", OK "\r\nmaybe", -1, END_CUT, "maybe", true);
	shows("gemini://t.com/", "20 text/plain\r\nmaybe", -1, END_CUT, "maybe", true);
	shows("https://t.com/", OK "Content-Length: 5\r\n\r\nwhole", -1, END_CUT, "whole", false);
	fails("https://t.com/", OK "\r\n", END_CUT, "The response ended early.");
	fails("https://t.com/", OK "Content-Length: 6\r\n\r\nshort", END_CUT, "The response ended early.");
	fails("https://t.com/", OK "Transfer-Encoding: chunked\r\n\r\n5\r\nshort\r\n", END_CUT,
	      "The response ended early.");
	fails("https://t.com/", OK, END_CUT, "The TLS connection ended early.");
	palm_http_close(one("https://t.com/", big, gzip_reply(packed, sizeof(packed) - 4), END_CUT, PALM_HTTP_FAILED));

	request = start_asset("https://t.com/a.css", PALM_HTTP_STYLESHEET);
	stub_reset();
	stub_reply("HTTP/1.1 200 OK\r\nContent-Type: text/css\r\n\r\na{}", -1, END_CUT);
	CHECK(finish(request) == PALM_HTTP_FAILED);
	palm_http_close(request);

	request = one("https://t.com/f", "HTTP/1.1 200 OK\r\nContent-Type: application/x\r\n\r\ndata", -1, END_CUT,
		      PALM_HTTP_DOWNLOAD);
	CHECK(palm_http_download(request, "/f", &error));
	CHECK(finish(request) == PALM_HTTP_FAILED && !palm_http_saved(request));
	palm_http_close(request);
}

static void private_input(void)
{
	static const struct {
		const Char *to, *url;
	} moves[] = {
		{ "/next", "gemini://g.com/next" },
		{ "/next?page=2", "gemini://g.com/next?page=2" },
		{ "gemini://G.com:1965/a", "gemini://G.com:1965/a" },
		/* The server repeated the input, so it is still cleared. */
		{ "/in/?secret", "gemini://g.com/in/" },
		{ "gemini://g.com:1966/", NULL },
		{ "gemini://h.com/", NULL }
	};
	struct palm_http *request;
	Char reply[128];
	int i;

	for (i = 0; i < 6; ++i) {
		sprintf(reply, "30 %s\r\n", moves[i].to);
		request = start("gemini://g.com/in?secret");
		palm_http_private_query(request);
		stub_reset();
		stub_reply(reply, -1, END_CLEAN);
		stub_reply("20 text/plain\r\nhi", -1, END_CLEAN);
		if (moves[i].url) {
			CHECK(finish(request) == PALM_HTTP_DONE);
			CHECK(!strcmp(palm_http_url(request), moves[i].url));
			CHECK(!memmem(palm_http_url(request), PALM_URL_CAPACITY, "secret", 6));
		} else {
			CHECK(finish(request) == PALM_HTTP_FAILED && stub_connections == 1);
		}
		palm_http_close(request);
	}
}

static const Char *trust(const Char *host, UInt16 port, int print, UInt32 expiry)
{
	UInt8 identity[36];

	memset(identity, print, 32);
	identity[32] = expiry >> 24;
	identity[33] = expiry >> 16;
	identity[34] = expiry >> 8;
	identity[35] = expiry;
	return palm_gemini_authenticate(host, port, identity);
}

static void pins(void)
{
	UInt32 now = stub_seconds - 2082844800UL;
	Char host[260];
	int i;

	CHECK(palm_gemini_forget_pins());
	DmCreateDatabase(0, "", 'pEln', 'plGP', false);
	/* 0.12.2 saved the host, port and fingerprint only. */
	memset(big, 0, 290);
	strcpy(big, "old.com");
	big[256] = 1965 >> 8;
	big[257] = (Char)(1965 & 255);
	memset(big + 258, 1, 32);
	stub_add_record(big, 290);
	stub_alerts = 0;
	stub_answer = 1;
	CHECK(!trust("OLD.com", 1965, 1, now + 5));
	CHECK(!stub_alerts);
	CHECK(trust("old.com", 1965, 2, now + 5));
	CHECK(stub_alerts == 1 && stub_alert == GeminiChangedAlert);
	CHECK(!strcmp(stub_alert_text[0], "old.com:1965") && !strcmp(stub_alert_text[1], " "));
	/* Cancel kept the first one. */
	CHECK(!trust("old.com", 1965, 1, now + 5));
	stub_answer = 0;
	CHECK(!trust("old.com", 1965, 2, now - 5));
	stub_answer = 1;
	CHECK(!trust("old.com", 1965, 2, now - 5) && stub_alerts == 2);
	CHECK(trust("old.com", 1965, 1, now + 5));
	CHECK(strstr(stub_alert_text[1], "has expired"));

	for (i = 1; i < 32; ++i) {
		sprintf(host, "h%d.com", i);
		CHECK(!trust(host, 1965, i, now + 5));
	}
	CHECK(stub_alerts == 3);
	CHECK(trust("h1.com", 1965, 9, 0) && strstr(stub_alert_text[1], "not expired"));
	CHECK(trust("new.com", 1965, 7, 0) && stub_alert == GeminiFullAlert);
	CHECK(!strcmp(stub_alert_text[0], "old.com:1965") && !strcmp(stub_alert_text[1], "new.com:1965"));
	stub_answer = 0;
	CHECK(!trust("new.com", 1965, 7, 0));
	stub_answer = 1;
	i = stub_alerts;
	CHECK(!trust("new.com", 1965, 7, 0) && !trust("h1.com", 1965, 1, 0) && stub_alerts == i);
	CHECK(trust("old.com", 1965, 2, 0) && !strcmp(stub_alert_text[0], "h1.com:1965"));

	memset(host, 'a', 255);
	host[255] = 0;
	CHECK(trust(host, 65535, 1, 0));
	CHECK(palm_gemini_forget_pins());
}

static void timeouts(void)
{
	struct palm_http *request = start("http://slow.com/");
	int i;

	/* A page that keeps arriving can take more than two minutes. */
	strcpy(big, OK "\r\n");
	memset(big + strlen(big), 's', 30000);
	stub_reset();
	stub_reply(big, strlen(OK) + 2 + 30000, END_WAIT);
	for (i = 0; i < 46; ++i) {
		CHECK(palm_http_step(request) == PALM_HTTP_PENDING);
		if (i > 5)
			stub_ticks += 1500;
	}
	CHECK(palm_http_step(request) == PALM_HTTP_PENDING);
	stub_ticks += 3000;
	CHECK(palm_http_step(request) == PALM_HTTP_FAILED);
	palm_http_close(request);
}

int main(void)
{
	urls();
	headers();
	errors();
	redirects();
	cookies();
	strict_redirects();
	retries();
	long_posts();
	compression();
	closes();
	private_input();
	pins();
	timeouts();
	CHECK(!stub_used);
	puts("network: passed");
	return 0;
}
