#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "document/forms.h"
#include "util/box.h"
#include "util/string.h"

#include "browser_dialog.h"
#include "browser_form.h"
#include "browser_save.h"
#include "browser_window.h"
#include "document.h"
#include "utf.h"

HWND form_entry;
int form_entry_link;
int form_entry_busy;

/* Moves the text from the edit control to the form. */
static int store_form_text(HWND entry, const struct el_form_control *field)
{
	WCHAR *text = malloc((CE_FORM_TEXT_LIMIT * 2 + 1) * sizeof(*text));
	char *value = malloc(CE_FORM_TEXT_LIMIT * 3 + 1);
	int stored = 0;

	if (text && value) {
		text[0] = 0;
		GetWindowText(entry, text, CE_FORM_TEXT_LIMIT * 2 + 1);
		if (field->type == FC_TEXTAREA) {
			WCHAR *read = text, *write = text;

			while (*read) {
				if (*read == L'\r' && read[1] == L'\n')
					++read;
				*write++ = *read++;
			}
			*write = 0;
		}
		stored = ce_wide_to_utf8(text, value, CE_FORM_TEXT_LIMIT * 3 + 1) &&
			ce_page_form_set_text(page, field, value);
	}
	free(value);
	free(text);
	return stored;
}

int finish_form_edit(HWND window, int save)
{
	HWND entry = form_entry;
	const struct el_form_control *field;

	if (!entry)
		return 1;
	if (form_entry_busy)
		return 0;
	field = ce_page_form_control(page, form_entry_link);
	if (save && field && SendMessage(entry, EM_GETMODIFY, 0, 0) && !store_form_text(entry, field)) {
		form_entry_busy = 1;
		message_box(window, L"Could not change the form field.", MB_OK | MB_ICONEXCLAMATION);
		SetFocus(entry);
		form_entry_busy = 0;
		return 0;
	}
	form_entry = NULL;
	if (GetFocus() == entry)
		SetFocus(window);
	DestroyWindow(entry);
#ifdef PELINKS_WINDOWS_MOBILE
	ce_mobile_keyboard(0);
#endif
	invalidate_link(window, form_entry_link);
	return 1;
}

int text_field(const struct el_form_control *control)
{
	return control && control->mode == FORM_MODE_NORMAL &&
		(control->type == FC_TEXT || control->type == FC_PASSWORD ||
		 control->type == FC_TEXTAREA);
}

int edit_text_field(HWND window, const struct el_form_control *control, const POINT *pointer)
{
	const int capacity = CE_FORM_TEXT_LIMIT * 2 + 1;
	WCHAR *text;
	char *original;
	int filled;
	struct el_box bounds;
	RECT area;
	DWORD style = WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL;
	int left, top, right, bottom;
	int limit = CE_FORM_TEXT_LIMIT;
	int end;

	if (!ce_page_link_bounds(page, current.active, &bounds))
		return 0;
	if (!pointer) {
		int old_top = current.top;

		current.top = int_min(bounds.y, int_max(current.top, bounds.y + bounds.height - clear_rows()));
		scroll_page(window, old_top);
	}
	page_rectangle(window, &area);
	left = int_max(0, bounds.x * cell_width);
	top = int_max(area.top, area.top + (bounds.y - current.top) * cell_height);
	right = int_min(area.right, (bounds.x + bounds.width) * cell_width);
	bottom = int_min(area.bottom, area.top + (bounds.y + bounds.height - current.top) *
			 cell_height);
	if (left >= right || top >= bottom)
		return 0;

	original = ce_page_form_text(page, control);
	text = malloc(capacity * sizeof(*text));
	if (!original || !text) {
		free(original);
		free(text);
		show_message(window, L"Not enough memory to edit the form field.");
		return 0;
	}
	filled = ce_utf8_to_wide(original, text, CE_FORM_TEXT_LIMIT + 1);
	free(original);
	if (!filled) {
		free(text);
		show_message(window, L"This field is too long to edit. The limit is 4096 characters.");
		return 0;
	}
	for (end = 0; text[end]; ++end)
		;
	if (control->maxlength > 0)
		limit = int_min(limit, control->maxlength);
	if (control->type == FC_PASSWORD) {
		style |= ES_PASSWORD;
	} else if (control->type == FC_TEXTAREA) {
		int read, write;

		style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
		if (control->wrap != FORM_WRAP_NONE)
			style &= ~ES_AUTOHSCROLL;
		/* The CE edit control uses CRLF for new lines. */
		for (read = 0, write = 0; text[read]; ++read, ++write) {
			if (text[read] == L'\n' && (!read || text[read - 1] != L'\r'))
				++write;
		}
		limit = int_min(CE_FORM_TEXT_LIMIT * 2, limit + write - read);
		end = write;
		text[write] = 0;
		while (read > 0) {
			text[--write] = text[--read];
			if (text[write] == L'\n' && (!read || text[read - 1] != L'\r'))
				text[--write] = L'\r';
		}
	}
	if (loading_page()) {
		cancel_request(window);
		show_address(current.url);
	}
	form_entry = CreateWindow(L"EDIT", L"", style, left, top, right - left, bottom - top,
				  window, (HMENU)CONTROL_FORM_EDIT, browser_instance, NULL);
	if (!form_entry) {
		free(text);
		show_message(window, L"Could not open the form field.");
		return 0;
	}
	form_entry_link = current.active;
	SendMessage(form_entry, WM_SETFONT, (WPARAM)font, FALSE);
	filled = SetWindowText(form_entry, text);
	free(text);
	if (!filled) {
		finish_form_edit(window, 0);
		show_message(window, L"Could not open the form field.");
		return 0;
	}
	SendMessage(form_entry, EM_LIMITTEXT, limit, 0);
	SendMessage(form_entry, EM_SETMODIFY, FALSE, 0);
	SetFocus(form_entry);
#ifdef PELINKS_WINDOWS_MOBILE
	if (pointer) {
		int index = LOWORD(SendMessage(form_entry, EM_CHARFROMPOS, 0,
					      MAKELPARAM(pointer->x - left, pointer->y - top)));

		if (index > 0 && index <= end)
			end = index;
		else if (index == 0 && pointer->x - left < cell_width)
			end = 0;
	}
	SendMessage(form_entry, EM_SETSEL, end, end);
	ce_mobile_keyboard(1);
#else
	if (pointer)
		SendMessage(form_entry, WM_LBUTTONDOWN, MK_LBUTTON,
			    MAKELPARAM(pointer->x - left, pointer->y - top));
	else
		SendMessage(form_entry, EM_SETSEL, end, end);
#endif
	return 1;
}

