#include "elinks.h"

#include "document/forms.h"
#include "util/string.h"

#include "browser_form.h"
#include "document.h"
#include "test.h"

static const char *upload_data = "file";

int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length)
{
	if (strlen(upload_data) > limit)
		return -2;
	*data = stracpy(upload_data);
	*length = strlen(upload_data);
	return 1;
}

static struct ce_page *render(const char *html)
{
	char url[] = "http://a.example/dir/page";
	char *source = stracpy(html);
	struct ce_page *page = ce_render_page(url, NULL, source, strlen(source), 60, 20, 0, 0, NULL);

	free(source);
	CHECK(page);
	return page;
}

/* The control with this name, or the one after it for each skip. */
static const struct el_form_control *control(const struct ce_page *page, const char *name, int skip)
{
	int link;

	for (link = 0; link < ce_page_link_count(page); ++link) {
		const struct el_form_control *item = ce_page_form_control(page, link);

		if (item && !strcmp(item->name ? item->name : "", name) && !skip--)
			return item;
	}
	return NULL;
}

static void check_url(struct ce_page *page, const struct el_form_control *submit, const char *url)
{
	struct ce_form_submission result;

	CHECK(submit && ce_page_form_submit(page, submit, &result));
	if (!result.url || strcmp(result.url, url))
		fprintf(stderr, "got %s\n", result.url);
	CHECK(!strcmp(result.url, url) && !result.body);
	ce_form_submission_free(&result);
}

static void check_get(const char *html, const char *name, const char *url)
{
	struct ce_page *page = render(html);

	check_url(page, control(page, name, 0), url);
	ce_close_page(page);
}

static void test_order(void)
{
	struct ce_page *page;

	/* PHP and Rails keep the last value of a name. */
	check_get("<form action=/s><input type=hidden name=on value=0>"
		  "<input type=checkbox name=on value=1 checked><input type=submit name=go value=Go></form>",
		  "go", "http://a.example/s?on=0&on=1&go=Go");
	check_get("<form action=/s?old=1#end><input name=b value=1><input type=submit name=go value=Go>"
		  "<input name=a value='2 3'></form>",
		  "go", "http://a.example/s?b=1&go=Go&a=2+3#end");
	/* The renderer measures a table before it draws it. */
	check_get("<form action=/s><input name=a value=1><table><tr><td><input name=b value=2>"
		  "<td><table><tr><td><input type=hidden name=c value=3><input name=d value=4></table>"
		  "<tr><td><input type=checkbox name=e value=5 checked><td><textarea name=f>6</textarea></table>"
		  "<input type=submit name=go value=Go></form>",
		  "go", "http://a.example/s?a=1&b=2&c=3&d=4&e=5&f=6&go=Go");

	page = render("<form action=/s><input type=radio name=r value=1 checked><input name=t value=x>"
		      "<input type=radio name=r value=2><select name=s><option value=m>M<option value=n selected>N"
		      "</select><input type=submit name=go value=Go><input type=submit name=go value=Other></form>");
	check_url(page, control(page, "go", 0), "http://a.example/s?r=1&t=x&s=n&go=Go");
	check_url(page, control(page, "go", 1), "http://a.example/s?r=1&t=x&s=n&go=Other");
	CHECK(ce_page_form_set_state(page, control(page, "r", 1), 1));
	CHECK(ce_page_form_set_state(page, control(page, "s", 0), 0));
	CHECK(ce_page_form_set_text(page, control(page, "t", 0), "\xc3\xa9&"));
	check_url(page, control(page, "go", 0), "http://a.example/s?t=%C3%A9%26&r=2&s=m&go=Go");
	ce_close_page(page);

	/* An edit inside a table reaches the form. */
	page = render("<form action=/s><table><tr><td><input name=a value=1><td><input name=b value=2></table>"
		      "<input type=submit></form>");
	CHECK(ce_page_form_set_text(page, control(page, "b", 0), "new"));
	check_url(page, control(page, "", 0), "http://a.example/s?a=1&b=new");
	ce_close_page(page);
}

static void test_image(void)
{
	check_get("<form action=/s><input name=a value=1><input type=image name=go src=go.png alt=Go>"
		  "<input type=image name=no src=no.png alt=No><input name=b value=2></form>",
		  "go", "http://a.example/s?a=1&go.x=0&go.y=0&b=2");
	check_get("<form action=/s><input name=a value=1><input type=image src=go.png alt=Go></form>",
		  "", "http://a.example/s?a=1&x=0&y=0");
	check_get("<form action=/s><input type=image name=i src=go.png alt=Go><input type=submit name=go value=1></form>",
		  "go", "http://a.example/s?go=1");
}

