#ifndef PELINKS_CE_BROWSER_FORM_H
#define PELINKS_CE_BROWSER_FORM_H

struct ce_form_edit;
struct el_form_control;
struct form;

struct ce_form_submission {
	char *url;
	char *body;
};

const char *ce_form_text_edited(const struct ce_form_edit *edits, const struct el_form_control *control);
int ce_form_state(const struct ce_form_edit *edits, const struct el_form_control *control);
int ce_form_set_text(struct ce_form_edit **edits, const struct el_form_control *control,
		     const char *text);
int ce_form_set_state(struct ce_form_edit **edits, const struct el_form_control *control, int state);
void ce_form_reset(struct ce_form_edit **edits, const struct form *form);

/* A non-NULL body, including an empty string, is a URL-encoded POST. */
int ce_form_submit(const struct ce_form_edit *edits, const struct el_form_control *submit,
		   int codepage, struct ce_form_submission *result);
void ce_form_submission_free(struct ce_form_submission *submission);

#endif
