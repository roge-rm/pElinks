#include <windows.h>

#include "elinks.h"
#include "alternate.h"
#include "browser_state.h"
#include "gemini_pins.h"
#include "fake_net.h"
#include "test.h"

static struct ce_alternate_request *request;

static enum ce_http_stage load(char *url, const struct fake_reply *replies)
{
	enum ce_http_stage stage;

	ce_alternate_close(request);
	fake_net_reset(replies);
	request = ce_alternate_start(url, &fake_tls, 0);
	do
		stage = ce_alternate_step(request, 0);
	while (stage < CE_HTTP_COMPLETE);
	return stage;
}

static void test_pages(void)
{
	static const struct fake_reply quoted[] = { { "20 text/gemini; charset=\"utf-8\"\r\nhi" } };
	static const struct fake_reply cut[] = { { "20 text/gemini\r\nhi", 0, 1 } };
	static const struct fake_reply cut_file[] = { { "20 image/png\r\nhi", 0, 1 } };
	static const struct fake_reply cut_early[] = { { "20 text/gem", 0, 1 } };
	static const struct fake_reply untrusted[] = { { "", 0, 0, -7 }, { "20 text/plain\r\nhi" } };
	enum ce_http_stage stage;

	CHECK(load("gemini://a.example/", quoted) == CE_HTTP_COMPLETE);
	CHECK(!ce_alternate_response(request)->incomplete);
	CHECK(load("gemini://a.example/", cut) == CE_HTTP_COMPLETE);
	CHECK(ce_alternate_response(request)->incomplete);
	CHECK(load("gemini://a.example/", cut_file) == CE_HTTP_FAILED);
	CHECK(load("gemini://a.example/", cut_early) == CE_HTTP_FAILED);
	CHECK(load("gemini://a.example/p?q", untrusted) == CE_HTTP_FAILED);
	ce_alternate_retry(request, 0);
	do
		stage = ce_alternate_step(request, 0);
	while (stage < CE_HTTP_COMPLETE);
	CHECK(stage == CE_HTTP_COMPLETE && ce_alternate_error(request, NULL) == CE_HTTP_OK);
	CHECK(!strcmp(fake_sent[1], "gemini://a.example/p?q\r\n"));
}

static enum ce_pin_status check(const char *host, int certificate)
{
	unsigned char fingerprint[32];

	memset(fingerprint, certificate, sizeof(fingerprint));
	return ce_pin_check(host, 1965, 1000, 2000 + certificate, fingerprint);
}

static void test_pins(void)
{
	const WCHAR *slots[] = {
		L"\\My Documents\\pElinks\\gemini.0", L"\\My Documents\\pElinks\\gemini.1"
	};
	char host[20];
	int i;

	fake_reset();
	CHECK(!ce_pin_accept());
	CHECK(check("a", 1) == CE_PIN_OK && check("a", 1) == CE_PIN_OK && !ce_pin_offered());
	CHECK(check("a", 2) == CE_PIN_CHANGED && !strcmp(ce_pin_offered()->host, "a"));
	CHECK(!ce_pin_offered()->old_expired);
	ce_pin_decline();
	CHECK(!ce_pin_offered() && !ce_pin_accept());
	CHECK(check("a", 1) == CE_PIN_OK);
	CHECK(check("a", 2) == CE_PIN_CHANGED);
	CHECK(ce_pin_accept());
	CHECK(check("a", 2) == CE_PIN_OK && check("a", 1) == CE_PIN_CHANGED);

	/* A failed save changes nothing and leaves the pins usable. */
	CHECK(check("a", 3) == CE_PIN_CHANGED);
	fake_disk_space = 20;
	CHECK(!ce_pin_accept());
	fake_disk_space = 0;
	CHECK(check("b", 1) == CE_PIN_STORE_FAILED);
	fake_disk_space = -1;
	CHECK(check("a", 2) == CE_PIN_OK && check("b", 1) == CE_PIN_OK);

	for (i = 0; i < 30; ++i) {
		sprintf(host, "h%d", i);
		CHECK(check(host, 1) == CE_PIN_OK);
	}
	CHECK(check("new", 1) == CE_PIN_FULL && !strcmp(ce_pin_offered()->old_host, "a"));
	CHECK(check("b", 1) == CE_PIN_OK && !ce_pin_accept());
	CHECK(check("new", 1) == CE_PIN_FULL && ce_pin_accept());
	CHECK(check("new", 1) == CE_PIN_OK && check("b", 1) == CE_PIN_OK && check("a", 2) == CE_PIN_FULL);

	/* A damaged file stops everything until the user agrees to the good copy. */
	for (i = 0; i < 2; ++i) {
		struct fake_file *file = fake_find(slots[i]);

		CHECK(file);
		file->data[200] ^= 1;
		CHECK(check("h9", 1) == CE_PIN_DAMAGED && !ce_pin_offered()->all_lost);
		CHECK(check("h9", 2) == CE_PIN_DAMAGED);
		ce_pin_decline();
		CHECK(fake_find(slots[i]) && check("h9", 1) == CE_PIN_DAMAGED);
		CHECK(ce_pin_accept());
		CHECK(!fake_find(slots[i]) && fake_find(slots[!i]));
		CHECK(check("h9", 1) == CE_PIN_OK && check("h9", 2) == CE_PIN_CHANGED);
		/* Fill the empty slot again. */
		CHECK(check("h8", 5 + i) == CE_PIN_CHANGED && ce_pin_accept());
	}
	fake_find(slots[0])->size = 5;
	fake_find(slots[1])->size = 0;
	CHECK(check("b", 1) == CE_PIN_DAMAGED && ce_pin_offered()->all_lost);
	CHECK(ce_pin_accept() && check("b", 5) == CE_PIN_OK);
}

/* Time spent in a dialog doesn't time out any stage. */
static void test_resumed(void)
{
	static const struct fake_reply reply[] = { { "20 text/plain\r\nhi" } };
	enum ce_http_stage target, stage;
	int resumed;

	for (target = CE_HTTP_DNS; target <= CE_HTTP_RECEIVE; ++target) {
		for (resumed = 0; resumed < 2; ++resumed) {
			ce_alternate_close(request);
			fake_net_reset(reply);
			fake_stalled = target;
			fake_read_size = 1;
			request = ce_alternate_start("gemini://a.example/", &fake_tls, 0);
			do
				stage = ce_alternate_step(request, 0);
			while (stage < target);
			CHECK(stage == target);
			if (resumed)
				ce_alternate_resumed(request, 60000);
			CHECK((ce_alternate_step(request, 60001) == CE_HTTP_FAILED) == !resumed);
		}
	}
}

int main(void)
{
	test_pages();
	test_resumed();
	ce_alternate_close(request);
	test_pins();
	return PASSED();
}
