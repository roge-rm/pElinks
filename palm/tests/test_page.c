#include <time.h>
#include "test.h"
#include "../reader.h"

/* From the address sanitizer. */
size_t __sanitizer_get_current_allocated_bytes(void);

#define STYLES PALM_READER_STYLES
#define ALL (PALM_READER_STYLES | PALM_READER_EXTERNAL | PALM_READER_IMAGES)

static unsigned char widths[256];
static Char source[PALM_PAGE_SOURCE_LIMIT + 1];
static Char output[100000];

static struct palm_page *render(const Char *html, unsigned int options)
{
	struct palm_sheets *sheets = palm_sheets_collect(html, strlen(html), options);
	struct palm_page *page = palm_page_render(html, strlen(html), widths, NULL, 160, 1, options, sheets);

	palm_sheets_free(sheets);
	CHECK(page);
	return page;
}

static void find(const struct palm_page *page, const Char *text, int *row, int *column)
{
	int length;

	for (*row = 0; *row < palm_page_lines(page); ++*row) {
		const Char *line = palm_page_line(page, *row, &length);
		const Char *found = length ? strstr(line, text) : NULL;

		if (found) {
			*column = found - line;
			return;
		}
	}
	printf("not on the page: %s\n", text);
	exit(1);
}

static const Char *target(const struct palm_page *page, const Char *text)
{
	const Char *field;
	int row, column;

	find(page, text, &row, &column);
	return palm_page_link(page, row, column, &field);
}

static int control(const struct palm_page *page, const Char *text)
{
	int row, column;

	find(page, text, &row, &column);
	return palm_page_control(page, row, column);
}

static int bold(const struct palm_page *page, const Char *text)
{
	int row, column;

	find(page, text, &row, &column);
	return palm_page_bold(page, row, column) != 0;
}

static const Char *sends(const struct palm_page *page, int submit)
{
	unsigned long length, measured;

	CHECK(palm_page_form_encode(page, submit, output, sizeof(output), &length) == 1);
	CHECK(length == strlen(output));
	CHECK(palm_page_form_encode(page, submit, NULL, 0, &measured) == 1 && measured == length);
	return output;
}

static void links(void)
{
	struct palm_page *page;
	Char text[32], url[64];
	const Char *field;
	Char *write = source;
	int i, row, column;

	for (i = 0; i < 500; ++i)
		write += sprintf(write, "<p id=p%d>x <a href=\"http://example.com/some/path/%d\">link%dz</a> y", i, i, i);
	page = render(source, STYLES);
	CHECK(!palm_page_truncated(page));
	for (i = 0; i < 500; ++i) {
		sprintf(text, "link%dz", i);
		sprintf(url, "http://example.com/some/path/%d", i);
		find(page, text, &row, &column);
		CHECK(!strcmp(palm_page_link(page, row, column, &field), url) && !field);
		CHECK(!palm_page_link(page, row, column - 2, &field));
		CHECK(!palm_page_link(page, row, column + strlen(text) + 1, &field));
		sprintf(text, "p%d", i);
		CHECK(palm_page_anchor(page, text) == row);
	}
	CHECK(palm_page_anchor(page, "none") == -1);
	palm_page_free(page);

	/* A link can hold anchors, wrap and carry on around a field. */
	page = render("<form action=/f><a href=/a>one <b id=i>two</b> three four five six seven eight "
		      "nine <input name=n> ten</a> end</form>", STYLES);
	CHECK(!strcmp(target(page, "one"), "/a") && !strcmp(target(page, "two"), "/a"));
	CHECK(!strcmp(target(page, "nine"), "/a") && !strcmp(target(page, "ten"), "/a"));
	CHECK(control(page, "ten") == -1 && control(page, "[n]") == 0 && !target(page, "end"));
	palm_page_free(page);
}

