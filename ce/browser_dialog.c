#include <windows.h>
#include <stddef.h>

#include "browser_dialog.h"
#include "utf.h"

#define VALUE_CONTROL 100
#define REMOVE_BUTTON 101

struct browser_dialog {
	HINSTANCE instance;
	const WCHAR *title;
	WCHAR *text;
	int capacity;
	int secret;
	int multiline;
	const char *const *items;
	int count;
	int selected;
	int removable;
};

static HWND control(HWND dialog, struct browser_dialog *data, const WCHAR *name,
		    const WCHAR *text, DWORD style, int id, const RECT *rect)
{
	HWND window = CreateWindow(name, text, WS_CHILD | WS_VISIBLE | style,
				   rect->left, rect->top, rect->right - rect->left,
				   rect->bottom - rect->top, dialog, (HMENU)id, data->instance, NULL);

	if (window)
		SendMessage(window, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FONT), FALSE);
	return window;
}

static HWND content(HWND dialog, struct browser_dialog *data, const RECT *area)
{
	HWND window;
	int i;

	if (data->text) {
		DWORD style = WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL;

		if (data->secret)
			style |= ES_PASSWORD;
		if (data->multiline)
			style |= ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL;
		window = control(dialog, data, L"EDIT", data->text, style, VALUE_CONTROL, area);
		if (window) {
			SendMessage(window, EM_LIMITTEXT, data->capacity - 1, 0);
			SendMessage(window, EM_SETSEL, 0, -1);
		}
		return window;
	}

	window = control(dialog, data, L"LISTBOX", L"",
			 WS_BORDER | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY, VALUE_CONTROL, area);
	if (!window)
		return NULL;
	for (i = 0; i < data->count; ++i) {
		WCHAR label[160];

		if (!ce_utf8_to_wide(data->items[i], label, sizeof(label) / sizeof(label[0])))
			ce_utf8_to_wide("(Untitled)", label, sizeof(label) / sizeof(label[0]));
		if (SendMessage(window, LB_ADDSTRING, 0, (LPARAM)label) < 0)
			return NULL;
	}
	SendMessage(window, LB_SETCURSEL, data->selected, 0);
	return window;
}

static BOOL CALLBACK dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
	struct browser_dialog *data;

	switch (message) {
	case WM_INITDIALOG: {
		RECT area;
		RECT rect;
		HWND value;
		HWND accept;
		HWND cancel;

		data = (struct browser_dialog *)lp;
		SetWindowLong(dialog, DWL_USER, (LONG)data);
		SetWindowText(dialog, data->title);
		GetClientRect(dialog, &area);
		SetRect(&rect, 8, 8, area.right - 8, area.bottom - 38);
		value = content(dialog, data, &rect);
		SetRect(&rect, area.right - 130, area.bottom - 31, area.right - 73, area.bottom - 8);
		accept = control(dialog, data, L"BUTTON", data->text ? L"OK" : L"Open",
				 WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, &rect);
		SetRect(&rect, area.right - 65, area.bottom - 31, area.right - 8, area.bottom - 8);
		cancel = control(dialog, data, L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL, &rect);
		if (data->removable) {
			SetRect(&rect, 8, area.bottom - 31, 73, area.bottom - 8);
			if (!control(dialog, data, L"BUTTON", L"Remove", WS_TABSTOP, REMOVE_BUTTON, &rect)) {
				EndDialog(dialog, IDCANCEL);
				return TRUE;
			}
		}
		if (!value || !accept || !cancel) {
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		SendMessage(dialog, DM_SETDEFID, IDOK, 0);
		SetFocus(value);
		return FALSE;
	}
	case WM_COMMAND: {
		int command = LOWORD(wp);
		HWND value;

		if (command == IDCANCEL) {
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		if (command != IDOK && command != REMOVE_BUTTON &&
		    !(command == VALUE_CONTROL && HIWORD(wp) == LBN_DBLCLK))
			break;
		data = (struct browser_dialog *)GetWindowLong(dialog, DWL_USER);
		value = GetDlgItem(dialog, VALUE_CONTROL);
		if (data->text) {
			if (command != IDOK)
				break;
			GetWindowText(value, data->text, data->capacity);
		} else {
			int selected = (int)SendMessage(value, LB_GETCURSEL, 0, 0);

			if (selected < 0 || selected >= data->count)
				return TRUE;
			data->selected = selected;
		}
		EndDialog(dialog, command == REMOVE_BUTTON ? REMOVE_BUTTON : IDOK);
		return TRUE;
	}
	case WM_CLOSE:
		EndDialog(dialog, IDCANCEL);
		return TRUE;
	}
	return FALSE;
}

static int show_dialog(HWND owner, struct browser_dialog *data)
{
	DWORD storage[8] = { 0 };
	DLGTEMPLATE *layout = (DLGTEMPLATE *)storage;
	int result;

	layout->style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
	layout->cx = 200;
	layout->cy = !data->text || data->multiline ? 90 : 43;
	result = DialogBoxIndirectParam(data->instance, layout, owner, dialog_proc, (LPARAM)data);
	SetFocus(owner);
	return result;
}

int ce_browser_text(HWND owner, HINSTANCE instance, const WCHAR *title,
		    WCHAR *text, int capacity, int secret, int multiline)
{
	struct browser_dialog data = { 0 };

	data.instance = instance;
	data.title = title;
	data.text = text;
	data.capacity = capacity;
	data.secret = secret;
	data.multiline = multiline;
	return show_dialog(owner, &data) == IDOK;
}

int ce_browser_choose(HWND owner, HINSTANCE instance, const WCHAR *title,
		      const char *const *items, int count, int *selected, int removable)
{
	struct browser_dialog data = { 0 };
	int result;

	if (count <= 0)
		return 0;
	data.instance = instance;
	data.title = title;
	data.items = items;
	data.count = count;
	data.selected = *selected >= 0 && *selected < count ? *selected : 0;
	data.removable = removable;
	result = show_dialog(owner, &data);
	if (result == IDOK || result == REMOVE_BUTTON) {
		*selected = data.selected;
		return result == IDOK ? 1 : 2;
	}
	return 0;
}
