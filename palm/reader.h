#ifndef PELINKS_PALM_READER_H
#define PELINKS_PALM_READER_H

#define PALM_PAGE_SOURCE_LIMIT 49152U

struct palm_page;

/* Allow space for both the response and the rendered page in the dynamic heap. */
unsigned int palm_page_source_limit(unsigned long free_bytes, unsigned long largest_chunk);

/* Lines are NUL terminated. Link columns count characters. */
struct palm_page *palm_page_render_width(const char *source, unsigned int length,
					 const unsigned char *widths, unsigned int pixels, int is_html);
void palm_page_free(struct palm_page *page);
const char *palm_page_title(const struct palm_page *page);
int palm_page_lines(const struct palm_page *page);
const char *palm_page_line(const struct palm_page *page, int row, int *length);

/* A non-NULL field names the text input of a GET form. */
const char *palm_page_link(const struct palm_page *page, int row, int column,
			   const char **field);
int palm_page_anchor(const struct palm_page *page, const char *fragment);
int palm_page_truncated(const struct palm_page *page);

#endif
