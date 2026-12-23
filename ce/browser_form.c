#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "elinks.h"

#include "document/forms.h"
#ifdef PELINKS_WINDOWS_MOBILE
#include "document/document.h"
#endif
#include "intl/charsets.h"
#include "util/snprintf.h"
#include "util/string.h"

#include "browser_form.h"
#include "japanese.h"
#include "compat/stdlib_extra.h"

#define EDIT_LIMIT 64
/* UTF-8 takes up to three bytes for each UTF-16 unit. */
#define FIELD_LIMIT (CE_FORM_TEXT_LIMIT * 3 + 1)

/* The native reader opens the Unicode path and enforces the remaining limit. */
int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length);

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

#ifdef PELINKS_WINDOWS_MOBILE
int ce_form_same_control(const struct el_form_control *a, const struct el_form_control *b)
{
	return a && b && a->position == b->position && a->type == b->type &&
		(a->form == b->form ||
		 (a->form && b->form && a->form->form_num == b->form->form_num));
}

/* Reflow parses the same response. Keep the edit order for radio groups. */
int ce_form_copy_edits(struct ce_form_edit **destination, const struct ce_form_edit *source,
		       const struct document *document)
{
	for (; source; source = source->next) {
		struct ce_form_edit *edit;
		const struct el_form_control *control = NULL;
		int link;

		for (link = 0; link < document->nlinks; ++link) {
			control = get_link_form_control(&document->links[link]);
			if (ce_form_same_control(control, source->control))
				break;
		}
		if (link == document->nlinks)
			return 0;
		edit = calloc(1, sizeof(*edit));
		if (!edit)
			return 0;
		edit->control = control;
		edit->state = source->state;
		*destination = edit;
		if (source->text && !(edit->text = stracpy(source->text)))
			return 0;
		destination = &edit->next;
	}
	return 1;
}
#endif

