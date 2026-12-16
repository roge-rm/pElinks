#include <stdlib.h>
#include <string.h>

#include "elinks.h"

#include "document/forms.h"
#include "intl/charsets.h"
#include "util/string.h"

#include "browser_form.h"

#define EDIT_LIMIT 64
#define FIELD_LIMIT 1024
#define FORM_LIMIT 8192

struct ce_form_edit {
	struct ce_form_edit *next;
	const struct el_form_control *control;
	char *text;
	int state;
};

static const struct ce_form_edit *find_edit(const struct ce_form_edit *edit,
					    const struct el_form_control *control)
{
	for (; edit; edit = edit->next) {
		if (edit->control == control)
			return edit;
	}
	return NULL;
}

const char *ce_form_text_edited(const struct ce_form_edit *edits, const struct el_form_control *control)
{
	const struct ce_form_edit *edit = find_edit(edits, control);

	return edit ? edit->text : NULL;
}

int ce_form_state(const struct ce_form_edit *edits, const struct el_form_control *control)
{
	const struct ce_form_edit *edit;

	if (control->type == FC_RADIO && control->name && *control->name) {
		for (edit = edits; edit; edit = edit->next) {
			const struct el_form_control *item = edit->control;

			if (item->type == FC_RADIO && item->form == control->form &&
			    item->name && !strcmp(item->name, control->name))
				return item == control && edit->state != 0;
		}
	}
	edit = find_edit(edits, control);
	return edit ? edit->state : control->default_state;
}

static struct ce_form_edit *get_edit(struct ce_form_edit **edits, const struct el_form_control *control)
{
	struct ce_form_edit *edit;
	int count = 0;

	for (edit = *edits; edit; edit = edit->next) {
		if (edit->control == control)
			return edit;
		++count;
	}
	if (count >= EDIT_LIMIT)
		return NULL;
	edit = calloc(1, sizeof(*edit));
	if (edit) {
		edit->control = control;
		edit->state = control->default_state;
		edit->next = *edits;
		*edits = edit;
	}
	return edit;
}

int ce_form_set_text(struct ce_form_edit **edits, const struct el_form_control *control,
		     const char *text)
{
	struct ce_form_edit *edit;
	char *copy;

	if (strlen(text) >= FIELD_LIMIT)
		return 0;
	copy = stracpy(text);
	if (!copy)
		return 0;
	edit = get_edit(edits, control);
	if (!edit) {
		free(copy);
		return 0;
	}
	free(edit->text);
	edit->text = copy;
	return 1;
}

int ce_form_set_state(struct ce_form_edit **edits, const struct el_form_control *control, int state)
{
	struct ce_form_edit *edit = get_edit(edits, control);

	if (!edit)
		return 0;
	if (control->type == FC_RADIO && *edits != edit) {
		struct ce_form_edit **position = edits;

		while (*position != edit)
			position = &(*position)->next;
		*position = edit->next;
		edit->next = *edits;
		*edits = edit;
	}
	edit->state = state;
	return 1;
}

void ce_form_reset(struct ce_form_edit **edits, const struct form *form)
{
	while (*edits) {
		struct ce_form_edit *edit = *edits;

		if (!form || edit->control->form == form) {
			*edits = edit->next;
			free(edit->text);
			free(edit);
		} else {
			edits = &edit->next;
		}
	}
}

static int encode(struct string *out, const char *value)
{
	static const char hex[] = "0123456789ABCDEF";

	while (*value) {
		unsigned char ch = (unsigned char)*value++;
		char escaped[3];
		int count;

		if (out->length >= FORM_LIMIT)
			return 0;
		if (ch == '\r' || ch == '\n') {
			if (ch == '\r' && *value == '\n')
				++value;
			if (!add_bytes_to_string(out, "%0D%0A", 6))
				return 0;
			continue;
		}
		if (ch == ' ') {
			escaped[0] = '+';
			count = 1;
		} else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
			   (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '*') {
			escaped[0] = ch;
			count = 1;
		} else {
			escaped[0] = '%';
			escaped[1] = hex[ch >> 4];
			escaped[2] = hex[ch & 15];
			count = 3;
		}
		if (!add_bytes_to_string(out, escaped, count))
			return 0;
	}
	return 1;
}

static int append_field(struct string *out, const char *name, const char *value)
{
	return (!out->length || add_char_to_string(out, '&')) && encode(out, name) &&
		add_char_to_string(out, '=') && encode(out, value) && out->length <= FORM_LIMIT;
}

static int add_control(struct string *out, const struct ce_form_edit *edits,
		       const struct el_form_control *item, const struct el_form_control *submit,
		       struct conv_table *table)
{
	const struct ce_form_edit *edit;
	const char *value = item->default_value ? item->default_value : "";
	char *encoded = NULL;
	int state;
	int success;

	if (!item->name || !*item->name || item->mode == FORM_MODE_DISABLED)
		return 1;
	switch (item->type) {
	case FC_SUBMIT:
		if (item != submit)
			return 1;
		break;
	case FC_RESET:
	case FC_BUTTON:
	case FC_IMAGE:
		return 1;
	case FC_FILE:
		return 0;
	case FC_CHECKBOX:
	case FC_RADIO:
		if (!ce_form_state(edits, item))
			return 1;
		break;
	case FC_SELECT:
		state = ce_form_state(edits, item);
		if (state < 0 || state >= item->nvalues)
			return 1;
		value = item->values[state];
		break;
	case FC_TEXT:
	case FC_PASSWORD:
	case FC_TEXTAREA:
		edit = find_edit(edits, item);
		if (edit && edit->text) {
			encoded = convert_string(table, edit->text, strlen(edit->text),
						 -1, CSM_FORM, NULL, NULL, NULL);
			if (!encoded)
				return 0;
			value = encoded;
		}
		break;
	default:
		break;
	}
	success = append_field(out, item->name, value);
	free(encoded);
	return success;
}

static int submit_get(const char *action, struct string *fields, struct ce_form_submission *result)
{
	struct string url;
	const char *fragment = strchr(action, '#');
	const char *query = strchr(action, '?');
	const char *base_end = fragment ? fragment : action + strlen(action);

	if (query && query < base_end)
		base_end = query;
	if (!init_string(&url))
		return 0;
	if (!add_bytes_to_string(&url, action, base_end - action) ||
	    !add_char_to_string(&url, '?') || !add_string_to_string(&url, fields) ||
	    (fragment && !add_to_string(&url, fragment))) {
		done_string(&url);
		return 0;
	}
	result->url = url.source;
	return 1;
}

int ce_form_submit(const struct ce_form_edit *edits, const struct el_form_control *submit,
		   int codepage, struct ce_form_submission *result)
{
	const struct el_form_control *item;
	struct form *form = submit->form;
	struct string fields;
	struct conv_table *table;
	int success = 0;

	result->url = result->body = NULL;
	if (!form || !form->action ||
	    (form->method != FORM_METHOD_GET && form->method != FORM_METHOD_POST) ||
	    !init_string(&fields))
		return 0;
	table = get_translation_table(get_cp_index("UTF-8"), codepage);
	foreach (item, form->items) {
		if (!add_control(&fields, edits, item, submit, table))
			goto done;
	}
	if (form->method == FORM_METHOD_GET) {
		success = submit_get(form->action, &fields, result);
	} else {
		result->url = stracpy(form->action);
		if (result->url) {
			result->body = fields.source;
			return 1;
		}
	}
done:
	done_string(&fields);
	return success;
}

void ce_form_submission_free(struct ce_form_submission *submission)
{
	free(submission->url);
	free(submission->body);
	submission->url = submission->body = NULL;
}