static void truncated(void)
{
	struct palm_page *page;
	Char *write = source;
	int i;

	for (i = 0; i < 3000; ++i)
		write += sprintf(write, "a<br>");
	page = render(source, STYLES);
	CHECK(palm_page_truncated(page) && palm_page_lines(page) == 2048);
	palm_page_free(page);

	/* A menu with too many choices loses the form and keeps the rest of the page. */
	write = source + sprintf(source, "<form action=/f><select name=s>");
	for (i = 0; i < 9; ++i)
		write += sprintf(write, "<option>%d", i);
	strcpy(write, "</select></form>after");
	page = render(source, STYLES);
	CHECK(palm_page_truncated(page) && !target(page, "after"));
	palm_page_free(page);
	page = render("short", STYLES);
	CHECK(!palm_page_truncated(page));
	palm_page_free(page);
}

/* A page keeps only what it uses. */
static void small_page(void)
{
	size_t before = __sanitizer_get_current_allocated_bytes(), used;
	struct palm_page *page;

	memset(source, ' ', 40000);
	strcpy(source + 40000, "<a href=/a>text</a>");
	page = render(source, STYLES);
	used = __sanitizer_get_current_allocated_bytes() - before;
	CHECK(used < 6000);
	CHECK(!strcmp(target(page, "text"), "/a"));
	palm_page_free(page);
	CHECK(__sanitizer_get_current_allocated_bytes() == before);
}

static void open_elements(void)
{
	static const Char *const optional[] = { "p", "li", "td", "th", "tr", "dt", "dd", "option" };
	struct palm_page *page;
	Char *write;
	unsigned int tag;
	int i;

	for (tag = 0; tag < sizeof(optional) / sizeof(optional[0]); ++tag) {
		write = source;
		for (i = 0; i < 120; ++i)
			write += sprintf(write, "<%s>word", optional[tag]);
		sprintf(write, " <b>heavy</b> light<span style=\"display:none\">secret</span> shown");
		page = render(source, STYLES);
		CHECK(bold(page, "heavy") && !bold(page, "light") && !bold(page, "shown"));
		palm_page_free(page);
	}
	page = render("<p style=\"font-weight:bold\">one<p>two<div>three", STYLES);
	CHECK(bold(page, "one") && !bold(page, "two") && !bold(page, "three"));
	palm_page_free(page);

	/* An element past the limit has no style, and those inside the limit still end. */
	write = source + sprintf(source, "<b>");
	for (i = 0; i < 200; ++i)
		write += sprintf(write, "<div>");
	write += sprintf(write, "<h1>deep</h1><span style=\"display:none\">odd</span>");
	for (i = 0; i < 200; ++i)
		write += sprintf(write, "</div>");
	sprintf(write, "inside</b> outside");
	page = render(source, STYLES);
	CHECK(bold(page, "inside") && !bold(page, "outside"));
	palm_page_free(page);
}

static int shown(const struct palm_page *page, const Char *text)
{
	int row, length;

	for (row = 0; row < palm_page_lines(page); ++row) {
		const Char *line = palm_page_line(page, row, &length);

		if (length && strstr(line, text))
			return 1;
	}
	return 0;
}

/* The end tags inside a hidden element don't end it, however deep it is. */
static void hidden_elements(void)
{
	static const Char *const inside[] = {
		"<li>a</li>", "<p>a</p>", "<p>a<p>b</p>", "<ul><li>a<li>b</li></ul>",
		"<table><tr><td>a<td>b</td></tr></table>", "<div><p>a</p></div>", "<b><p>a</b>",
		"<table><tbody><tr><td><p>a<li>b<dt>c<option>d</option></dt></li></p></td></tr></tbody></table>"
	};
	unsigned int part;
	int depth, i;

	for (depth = 60; depth < 100; ++depth)
		for (part = 0; part < sizeof(inside) / sizeof(inside[0]); ++part) {
			struct palm_page *page;
			Char *write = source + sprintf(source, "<ul><li style=\"display:none\"><ul>");

			for (i = 0; i < depth; ++i)
				write += sprintf(write, "<div>");
			write += sprintf(write, "%s secret", inside[part]);
			for (i = 0; i < depth; ++i)
				write += sprintf(write, "</div>");
			sprintf(write, "</ul>secret</li><li>plain</li></ul>after");
			page = render(source, STYLES);
			CHECK(!shown(page, "secret") && shown(page, "plain") && shown(page, "after"));
			palm_page_free(page);

			/* The limit falls inside the hidden element. A list item ends one just around it. */
			write = source;
			for (i = 0; i < depth; ++i)
				write += sprintf(write, "<div>");
			write += sprintf(write, "<ul><li style=\"display:none\"><i>%s secret</i>secret</li><li>plain</ul>",
					 inside[part]);
			for (i = 0; i < depth; ++i)
				write += sprintf(write, "</div>");
			strcpy(write, "after");
			page = render(source, STYLES);
			CHECK(shown(page, "plain") && shown(page, "after"));
			CHECK(!part || depth > 78 || !shown(page, "secret"));
			palm_page_free(page);
		}
}

