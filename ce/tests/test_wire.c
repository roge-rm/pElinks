#include "elinks.h"
#include "http_wire.h"
#include "test.h"

static struct ce_http_wire wire;

/* Every split of the input has to give the same result. */
static enum ce_http_error run(const char *text, int size)
{
	int length = strlen(text), offset;
	enum ce_http_error error = CE_HTTP_OK;

	ce_http_wire_close(&wire);
	CHECK(ce_http_wire_start(&wire, 1000));
	for (offset = 0; offset < length && !error && !wire.done; offset += size)
		error = ce_http_wire_read(&wire, text + offset, length - offset < size ? length - offset : size);
	return error ? error : ce_http_wire_end(&wire);
}

static void good(const char *text, const char *body, int reusable)
{
	int size;

	for (size = 1; size < 100; size += 7) {
		CHECK(run(text, size) == CE_HTTP_OK);
		CHECK(ce_http_wire_decode(&wire) == CE_HTTP_OK);
		CHECK(wire.body.length == (int)strlen(body) && !strcmp(wire.body.source, body));
		CHECK(wire.reusable == reusable);
	}
}

static void bad(const char *text, enum ce_http_error expected)
{
	CHECK(run(text, 1) == expected);
	CHECK(run(text, 1000) == expected);
}

#define OK "HTTP/1.1 200 OK\r\n"

static void compressed_page(void)
{
	static const char header[] = OK "Content-Type: text/html\r\nContent-Encoding: gzip\r\n\r\n";
	static const char data[] = "\x1f\x8b\x08\x00\x00\x00\x00\x00\x02\xff\xb3\x29\xb0\xf3\x48\xcd\xc9\xc9\xb7\xd1\x2f\xb0\x03\x00\xe7\x79\x5f\x50\x0c\x00\x00\x00";
	int i;

	ce_http_wire_close(&wire);
	CHECK(ce_http_wire_start(&wire, CE_HTTP_MAX_BODY));
	CHECK(!ce_http_wire_read(&wire, header, sizeof(header) - 1));
	for (i = 0; i < sizeof(data) - 1; ++i)
		CHECK(!ce_http_wire_read(&wire, data + i, 1));
	CHECK(!ce_http_wire_end(&wire) && !ce_http_wire_decode(&wire));
	CHECK(!strcmp(wire.body.source, "<p>Hello</p>"));
}

static void large_page(void)
{
	static const char header[] = OK "Content-Type: text/html; charset=UTF-8\r\n\r\n";
	static const char text[] = "<p>one two three four five</p>";
	char block[4096], *part;
	int i, length, total = 0;

	ce_http_wire_close(&wire);
	CHECK(ce_http_wire_start(&wire, CE_HTTP_MAX_BODY));
	CHECK(!ce_http_wire_read(&wire, header, sizeof(header) - 1));
	CHECK(!ce_http_wire_read(&wire, "<script>", 8));
	memset(block, 'x', sizeof(block));
	for (i = 0; i < 140; ++i)
		CHECK(!ce_http_wire_read(&wire, block, sizeof(block)));
	CHECK(!ce_http_wire_read(&wire, "</script>", 9));
	for (i = 0; i < 5000; ++i)
		CHECK(!ce_http_wire_read(&wire, text, sizeof(text) - 1));
	CHECK(!ce_http_wire_end(&wire) && !ce_http_wire_decode(&wire));
	CHECK(wire.part_count == 10);
	for (i = 0; i < wire.part_count; ++i) {
		int j;
		part = ce_http_wire_part(&wire, i, &length);
		CHECK(part && length && !part[length]);
		if (!i)
			CHECK(!strcmp(part, wire.body.source));
		for (j = 0; j < length; ++j)
			CHECK(part[j] == text[total++ % (sizeof(text) - 1)]);
		free(part);
	}
	CHECK(total == 5000 * (sizeof(text) - 1));
}

