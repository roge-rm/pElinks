#include "elinks.h"
#include "protocol/uri.h"
#include "browser_cookie.h"
#include "fake_net.h"
#include "test.h"

static struct ce_cookie_jar *jar;
static struct ce_http_request *request;
static int native;

#define PAGE "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\npage"
#define REDIRECT(status, url) "HTTP/1.1 " status " X\r\nLocation: " url "\r\nContent-Length: 0\r\n\r\n"

static enum ce_http_error load(char *url, const char *origin, const char *body, const struct fake_reply *replies)
{
	int steps;
	enum ce_http_stage stage = CE_HTTP_DNS;

	ce_http_close(request);
	fake_net_reset(replies);
	request = ce_http_start(url, &fake_tls, 0, origin, body, &jar);
	for (steps = 0; steps < 20000 && stage != CE_HTTP_COMPLETE && stage != CE_HTTP_FAILED; ++steps)
		stage = ce_http_step(request, 0);
	CHECK(steps < 20000);
	return ce_http_error(request, &native);
}

static void set_cookie(char *url, char *header)
{
	struct uri *uri = get_uri(url, 0);

	ce_cookie_receive(&jar, uri, header);
	done_uri(uri);
}

static enum ce_http_error redirect(char *from, const char *body, const char *reply)
{
	struct fake_reply replies[] = { { reply }, { PAGE } };

	return load(from, from, body, replies);
}

static void test_redirects(void)
{
	CHECK(redirect("http://a.example/", NULL, REDIRECT("302", "https://b.example/")) == CE_HTTP_OK);
	CHECK(redirect("https://a.example/", NULL, REDIRECT("302", "http://a.example/")) == CE_HTTP_INSECURE_REDIRECT);
	CHECK(redirect("http://a.example/", "x=1", REDIRECT("307", "https://a.example/n")) == CE_HTTP_OK);
	CHECK(!strncmp(fake_sent[1], "POST /n ", 8) && strstr(fake_sent[1], "\r\n\r\nx=1"));
	CHECK(redirect("http://a.example/", "x=1", REDIRECT("308", "https://A.example:443/")) == CE_HTTP_OK);
	CHECK(redirect("http://a.example/", "x=1", REDIRECT("307", "https://b.example/")) == CE_HTTP_INSECURE_REDIRECT);
	CHECK(redirect("http://a.example/", "x=1", REDIRECT("307", "https://a.example:444/")) == CE_HTTP_INSECURE_REDIRECT);
	CHECK(redirect("http://a.example:81/", "x=1", REDIRECT("307", "https://a.example/")) == CE_HTTP_INSECURE_REDIRECT);
	CHECK(redirect("https://a.example/", "x=1", REDIRECT("307", "http://a.example/")) == CE_HTTP_INSECURE_REDIRECT);
	CHECK(redirect("http://a.example/", "x=1", REDIRECT("302", "https://b.example/")) == CE_HTTP_OK);
	CHECK(!strncmp(fake_sent[1], "GET ", 4) && !strstr(fake_sent[1], "x=1"));
	CHECK(redirect("http://a.example/", NULL, REDIRECT("302", "/caf\xc3\xa9")) == CE_HTTP_OK);
	CHECK(!strncmp(fake_sent[1], "GET /caf%C3%A9 ", 15));
	CHECK(redirect("http://a.example/", NULL, "HTTP/1.1 302 X\r\nContent-Encoding: br\r\n"
		       "Location: /n\r\n\r\njunk") == CE_HTTP_OK);
}

static void test_same_site(void)
{
	static const struct fake_reply page[] = { { PAGE } };
	static const struct fake_reply upgrade[] = { { REDIRECT("301", "https://a.example/") }, { PAGE } };
	static const struct fake_reply away[] = { { REDIRECT("301", "https://a.example/") }, { PAGE } };

	set_cookie("https://a.example/", "X\r\nSet-Cookie: s=1; SameSite=Strict\r\n\r\n");
	CHECK(load("https://a.example/", NULL, NULL, page) == CE_HTTP_OK);
	CHECK(strstr(fake_sent[0], "Cookie: s=1\r\n"));
	CHECK(load("https://a.example/", "https://a.example/x", NULL, page) == CE_HTTP_OK);
	CHECK(strstr(fake_sent[0], "Cookie: s=1\r\n"));
	CHECK(load("https://a.example/", "https://www.a.example/", NULL, page) == CE_HTTP_OK);
	CHECK(!strstr(fake_sent[0], "Cookie:"));
	CHECK(load("https://a.example/", "gemini:", NULL, page) == CE_HTTP_OK);
	CHECK(!strstr(fake_sent[0], "Cookie:"));
	CHECK(load("https://a.example/", "file:///a.htm", NULL, page) == CE_HTTP_OK);
	CHECK(!strstr(fake_sent[0], "Cookie:"));
	/* A typed address often moves to HTTPS first. */
	CHECK(load("http://a.example/", NULL, NULL, upgrade) == CE_HTTP_OK);
	CHECK(strstr(fake_sent[1], "Cookie: s=1\r\n"));
	CHECK(load("http://a.example/", "http://a.example/x", NULL, upgrade) == CE_HTTP_OK);
	CHECK(!strstr(fake_sent[1], "Cookie:"));
	CHECK(load("https://b.example/", NULL, NULL, away) == CE_HTTP_OK);
	CHECK(!strstr(fake_sent[1], "Cookie:"));
}