/* These took minutes on a Palm when every tag was looked for to the end of the page. */
static void broken_tags(void)
{
	static const Char *const parts[] = {
		"<a", "<a ", "<a \"", "<a '\">", "<", "</", "<!--", "<!", "<p title='", "&", "&amp",
		"<select><option", "<select>", "<textarea>", "<style>", "<b>", "</b>", "<a href=\">"
	};
	unsigned int part;

	for (part = 0; part < sizeof(parts) / sizeof(parts[0]); ++part) {
		unsigned int size = strlen(parts[part]), used;
		clock_t start;

		for (used = 0; used + size <= PALM_PAGE_SOURCE_LIMIT; used += size)
			memcpy(source + used, parts[part], size);
		source[used] = 0;
		start = clock();
		palm_page_free(render(source, ALL));
		if (clock() - start > CLOCKS_PER_SEC / 4)
			printf("slow: %s\n", parts[part]);
		CHECK(clock() - start <= CLOCKS_PER_SEC / 4);
	}
}

static void field_values(void)
{
	struct palm_page *page;
	Char text[PALM_FORM_EDIT_LIMIT + 1];
	Char *write = source + sprintf(source, "<form action=/f><input name=long value=\"");
	int i;

	for (i = 0; i < 200; ++i)
		*write++ = 'a' + i % 26;
	strcpy(write, "\"><input name=wide value=\"\xe6\x97\xa5 \xe2\x80\x94\"><input name=plain value=\"caf\xc3\xa9\">"
		"<input type=password name=secret value=old></form>");
	page = render(source, STYLES);
	CHECK(!palm_page_control_text(page, 0, text, sizeof(text)) && strlen(text) == 128);
	CHECK(palm_page_control_edit(page, 0, text));
	CHECK(!palm_page_control_text(page, 1, text, sizeof(text)) && !strcmp(text, "? -"));
	CHECK(palm_page_control_edit(page, 1, text));
	CHECK(palm_page_control_text(page, 2, text, sizeof(text)) && !strcmp(text, "caf\xe9"));
	CHECK(palm_page_control_edit(page, 2, text));
	CHECK(!palm_page_edited(page));
	sends(page, 4);
	CHECK(strstr(output, "uvwxyzabcdefghijklmnopqr&wide=%E6%97%A5+%E2%80%94&plain=caf%C3%A9&secret=old"));

	CHECK(palm_page_control_edit(page, 0, "short") && palm_page_control_edit(page, 1, "? - x"));
	CHECK(palm_page_control_edit(page, 2, "") && palm_page_control_edit(page, 3, "new"));
	CHECK(palm_page_edited(page));
	CHECK(!strcmp(sends(page, 4), "long=short&wide=%3F+-+x&plain=&secret=new"));
	palm_page_form_reset(page, 4);
	CHECK(!palm_page_edited(page));
	palm_page_free(page);
}

static struct palm_page *long_page(const Char *before, unsigned int count, const Char *unit, const Char *after)
{
	Char *write = source + sprintf(source, "<form action=/f method=post>%s", before);

