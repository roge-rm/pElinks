#include <time.h>
#include <windows.h>

#include "elinks.h"
#include "protocol/uri.h"
#include "browser_cookie.h"
#include "browser_state.h"
#include "test.h"

static struct ce_cookie_jar *jar;

static void set(char *url, const char *cookie)
{
	struct uri *uri = get_uri(url, 0);
	char *header = malloc(strlen(cookie) + 64);

	sprintf(header, "HTTP/1.1 200 OK\r\nSet-Cookie: %s\r\n\r\n", cookie);
	ce_cookie_receive(&jar, uri, header);
	free(header);
	done_uri(uri);
}

static char *sent(char *url, int same_origin, int post)
{
	static char result[65536];
	struct uri *uri = get_uri(url, 0);
	struct string line;

	init_string(&line);
	CHECK(ce_cookie_add_header(jar, uri, &line, same_origin, post));
	strcpy(result, line.source);
	done_string(&line);
	done_uri(uri);
	return result;
}

static void expect(char *url, const char *cookies)
{
	char line[1024] = "";

	if (*cookies)
		sprintf(line, "Cookie: %s\r\n", cookies);
	CHECK(!strcmp(sent(url, 1, 0), line));
}

static void clear(void)
{
	ce_cookie_free(jar);
	jar = NULL;
}

/* As saved by 0.12.2. */
struct old_file {
	struct {
		char host[254], path[128], name[64], value[384];
		time_t expires;
		int secure, policy;
	} cookies[20];
	int count;
};

static void test_domains(void)
{
	set("https://www.example.com/", "a=1; Domain=example.com");
	set("https://www.example.com/", "b=2; Domain=.www.example.com");
	set("https://www.example.com/", "c=3; Domain=");
	set("https://www.example.com/", "d=4; Domain=ample.com");
	set("https://www.example.com/", "e=5; Domain=other.com");
	set("https://www.example.com/", "f=6; Domain=x.www.example.com");
	set("https://www.example.com/", "g=7; Domain=.");
	expect("https://www.example.com/", "a=1; b=2; c=3; g=7");
	expect("https://example.com/", "");
	expect("https://x.www.example.com/", "");
	expect("https://mail.example.com/", "");
	set("http://10.0.0.1/", "a=1; Domain=0.0.1");
	expect("http://10.0.0.1/", "");
	clear();
	set("https://a.example/", "__Host-a=1; Secure; Path=/; Domain=a.example");
	set("https://a.example/", "__Host-b=1; Secure; Path=/; Domain=example");
	set("https://a.example/", "__Host-c=1; Secure");
	set("https://a.example/", "__Host-d=1; Secure; Path=/");
	set("https://a.example/", "__Secure-e=1");
	expect("https://a.example/", "__Host-d=1");
	expect("http://a.example/", "");
	clear();
}

static void test_values(void)
{
	char text[5000];
	int i;

	set("http://a.example/", "a=one two, three");
	set("http://a.example/", "b=\"quoted\"");
	expect("http://a.example/", "a=one two, three; b=\"quoted\"");
	/* A refused value still removes the old cookie. */
	set("http://a.example/", "b=bad\"value");
	expect("http://a.example/", "a=one two, three");
	memset(text, 'x', sizeof(text));
	memcpy(text, "a=", 2);
	text[2 + 4096] = 0;
	set("http://a.example/", text);
	CHECK(strlen(sent("http://a.example/", 1, 0)) == 8 + 2 + 4096 + 2);
	text[2 + 4096] = 'x';
	text[2 + 4097] = 0;
	set("http://a.example/", text);
	expect("http://a.example/", "");
	/* An insecure reply cannot remove or replace a Secure cookie. */
	set("https://a.example/", "s=1; Secure");
	set("http://a.example/", "s=2");
	text[0] = 's';
	set("http://a.example/", text);
	set("http://a.example/", "s=; Max-Age=0");
	expect("https://a.example/", "s=1");
	clear();

	for (i = 0; i < 40; ++i) {
		sprintf(text, "n%d=v", i);
		set("http://a.example/", text);
		if (!i)
			set("http://b.example/", "other=1");
	}
	CHECK(!strncmp(sent("http://a.example/", 1, 0), "Cookie: n16=v; n17=v;", 21));
	expect("http://b.example/", "other=1");
	clear();
	/* One host stays under a server's header limit. */
	memset(text, 'x', sizeof(text));
	text[1] = '=';
	text[2002] = 0;
	for (i = 0; i < 10; ++i) {
		text[0] = 'a' + i;
		set("http://a.example/", text);
		CHECK(strlen(sent("http://a.example/", 1, 0)) < 8192);
	}
	CHECK(strstr(sent("http://a.example/", 1, 0), "j=x"));
	/* The jar as a whole drops the oldest. */
	for (i = 0; i < 40; ++i) {
		char url[40];

		sprintf(url, "http://h%d.example/", i);
		set(url, text);
	}
	CHECK(!*sent("http://a.example/", 1, 0) && !*sent("http://h20.example/", 1, 0));
	CHECK(*sent("http://h30.example/", 1, 0) && *sent("http://h39.example/", 1, 0));
	clear();
}

