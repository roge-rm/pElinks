#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "elinks.h"

#include "browser_dialog.h"
#include "browser_styles.h"
#include "browser_window.h"
#include "document.h"
#include "http.h"
#include "utf.h"

#define DIAL_TIMEOUT 60000UL

struct ce_ras_link dial_link;
RASENTRYNAME *network_profiles;
DWORD network_profile_count;

void network_menu(HWND window)
{
	HMENU menu;
	RASENTRYNAME *entries = NULL;
	DWORD count = 0;
	DWORD index;
#ifndef PELINKS_WINDOWS_MOBILE
	POINT point;
#endif
	DWORD error;

	ce_ras_check(&dial_link, &error);
	if (ce_ras_profiles(&entries, &count)) {
		show_message(window, L"Could not read Remote Networking profiles.");
		return;
	}
	if (!count && !dial_link.owned) {
		free(entries);
		show_message(window, L"Create a profile in Remote Networking.");
		return;
	}
	menu = CreatePopupMenu();
	if (!menu) {
		free(entries);
		return;
	}
	if (*ce_library_profile(library) && !dial_link.owned)
		AppendMenu(menu, MF_STRING, COMMAND_RECONNECT, L"Reconnect");
	for (index = 0; index < count; ++index)
		AppendMenu(menu, MF_STRING, COMMAND_PROFILE + index, entries[index].szEntryName);
	if (dial_link.owned)
		AppendMenu(menu, MF_STRING, COMMAND_DISCONNECT, L"Disconnect");
	free(network_profiles);
	network_profiles = entries;
	network_profile_count = count;
#ifdef PELINKS_WINDOWS_MOBILE
	mobile_popup(window, menu, toolbar_settings & TOOLBAR_TWO_ROWS ? COMMAND_CONNECT : COMMAND_BROWSE);
#else
	point.x = 0;
	point.y = TOOLBAR_HEIGHT - 1;
	ClientToScreen(toolbar_button(COMMAND_CONNECT)->window, &point);
	TrackPopupMenuEx(menu, TPM_LEFTALIGN | TPM_TOPALIGN, point.x, point.y, window, NULL);
#endif
	DestroyMenu(menu);
	SetFocus(window);
}

struct dial_dialog {
	const WCHAR *profile;
	const WCHAR *progress;
	HWND status;
	HWND button;
	DWORD started;
	time_t started_at;
	int finished;
	int connected;
#ifdef PELINKS_WINDOWS_MOBILE
	int width, height;
#endif
};

static const WCHAR *dial_progress(RASCONNSTATE state)
{
	switch (state) {
	case RASCS_OpenPort:
	case RASCS_PortOpened:
		return L"Opening modem port...";
	case RASCS_ConnectDevice:
		return L"Dialling...";
	case RASCS_DeviceConnected:
	case RASCS_AllDevicesConnected:
		return L"Negotiating the link...";
	case RASCS_Authenticate:
	case RASCS_AuthNotify:
	case RASCS_AuthRetry:
	case RASCS_ReAuthenticate:
		return L"Signing in...";
	case RASCS_AuthProject:
	case RASCS_Authenticated:
	case RASCS_Projected:
		return L"Setting up the network...";
	default:
		return L"Establishing connection...";
	}
}

static void finish_dial(HWND dialog, struct dial_dialog *data, const WCHAR *message)
{
	KillTimer(dialog, ACTIVITY_TIMER);
	data->finished = 1;
	SetWindowText(data->status, message);
	SetWindowText(data->button, L"OK");
}

static void dial_failed(HWND dialog, struct dial_dialog *data, DWORD error)
{
	WCHAR message[80];

	wsprintfW(message, L"Could not connect (Remote Networking error %lu).", error);
	finish_dial(dialog, data, message);
}

static BOOL CALLBACK dial_dialog_proc(HWND dialog, UINT message, WPARAM wp, LPARAM lp)
{
	struct dial_dialog *data = (struct dial_dialog *)GetWindowLong(dialog, DWL_USER);

	switch (message) {
	case WM_INITDIALOG: {
		RECT area;
		DWORD error;

		data = (struct dial_dialog *)lp;
		SetWindowLong(dialog, DWL_USER, (LONG)data);
		SetWindowText(dialog, L"Remote Networking");
#ifdef PELINKS_WINDOWS_MOBILE
		GetWindowRect(dialog, &area);
		data->width = area.right - area.left;
		data->height = area.bottom - area.top;
		ce_mobile_fit_dialog(dialog, data->width, data->height);
#endif
		GetClientRect(dialog, &area);
		data->progress = dial_progress(RASCS_OpenPort);
		data->status = CreateWindow(L"STATIC", data->progress,
					   WS_CHILD | WS_VISIBLE, 8, 8, area.right - 16,
					   area.bottom - 42, dialog, NULL, browser_instance, NULL);
		data->button = CreateWindow(L"BUTTON", L"Cancel",
					   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
					   area.right - 65, area.bottom - 31, 57, 23,
					   dialog, (HMENU)IDCANCEL, browser_instance, NULL);
		if (!data->status || !data->button || !SetTimer(dialog, ACTIVITY_TIMER, 200, NULL)) {
			EndDialog(dialog, -1);
			return TRUE;
		}
		SendMessage(data->status, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FONT), FALSE);
		SendMessage(data->button, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FONT), FALSE);
		data->started = GetTickCount();
		data->started_at = time(NULL);
		error = ce_ras_dial(&dial_link, dialog, data->profile);
		if (error)
			dial_failed(dialog, data, error);
		return TRUE;
	}