	while (count--)
		write += sprintf(write, "%s", unit);
	sprintf(write, "%s<input type=submit name=go value=Send></form>", after);
	CHECK(strlen(source) <= PALM_PAGE_SOURCE_LIMIT);
	return render(source, STYLES);
}

/* A NULL action means the form can't be sent. */
static const Char *action(const struct palm_page *page)
{
	int post, password, multipart;

	return palm_page_form_action(page, control(page, "[Send]"), &post, &password, &multipart);
}

static void long_values(void)
{
	static const unsigned int counts[] = { 511, 512, 2000, 8000, PALM_FORM_VALUE_LIMIT };
	struct palm_page *page;
	Char text[PALM_FORM_EDIT_LIMIT + 1];
	unsigned long length, size;
	unsigned int i, j;

	for (i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i) {
		page = long_page("<input type=hidden name=h value='", counts[i], "k", "'>");
		CHECK(action(page) && !palm_page_truncated(page));
		sends(page, 1);
		CHECK(!strncmp(output, "h=", 2) && !strcmp(output + 2 + counts[i], "&go=Send"));
		for (j = 0; j < counts[i]; ++j)
			CHECK(output[2 + j] == 'k');
		/* One byte too few never gives a cut form. */
		length = strlen(output);
		CHECK(!palm_page_form_encode(page, 1, output, length, &size) && !size);
		CHECK(palm_page_form_encode(page, 1, output, length + 1, &size) == 1 && size == length);
		palm_page_free(page);
	}
	page = long_page("<input type=hidden name=h value='", PALM_FORM_VALUE_LIMIT + 1, "k", "'>");
	CHECK(!action(page) && control(page, "[Send]") == 0);
	palm_page_free(page);

	/* The page ends where a value doesn't fit in its memory, and the form can't be sent. */
	page = long_page("<input type=submit value=First><input type=hidden name=h value='", 8000, "\xe9", "'>");
	CHECK(palm_page_truncated(page));
	{
		int post, password, multipart;

		CHECK(!palm_page_form_action(page, control(page, "[First]"), &post, &password, &multipart));
	}
	palm_page_free(page);

	/* 2,000 of each: 8,000 bytes of entities, and 3 bytes for each character. */
	page = long_page("<input type=hidden name=h value='", 2000, "&lt;+&#x65e5;", "'>");
	sends(page, 1);
	CHECK(strlen(output) == 2 + 2000 * 15 + 8 && !strncmp(output, "h=%3C%2B%E6%97%A5%3C", 20));
	CHECK(!strcmp(output + strlen(output) - 17, "%E6%97%A5&go=Send"));
	palm_page_free(page);

	/* Only the decoded length counts. */
	page = long_page("<input type=hidden name=h value='", 5000, "&#x0061;", "'>");
	CHECK(action(page) && strlen(sends(page, 1)) == 2 + 5000 + 8);
	palm_page_free(page);

	page = long_page("<select name=s><option value=1>One<option selected value='", 3000, "v", "'>Two</select>");
	sends(page, 1);
	CHECK(action(page) && strlen(output) == 3010 && !strncmp(output, "s=vvv", 5));
	palm_page_free(page);

	page = long_page("<textarea name=t>", 1000, "a\n", "</textarea>");
	CHECK(action(page) && strlen(sends(page, 1)) == 7010);
	CHECK(!palm_page_control_text(page, 0, text, sizeof(text)) && palm_page_control_edit(page, 0, text));
	CHECK(!palm_page_edited(page) && strlen(sends(page, 1)) == 7010);
	CHECK(palm_page_control_edit(page, 0, "new") && !strcmp(sends(page, 1), "t=new&go=Send"));
	palm_page_form_reset(page, 1);
	CHECK(strlen(sends(page, 1)) == 7010);
	palm_page_free(page);
}

