#ifndef PELINKS_CE_BROWSER_FORM_H
#define PELINKS_CE_BROWSER_FORM_H

struct ce_form_edit;
struct el_form_control;
struct form;

#define CE_FORM_UPLOAD_LIMIT (128 * 1024)
/* A form without files, once encoded. */
#define CE_FORM_LIMIT (64 * 1024)
/* The longest edited field in UTF-16 units. */
#define CE_FORM_TEXT_LIMIT 4096

enum ce_form_upload_error {
	CE_FORM_UPLOAD_OK,
	CE_FORM_UPLOAD_TOO_LARGE,
	CE_FORM_UPLOAD_UNREADABLE,
	CE_FORM_TOO_LARGE
};

struct ce_form_submission {
	char *url;
	char *body;
	unsigned int body_length;
	char *content_type;
	enum ce_form_upload_error upload_error;
};

const char *ce_form_text_edited(const struct ce_form_edit *edits, const struct el_form_control *control);
int ce_form_state(const struct ce_form_edit *edits, const struct el_form_control *control);
int ce_form_set_text(struct ce_form_edit **edits, const struct el_form_control *control,
		     const char *text);
int ce_form_set_state(struct ce_form_edit **edits, const struct el_form_control *control, int state);
void ce_form_reset(struct ce_form_edit **edits, const struct form *form);

int ce_form_file_supported(const struct el_form_control *control);
const char *ce_form_file_name(const char *path);

/* A non-NULL body, including an empty string, is a POST. */
int ce_form_submit(const struct ce_form_edit *edits, const struct el_form_control *submit,
		   int codepage, struct ce_form_submission *result);
void ce_form_submission_free(struct ce_form_submission *submission);

#ifdef PELINKS_WINDOWS_MOBILE
struct document;
int ce_form_same_control(const struct el_form_control *a, const struct el_form_control *b);
int ce_form_copy_edits(struct ce_form_edit **destination, const struct ce_form_edit *source,
		       const struct document *document);
#endif

#endif