#ifdef PELINKS_WINDOWS_MOBILE
	case WM_DISPLAYCHANGE:
	case WM_SETTINGCHANGE:
		if (data && data->status && data->button) {
			RECT area;

			ce_mobile_fit_dialog(dialog, data->width, data->height);
			GetClientRect(dialog, &area);
			MoveWindow(data->status, 8, 8, area.right - 16, area.bottom - 42, TRUE);
			MoveWindow(data->button, area.right - 65, area.bottom - 31, 57, 23, TRUE);
		}
		return FALSE;
#endif
	case WM_TIMER: {
		DWORD error;
		enum ce_ras_state state;
		time_t now;

		if (wp != ACTIVITY_TIMER || data->finished)
			break;
		state = ce_ras_check(&dial_link, &error);
		now = time(NULL);
		if (state == CE_RAS_CONNECTED) {
			data->connected = 1;
			finish_dial(dialog, data, L"Connected.");
		} else if (state != CE_RAS_DIALLING) {
			if (error)
				dial_failed(dialog, data, error);
			else
				finish_dial(dialog, data, L"Could not connect.");
		} else if (GetTickCount() - data->started >= DIAL_TIMEOUT ||
			   (data->started_at > 0 && now > data->started_at &&
			    (unsigned long)(now - data->started_at) >= DIAL_TIMEOUT / 1000)) {
			ce_ras_disconnect(&dial_link);
			finish_dial(dialog, data, L"The dial-up connection timed out.");
		} else {
			const WCHAR *progress = dial_progress(dial_link.progress);

			if (progress != data->progress) {
				data->progress = progress;
				SetWindowText(data->status, progress);
			}
		}
		return TRUE;
	}
	case WM_COMMAND:
		if (LOWORD(wp) != IDCANCEL && LOWORD(wp) != IDOK)
			break;
		/* Fall through. */
	case WM_CLOSE:
		if (!data->finished) {
			DWORD error = ce_ras_disconnect(&dial_link);

			if (error) {
				SetWindowText(data->status, L"Could not cancel dialling.");
				return TRUE;
			}
		}
		KillTimer(dialog, ACTIVITY_TIMER);
		EndDialog(dialog, IDOK);
		return TRUE;
	}
	return FALSE;
}

void dial_profile(HWND window, const WCHAR *profile)
{
	DWORD storage[8] = { 0 };
	DLGTEMPLATE *layout = (DLGTEMPLATE *)storage;
	struct dial_dialog data = { 0 };
	DWORD error;
	int result;

	ce_ras_check(&dial_link, &error);
	if (dial_link.owned) {
		show_message(window, dial_link.hanging_up ? L"Disconnecting..." :
			     L"Disconnect before dialling another profile.");
		return;
	}

	data.profile = profile;
	layout->style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
	layout->cx = 180;
	layout->cy = 52;
	begin_page_action(window);
	result = DialogBoxIndirectParam(browser_instance, layout, window, dial_dialog_proc, (LPARAM)&data);
	if (result == -1) {
		show_message(window, L"Could not open the dial-up dialog.");
	} else if (data.connected) {
		char name[CE_LIBRARY_PROFILE_SIZE];

		if (ce_wide_to_utf8(profile, name, sizeof(name)) &&
		    strcmp(name, ce_library_profile(library)))
			ce_library_set_profile(library, name);
	}
	last_activity_tick = GetTickCount();
	last_activity_time = time(NULL);
	if (dial_link.hanging_up)
		start_activity_timer(window);
	end_page_action(window);
	SetFocus(window);
}

void disconnect_profile(HWND window)
{
	DWORD error;

	cancel_request(window);
	stop_image_request();
	ce_stylesheets_close(stylesheets);
	stylesheets = NULL;
	stylesheets_changed = 0;
	next_image = ce_page_image_count(page);
	ce_http_disconnect_idle();

	ce_ras_check(&dial_link, &error);
	if (ce_ras_disconnect(&dial_link)) {
		show_message(window, L"Could not disconnect.");
	} else {
		start_activity_timer(window);
		set_title(window);
	}
}