static void form_attribute(void)
{
	struct palm_page *page = render(
		"<input name=early value=1 form=two><form id=one action=/one><input name=a value=1>"
		"<input name=b value=2 form=two><input type=submit value=First></form>"
		"<input name=late value=3 form=one><button form=two name=go value=4>Second</button>"
		"<form id=two action=/two method=post><input name=c value=5></form>"
		"<input name=lost value=6><input name=none value=7 form=missing>", STYLES);
	int post, password, multipart;

	CHECK(!strcmp(sends(page, control(page, "First")), "a=1&late=3"));
	CHECK(!strcmp(palm_page_form_action(page, control(page, "First"), &post, &password, &multipart), "/one"));
	CHECK(!post);
	CHECK(!strcmp(sends(page, control(page, "Second")), "early=1&b=2&go=4&c=5"));
	CHECK(!strcmp(palm_page_form_action(page, control(page, "Second"), &post, &password, &multipart), "/two"));
	CHECK(post);
	palm_page_free(page);
}

static void image_submits(void)
{
	struct palm_page *page = render(
		"<form action=/f><input name=q value=1><input type=image name=go src=a.gif alt=Search>"
		"<input type=image src=b.gif alt=Other><input type=submit name=s value=Plain></form>", STYLES);

	CHECK(!strcmp(sends(page, control(page, "Search")), "q=1&go.x=0&go.y=0"));
	CHECK(!strcmp(sends(page, control(page, "Other")), "q=1&x=0&y=0"));
	CHECK(!strcmp(sends(page, control(page, "Plain")), "q=1&s=Plain"));
	palm_page_free(page);
}

/* The place on the page has to be the same before and after its images load. */
static void image_rows(void)
{
	struct palm_page *page = render("one<br><img src=a>two<br>three<br><img src=b>four", ALL);
	int row, column, shown, at_image, first, i;
	int lines = palm_page_lines(page);

	CHECK(!strcmp(palm_page_image_url(page, 0), "a") && !strcmp(palm_page_image_url(page, 1), "b"));
	CHECK(palm_page_attach_image(page, 1, malloc(1), 7, &first));
	CHECK(palm_page_attach_image(page, 0, malloc(1), 5, &first));
	CHECK(palm_page_lines(page) == lines + 12);
	for (i = 0; i < lines; ++i) {
		shown = palm_page_shown_row(page, i, 0);
		CHECK(palm_page_text_row(page, shown, &at_image) == i);
		CHECK(at_image == (shown == 0));
	}
	for (row = 0; row < palm_page_lines(page); ++row)
		if (palm_page_image_at(page, row, &column) && !column) {
			i = palm_page_text_row(page, row, &at_image);
			CHECK(at_image && palm_page_shown_row(page, i, at_image) == row);
		}
	palm_page_free(page);
}

static UInt32 seed = 20260101;

static UInt32 number(UInt32 limit)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed % limit;
}

/* Use every part of a page the browser would. */
static void explore(struct palm_page *page)
{
	Char text[PALM_FORM_EDIT_LIMIT + 1];
	const Char *field, *link, *name, *value;
	unsigned int cursor;
	unsigned long size;
	int row, column, length, item, first, post, password, multipart, file, i;

	for (i = 0; palm_page_image_url(page, i); ++i)
		if (number(2))
			palm_page_attach_image(page, i, NULL, 3, &first);
		else {
			void *image = malloc(1);

			if (!palm_page_attach_image(page, i, image, 1 + number(20), &first))
				free(image);
		}
	for (row = 0; row < palm_page_lines(page); ++row) {
		const Char *line = palm_page_line(page, row, &length);

		CHECK((int)strlen(line) == length && length <= 256);
		for (column = 0; column <= length; ++column) {
			palm_page_bold(page, row, column);
			link = palm_page_link(page, row, column, &field);
			item = palm_page_control(page, row, column);
			CHECK(!link || strlen(link) < 512);
			if (item < 0)
				continue;
			CHECK(link);
			switch (palm_page_control_kind(page, item)) {
			case PALM_FORM_CHECK:
			case PALM_FORM_RADIO:
				palm_page_control_toggle(page, item);
				break;
			case PALM_FORM_SELECT:
				for (i = 0; i < palm_page_control_choices(page, item); ++i)
					palm_page_control_option(page, item, i, text, sizeof(text));
				palm_page_control_select(page, item, number(9));
				break;
			case PALM_FORM_FILE:
				palm_page_control_file(page, item, "/a");
				break;
			case PALM_FORM_SUBMIT:
				palm_page_form_action(page, item, &post, &password, &multipart);
				palm_page_form_encode(page, item, output, number(4096), &size);
				for (cursor = 0; palm_page_form_field(page, item, &cursor, &name, &value, &file); )
					CHECK(*name);
				break;
			case PALM_FORM_RESET:
				palm_page_form_reset(page, item);
				break;
			default:
				palm_page_control_text(page, item, text, sizeof(text));
				if (number(2))
					text[0] = 'z', text[1] = 0;
				palm_page_control_edit(page, item, text);
			}
		}
	}
	palm_page_edited(page);
	palm_page_anchor(page, "i");
	palm_page_text_row(page, number(palm_page_lines(page) + 1), &first);
}