static void cut_off(const char *reply, int length, enum ce_http_error expected, const char *body)
{
	struct fake_reply replies[] = { { reply, length, 1 } };
	const struct ce_http_response *response;

	CHECK(load("https://a.example/", NULL, NULL, replies) == expected);
	response = ce_http_response(request);
	CHECK(!expected == (response != NULL));
	if (response)
		CHECK(response->incomplete && !strcmp(response->body, body));
}

static int began;

static enum ce_http_error begin(void *context, const char *url, char *header, int status, int gzip,
				int *limit, int *stream)
{
	began = *stream = 1;
	return CE_HTTP_OK;
}

static enum ce_http_error receive(void *context, const char *data, int length) { return CE_HTTP_OK; }

static void test_cut_off(void)
{
	static const struct fake_reply whole[] = { { "HTTP/1.1 200 OK\r\n\r\npage" } };
	static const struct fake_reply part[] = { { "HTTP/1.1 200 OK\r\n\r\npage", 0, 1 } };
	static const char zipped[] = "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n"
		"\x1f\x8b\x08\0\0\0\0\0\0\x03\xcb\xc8\x04\0\xac\x2a\x93\xd8\x02\0\0\0";
	struct ce_http_body_sink sink = { NULL, begin, receive };
	enum ce_http_stage stage;

	CHECK(load("https://a.example/", NULL, NULL, whole) == CE_HTTP_OK);
	CHECK(!ce_http_response(request)->incomplete);
	cut_off("HTTP/1.1 200 OK\r\n\r\npage", 0, CE_HTTP_OK, "page");
	cut_off("HTTP/1.1 200 OK\r\n\r\n", 0, CE_HTTP_TLS_ERROR, NULL);
	cut_off("HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\npage", 0, CE_HTTP_TLS_ERROR, NULL);
	cut_off("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\npage\r\n", 0, CE_HTTP_TLS_ERROR, NULL);
	cut_off("HTTP/1.1 200 OK\r\nX: y", 0, CE_HTTP_TLS_ERROR, NULL);
	cut_off(zipped, sizeof(zipped) - 1 - 12, CE_HTTP_TLS_ERROR, NULL);

	ce_http_close(request);
	fake_net_reset(part);
	request = ce_http_start_with_sink("https://a.example/", &fake_tls, 0, NULL, NULL, 0, NULL, &jar, &sink);
	do
		stage = ce_http_step(request, 0);
	while (stage != CE_HTTP_COMPLETE && stage != CE_HTTP_FAILED);
	CHECK(began && stage == CE_HTTP_FAILED);

	ce_http_close(request);
	fake_net_reset(part);
	request = ce_http_start_stylesheet("https://a.example/", &fake_tls, 0);
	do
		stage = ce_http_step(request, 0);
	while (stage != CE_HTTP_COMPLETE && stage != CE_HTTP_FAILED);
	CHECK(stage == CE_HTTP_FAILED);
}

/* Time spent in a dialog doesn't time out any stage. */
static void test_resumed(void)
{
	static const struct fake_reply reply[] = { { PAGE } };
	enum ce_http_stage target, stage;
	int resumed;

	for (target = CE_HTTP_DNS; target <= CE_HTTP_RECEIVE; ++target) {
		for (resumed = 0; resumed < 2; ++resumed) {
			ce_http_close(request);
			fake_net_reset(reply);
			fake_stalled = target;
			fake_read_size = 1;
			request = ce_http_start("https://a.example/", &fake_tls, 0, NULL, NULL, &jar);
			do
				stage = ce_http_step(request, 0);
			while (stage < target);
			CHECK(stage == target);
			if (resumed)
				ce_http_resumed(request, 60000);
			CHECK((ce_http_step(request, 60001) == CE_HTTP_FAILED) == !resumed);
		}
	}
}

int main(void)
{
	test_redirects();
	test_same_site();
	test_cut_off();
	test_resumed();
	ce_http_close(request);
	ce_http_disconnect_idle();
	ce_cookie_free(jar);
	return PASSED();
}
