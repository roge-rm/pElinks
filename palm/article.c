#include "article.h"
#include <FileStream.h>
#include "../shared/page_filter.h"
#include "../shared/page_gzip.h"

#define MAX_PARTS 1024
#define MAX_INPUT (16UL * 1024 * 1024)
#define PART_SIZE 8192

struct article {
	FileHand file;
	void *gzip;
	struct page_filter filter;
	UInt32 expanded, size;
	UInt32 offsets[MAX_PARTS + 1];
	UInt16 count, used;
	Boolean tag, form, link;
	Int16 tag_length;
	Char name[10];
	Char quote;
	Char buffer[1024];
	const Char *failure;
};

void article_close(struct article *a)
{
	if (a) {
		if (a->file)
			FileClose(a->file);
		if (a->gzip)
			MemPtrFree(a->gzip);
		MemPtrFree(a);
	}
}

struct article *article_open(Boolean gzip, const Char **error)
{
	struct article *a = MemPtrNew(sizeof(*a));
	Char name[32];
	UInt16 i;
	Err result;

	*error = "Not enough memory.";
	if (!a)
		return NULL;
	MemSet(a, sizeof(*a), 0);
	if (gzip) {
		a->gzip = MemPtrNew(page_gzip_size());
		if (!a->gzip) {
			article_close(a);
			return NULL;
		}
		MemSet(a->gzip, page_gzip_size(), 0);
	}
	for (i = 0; i < 16; ++i) {
		StrPrintF(name, "pElinks page %u", i);
		a->file = FileOpen(0, name, 0, 'pEln',
			fileModeReadWrite | fileModeTemporary | fileModeDontOverwrite, &result);
		if (a->file) {
			*error = NULL;
			return a;
		}
	}
	*error = "No storage for this page.";
	article_close(a);
	return NULL;
}

static int flush_article(struct article *a)
{
	Err result;

	if (a->used && (FileWrite(a->file, a->buffer, 1, a->used, &result) != a->used || result)) {
		a->failure = "Cannot save page in memory.";
		return 0;
	}
	a->used = 0;
	return 1;
}

static int store_html(void *context, const char *bytes, unsigned int length)
{
	struct article *a = context;

	while (length--) {
		Char c = *bytes++;
		UInt32 span = a->size - a->offsets[a->count];

		/* Prefer the end of a tag or word. Never split a UTF-8 character. */
		if (!a->tag && !a->form && (!a->link || span >= PART_SIZE + 1024) && span >= PART_SIZE &&
		    (c == '<' || c == ' ' || c == '\n' ||
		     (span >= PART_SIZE + 1024 && ((UInt8)c & 0xc0) != 0x80))) {
			if (a->count == MAX_PARTS - 1) {
				a->failure = "Article too long.";
				return 0;
			}
			a->offsets[++a->count] = a->size;
		} else if (span >= 16000) {
			a->failure = "Form or tag too large.";
			return 0;
		}
		if (a->tag && a->tag_length >= 0) {
			if (c == '>' || pf_space(c)) {
				a->name[a->tag_length] = 0;
				if (!StrCompare(a->name, "form"))
					a->form = true;
				else if (!StrCompare(a->name, "/form"))
					a->form = false;
				else if (!StrCompare(a->name, "a"))
					a->link = true;
				else if (!StrCompare(a->name, "/a"))
					a->link = false;
				a->tag_length = -1;
			} else if (a->tag_length < 9)
				a->name[a->tag_length++] = c;
		}
		if (a->quote) {
			if (c == a->quote)
				a->quote = 0;
		} else if (a->tag && (c == '"' || c == 39))
			a->quote = c;
		else if (c == '<') {
			a->tag = true;
			a->tag_length = 0;
		} else if (c == '>')
			a->tag = false;
		a->buffer[a->used++] = c ? c : ' ';
		++a->size;
		if (a->used == sizeof(a->buffer) && !flush_article(a))
			return 0;
	}
	return 1;
}

static int filter_html(void *context, const char *bytes, unsigned int length)
{
	struct article *a = context;

	if (length > MAX_INPUT - a->expanded) {
		a->failure = "Page exceeds 16 MiB.";
		return 0;
	}
	a->expanded += length;
	return page_filter_feed(&a->filter, bytes, length, store_html, a);
}

Boolean article_write(struct article *a, const Char *data, UInt16 length, const Char **error)
{
	if (a->gzip ? page_gzip_feed(a->gzip, data, length, filter_html, a) :
		      filter_html(a, data, length))
		return true;
	*error = a->failure ? a->failure : "Invalid compressed page.";
	return false;
}

Boolean article_finish(struct article *a, const Char **error)
{
	if ((a->gzip && !page_gzip_finish(a->gzip)) ||
	    !page_filter_finish(&a->filter, store_html, a) || !flush_article(a)) {
		*error = a->failure ? a->failure : "Incomplete compressed page.";
		return false;
	}
	if (a->gzip) {
		MemPtrFree(a->gzip);
		a->gzip = NULL;
	}
	a->offsets[++a->count] = a->size;
	return true;
}

UInt16 article_count(const struct article *a)
{
	return a ? a->count : 0;
}

Char *article_read(struct article *a, UInt16 part, UInt16 *length)
{
	Char *html;
	UInt16 size;
	Err result;

	if (!a || part >= a->count || FileSeek(a->file, a->offsets[part], fileOriginBeginning))
		return NULL;
	size = a->offsets[part + 1] - a->offsets[part];
	html = MemPtrNew(size + 128UL);
	if (!html)
		return NULL;
	if (size && FileRead(a->file, html, 1, size, &result) != size) {
		MemPtrFree(html);
		return NULL;
	}
	html[size] = 0;
	if (part)
		StrCat(html, "<p><a href=\"#pelinks-prev\">Previous page</a> ");
	if (part + 1 < a->count)
		StrCat(html, "<p><a href=\"#pelinks-next\">Next page</a>");
	*length = StrLen(html);
	return html;
}
