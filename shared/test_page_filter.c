#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "page_filter.h"

static int collect(void *context, const char *data, unsigned int n)
{
	char *dest = context;
	if (!dest)
		return 0;
	memcpy(dest + strlen(dest), data, n);
	return 1;
}

static void check(const char *html, const char *expected)
{
	unsigned int split;
	for (split = 0; split <= strlen(html); ++split) {
		struct page_filter filter = {0};
		char result[1024] = {0};
		assert(page_filter_feed(&filter, html, split, collect, result));
		assert(page_filter_feed(&filter, html + split, strlen(html) - split, collect, result));
		assert(page_filter_finish(&filter, collect, result));
		if (strcmp(result, expected)) fprintf(stderr, "%s != %s\n", result, expected);
		assert(!strcmp(result, expected));
	}
}

int main(void)
{
	struct page_filter filter = {0};
	char buffer[1024];
	char result[1024] = {0};
	unsigned int i;

	check("A<!-- > --><SCRIPT x='>'>if (a<b) '</scripted>';</ScRipt >B<style>html{}</style>C", "ABC");
	check("<h2 data-mw='big' id=X>Title</h2><A href = \"/Foo?a=1&b=2\" class=x>Foo</a>",
	      "<h2 id=X>Title</h2><a href=\"/Foo?a=1&b=2\">Foo</a>");
	check("<form action=/a><input disabled name=x value='Hi > there'>"
	      "<textarea>  <style>\n</textarea ></form>",
	      "<form action=/a><input disabled name=x value='Hi > there'>"
	      "<textarea>  <style>\n</textarea ></form>");
	check("<title>Test</title>a  b < 1<pre>c  d\ne</pre><img src=a alt=b>",
	      "<title>Test</title>a b < 1<pre>c  d\ne</pre><img src=a alt=b>");
	memset(buffer, 'a', sizeof(buffer));
	assert(page_filter_feed(&filter, "<p data-x='", 11, collect, result));
	for (i = 0; i < 128; ++i)
		assert(page_filter_feed(&filter, buffer, sizeof(buffer), collect, result));
	assert(page_filter_feed(&filter, "'>ok", 4, collect, result));
	assert(page_filter_finish(&filter, collect, result));
	assert(!strcmp(result, "<p>ok"));
	memset(&filter, 0, sizeof(filter));
	assert(!page_filter_feed(&filter, buffer, sizeof(buffer), collect, 0));
	return 0;
}
