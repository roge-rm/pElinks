#include "elinks.h"
#include "protocol/header.h"
#include "util/memory.h"
#include "test.h"

static void header(char *head, const char *name, const char *expected)
{
	char *value = parse_header(head, name, NULL);

	CHECK(expected ? value && !strcmp(value, expected) : !value);
	mem_free_if(value);
}

static void param(char *text, const char *name, int disposition, const char *expected)
{
	char *value;
	enum parse_header_param status = parse_header_param(text, name, &value, disposition);

	CHECK(status == (expected ? HEADER_PARAM_FOUND : HEADER_PARAM_NOT_FOUND));
	CHECK(expected ? value && !strcmp(value, expected) : !value);
	mem_free_if(value);
	CHECK(parse_header_param(text, name, NULL, disposition) == status);
}

static void filename(char *text, const char *expected)
{
	char *value = parse_header_filename(text);

	CHECK(expected ? value && !strcmp(value, expected) : !value);
	mem_free_if(value);
}

int main(void)
{
	header("HTTP/1.1 302 X\r\nLocation: /caf\xc3\xa9/\xff\r\n\r\n", "Location", "/caf\xc3\xa9/\xff");
	header("HTTP/1.1 200 X\r\nServer: a\x01z\r\nX: y\r\n\r\n", "Server", NULL);
	header("HTTP/1.1 200 X\nServer: a\nX: y\n\n", "X", "y");
	header("HTTP/1.1 200 X\r\nX-Long: a\r\n\r\n", "X", NULL);

	param("text/html; charset=utf-8", "charset", 0, "utf-8");
	param("text/html; charset=\"utf-8\"", "charset", 0, "utf-8");
	param("text/html;charset = \"utf-8\" ; x=y", "charset", 0, "utf-8");
	param("text/html; charset=\"utf-8", "charset", 0, "utf-8");
	param("text/html; charset='utf-8'", "charset", 0, "utf-8");
	param("text/html; charset=\"\"", "charset", 0, "");
	param("text/html; x=\"; charset=bad\"; charset=good", "charset", 0, "good");
	param("text/html; x=\"open; charset=good", "charset", 0, "good");
	param("text/html; charsets=no", "charset", 0, NULL);
	param("text/html; charset", "charset", 0, "");
	param("charset=first", "charset", 0, NULL);
	param("0; URL='http://a/b'", "URL", 0, "http://a/b");
	param("a=b; secure; path=/x", "secure", 0, "");
	param("a=b; secure; path=/x", "path", 0, "/x");
	param("attachment; filename=\"a;b \\\"c\\\" \\\\d.txt\"", "filename", 1, "a;b \"c\" \\d.txt");
	param("attachment; filename=\"C:\\dir\\x.txt\"", "filename", 1, "C:\\dir\\x.txt");
	param("attachment; filename=caf\xc3\xa9.txt", "filename", 1, "caf\xc3\xa9.txt");
	param("attachment; filename*=UTF-8''x", "filename", 1, NULL);
	param("filename=x", "filename", 1, "x");

	filename("attachment; filename*=UTF-8''na%C3%AFve%20file.txt; filename=plain.txt", "na\xc3\xafve file.txt");
	filename("attachment; filename=plain.txt; filename*=utf-8'en'%e2%82%ac.txt", "\xe2\x82\xac.txt");
	filename("attachment; filename*=ISO-8859-1''%E9.txt", "\xc3\xa9.txt");
	/* Unusable extended names fall back to the plain one. */
	filename("attachment; filename*=UTF-8''%C3; filename=a", "a");
	filename("attachment; filename*=UTF-8''%C3%28; filename=a", "a");
	filename("attachment; filename*=UTF-8''%00x; filename=a", "a");
	filename("attachment; filename*=UTF-8''%4; filename=a", "a");
	filename("attachment; filename*=UTF-8''%; filename=a", "a");
	filename("attachment; filename*=UTF-8'; filename=a", "a");
	filename("attachment; filename*=UTF-8''; filename=a", "a");
	filename("attachment; filename*=Big5''x; filename=a", "a");
	filename("attachment", NULL);
	return PASSED();
}