void edit_form(HWND window, const struct el_form_control *control)
{
	struct ce_page *original_page = page;

	switch (control->type) {
	case FC_CHECKBOX:
	case FC_RADIO:
		if (!ce_page_form_set_state(page, control, control->type == FC_RADIO ||
					   !ce_page_form_state(page, control)))
			show_message(window, L"Could not change the form field.");
		break;
	case FC_SELECT: {
		int index = ce_page_form_state(page, control);

		begin_page_action(window);
		if (ce_browser_choose(window, browser_instance, L"Choose a Value",
				      (const char *const *)control->labels, control->nvalues, &index, 0) &&
		    !ce_page_form_set_state(page, control, index))
			show_message(window, L"Could not change the form field.");
		end_page_action(window);
		break;
	}
	case FC_RESET:
		ce_page_form_reset(page, control);
		break;
	case FC_FILE: {
		char path[3 * MAX_PATH + 1];
		int picked;

		if (!ce_form_file_supported(control)) {
			show_message(window, L"This form does not support file uploads.");
			break;
		}
		begin_page_action(window);
		picked = ce_browser_upload_pick(window, path, sizeof(path));
		if (picked == -2)
			show_message(window, L"Choose a file smaller than 128 KiB.");
		else if (picked < 0 || (picked && !ce_page_form_set_text(page, control, path)))
			show_message(window, L"Could not select the file.");
		end_page_action(window);
		break;
	}
	case FC_IMAGE:
	case FC_SUBMIT: {
		struct ce_form_submission submission;

		if (!ce_page_form_submit(page, control, &submission)) {
			if (submission.upload_error == CE_FORM_UPLOAD_TOO_LARGE)
				show_message(window, L"The upload exceeds 128 KiB.");
			else if (submission.upload_error == CE_FORM_TOO_LARGE)
				show_message(window, L"The form exceeds 64 KiB.");
			else if (submission.upload_error == CE_FORM_UPLOAD_UNREADABLE)
				show_message(window, L"Could not read the selected file.");
			else
				show_message(window, L"This form could not be submitted.");
			break;
		}
		if (!c_strncasecmp(current.url, "https://", 8) &&
		    c_strncasecmp(submission.url, "https://", 8)) {
			show_message(window, L"The form submits to an insecure address.");
		} else if (!c_strncasecmp(current.url, "http", 4) &&
			   c_strncasecmp(submission.url, "http://", 7) &&
			   c_strncasecmp(submission.url, "https://", 8)) {
			show_message(window, L"The form does not submit to a web address.");
		} else if (!submission.body && strlen(submission.url) >= URL_CAPACITY) {
			show_message(window, L"This form is too long to send in an address.");
		} else {
			open_url_from(window, submission.url, NAV_OPEN, current.url, submission.body,
				      submission.body_length, submission.content_type);
		}
		ce_form_submission_free(&submission);
		return;
	}
	default:
		break;
	}
	if (page == original_page) {
		if (control->type == FC_RADIO || control->type == FC_RESET) {
			int index;
			int count = ce_page_link_count(page);

			for (index = 0; index < count; ++index) {
				const struct el_form_control *field = ce_page_form_control(page, index);

				if (field && field->form == control->form)
					invalidate_link(window, index);
			}
		} else {
			invalidate_link(window, current.active);
		}
	}
}

#ifdef PELINKS_WINDOWS_MOBILE
void position_form_entry(HWND window)
{
	struct el_box bounds;
	RECT area;
	int left, top, right, bottom;

	if (!ce_page_link_bounds(page, form_entry_link, &bounds))
		return;
	current.top = int_min(bounds.y, int_max(current.top, bounds.y + bounds.height - clear_rows()));
	current.top = int_max(0, int_min(current.top, scroll_limit()));
	page_rectangle(window, &area);
	left = int_max(area.left, int_min(area.right - cell_width, bounds.x * cell_width));
	top = int_max(area.top, area.top + (bounds.y - current.top) * cell_height);
	right = int_min(area.right, int_max(left + cell_width, (bounds.x + bounds.width) * cell_width));
	bottom = int_min(area.bottom, area.top + (bounds.y + bounds.height - current.top) * cell_height);
	MoveWindow(form_entry, left, top, int_max(1, right - left), int_max(1, bottom - top), TRUE);
}
#endif
