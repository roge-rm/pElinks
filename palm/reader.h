#ifndef PELINKS_PALM_READER_H
#define PELINKS_PALM_READER_H

#define PALM_PAGE_SOURCE_LIMIT 49152U
#define PALM_READER_STYLES 1U
#define PALM_READER_EXTERNAL 2U
#define PALM_READER_IMAGES 4U
#define PALM_READER_MODE 8U

extern unsigned int palm_reader_options;

struct palm_page;
struct palm_sheets;

/* Allow space for both the response and the rendered page in the dynamic heap. */
unsigned int palm_page_source_limit(unsigned long free_bytes, unsigned long largest_chunk);

/* Lines are NUL terminated. Link columns count characters. */
struct palm_page *palm_page_render_width(const char *source, unsigned int length,
					 const unsigned char *widths, unsigned int pixels, int is_html);
struct palm_page *palm_page_render(const char *source, unsigned int length,
				   const unsigned char *widths, const unsigned char *bold_widths,
				   unsigned int pixels, int is_html, unsigned int options,
				   const struct palm_sheets *sheets);

struct palm_sheets *palm_sheets_collect(const char *source, unsigned int length, unsigned int options);
const char *palm_sheets_url(const struct palm_sheets *sheets, unsigned int index);
void palm_sheets_store(struct palm_sheets *sheets, unsigned int index,
		       const char *source, unsigned int length);
void palm_sheets_free(struct palm_sheets *sheets);

const char *palm_page_image_url(const struct palm_page *page, unsigned int index);
void *palm_page_image_at(const struct palm_page *page, int row, int *part);
int palm_page_attach_image(struct palm_page *page, unsigned int index, void *image, unsigned int rows,
			   int *first_row);
int palm_page_text_row(const struct palm_page *page, int row, int *at_image);
int palm_page_shown_row(const struct palm_page *page, int row, int at_image);
int palm_page_bold(const struct palm_page *page, int row, int column);
void palm_page_set_source(struct palm_page *page, char *source, unsigned int length);
const char *palm_page_source(const struct palm_page *page, unsigned int *length);
void palm_page_free(struct palm_page *page);
const char *palm_page_title(const struct palm_page *page);
int palm_page_lines(const struct palm_page *page);
const char *palm_page_line(const struct palm_page *page, int row, int *length);

enum palm_form_kind {
	PALM_FORM_TEXT, PALM_FORM_TEXTAREA, PALM_FORM_PASSWORD, PALM_FORM_CHECK,
	PALM_FORM_RADIO, PALM_FORM_SELECT, PALM_FORM_SUBMIT, PALM_FORM_RESET,
	PALM_FORM_HIDDEN, PALM_FORM_FILE
};

#define PALM_FORM_EDIT_LIMIT 128
#define PALM_FORM_CHOICE_LIMIT 8
/* The longest value in UTF-8. A form with a longer one can't be sent. */
#define PALM_FORM_VALUE_LIMIT 32768U

int palm_page_control(const struct palm_page *page, int row, int column);
enum palm_form_kind palm_page_control_kind(const struct palm_page *page, int control);
int palm_page_control_checked(const struct palm_page *page, int control);
void palm_page_control_toggle(struct palm_page *page, int control);
/* Return 0 when the text can't hold all of the value. */
int palm_page_control_text(const struct palm_page *page, int control, char *text, unsigned int capacity);
unsigned int palm_form_glyph_utf8(unsigned char letter, char output[3]);
int palm_page_control_edit(struct palm_page *page, int control, const char *text);
int palm_page_control_file(struct palm_page *page, int control, const char *path);
const char *palm_page_control_path(const struct palm_page *page, int control);
int palm_page_control_choices(const struct palm_page *page, int control);
int palm_page_control_selection(const struct palm_page *page, int control);
void palm_page_control_option(const struct palm_page *page, int control, int choice,
			      char *text, unsigned int capacity);
void palm_page_control_select(struct palm_page *page, int control, int choice);
/* True when the form fields hold changes that would be lost with the page. */
int palm_page_edited(const struct palm_page *page);
void palm_page_form_reset(struct palm_page *page, int control);
const char *palm_page_form_action(const struct palm_page *page, int control,
				 int *post, int *password, int *multipart);
int palm_page_form_valid(const struct palm_page *page, int control);
int palm_page_form_field(const struct palm_page *page, int control, unsigned int *cursor,
			 const char **name, const char **value, int *file);
/*
 * Return 1 with the length, 0 when the form doesn't fit or -1 when a required field is empty.
 * A NULL output only measures. The capacity includes the NUL and the length doesn't.
 */
int palm_page_form_encode(const struct palm_page *page, int control, char *out, unsigned long capacity,
			  unsigned long *length);

/* A non-NULL field names the text input at this position. */
const char *palm_page_link(const struct palm_page *page, int row, int column,
			   const char **field);
int palm_page_anchor(const struct palm_page *page, const char *fragment);
int palm_page_truncated(const struct palm_page *page);

#endif