static void test_post(void)
{
	struct ce_page *page = render("<form method=post action=/p?q=1><input name=a value=1>"
				      "<textarea name=t></textarea><input type=image name=go src=g.png alt=Go></form>");
	struct ce_form_submission result;

	CHECK(ce_page_form_set_text(page, control(page, "t", 0), "x\ny"));
	CHECK(ce_page_form_submit(page, control(page, "go", 0), &result));
	CHECK(!strcmp(result.url, "http://a.example/p?q=1"));
	CHECK(result.body && result.body_length == strlen(result.body));
	CHECK(!strcmp(result.body, "a=1&t=x%0D%0Ay&go.x=0&go.y=0"));
	/* The connection code names the usual type. */
	CHECK(!result.content_type);
	ce_form_submission_free(&result);
	ce_close_page(page);
}

static void test_multipart(void)
{
	struct ce_page *page = render("<form method=post enctype=multipart/form-data action=/p>"
				      "<input type=hidden name=on value=0><input type=checkbox name=on value=1 checked>"
				      "<input type=file name=f><input type=image name=go src=g.png alt=Go></form>");
	static const char *const parts[] = {
		"name=\"on\"\r\n\r\n0\r\n", "name=\"on\"\r\n\r\n1\r\n",
		"name=\"f\"; filename=\"a.txt\"\r\nContent-Type: application/octet-stream\r\n\r\nfile\r\n",
		"name=\"go.x\"\r\n\r\n0\r\n", "name=\"go.y\"\r\n\r\n0\r\n"
	};
	struct ce_form_submission result;
	const char *boundary, *scan;
	int index;

	CHECK(ce_page_form_set_text(page, control(page, "f", 0), "\\docs\\a.txt"));
	CHECK(ce_page_form_submit(page, control(page, "go", 0), &result));
	boundary = strstr(result.content_type, "boundary=");
	CHECK(boundary && strstr(result.body, boundary + 9));
	for (index = 0, scan = result.body; index < sizeof_array(parts); ++index) {
		scan = strstr(scan, parts[index]);
		CHECK(scan);
		scan += strlen(parts[index]);
	}
	CHECK(!strstr(scan, "name="));
	ce_form_submission_free(&result);
	ce_close_page(page);
}

static void test_limits(void)
{
	struct ce_page *page = render("<form method=post action=/p><textarea name=a></textarea>"
				      "<textarea name=b></textarea><input type=submit name=go value=Go></form>");
	struct ce_form_submission result;
	char *text = malloc(CE_FORM_TEXT_LIMIT * 3 + 2);
	int index;

	/* The longest field, in characters that take the most room. */
	for (index = 0; index < CE_FORM_TEXT_LIMIT; ++index)
		memcpy(text + index * 3, "\xe2\x82\xac", 3);
	text[CE_FORM_TEXT_LIMIT * 3] = 0;
	CHECK(ce_page_form_set_text(page, control(page, "a", 0), text));
	CHECK(ce_page_form_submit(page, control(page, "go", 0), &result));
	CHECK(result.body_length == 2 + CE_FORM_TEXT_LIMIT * 9 + strlen("&b=&go=Go"));
	ce_form_submission_free(&result);

	CHECK(ce_page_form_set_text(page, control(page, "b", 0), text));
	CHECK(!ce_page_form_submit(page, control(page, "go", 0), &result));
	CHECK(result.upload_error == CE_FORM_TOO_LARGE);
	ce_form_submission_free(&result);
	strcat(text, "x");
	CHECK(!ce_page_form_set_text(page, control(page, "a", 0), text));
	free(text);
	ce_close_page(page);
}

/* Moving to an anchor keeps the edits. */
static void test_anchor(void)
{
	struct ce_page *page = render("<form action=/s><input name=a value=1><input type=submit name=go value=Go></form>"
				      "<p>one<p>two<p><a name='b c'>three</a>");
	char there[] = "http://a.example/dir/page#b%20c";
	char missing[] = "http://a.example/dir/page#none";
	char plain[] = "http://a.example/dir/page";

	CHECK(ce_page_form_set_text(page, control(page, "a", 0), "new"));
	CHECK(ce_page_set_fragment(page, there) > 2);
	CHECK(ce_page_set_fragment(page, missing) == -1);
	CHECK(ce_page_set_fragment(page, plain) == 0);
	check_url(page, control(page, "go", 0), "http://a.example/s?a=new&go=Go");
	ce_close_page(page);
}

int main(void)
{
	test_anchor();
	test_order();
	test_image();
	test_post();
	test_multipart();
	test_limits();
	return PASSED();
}
