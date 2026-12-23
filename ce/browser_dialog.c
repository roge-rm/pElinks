#include <windows.h>
#include <stddef.h>

#ifdef PELINKS_WINDOWS_MOBILE
#include <aygshell.h>
#include <sipapi.h>
#endif

#include "browser_dialog.h"
#include "browser_text.h"
#include "utf.h"

#define VALUE_CONTROL 100
#define REMOVE_BUTTON 101

#ifdef PELINKS_WINDOWS_MOBILE
/* The keyboard button, if it is in the lower half of the area. */
static int sip_button_over(const RECT *area, RECT *bounds)
{
	HWND button = FindWindow(L"MS_SIPBUTTON", NULL);

	return button && GetWindowRect(button, bounds) &&
		bounds->top > area->top + (area->bottom - area->top) / 2 &&
		bounds->bottom > bounds->top && bounds->left < area->right && bounds->right > area->left;
}

/* A button hidden behind a dialog counts, so the page doesn't move when one opens. */
int ce_mobile_covered_height(const RECT *page)
{
	RECT bounds;

	return sip_button_over(page, &bounds) && bounds.top < page->bottom ?
		page->bottom - bounds.top : 0;
}

void ce_mobile_work_area(RECT *area, int reserve_sip_button)
{
	SIPINFO sip = { 0 };

	if (!SystemParametersInfo(SPI_GETWORKAREA, 0, area, 0))
		SetRect(area, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
	sip.cbSize = sizeof(sip);
	if (SHSipInfo(SPI_GETSIPINFO, 0, &sip, 0) && (sip.fdwFlags & SIPF_ON)) {
		RECT visible;

		if (IntersectRect(&visible, area, &sip.rcVisibleDesktop))
			*area = visible;
	} else if (reserve_sip_button) {
		int height = GetSystemMetrics(SM_CYMENU);
		int bottom = GetSystemMetrics(SM_CYSCREEN) - (height > 26 ? height : 26);
		RECT bounds;

		/* Some shells leave the keyboard button inside SPI_GETWORKAREA. */
		if (sip_button_over(area, &bounds) &&
		    IsWindowVisible(FindWindow(L"MS_SIPBUTTON", NULL)))
			bottom = bounds.top;
		if (bottom > area->top && bottom < area->bottom)
			area->bottom = bottom;
	}
}

void ce_mobile_keyboard(int show)
{
	SipShowIM(show ? SIPF_ON : SIPF_OFF);
}

void ce_mobile_fit_dialog(HWND dialog, int width, int height)
{
	RECT area;

	ce_mobile_work_area(&area, 0);
	if (width > area.right - area.left)
		width = area.right - area.left;
	if (height > area.bottom - area.top)
		height = area.bottom - area.top;
	MoveWindow(dialog, (area.left + area.right - width) / 2,
		   (area.top + area.bottom - height) / 2, width, height, TRUE);
}
#endif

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
#ifdef PELINKS_WINDOWS_MOBILE
	int width, height;
	WNDPROC value_proc;
#endif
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
		char text[480];

		if (data->items[i])
			ce_shorten_text(data->items[i], text, sizeof(text), sizeof(label) / sizeof(label[0]));
		if (!data->items[i] || !ce_utf8_to_wide(text, label, sizeof(label) / sizeof(label[0])))
			ce_utf8_to_wide("(Untitled)", label, sizeof(label) / sizeof(label[0]));
		if (SendMessage(window, LB_ADDSTRING, 0, (LPARAM)label) < 0)
			return NULL;
	}
	SendMessage(window, LB_SETCURSEL, data->selected, 0);
	return window;
}

#ifdef PELINKS_WINDOWS_MOBILE
static void layout_dialog_controls(HWND dialog, const struct browser_dialog *data)
{
	RECT area;
	int button_width;

	GetClientRect(dialog, &area);
	button_width = (area.right - 28) / (data->removable ? 3 : 2);
	if (button_width > 65)
		button_width = 65;
	MoveWindow(GetDlgItem(dialog, VALUE_CONTROL), 8, 8,
		   area.right - 16, area.bottom - 46, TRUE);
	MoveWindow(GetDlgItem(dialog, IDOK), area.right - 14 - button_width * 2,
		   area.bottom - 32, button_width, 24, TRUE);
	MoveWindow(GetDlgItem(dialog, IDCANCEL), area.right - 8 - button_width,
		   area.bottom - 32, button_width, 24, TRUE);
	if (data->removable)
		MoveWindow(GetDlgItem(dialog, REMOVE_BUTTON), 8, area.bottom - 32,
			   button_width, 24, TRUE);
}
#endif

#ifdef PELINKS_WINDOWS_MOBILE
/* Windows Mobile gives Enter to the text or list, and neither one presses the default button. */
static LRESULT CALLBACK value_proc(HWND window, UINT message, WPARAM wp, LPARAM lp)
{
	HWND dialog = GetParent(window);
	struct browser_dialog *data = (struct browser_dialog *)GetWindowLong(dialog, DWL_USER);

	if (message == WM_KEYDOWN && wp == VK_RETURN) {
		/* A key held since the last dialog or the page doesn't count. */
		if (!(lp & KEY_REPEATED))
			SendMessage(dialog, WM_COMMAND, IDOK, (LPARAM)GetDlgItem(dialog, IDOK));
		return 0;
	}
	if (message == WM_CHAR && wp == '\r')
		return 0;
	return CallWindowProc(data->value_proc, window, message, wp, lp);
}
#endif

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
#ifdef PELINKS_WINDOWS_MOBILE
		GetWindowRect(dialog, &area);
		data->width = area.right - area.left;
		data->height = area.bottom - area.top;
		ce_mobile_fit_dialog(dialog, data->width, data->height);
#endif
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
#ifdef PELINKS_WINDOWS_MOBILE
		layout_dialog_controls(dialog, data);
#endif
		SetFocus(value);
#ifdef PELINKS_WINDOWS_MOBILE
		if (!data->multiline)
			data->value_proc = (WNDPROC)SetWindowLong(value, GWL_WNDPROC, (LONG)value_proc);
		if (data->text)
			ce_mobile_keyboard(1);
#endif
		return FALSE;
	}
#ifdef PELINKS_WINDOWS_MOBILE
	case WM_DISPLAYCHANGE:
	case WM_SETTINGCHANGE:
		data = (struct browser_dialog *)GetWindowLong(dialog, DWL_USER);
		if (data && GetDlgItem(dialog, VALUE_CONTROL)) {
			ce_mobile_fit_dialog(dialog, data->width, data->height);
			layout_dialog_controls(dialog, data);
		}
		return FALSE;
	case WM_DESTROY:
		data = (struct browser_dialog *)GetWindowLong(dialog, DWL_USER);
		if (data && data->text)
			ce_mobile_keyboard(0);
		break;
#endif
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