int main(void)
{
	good(OK "Content-Length: 5\r\n\r\nhello", "hello", 1);
	good(OK "Content-Length: 5\r\nContent-Length: 5\r\n\r\nhello", "hello", 1);
	good(OK "Content-Length: 5, 5\r\n\r\nhello", "hello", 1);
	bad(OK "Content-Length: 5\r\nContent-Length: 6\r\n\r\nhello!", CE_HTTP_BAD_RESPONSE);
	bad(OK "Content-Length: 5, 6\r\n\r\nhello!", CE_HTTP_BAD_RESPONSE);
	bad(OK "Content-Length: 5,\r\n\r\nhello", CE_HTTP_BAD_RESPONSE);
	bad(OK "Content-Length: -5\r\n\r\nhello", CE_HTTP_BAD_RESPONSE);
	bad(OK "Content-Length: 5 5\r\n\r\nhello", CE_HTTP_BAD_RESPONSE);
	bad(OK "Content-Length: 99999999999\r\n\r\nhello", CE_HTTP_TOO_LARGE);
	bad(OK "Content-Length: 1001\r\n\r\nhello", CE_HTTP_TOO_LARGE);
	bad(OK "Content-Length: 6\r\n\r\nhello", CE_HTTP_BAD_RESPONSE);

	good("HTTP/1.1 200 OK\nContent-Length: 5\n\nhello", "hello", 1);
	good("HTTP/1.1 200\n\nhello", "hello", 0);
	good("HTTP/1.1 200 OK\nX: y\r\n\nhello", "hello", 0);
	good("HTTP/1.1 100 Continue\n\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nhi", "hi", 1);

#define CHUNKED OK "Transfer-Encoding: chunked\r\n"
	good(CHUNKED "\r\n5\r\nhello\r\n0\r\n\r\n", "hello", 1);
	good(CHUNKED "\r\n5  \r\nhello\r\n1\t;x=y\r\n!\r\n0 \r\nTrailer: x\r\n\r\n", "hello!", 1);
	good(CHUNKED "Content-Length: 3\r\n\r\n5\r\nhello\r\n0\r\n\r\n", "hello", 0);
	good(CHUNKED "Content-Length: 5000\r\n\r\n5\r\nhello\r\n0\r\n\r\n", "hello", 0);
	good(CHUNKED "Content-Length: junk\r\n\r\n5\r\nhello\r\n0\r\n\r\n", "hello", 0);
	bad(CHUNKED "\r\n5 5\r\nhello\r\n0\r\n\r\n", CE_HTTP_BAD_RESPONSE);
	bad(CHUNKED "\r\n \r\nhello\r\n0\r\n\r\n", CE_HTTP_BAD_RESPONSE);
	bad(CHUNKED "\r\n5\r\nhello\r\n", CE_HTTP_BAD_RESPONSE);
	bad(CHUNKED "\r\n5\r\nhello\r\n0\r\n", CE_HTTP_BAD_RESPONSE);
	bad(CHUNKED "\r\nfff\r\nhello", CE_HTTP_TOO_LARGE);
	bad(OK "Transfer-Encoding: gzip\r\n\r\nx", CE_HTTP_UNSUPPORTED_ENCODING);

	good(OK "Content-Encoding: gzip\r\nContent-Length: 0\r\n\r\n", "", 1);
	good(CHUNKED "Content-Encoding: gzip\r\n\r\n0\r\n\r\n", "", 1);
	bad(OK "Content-Encoding: br\r\nContent-Length: 1\r\n\r\nx", CE_HTTP_UNSUPPORTED_ENCODING);
	good("HTTP/1.1 302 X\r\nLocation: /\r\nContent-Encoding: br\r\nContent-Length: 1\r\n\r\nx", "x", 1);
	bad("HTTP/1.1 302 X\r\nContent-Encoding: br\r\nContent-Length: 1\r\n\r\nx", CE_HTTP_UNSUPPORTED_ENCODING);
	{
		/* gzip of no data, and the same one cut short. */
		static const char empty[] = "\x1f\x8b\x08\0\0\0\0\0\0\x03\x03\0\0\0\0\0\0\0\0\0";

		CHECK(run(OK "Content-Encoding: gzip\r\n\r\n", 1000) == CE_HTTP_OK);
		wire.done = 0;
		CHECK(ce_http_wire_read(&wire, empty, 20) == CE_HTTP_OK);
		CHECK(ce_http_wire_decode(&wire) == CE_HTTP_OK && !wire.body.length);
		CHECK(run(OK "Content-Encoding: gzip\r\n\r\n", 1000) == CE_HTTP_OK);
		wire.done = 0;
		CHECK(ce_http_wire_read(&wire, empty, 12) == CE_HTTP_OK);
		CHECK(ce_http_wire_decode(&wire) == CE_HTTP_BAD_RESPONSE);
	}
	compressed_page();
	large_page();
	ce_http_wire_close(&wire);
	return PASSED();
}
