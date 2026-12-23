#ifndef PELINKS_CE_DOCUMENT_H
#define PELINKS_CE_DOCUMENT_H

struct ce_page;
struct el_box;
struct screen_char;
struct el_form_control;
struct ce_form_submission;
struct ce_stylesheets;

#define CE_PAGE_IMAGE_LIMIT 6

struct ce_inline_image {
	char *url;
	int column, row;
	int columns, rows;
};

struct ce_page *ce_render_page(char *url, char *header, char *source, unsigned int length,
			       int width, int height, int show_images, int use_css,
			       struct ce_stylesheets *stylesheets);
void ce_close_page(struct ce_page *page);
int ce_page_image_count(const struct ce_page *page);
const struct ce_inline_image *ce_page_image(const struct ce_page *page, int index);
const char *ce_page_title(const struct ce_page *page);
const struct screen_char *ce_page_row(const struct ce_page *page, int row, unsigned int *length);
int ce_page_has_form_edits(const struct ce_page *page);
int ce_page_height(const struct ce_page *page);
/* The row of the address's anchor, 0 without one and -1 if the page has no such anchor. */
int ce_page_fragment(const struct ce_page *page);
int ce_page_set_fragment(struct ce_page *page, char *url);
int ce_page_link_count(const struct ce_page *page);
int ce_page_link_bounds(const struct ce_page *page, int link, struct el_box *bounds);
int ce_page_link_row(const struct ce_page *page, int link);
int ce_page_link_at(const struct ce_page *page, int column, int row);
int ce_page_link_has_cell(const struct ce_page *page, int link, int column, int row);
const char *ce_page_link(const struct ce_page *page, int link);

const struct el_form_control *ce_page_form_control(const struct ce_page *page, int link);
char *ce_page_form_text(const struct ce_page *page, const struct el_form_control *control);
int ce_page_form_state(const struct ce_page *page, const struct el_form_control *control);
int ce_page_form_set_text(struct ce_page *page, const struct el_form_control *control, const char *value);
int ce_page_form_set_state(struct ce_page *page, const struct el_form_control *control, int state);
void ce_page_form_reset(struct ce_page *page, const struct el_form_control *control);
int ce_page_form_submit(const struct ce_page *page, const struct el_form_control *control,
			struct ce_form_submission *submission);

int ce_page_render_width(const struct ce_page *page);
#ifdef PELINKS_WINDOWS_MOBILE
void ce_page_take_local_source(struct ce_page *page, char *source, unsigned int length);
char *ce_page_local_source(const struct ce_page *page, unsigned int *length);
void ce_page_move_local_source(struct ce_page *page, struct ce_page *previous);
int ce_page_copy_form_state(struct ce_page *page, const struct ce_page *previous, int *edit_link);
#endif

#endif
