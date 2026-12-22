#include "test.h"
#include "../cookie.h"

#define NOW 3900000000UL

static Char header[8192];

static void receive(const Char *host, const Char *path, int secure, const Char *value)
{
	palm_cookie_receive(host, strlen(host), path, strlen(path), secure, value, NOW);
}

static const Char *sent(const Char *host, const Char *path, int secure, int same_origin)
{
	palm_cookie_header(header, sizeof(header), host, strlen(host), path, strlen(path), secure,
			   same_origin, 0, NOW);
	return header;
}

static void domains(void)
{
	receive("www.example.com", "/", 1, "a=1; Domain=example.com");
	receive("www.example.com", "/", 1, "b=2; Domain=.example.com");
	receive("www.example.com", "/", 1, "c=3; Domain=");
	receive("www.example.com", "/", 1, "d=4; Domain=WWW.EXAMPLE.COM");
	receive("www.example.com", "/", 1, "e=5; Domain=other.com");
	receive("www.example.com", "/", 1, "f=6; Domain=ample.com");
	receive("www.example.com", "/", 1, "g=7; Domain=a.www.example.com");
	receive("10.0.0.1", "/", 1, "h=8; Domain=0.0.1");
	CHECK(!strcmp(sent("www.example.com", "/", 1, 1), "Cookie: a=1; b=2; c=3; d=4\r\n"));
	CHECK(!*sent("example.com", "/", 1, 1));
	CHECK(!*sent("mail.example.com", "/", 1, 1));
	CHECK(!*sent("a.www.example.com", "/", 1, 1));
	CHECK(!*sent("10.0.0.1", "/", 1, 1));
	palm_cookie_close();
	receive("www.example.com", "/", 1, "__Host-a=1; Secure; Path=/; Domain=example.com");
	receive("www.example.com", "/", 1, "__Host-b=1; Secure; Path=/; Domain=");
	receive("www.example.com", "/", 1, "__Host-c=1; Secure; Path=/");
	receive("www.example.com", "/", 1, "__Host-d=1; Path=/");
	CHECK(!strcmp(sent("www.example.com", "/", 1, 1), "Cookie: __Host-c=1\r\n"));
	palm_cookie_close();
}

static void policy(void)
{
	receive("a.com", "/", 1, "s=1; Secure");
	receive("a.com", "/", 1, "t=1; SameSite=Strict");
	receive("a.com", "/", 0, "u=1; Secure");
	CHECK(!strcmp(sent("a.com", "/", 0, 1), "Cookie: t=1\r\n"));
	CHECK(!strcmp(sent("a.com", "/", 1, 0), "Cookie: s=1\r\n"));
	palm_cookie_close();
}

static void add(const Char *host, const Char *name, int size)
{
	Char text[2048];

	sprintf(text, "%s=", name);
	memset(text + strlen(name) + 1, 'x', size);
	strcpy(text + strlen(name) + 1 + size, "; Max-Age=1000");
	receive(host, "/", 1, text);
}

static void sizes(void)
{
	Char name[16];
	int i;

	add("a.com", "big", 1024);
	add("a.com", "huge", 1025);
	CHECK(strlen(sent("a.com", "/", 1, 1)) == strlen("Cookie: big=\r\n") + 1024);
	palm_cookie_close();

	/* A busy site loses its own cookies before anyone else's. */
	add("quiet.com", "keep", 1);
	for (i = 0; i < 40; ++i) {
		sprintf(name, "n%d", i);
		add("busy.com", name, 1);
	}
	CHECK(!strcmp(sent("quiet.com", "/", 1, 1), "Cookie: keep=x\r\n"));
	sent("busy.com", "/", 1, 1);
	CHECK(!strstr(header, "n16=") && strstr(header, "n17=") && strstr(header, "n39="));
	for (i = 0; i < 12; ++i) {
		sprintf(name, "b%d", i);
		add("busy.com", name, 1000);
	}
	CHECK(!strcmp(sent("quiet.com", "/", 1, 1), "Cookie: keep=x\r\n"));
	sent("busy.com", "/", 1, 1);
	CHECK(!strstr(header, "n39=") && strstr(header, "b11=") && strlen(header) > 6000);
	palm_cookie_save(1, 3, NOW);
	palm_cookie_close();
	palm_cookie_load(1, 3, NOW);
	CHECK(!strcmp(sent("quiet.com", "/", 1, 1), "Cookie: keep=x\r\n"));
	CHECK(strlen(sent("busy.com", "/", 1, 1)) > 6000);
	palm_cookie_close();

	/* With nothing of its own to drop, a new site takes the oldest place. */
	add("first.com", "a", 1);
	for (i = 0; i < 23; ++i)
		add("second.com", (sprintf(name, "c%d", i), name), 1);
	add("third.com", "z", 1);
	CHECK(!*sent("first.com", "/", 1, 1));
	CHECK(*sent("third.com", "/", 1, 1));
	palm_cookie_close();
}

static void saved_format(void)
{
	/* Two cookies as 0.12.2 saved them. */
	static const Char saved[] =
		"\xf0\x00\x00\x00\x05" "a.com\0/\0one\0" "1\0"
		"\xf0\x00\x00\x00\x00" "b.com\0/x\0two\0" "2";

	PrefSetAppPreferences(1, 3, 1, saved, sizeof(saved), true);
	palm_cookie_load(1, 3, NOW);
	CHECK(!strcmp(sent("a.com", "/", 1, 1), "Cookie: one=1\r\n"));
	CHECK(!*sent("a.com", "/", 0, 1));
	CHECK(!*sent("a.com", "/", 1, 0));
	CHECK(!strcmp(sent("b.com", "/x/y", 0, 1), "Cookie: two=2\r\n"));
	palm_cookie_close();
}

int main(void)
{
	domains();
	policy();
	sizes();
	saved_format();
	puts("cookies: passed");
	return 0;
}