static void test_policy(void)
{
	set("https://a.example/", "s=1; SameSite=Strict");
	set("https://a.example/", "l=1");
	set("https://a.example/", "n=1; SameSite=None; Secure");
	set("https://a.example/", "bad=1; SameSite=None");
	CHECK(!strcmp(sent("https://a.example/", 0, 0), "Cookie: l=1; n=1\r\n"));
	CHECK(!strcmp(sent("https://a.example/", 0, 1), "Cookie: n=1\r\n"));
	expect("https://a.example/", "s=1; l=1; n=1");
	clear();
}

static void test_saved(void)
{
	static struct old_file old;
	char text[4200];

	fake_reset();
	old.count = 3;
	strcpy(old.cookies[0].host, "a.example");
	strcpy(old.cookies[0].path, "/");
	strcpy(old.cookies[0].name, "old");
	strcpy(old.cookies[0].value, "value");
	old.cookies[0].expires = time(NULL) + 1000;
	old.cookies[1] = old.cookies[0];
	strcpy(old.cookies[1].name, "secure");
	old.cookies[1].secure = 1;
	old.cookies[2] = old.cookies[0];
	strcpy(old.cookies[2].name, "gone");
	old.cookies[2].expires = 1;
	CHECK(ce_state_write(CE_STATE_COOKIES, &old, sizeof(old)));
	jar = ce_cookie_load();
	CHECK(jar);
	expect("https://a.example/", "old=value; secure=value");
	expect("http://a.example/", "old=value");

	memset(text, 'y', sizeof(text));
	memcpy(text, "big=", 4);
	strcpy(text + 4 + 4000, "; Max-Age=1000; Path=/p; SameSite=Strict; Secure");
	set("https://b.example/", text);
	set("https://b.example/", "session=1");
	CHECK(ce_cookie_save(jar, 0));
	clear();
	jar = ce_cookie_load();
	CHECK(jar);
	expect("https://a.example/", "old=value; secure=value");
	expect("https://b.example/", "");
	CHECK(strlen(sent("https://b.example/p/x", 1, 0)) == 8 + 4 + 4000 + 2);
	CHECK(!*sent("https://b.example/p", 0, 0) && !*sent("http://b.example/p", 1, 0));

	/* A failed save keeps the last good copy. */
	set("https://a.example/", "old=new; Max-Age=1000");
	fake_disk_space = 100;
	CHECK(!ce_cookie_save(jar, 0));
	fake_disk_space = -1;
	clear();
	jar = ce_cookie_load();
	CHECK(jar);
	expect("https://a.example/", "old=value; secure=value");
	clear();

	/* Damaged records that pass the checksum are ignored. */
	CHECK(ce_state_write(CE_STATE_COOKIES, "\001PC2\xff\xff\xff\x7f\0a.example\0/\0n", 22));
	jar = ce_cookie_load();
	CHECK(jar);
	expect("https://a.example/", "");
	clear();
}

int main(void)
{
	test_domains();
	test_values();
	test_policy();
	test_saved();
	return PASSED();
}