static int encode(struct string *out, const char *value)
{
	static const char hex[] = "0123456789ABCDEF";

	while (*value) {
		unsigned char ch = (unsigned char)*value++;
		char escaped[3];
		int count;

		if (out->length >= CE_FORM_LIMIT)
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
		add_char_to_string(out, '=') && encode(out, value) && out->length <= CE_FORM_LIMIT;
}

int ce_form_file_supported(const struct el_form_control *control)
{
	return control->type == FC_FILE && control->form &&
		control->form->method == FORM_METHOD_POST_MP && control->name && *control->name;
}

const char *ce_form_file_name(const char *path)
{
	const char *name = path;

	for (; *path; ++path) {
		if (*path == '\\' || *path == '/')
			name = path + 1;
	}
	return name;
}

struct multipart {
	char boundary[48];
	enum ce_japanese japanese;
	enum ce_form_upload_error error;
};

static int append_part(struct string *out, struct multipart *form, const char *data, unsigned int length)
{
	if (length > (unsigned int)(CE_FORM_UPLOAD_LIMIT - out->length)) {
		form->error = CE_FORM_UPLOAD_TOO_LARGE;
		return 0;
	}
	return add_bytes_to_string(out, data, length) != NULL;
}

static int append_parameter(struct string *out, struct multipart *form, const char *value)
{
	for (; *value; ++value) {
		const char *escape = NULL;

		/* The second byte of a pair can look like a backslash. */
		if (form->japanese == CE_SHIFT_JIS && ce_shift_jis_lead(*value) && value[1]) {
			if (!append_part(out, form, value++, 2))
				return 0;
			continue;
		}
		switch (*value) {
		case '\r': escape = "%0D"; break;
		case '\n': escape = "%0A"; break;
		case '"': escape = "%22"; break;
		case '\\': escape = "%5C"; break;
		}
		if (!append_part(out, form, escape ? escape : value, escape ? 3 : 1))
			return 0;
	}
	return 1;
}

static int no_boundary(const char *data, unsigned int length, const char *boundary)
{
	unsigned int boundary_length = strlen(boundary);
	unsigned int index;

	for (index = 0; index + boundary_length <= length; ++index) {
		if (data[index] == boundary[0] && !memcmp(data + index, boundary, boundary_length))
			return 0;
	}
	return 1;
}

static int append_field_text(struct string *out, struct multipart *form, const char *value)
{
	while (*value) {
		const char *end = value + strcspn(value, "\r\n");

		if (!append_part(out, form, value, end - value))
			return 0;
		if (!*end)
			return 1;
		value = end + 1;
		if (*end == '\r' && *value == '\n')
			++value;
		if (!append_part(out, form, "\r\n", 2))
			return 0;
	}
	return 1;
}

static int append_multipart(struct string *out, struct multipart *form,
			    const char *name, const char *value, const char *path)
{
	static const char disposition[] = "\r\nContent-Disposition: form-data; name=\"";
	static const char file_type[] = "\"\r\nContent-Type: application/octet-stream\r\n\r\n";

	if (!append_part(out, form, "--", 2) ||
	    !append_part(out, form, form->boundary, strlen(form->boundary)) ||
	    !append_part(out, form, disposition, sizeof(disposition) - 1) ||
	    !append_parameter(out, form, name))
		return 0;
	if (path) {
		char *bytes = NULL;
		unsigned int length = 0;
		const char *file = ce_form_file_name(path);
		char *encoded = form->japanese ? ce_japanese_encode(form->japanese, file) : NULL;
		int success = (!form->japanese || encoded) &&
			append_part(out, form, "\"; filename=\"", 13) &&
			append_parameter(out, form, encoded ? encoded : file);

		free(encoded);
		if (!success || !append_part(out, form, file_type, sizeof(file_type) - 1))
			return 0;
		if (*path) {
			int read = ce_browser_upload_read(path, CE_FORM_UPLOAD_LIMIT - out->length,
							 &bytes, &length);

			if (read != 1) {
				form->error = read == -2 ? CE_FORM_UPLOAD_TOO_LARGE : CE_FORM_UPLOAD_UNREADABLE;
				return 0;
			}
		}
		success = !length || (no_boundary(bytes, length, form->boundary) &&
				      append_part(out, form, bytes, length));
		free(bytes);
		if (!success)
			return 0;
	} else if (!no_boundary(value, strlen(value), form->boundary) ||
		   !append_part(out, form, "\"\r\n\r\n", 5) || !append_field_text(out, form, value)) {
		return 0;
	}
	return append_part(out, form, "\r\n", 2);
}

static int add_field(struct string *out, const char *name, const char *value, const char *path,
		     enum ce_japanese japanese, struct multipart *multipart)
{
	char *japanese_name = NULL, *japanese_value = NULL;
	int success = 1;

	/* The page was turned into UTF-8 to read it. */
	if (japanese) {
		name = japanese_name = ce_japanese_encode(japanese, name);
		if (value)
			value = japanese_value = ce_japanese_encode(japanese, value);
		success = japanese_name && (japanese_value || path);
	}
	if (success)
		success = multipart ? append_multipart(out, multipart, name, value, path) :
			append_field(out, name, value);
	free(japanese_value);
	free(japanese_name);
	return success;
}

/* An image button sends where it was clicked. A label has no such place, so it sends 0,0. */
static int add_image(struct string *out, const char *name, enum ce_japanese japanese,
		     struct multipart *multipart)
{
	static const char *const axes[] = { "x", "y" };
	int axis, success = 1;

	for (axis = 0; success && axis < 2; ++axis) {
		struct string field;

		if (!init_string(&field))
			return 0;
		success = (!name || !*name || (add_to_string(&field, name) && add_char_to_string(&field, '.'))) &&
			add_to_string(&field, axes[axis]) &&
			add_field(out, field.source, "0", NULL, japanese, multipart);
		done_string(&field);
	}
	return success;
}

static int add_control(struct string *out, const struct ce_form_edit *edits,
		       const struct el_form_control *item, const struct el_form_control *submit,
		       struct conv_table *table, enum ce_japanese japanese, struct multipart *multipart)
{
	const struct ce_form_edit *edit;
	const char *value = item->default_value ? item->default_value : "";
	char *encoded = NULL;
	int state;
	int success;

	if (item->mode == FORM_MODE_DISABLED)
		return 1;
	if (item->type == FC_IMAGE)
		return item != submit || add_image(out, item->name, japanese, multipart);
	if (!item->name || !*item->name)
		return 1;
	switch (item->type) {
	case FC_SUBMIT:
		if (item != submit)
			return 1;
		break;
	case FC_RESET:
	case FC_BUTTON:
		return 1;
	case FC_FILE:
		edit = find_edit(edits, item);
		if (multipart)
			return add_field(out, item->name, NULL, edit && edit->text ? edit->text : "",
					 japanese, multipart);
		value = "";
		break;
	case FC_CHECKBOX:
	case FC_RADIO:
		if (!ce_form_state(edits, item))
			return 1;
		break;
	case FC_SELECT:
		state = ce_form_state(edits, item);
		if (state < 0 || state >= item->nvalues)
			return 1;
		value = item->values[state] ? item->values[state] : "";
		break;
	case FC_TEXT:
	case FC_PASSWORD:
	case FC_TEXTAREA:
		edit = find_edit(edits, item);
		if (edit && edit->text && japanese) {
			value = edit->text;
		} else if (edit && edit->text) {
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
	success = add_field(out, item->name, value, NULL, japanese, multipart);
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

static int compare_position(const void *first, const void *second)
{
	const struct el_form_control *a = *(const struct el_form_control *const *)first;
	const struct el_form_control *b = *(const struct el_form_control *const *)second;

	return a->position < b->position ? -1 : a->position > b->position;
}

/* The form's list is in the order the renderer met the controls. Tables change
 * that order and can add a control twice. Returns the controls in document order. */
static const struct el_form_control **ordered_controls(const struct ce_form_edit *edits,
						       const struct el_form_control *submit, int *count)
{
	struct form *form = submit->form;
	const struct el_form_control **controls;
	const struct el_form_control *item;
	int total = 0, kept = 0, index;

	foreach (item, form->items)
		++total;
	controls = malloc((total + 1) * sizeof(*controls));
	if (!controls)
		return NULL;
	total = 0;
	foreach (item, form->items)
		controls[total++] = item;
	qsort((void *)controls, total, sizeof(*controls), compare_position);
	for (index = 0; index < total; ++index) {
		item = controls[index];
		if (!kept || controls[kept - 1]->position != item->position)
			controls[kept++] = item;
		else if (item == submit || (controls[kept - 1] != submit && find_edit(edits, item)))
			controls[kept - 1] = item;
	}
	*count = kept;
	return controls;
}

int ce_form_submit(const struct ce_form_edit *edits, const struct el_form_control *submit,
		   int codepage, struct ce_form_submission *result)
{
	const struct el_form_control **controls;
	struct form *form = submit->form;
	struct string fields;
	struct conv_table *table;
	struct multipart multipart;
	struct multipart *parts = NULL;
	enum ce_japanese japanese = ce_japanese_charset(codepage);
	int count, index;
	int success = 0;

	memset(result, 0, sizeof(*result));
	if (!form || !form->action ||
	    (form->method != FORM_METHOD_GET && form->method != FORM_METHOD_POST &&
	     form->method != FORM_METHOD_POST_MP) ||
	    !init_string(&fields))
		return 0;
	if (form->method == FORM_METHOD_POST_MP) {
		static unsigned long next_boundary;

		parts = &multipart;
		multipart.error = CE_FORM_UPLOAD_OK;
		multipart.japanese = japanese;
		snprintf(multipart.boundary, sizeof(multipart.boundary),
			 "----pElinksFormBoundary%08lx", ++next_boundary);
	}
	table = get_translation_table(get_cp_index("UTF-8"), codepage);
	controls = ordered_controls(edits, submit, &count);
	if (!controls)
		goto done;
	for (index = 0; index < count; ++index) {
		if (!add_control(&fields, edits, controls[index], submit, table, japanese, parts))
			break;
	}
	free((void *)controls);
	if (index < count) {
		if (!parts && fields.length >= CE_FORM_LIMIT)
			result->upload_error = CE_FORM_TOO_LARGE;
		goto done;
	}
	if (form->method == FORM_METHOD_GET) {
		success = submit_get(form->action, &fields, result);
	} else {
		if (parts) {
			char type[96];

			if (!append_part(&fields, parts, "--", 2) ||
			    !append_part(&fields, parts, parts->boundary, strlen(parts->boundary)) ||
			    !append_part(&fields, parts, "--\r\n", 4))
				goto done;
			snprintf(type, sizeof(type), "multipart/form-data; boundary=%s", parts->boundary);
			result->content_type = stracpy(type);
			if (!result->content_type)
				goto done;
		}
		result->url = stracpy(form->action);
		if (result->url) {
			result->body = fields.source;
			result->body_length = fields.length;
			return 1;
		}
		free(result->content_type);
		result->content_type = NULL;
	}
done:
	if (parts)
		result->upload_error = parts->error;
	done_string(&fields);
	return success;
}

void ce_form_submission_free(struct ce_form_submission *submission)
{
	free(submission->url);
	free(submission->body);
	free(submission->content_type);
	memset(submission, 0, sizeof(*submission));
}