static void fuzz(void)
{
	static const Char *const parts[] = {
		"<p>", "</p>", "<b>", "</b>", "<div>", "</div>", "<table>", "</table>", "<tr>", "<td>",
		"<ul>", "</ul>", "<li>", "<pre>", "</pre>", "\n", " ", "word ", "averyveryverylongwordwithoutanyspaces",
		"<a href=/a>", "<a href=\"http://example.com/x?y=1&amp;z=2\">", "</a>", "<a name=i>", "<span id=i>",
		"<form action=/f>", "<form id=k action=/g method=post>", "</form>", "<input name=t value=v>",
		"<input type=checkbox name=c checked>", "<input type=radio name=r value=1>", "<input type=radio name=r checked>",
		"<input type=image name=go>", "<input type=submit>", "<input type=reset>", "<input type=file name=f>",
		"<input type=hidden name=h value=1>", "<input type=password name=p>", "<input name=q form=k required>",
		"<select name=s>", "<option selected>", "</select>", "<textarea name=t>", "</textarea>",
		"<button form=k>", "</button>", "<fieldset disabled>", "</fieldset>", "<img src=a.gif alt=x>",
		"<style>", "</style>", "b{display:none}p{font-weight:bold}@media screen{", "}", "<title>", "</title>",
		"<div style=\"display:none\">", "<span style=\"display:block;font-weight:bold\">", "<h1>", "</h1>",
		"&amp;", "&#8212;", "&#x65e5;", "&bogus;", "\xe6\x97\xa5", "\xff", "<!--", "-->", "<", ">", "\"", "'", "=", "/>"
	};
	int run;

	for (run = 0; run < 3000; ++run) {
		unsigned int limit = run % 50 ? number(3000) : number(PALM_PAGE_SOURCE_LIMIT), used = 0;
		unsigned int options = number(8);
		struct palm_sheets *sheets;
		struct palm_page *page;
		Char *copy;

		while (used + 64 < limit) {
			const Char *part = parts[number(sizeof(parts) / sizeof(parts[0]))];

			memcpy(source + used, part, strlen(part));
			used += strlen(part);
			if (!number(12))
				source[number(used)] = number(256);
		}
		/* An exact copy lets the sanitizer see a read past the end. */
		copy = malloc(used ? used : 1);
		memcpy(copy, source, used);
		sheets = palm_sheets_collect(copy, used, options);
		if (palm_sheets_url(sheets, 0))
			palm_sheets_store(sheets, 0, "p{color:red}", 12);
		page = palm_page_render(copy, used, widths, NULL, 20 + number(300), number(10) != 0, options, sheets);
		palm_sheets_free(sheets);
		free(copy);
		CHECK(page);
		explore(page);
		palm_page_free(page);
	}
}

int main(void)
{
	memset(widths, 5, sizeof(widths));
	links();
	truncated();
	small_page();
	open_elements();
	hidden_elements();
	broken_tags();
	field_values();
	long_values();
	form_attribute();
	image_submits();
	image_rows();
	fuzz();
	puts("page: ok");
	return 0;
}
