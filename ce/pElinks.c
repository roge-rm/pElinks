#include <windows.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "elinks.h"
#include "alternate.h"
#include "document/forms.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "terminal/color.h"
#include "terminal/draw.h"
#include "util/string.h"

#include "browser_cookie.h"
#include "browser_dialog.h"
#include "browser_find.h"
#include "browser_form.h"
#include "browser_history.h"
#include "browser_state.h"
#include "browser_styles.h"
#include "browser_toolbar.h"
#include "browser_memory.h"
#include "browser_save.h"
#include "browser_xbel.h"
#include "compat/stdlib_extra.h"
#include "util/box.h"

#include "document.h"
#include "http.h"
#include "image_bitmap.h"
#include "image_decode.h"
#include "net.h"
#include "net_ras.h"
#include "tls.h"
#include "tls_platform.h"

#include "utf.h"

#define URL_CAPACITY CE_LIBRARY_URL_SIZE
#define APP_NAME L"pElinks"
#define PAGE_LIMIT (128UL * 1024)
#ifdef PELINKS_WINDOWS_MOBILE
#define TOOLBAR_HEIGHT 28
#else
#define TOOLBAR_HEIGHT 24
#endif
#define NAV_HEIGHT TOOLBAR_HEIGHT
#define ADDRESS_CAPACITY (URL_CAPACITY - 1)
#define ACTIVITY_TIMER 1
#define WAKE_GAP 35000UL
#define DIAL_TIMEOUT 60000UL
#define COMMAND_GO 101
#define COMMAND_CONNECT 102
#define COMMAND_DISCONNECT 103
#define COMMAND_FILE 104
#define COMMAND_BROWSE 105
#define COMMAND_BACK 106
#define COMMAND_FORWARD 107
#define COMMAND_BOOKMARKS 108
#define COMMAND_ADD_BOOKMARK 109
#define COMMAND_HISTORY 110
#define COMMAND_FIND 111
#define COMMAND_SAVE 112
#define COMMAND_RECONNECT 113
#define COMMAND_IMAGES 114
#define CONTROL_FORM_EDIT 115
#define COMMAND_CLOSE 116
#define CONTROL_ADDRESS 117
#define COMMAND_ADDRESS 118
#define COMMAND_PROXY 119
#define COMMAND_SAVE_HISTORY 120
#define COMMAND_KEEP_COOKIES 121
#define COMMAND_CLEAR_HISTORY 122
#define COMMAND_CLEAR_COOKIES 123
#define COMMAND_TAB_NEW 124
#define COMMAND_TAB_SWITCH 125
#define COMMAND_TAB_CLOSE 126
#define COMMAND_CSS 127
#define COMMAND_EXTERNAL_CSS 128
#define COMMAND_IMPORT_BOOKMARKS 129
#define COMMAND_EXPORT_BOOKMARKS 130
#define COMMAND_CLEAR_GEMINI 131
#define COMMAND_STOP 132
#define COMMAND_OPEN_LOCAL 133
#ifdef PELINKS_WINDOWS_MOBILE
#define COMMAND_TOOLBAR_TOP 134
#define COMMAND_TOOLBAR_BOTTOM 135
#define COMMAND_TOOLBAR_ONE_ROW 136
#define COMMAND_TOOLBAR_TWO_ROWS 137
#define TOOLBAR_BOTTOM 1
#define TOOLBAR_TWO_ROWS 2
#endif
#define COMMAND_PROFILE 200
#define TAB_LIMIT 3
#ifdef PELINKS_WINDOWS_MOBILE
#define TOOLBAR_BUTTON_WIDTH 28
#define TOOLBAR_GAP 2
#define TOOLBAR_INSET 1
#else
#define TOOLBAR_BUTTON_WIDTH 24
#define COMPACT_ADDRESS_WIDTH 130
#endif
#ifdef PELINKS_WINDOWS_MOBILE
#define MOBILE_REFLOW (WM_APP + 3)
#define MOBILE_RESTORE_EDITOR (WM_APP + 4)
#else
#define FINISH_FORM_EDIT (WM_APP + 1)
#define FINISH_ADDRESS_EDIT (WM_APP + 2)
#endif
#define FORM_TEXT_LIMIT 341
#define TEXT_RUN_LIMIT 64

enum navigation {
	NAV_RELAYOUT = -2,
	NAV_OPEN = -1
};

static struct ce_page *page;
static int show_images;
static int page_images_enabled;
static int next_image;
static HBITMAP image_bitmaps[CE_PAGE_IMAGE_LIMIT];
static struct ce_http_request *image_request;
static struct ce_stylesheets *stylesheets;
static int stylesheets_changed;
static unsigned int style_revision;
static unsigned int page_style_revision;
static struct ce_location current;
static struct ce_history history;
static struct ce_history recent_history;
static struct ce_library *library;
static struct ce_cookie_jar *cookies;
static HINSTANCE browser_instance;
static WCHAR search_text[129];
static struct ce_match search_match;
static int has_match;
static int page_modal_depth;
static int deferred_relayout;
static int deferred_memory_release;
static int deferred_close;
static int columns = 72;
static int rows = 16;
static int cell_width = 8;
static int cell_height = 12;
static int fixed_pitch;
static HFONT font;
static WCHAR header_title[128] = APP_NAME;
static int header_title_length = sizeof(APP_NAME) / sizeof(WCHAR) - 1;
static HWND address_entry;
static HWND address_button;
/* Beside the page only, so the toolbar rows get the full width. */
static HWND page_scroll;
static int page_scroll_visible;
static int address_editing;
#ifdef PELINKS_WINDOWS_MOBILE
static unsigned int toolbar_settings;
#endif
static struct toolbar_button {
	unsigned int command;
	enum ce_toolbar_icon icon;
	const WCHAR *name;
	HWND window;
	int enabled;
} toolbar_buttons[] = {
#ifndef PELINKS_WINDOWS_MOBILE
	{ COMMAND_ADDRESS, CE_TOOLBAR_ADDRESS, L"Address" },
#endif
	{ COMMAND_BACK, CE_TOOLBAR_BACK, L"Back" },
	{ COMMAND_FORWARD, CE_TOOLBAR_FORWARD, L"Forward" },
	{ COMMAND_GO, CE_TOOLBAR_RELOAD, L"Reload" },
	{ COMMAND_FIND, CE_TOOLBAR_FIND, L"Find" },
	{ COMMAND_BOOKMARKS, CE_TOOLBAR_BOOKMARKS, L"Bookmarks" },
	{ COMMAND_STOP, CE_TOOLBAR_STOP, L"Stop" },
	{ COMMAND_FILE, CE_TOOLBAR_OPEN, L"File" },
	{ COMMAND_CONNECT, CE_TOOLBAR_CONNECT, L"Connect" },
	{ COMMAND_BROWSE, CE_TOOLBAR_BROWSE, L"Browse" },
	{ COMMAND_CLOSE, CE_TOOLBAR_CLOSE, L"Close" }
};
static HWND form_entry;
static int form_entry_link;
static int form_entry_busy;
static struct ce_http_request *pending_request;
static struct ce_http_request *displayed_request;
static struct ce_alternate_request *alternate_pending;
static struct ce_alternate_request *alternate_displayed;
static int alternate_private;
static struct ce_download download;
static int download_prompted;
static int pending_navigation;
static enum ce_http_stage last_stage;
static DWORD securing_started;
static DWORD securing_seconds;
static unsigned long last_received;
static unsigned long last_activity_tick;
static time_t last_activity_time;
static struct ce_ras_link dial_link;
static RASENTRYNAME *network_profiles;
static DWORD network_profile_count;

static struct {
	unsigned int save_history;
	unsigned int keep_cookies;
	unsigned int css;
	unsigned int external_css;
	char proxy[260];
} settings;

struct browser_tab {
	struct ce_page *page;
	struct ce_http_request *response;
	struct ce_alternate_request *alternate;
	struct ce_stylesheets *stylesheets;
	struct ce_location location;
	struct ce_history history;
	HBITMAP bitmaps[CE_PAGE_IMAGE_LIMIT];
	int next_image;
	int page_images_enabled;
	int stylesheets_changed;
	unsigned int page_style_revision;
};

/* The visible tab is held by the window globals. Its slot is empty. */
static struct browser_tab tabs[TAB_LIMIT];
static int tab_count = 1;
static int active_tab;

int errline;
const char *errfile;
int assert_failed;

void elinks_internal(const char *format, ...)
{
	(void)format;
	OutputDebugString(L"pElinks: internal ELinks error\r\n");
}

static void show_message(HWND window, const wchar_t *message)
{
	MessageBox(window, message, APP_NAME, MB_OK | MB_ICONEXCLAMATION);
	SetFocus(window);
}

static void clear_private(void *data, size_t size)
{
	volatile unsigned char *bytes = data;

	while (size--)
		*bytes++ = 0;
}

static int loading_page(void)
{
	return pending_request || alternate_pending;
}

static const struct ce_http_response *displayed_response(void)
{
	if (displayed_request)
		return ce_http_response(displayed_request);
	return alternate_displayed ? ce_alternate_response(alternate_displayed) : NULL;
}

static void clear_displayed_response(void)
{
	ce_http_close(displayed_request);
	displayed_request = NULL;
	ce_alternate_close(alternate_displayed);
	alternate_displayed = NULL;
}

static int hex_digit(int value)
{
	if (value >= '0' && value <= '9')
		return value - '0';
	if (value >= 'a' && value <= 'f')
		return value - 'a' + 10;
	if (value >= 'A' && value <= 'F')
		return value - 'A' + 10;
	return -1;
}

static int file_path(const char *url, WCHAR path[MAX_PATH])
{
	char utf8[URL_CAPACITY];
	unsigned int offset = 0;

	/* Accept only local absolute file URIs. */
	if (strncmp(url, "file:///", 8))
		return 0;
	url += 7;
	while (*url && *url != '#' && *url != '?') {
		unsigned char value = *url++;

		if (value == '%') {
			int high = hex_digit((unsigned char)url[0]);
			int low = high >= 0 ? hex_digit((unsigned char)url[1]) : -1;

			if (low < 0)
				return 0;
			value = (unsigned char)((high << 4) | low);
			url += 2;
			if (!value)
				return 0;
		}
		if (offset + 1 >= sizeof(utf8))
			return 0;
		utf8[offset++] = value == '/' ? '\\' : value;
	}
	utf8[offset] = 0;
	return ce_utf8_to_wide(utf8, path, MAX_PATH);
}

static int file_url(const WCHAR *path, char url[URL_CAPACITY])
{
	static const char digits[] = "0123456789ABCDEF";
	char utf8[MAX_PATH * 3];
	char *out = url + 7;
	const unsigned char *scan = (const unsigned char *)utf8;

	if (*path != '\\' && *path != '/')
		return 0;
	if (!ce_wide_to_utf8(path, utf8, sizeof(utf8)))
		return 0;
	memcpy(url, "file://", 7);
	while (*scan) {
		unsigned char value = *scan++;

		if ((value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z') ||
		    (value >= '0' && value <= '9') || value == '-' || value == '.' ||
		    value == '_' || value == '~' || value == '/' || value == '\\') {
			*out++ = value == '\\' ? '/' : value;
		} else {
			if (out > url + URL_CAPACITY - 4)
				return 0;
			*out++ = '%';
			*out++ = digits[value >> 4];
			*out++ = digits[value & 15];
		}
		if (out >= url + URL_CAPACITY)
			return 0;
	}
	*out = 0;
	return 1;
}

static char *read_file(const WCHAR *path, DWORD *length, DWORD limit)
{
	HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL,
				 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	char *source = NULL;
	DWORD read;

	if (file == INVALID_HANDLE_VALUE)
		return NULL;
	*length = GetFileSize(file, NULL);
	if (*length <= limit) {
		source = malloc(*length + 1);
		if (source) {
			if (!ReadFile(file, source, *length, &read, NULL) || read != *length) {
				free(source);
				source = NULL;
			} else {
				source[*length] = 0;
			}
		}
	}
	CloseHandle(file);
	return source;
}

static struct toolbar_button *toolbar_button(unsigned int command)
{
	unsigned int index;

	for (index = 0; index < sizeof_array(toolbar_buttons); ++index)
		if (toolbar_buttons[index].command == command)
			return &toolbar_buttons[index];
	return NULL;
}

#ifdef PELINKS_WINDOWS_MOBILE
enum { TOOLBAR_SHORTCUT_COUNT = sizeof_array(toolbar_buttons) - 1 };

static int mobile_toolbar_button_width(int width)
{
	if (!(toolbar_settings & TOOLBAR_TWO_ROWS))
		return TOOLBAR_BUTTON_WIDTH;
	return int_max(1, (width - 2 * TOOLBAR_INSET -
			   (TOOLBAR_SHORTCUT_COUNT - 1) * TOOLBAR_GAP) / TOOLBAR_SHORTCUT_COUNT);
}

static int mobile_toolbar_left(int width, int button_width)
{
	int shortcut_width = TOOLBAR_SHORTCUT_COUNT * button_width +
			     (TOOLBAR_SHORTCUT_COUNT - 1) * TOOLBAR_GAP;

	return toolbar_settings & TOOLBAR_TWO_ROWS ?
		int_max(0, (width - shortcut_width) / 2) : TOOLBAR_INSET;
}
#endif

static int header_buttons_start(int width)
{
#ifdef PELINKS_WINDOWS_MOBILE
	int button_width = mobile_toolbar_button_width(width);

	if (toolbar_settings & TOOLBAR_TWO_ROWS)
		return mobile_toolbar_left(width, button_width) +
		       (TOOLBAR_SHORTCUT_COUNT - 1) * (button_width + TOOLBAR_GAP);
	return width - TOOLBAR_INSET - 2 * button_width - TOOLBAR_GAP;
#else
	return width - int_min(TOOLBAR_BUTTON_WIDTH * sizeof_array(toolbar_buttons),
			       width * 2 / 3) - 1;
#endif
}

static void update_toolbar(void);

static int header_title_width(int width)
{
#ifdef PELINKS_WINDOWS_MOBILE
	(void)width;
	return 0;
#else
	int available = header_buttons_start(width);

	return available - int_min(COMPACT_ADDRESS_WIDTH, available / 2) - 4;
#endif
}

static void display_title(HWND window, const WCHAR *title)
{
	RECT area;

	for (header_title_length = 0; header_title_length < sizeof_array(header_title) &&
	     title[header_title_length]; ++header_title_length)
		header_title[header_title_length] = title[header_title_length];
	SetWindowText(window, title);
	update_toolbar();
	if (address_editing)
		return;
	GetClientRect(window, &area);
	area.right = header_title_width(area.right);
	area.bottom = TOOLBAR_HEIGHT;
	InvalidateRect(window, &area, FALSE);
}

static void show_securing_progress(HWND window, DWORD now)
{
	DWORD seconds;
	WCHAR title[48];

	if (last_stage != CE_HTTP_TLS) {
		last_stage = CE_HTTP_TLS;
		securing_started = now;
		securing_seconds = 0;
		display_title(window, L"Securing connection");
	}
	seconds = (now - securing_started) / 1000;
	if (seconds != securing_seconds) {
		securing_seconds = seconds;
		wsprintfW(title, L"Securing connection (%lu s)", seconds);
		display_title(window, title);
	}
}

static void set_title(HWND window)
{
	WCHAR title[128];
	const char *text = page ? ce_page_title(page) : NULL;

	if (text && ce_utf8_to_wide(text, title, sizeof_array(title)))
		display_title(window, title);
	else
		display_title(window, APP_NAME);
}

static int scroll_limit(void)
{
	return page ? int_max(0, ce_page_height(page) - rows) : 0;
}

#ifdef PELINKS_WINDOWS_MOBILE
static int toolbar_height(void)
{
	return TOOLBAR_HEIGHT * (toolbar_settings & TOOLBAR_TWO_ROWS ? 2 : 1);
}

static int address_row_y(int height)
{
	return toolbar_settings & TOOLBAR_BOTTOM ? int_max(0, height - TOOLBAR_HEIGHT) : 0;
}

static void mobile_popup(HWND window, HMENU menu, unsigned int command)
{
	HWND button = toolbar_button(command)->window;
	RECT bounds;
	POINT point;
	UINT flags = TPM_RIGHTALIGN;

	GetClientRect(button, &bounds);
	point.x = bounds.right - 1;
	if (toolbar_settings & TOOLBAR_BOTTOM) {
		point.y = 0;
		flags |= TPM_BOTTOMALIGN;
	} else {
		point.y = bounds.bottom - 1;
		flags |= TPM_TOPALIGN;
	}
	ClientToScreen(button, &point);
	TrackPopupMenuEx(menu, flags, point.x, point.y, window, NULL);
}
#endif

static void page_rectangle(HWND window, RECT *rectangle)
{
	GetClientRect(window, rectangle);
#ifdef PELINKS_WINDOWS_MOBILE
	if (toolbar_settings & TOOLBAR_BOTTOM)
		rectangle->bottom = int_max(0, rectangle->bottom - toolbar_height());
	else
		rectangle->top = int_min(rectangle->bottom, toolbar_height());
#else
	rectangle->top = int_min(rectangle->bottom, NAV_HEIGHT);
#endif
	rectangle->right = int_max(rectangle->left, rectangle->right - GetSystemMetrics(SM_CXVSCROLL));
}

static void sync_page_scroll(HWND window)
{
	SCROLLINFO bar = { 0 };
	int visible = scroll_limit() > 0;

	if (visible != page_scroll_visible) {
		page_scroll_visible = visible;
		if (!visible) {
			RECT gutter, client;

			if (GetFocus() == page_scroll)
				SetFocus(window);
			ShowWindow(page_scroll, SW_HIDE);
			page_rectangle(window, &gutter);
			GetClientRect(window, &client);
			gutter.left = gutter.right;
			gutter.right = client.right;
			InvalidateRect(window, &gutter, FALSE);
		} else {
			ShowWindow(page_scroll, SW_SHOWNA);
		}
	}
	if (!visible)
		return;

	bar.cbSize = sizeof(bar);
	bar.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
	bar.nMax = ce_page_height(page) - 1;
	bar.nPage = rows;
	bar.nPos = current.top;
	SetScrollInfo(page_scroll, SB_CTL, &bar, TRUE);
}

static void refresh_page(HWND window)
{
	RECT rectangle;

	current.top = int_max(0, int_min(current.top, scroll_limit()));
	sync_page_scroll(window);
	page_rectangle(window, &rectangle);
	InvalidateRect(window, &rectangle, FALSE);
}

static void invalidate_cells(HWND window, int x, int y, int width, int height)
{
	RECT page_area, rectangle;

	page_rectangle(window, &page_area);
	rectangle.left = int_max(0, x) * cell_width;
	rectangle.right = int_min(page_area.right, (x + width) * cell_width);
	rectangle.top = page_area.top + int_max(0, y - current.top) * cell_height;
	rectangle.bottom = int_min(page_area.bottom, page_area.top +
				   int_min(rows, y + height - current.top) * cell_height);
	if (rectangle.left < rectangle.right && rectangle.top < rectangle.bottom)
		InvalidateRect(window, &rectangle, FALSE);
}

static void invalidate_link(HWND window, int link)
{
	struct el_box bounds;

	if (ce_page_link_bounds(page, link, &bounds))
		invalidate_cells(window, bounds.x, bounds.y, bounds.width, bounds.height);
}

static int finish_form_edit(HWND window, int save)
{
	HWND entry = form_entry;
	const struct el_form_control *field;

	if (!entry)
		return 1;
	if (form_entry_busy)
		return 0;
	field = ce_page_form_control(page, form_entry_link);
	if (save && field && SendMessage(entry, EM_GETMODIFY, 0, 0)) {
		WCHAR text[FORM_TEXT_LIMIT * 2 + 1];
		char value[FORM_TEXT_LIMIT * 3 + 1];

		text[0] = 0;
		GetWindowText(entry, text, sizeof_array(text));
		if (field->type == FC_TEXTAREA) {
			WCHAR *read = text, *write = text;

			while (*read) {
				if (*read == L'\r' && read[1] == L'\n')
					++read;
				*write++ = *read++;
			}
			*write = 0;
		}
		if (!ce_wide_to_utf8(text, value, sizeof(value)) ||
		    !ce_page_form_set_text(page, field, value)) {
			form_entry_busy = 1;
			MessageBox(window, L"Could not change the form field.", APP_NAME,
				   MB_OK | MB_ICONEXCLAMATION);
			SetFocus(entry);
			form_entry_busy = 0;
			return 0;
		}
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

static void scroll_page(HWND window, int old_top)
{
	RECT rectangle;
	int delta;

	current.top = int_max(0, int_min(current.top, scroll_limit()));
	delta = old_top - current.top;
	if (!delta)
		return;
	sync_page_scroll(window);
	page_rectangle(window, &rectangle);
	rectangle.bottom = int_min(rectangle.bottom, rectangle.top + rows * cell_height);

	/* Leave pending paint in place and draw the new view from scratch. */
	if (delta <= -rows || delta >= rows || GetUpdateRect(window, NULL, FALSE) ||
	    !ScrollWindowEx(window, 0, delta * cell_height, &rectangle, &rectangle,
			    NULL, NULL, SW_INVALIDATE))
		refresh_page(window);
}

static void show_address(const char *url)
{
	struct uri *uri;
	WCHAR address[254];
	char host[254];
	const WCHAR *label = L"Address...";

	if (!c_strncasecmp(url, "file:", 5)) {
		SetWindowText(address_button, L"Local file");
		return;
	}
	uri = *url ? get_uri((char *)url, URI_BASE) : NULL;
	if (uri && uri->hostlen && uri->hostlen < sizeof(host)) {
		memcpy(host, uri->host, uri->hostlen);
		host[uri->hostlen] = 0;
		if (ce_utf8_to_wide(host, address, sizeof_array(address)))
			label = address;
	}
	if (uri)
		done_uri(uri);
	SetWindowText(address_button, label);
}

static void layout_address(int width, int height)
{
#ifdef PELINKS_WINDOWS_MOBILE
	int button_width = mobile_toolbar_button_width(width);
	int entry_start = mobile_toolbar_left(width, button_width);
	int right = header_buttons_start(width) - TOOLBAR_GAP;
	int top = address_row_y(height) + 1;
	int start;

	if (!(toolbar_settings & TOOLBAR_TWO_ROWS))
		entry_start += 2 * (button_width + TOOLBAR_GAP);
	start = entry_start;
#else
	int right = header_buttons_start(width) - 2;
	int entry_start = 1;
	int start = header_title_width(width) + 2;
	int top = 1;

	(void)height;
#endif

	MoveWindow(address_button, start, top, int_max(1, right - start), TOOLBAR_HEIGHT - 2, TRUE);
	MoveWindow(address_entry, entry_start, top, int_max(1, right - entry_start),
		   TOOLBAR_HEIGHT - 2, TRUE);
}

static void switch_address(HWND window, int editing)
{
	RECT area;
#ifndef PELINKS_WINDOWS_MOBILE
	HWND go = toolbar_button(COMMAND_GO)->window;
#endif

	address_editing = editing;
#ifdef PELINKS_WINDOWS_MOBILE
	update_toolbar();
#else
	SetWindowText(go, editing ? L"Go" : L"Reload");
	InvalidateRect(go, NULL, FALSE);
#endif
	ShowWindow(editing ? address_button : address_entry, SW_HIDE);
	ShowWindow(editing ? address_entry : address_button, SW_SHOWNA);
	GetClientRect(window, &area);
	area.right = header_buttons_start(area.right);
#ifdef PELINKS_WINDOWS_MOBILE
	area.top = address_row_y(area.bottom);
	area.bottom = area.top + TOOLBAR_HEIGHT;
#else
	area.bottom = TOOLBAR_HEIGHT;
#endif
	InvalidateRect(window, &area, FALSE);
}

static void edit_address(HWND window)
{
	if (!address_editing) {
		WCHAR address[ADDRESS_CAPACITY + 1];

		if (!ce_utf8_to_wide(current.url, address, sizeof_array(address)))
			address[0] = 0;
		SetWindowText(address_entry, address);
		switch_address(window, 1);
	}
	SetFocus(address_entry);
	SendMessage(address_entry, EM_SETSEL, 0, -1);
#ifdef PELINKS_WINDOWS_MOBILE
	ce_mobile_keyboard(1);
#endif
}

static void finish_address(HWND window)
{
	if (address_editing) {
		if (GetFocus() == address_entry)
			SetFocus(window);
		switch_address(window, 0);
#ifdef PELINKS_WINDOWS_MOBILE
		ce_mobile_keyboard(0);
#endif
	}
}

static void stop_image_request(void)
{
	ce_http_close(image_request);
	image_request = NULL;
}

static void clear_images(void)
{
	int index;

	stop_image_request();
	for (index = 0; index < CE_PAGE_IMAGE_LIMIT; ++index) {
		if (image_bitmaps[index])
			DeleteObject(image_bitmaps[index]);
		image_bitmaps[index] = NULL;
	}
	next_image = 0;
}

static int images_pending(void)
{
	return show_images && page_images_enabled && next_image < ce_page_image_count(page);
}

static int styles_pending(void)
{
	return settings.css && settings.external_css && ce_stylesheets_pending(stylesheets);
}

static int loading_content(void)
{
	return loading_page() || images_pending() || styles_pending();
}

static void enable_toolbar_button(unsigned int command, int enabled)
{
	struct toolbar_button *button = toolbar_button(command);

	if (button->window && button->enabled != enabled) {
		button->enabled = enabled;
		EnableWindow(button->window, enabled);
	}
}

static void update_toolbar(void)
{
#ifdef PELINKS_WINDOWS_MOBILE
	struct toolbar_button *go = toolbar_button(COMMAND_GO);
	enum ce_toolbar_icon icon = address_editing ? CE_TOOLBAR_GO :
		(!(toolbar_settings & TOOLBAR_TWO_ROWS) && loading_content()) ?
			CE_TOOLBAR_STOP : CE_TOOLBAR_RELOAD;

	if (go->window && go->icon != icon) {
		go->icon = icon;
		SetWindowText(go->window, icon == CE_TOOLBAR_GO ? L"Go" :
			      icon == CE_TOOLBAR_STOP ? L"Stop" : L"Reload");
		InvalidateRect(go->window, NULL, FALSE);
	}
#endif
	enable_toolbar_button(COMMAND_BACK, history.selected > 0);
	enable_toolbar_button(COMMAND_FORWARD, history.selected + 1 < history.count);
	enable_toolbar_button(COMMAND_FIND, page != NULL);
	enable_toolbar_button(COMMAND_STOP, loading_content());
}

static void display_image(HWND window, const struct ce_inline_image *image,
			  const char *source, unsigned int length)
{
	int width = image->columns * cell_width;
	int height = image->rows * cell_height;
	unsigned char *grey = ce_image_decode(source, length, width, height);

	if (!grey)
		return;
	image_bitmaps[next_image] = ce_image_bitmap(grey, width, height);
	free(grey);
	if (image_bitmaps[next_image])
		invalidate_cells(window, image->column, image->row, image->columns, image->rows);
}

static void step_images(HWND window, unsigned long now)
{
	const struct ce_inline_image *image = ce_page_image(page, next_image);
	int local_page = !c_strncasecmp(current.url, "file:", 5);
	int secure_page = !c_strncasecmp(current.url, "https:", 6);

	if (image_request) {
		enum ce_http_stage stage = ce_http_step(image_request, now);

		if (stage == CE_HTTP_COMPLETE) {
			const struct ce_http_response *response = ce_http_response(image_request);

			if (response->status == 200 && response->length > 0)
				display_image(window, image, response->body, response->length);
		} else if (stage != CE_HTTP_FAILED) {
			return;
		}
		stop_image_request();
	} else if (local_page && !c_strncasecmp(image->url, "file:", 5)) {
		WCHAR path[MAX_PATH];
		DWORD length;

		if (file_path(image->url, path) && path[1] != L'\\') {
			char *data = read_file(path, &length, CE_HTTP_MAX_IMAGE);

			if (data) {
				display_image(window, image, data, length);
				free(data);
			}
		}
	} else if (!local_page && (!c_strncasecmp(image->url, "https://", 8) ||
			    (!secure_page && !c_strncasecmp(image->url, "http://", 7)))) {
		image_request = ce_http_start_image(image->url, &ce_http_tls_backend, now);
		if (image_request)
			return;
	}
	++next_image;
}

static BOOL start_activity_timer(HWND window);

static void note_heap(void)
{
	struct ce_heap_stats stats;
	WCHAR message[80];

	ce_heap_measure(&stats);
	wsprintfW(message, L"pElinks heap: %lu live, %lu peak\r\n",
		  (unsigned long)stats.used, (unsigned long)stats.peak);
	OutputDebugString(message);
}

#ifdef PELINKS_WINDOWS_MOBILE
static void position_form_entry(HWND window);
#endif

static int display_page(HWND window, const char *url, char *header, char *source,
			unsigned int length, int navigation)
{
	struct ce_page *replacement;
	struct ce_stylesheets *next_stylesheets = NULL;
	char stable_url[URL_CAPACITY];
	enum ce_render_failure failure;
#ifdef PELINKS_WINDOWS_MOBILE
	int edit_link = -1;

	if (navigation == NAV_RELAYOUT && form_entry)
		edit_link = form_entry_link;
	if (edit_link < 0 && !finish_form_edit(window, 1))
#else
	if (!finish_form_edit(window, 1))
#endif
		return 0;
	if (strlen(url) >= sizeof(stable_url)) {
		show_message(window, L"The address is too long.");
		return 0;
	}
	strcpy(stable_url, url);
	if (!ce_heap_begin_render()) {
		set_title(window);
		show_message(window, L"Not enough memory to display the page.");
		return 0;
	}
	display_title(window, L"Rendering page");
	if (settings.css && settings.external_css)
		next_stylesheets = navigation == NAV_RELAYOUT && stylesheets ? stylesheets :
			ce_stylesheets_create(stable_url);
	replacement = ce_render_page(stable_url, header, source, length, columns, rows, show_images,
				     settings.css, next_stylesheets);
#ifdef PELINKS_WINDOWS_MOBILE
	if (replacement && page && navigation == NAV_RELAYOUT &&
	    !ce_page_copy_form_state(replacement, page, &edit_link)) {
		ce_close_page(replacement);
		replacement = NULL;
	}
#endif
	failure = ce_heap_end_render();
	if (!replacement || failure != CE_RENDER_OK) {
		const WCHAR *message;

		ce_close_page(replacement);
		if (next_stylesheets != stylesheets)
			ce_stylesheets_close(next_stylesheets);
		if (failure == CE_RENDER_TOO_TALL)
			message = L"The page has too many lines to display.";
		else if (failure == CE_RENDER_TOO_WIDE)
			message = L"The page is too wide to display.";
		else if (failure == CE_RENDER_NO_MEMORY)
			message = L"Not enough memory to display the page.";
		else
			message = L"Could not display the page.";
		set_title(window);
		show_message(window, message);
		return 0;
	}

	if (page && navigation != NAV_RELAYOUT)
		ce_history_update(&history, &current);
	if (stylesheets != next_stylesheets)
		ce_stylesheets_close(stylesheets);
	stylesheets = next_stylesheets;
	stylesheets_changed = 0;
	page_style_revision = style_revision;
	clear_images();
#ifdef PELINKS_WINDOWS_MOBILE
	if (page && navigation == NAV_RELAYOUT)
		ce_page_move_local_source(replacement, page);
#endif
	ce_close_page(page);
	page = replacement;
#ifdef PELINKS_WINDOWS_MOBILE
	if (form_entry && edit_link >= 0) {
		form_entry_link = edit_link;
		current.active = edit_link;
		position_form_entry(window);
	}
#endif
	page_images_enabled = show_images;
	strcpy(current.url, stable_url);
	{
		const char *title = ce_page_title(page);
		const struct ce_location *previous = ce_history_at(&history, navigation);

		current.title[0] = 0;
		if (title && strlen(title) < sizeof(current.title))
			strcpy(current.title, title);
		if (previous) {
			current.top = previous->top;
			current.active = previous->active;
		} else if (navigation != NAV_RELAYOUT) {
			current.top = int_max(0, ce_page_fragment(page));
			current.active = -1;
		}
	}
	if (current.active >= ce_page_link_count(page))
		current.active = -1;
	has_match = 0;
	if (navigation != NAV_RELAYOUT)
		ce_history_visit(&history, &current, navigation);
	if (navigation != NAV_RELAYOUT) {
		ce_history_record(&recent_history, &current);
		if (settings.save_history)
			ce_history_save(&recent_history);
	}
	show_address(current.url);
	set_title(window);
	refresh_page(window);
	if (images_pending() || styles_pending())
		start_activity_timer(window);
	return 1;
}

static int open_local(HWND window, const char *url, int navigation)
{
	WCHAR path[MAX_PATH];
	DWORD length;
	char *source;
	int success;

	if (!file_path(url, path)) {
		show_message(window, L"Enter a web address or open a local HTML file.");
		return 0;
	}
	source = read_file(path, &length, PAGE_LIMIT);
	if (!source) {
		show_message(window, L"Could not read the HTML file. The size limit is 128 KB.");
		return 0;
	}
	success = display_page(window, url, NULL, source, length, navigation);
#ifdef PELINKS_WINDOWS_MOBILE
	if (success)
		ce_page_take_local_source(page, source, length);
	else
#endif
		free(source);
	if (success)
		clear_displayed_response();
	return success;
}

static const WCHAR *request_error(enum ce_http_error error)
{
	switch (error) {
	case CE_HTTP_BAD_URL: return L"Invalid web address.";
	case CE_HTTP_NO_TLS: return L"HTTPS support is unavailable in this build.";
	case CE_HTTP_INSECURE_REDIRECT: return L"The site redirected through an unsafe address.";
	case CE_HTTP_TOO_MANY_REDIRECTS: return L"The site redirected too many times.";
	case CE_HTTP_LOOKUP_ERROR: return L"Could not find the server. Check the network connection.";
	case CE_HTTP_CONNECT_ERROR: return L"Could not reach the server. Check the network connection.";
	case CE_HTTP_PROXY_ERROR: return L"The proxy refused the connection.";
	case CE_HTTP_TLS_ERROR: return L"Could not establish a secure connection.";
	case CE_HTTP_IO_ERROR: return L"The connection was interrupted.";
	case CE_HTTP_TIMEOUT: return L"The server did not respond in time.";
	case CE_HTTP_BAD_RESPONSE: return L"The server sent an invalid response.";
	case CE_HTTP_UNSUPPORTED_ENCODING: return L"The server used an unsupported encoding.";
	case CE_HTTP_TOO_LARGE: return L"The response is too large.";
	case CE_HTTP_FILE_ERROR: return L"Could not save the download.";
	case CE_HTTP_NO_MEMORY: return L"Out of memory.";
	default: return L"Could not load the page.";
	}
}

static void cancel_request(HWND window)
{
	ce_http_close(pending_request);
	pending_request = NULL;
	ce_alternate_close(alternate_pending);
	alternate_pending = NULL;
	ce_download_cancel(&download);
	set_title(window);
}

static void stop_loading(HWND window)
{
	stop_image_request();
	next_image = ce_page_image_count(page);
	ce_stylesheets_stop(stylesheets);
	stylesheets_changed = 0;
	cancel_request(window);
	show_address(current.url);
}

static BOOL start_activity_timer(HWND window)
{
	last_activity_tick = GetTickCount();
	last_activity_time = time(NULL);
	return SetTimer(window, ACTIVITY_TIMER, 50, NULL) != 0;
}

static void release_idle_memory(HWND window)
{
	int tab;

	if (page && ce_page_image_count(page)) {
		clear_images();
		next_image = ce_page_image_count(page);
		refresh_page(window);
	}
#ifdef PELINKS_WINDOWS_MOBILE
	/* Rotation reflows the current response and any loaded stylesheets. */
	ce_stylesheets_stop(stylesheets);
#else
	clear_displayed_response();
	ce_stylesheets_close(stylesheets);
	stylesheets = NULL;
#endif
	stylesheets_changed = 0;
	for (tab = 0; tab < tab_count; ++tab) {
		struct browser_tab *parked = &tabs[tab];
		int image;

		for (image = 0; image < CE_PAGE_IMAGE_LIMIT; ++image) {
			if (parked->bitmaps[image])
				DeleteObject(parked->bitmaps[image]);
			parked->bitmaps[image] = NULL;
		}
		parked->next_image = ce_page_image_count(parked->page);
#ifdef PELINKS_WINDOWS_MOBILE
		ce_stylesheets_stop(parked->stylesheets);
#else
		ce_http_close(parked->response);
		parked->response = NULL;
		ce_alternate_close(parked->alternate);
		parked->alternate = NULL;
		ce_stylesheets_close(parked->stylesheets);
		parked->stylesheets = NULL;
#endif
		parked->stylesheets_changed = 0;
	}
	free(network_profiles);
	network_profiles = NULL;
	network_profile_count = 0;
	ce_http_disconnect_idle();
	ce_tls_shutdown();
}

static void open_url(HWND window, const char *url, int navigation);

static void begin_page_action(HWND window)
{
	++page_modal_depth;
	if (loading_page())
		cancel_request(window);
}

static void end_page_action(HWND window)
{
	if (--page_modal_depth != 0)
		return;
	if (deferred_close) {
		deferred_close = 0;
		PostMessage(window, WM_CLOSE, 0, 0);
		return;
	}
	if (deferred_relayout) {
		deferred_relayout = 0;
#ifdef PELINKS_WINDOWS_MOBILE
		PostMessage(window, MOBILE_REFLOW, 0, 0);
#else
		if (page && !ce_page_has_form_edits(page))
			open_url(window, current.url, NAV_RELAYOUT);
#endif
	}
	if (deferred_memory_release) {
		deferred_memory_release = 0;
		release_idle_memory(window);
	}
}

static int type_is(const char *type, const char *test)
{
	size_t length = strlen(test);

	return !c_strncasecmp(type, test, length) &&
		(!type[length] || type[length] == ';' || type[length] == ' ');
}

static int is_download(char *header)
{
	char *disposition = parse_header(header, "Content-Disposition", NULL);
	char *type = parse_header(header, "Content-Type", NULL);
	int download = (disposition && type_is(disposition, "attachment")) ||
		(type && !type_is(type, "text/html") && !type_is(type, "text/plain") &&
		 !type_is(type, "application/xhtml+xml"));

	free(disposition);
	free(type);
	return download;
}

static char *download_name(const char *url, char *header, char file[MAX_PATH])
{
	const char *name = url + strcspn(url, "?#");
	const char *start = name;
	char *disposition = parse_header(header, "Content-Disposition", NULL);
	char *suggested = NULL;
	size_t length;

	while (start > url && start[-1] != '/')
		--start;
	length = name - start;
	if (length >= MAX_PATH)
		length = 0;
	memcpy(file, start, length);
	file[length] = 0;
	if (disposition)
		parse_header_param(disposition, "filename", &suggested, 1);
	free(disposition);
	return suggested;
}

static void save_response(HWND window, const struct ce_http_response *response)
{
	char file[MAX_PATH];
	char *suggested = download_name(response->url, response->header, file);

	begin_page_action(window);
	if (ce_browser_save(window, suggested ? suggested : file, response->body, response->length) < 0)
		show_message(window, L"Could not save the download.");
	free(suggested);
	end_page_action(window);
}

static enum ce_http_error start_download(void *owner, const char *url, char *header,
					int status, int gzip, int *limit, int *stream)
{
	char file[MAX_PATH];
	char *suggested;
	int selected;

	if (status < 200 || status >= 300 || gzip || !is_download(header))
		return CE_HTTP_OK;
	suggested = download_name(url, header, file);
	++page_modal_depth;
	selected = ce_download_open(&download, (HWND)owner, suggested ? suggested : file);
	--page_modal_depth;
	download_prompted = 1;
	free(suggested);
	if (selected <= 0)
		return selected ? CE_HTTP_FILE_ERROR : CE_HTTP_CANCELLED;
	*limit = CE_DOWNLOAD_LIMIT;
	*stream = 1;
	return CE_HTTP_OK;
}

static enum ce_http_error write_download(void *owner, const char *data, int length)
{
	(void)owner;
	return ce_download_write(&download, data, length) ? CE_HTTP_OK : CE_HTTP_FILE_ERROR;
}

static void save_current(HWND window)
{
	const struct ce_http_response *response = displayed_response();

	if (response)
		save_response(window, response);
}

static void authenticate(HWND window)
{
	struct ce_http_request *request = pending_request;
	WCHAR host[256], user[128] = L"", password[128] = L"";
	char utf8_user[384] = "", utf8_password[384] = "";
	WCHAR title[320];
	int accepted = 0;

	if (!ce_utf8_to_wide(ce_http_auth_host(request), host, sizeof_array(host)))
		host[0] = 0;
	++page_modal_depth;
	wsprintfW(title, L"Username for %s", host);
	if (ce_browser_text(window, browser_instance, title, user, sizeof_array(user), 0, 0)) {
		const WCHAR *label = ce_http_auth_encrypted(request) ?
			L"Password" : L"Password (sent without encryption)";

		accepted = ce_browser_text(window, browser_instance, label, password,
					   sizeof_array(password), 1, 0) &&
			ce_wide_to_utf8(user, utf8_user, sizeof(utf8_user)) &&
			ce_wide_to_utf8(password, utf8_password, sizeof(utf8_password));
	}
	if (pending_request == request)
		ce_http_authenticate(request, accepted ? utf8_user : NULL,
				     accepted ? utf8_password : NULL, GetTickCount());
	clear_private(password, sizeof(password));
	clear_private(utf8_password, sizeof(utf8_password));
	last_activity_tick = GetTickCount();
	last_activity_time = time(NULL);
	end_page_action(window);
}

static void step_request(HWND window, unsigned long now)
{
	enum ce_http_stage stage = ce_http_step(pending_request, now);

	if (download_prompted) {
		download_prompted = 0;
		now = GetTickCount();
		last_activity_tick = now;
		last_activity_time = time(NULL);
		ce_http_resumed(pending_request, now);
	}
	if (stage == CE_HTTP_COMPLETE) {
		const struct ce_http_response *response = ce_http_response(pending_request);
		struct ce_http_request *loaded = pending_request;

		pending_request = NULL;
		if (settings.keep_cookies)
			ce_cookie_save(cookies, 0);
		if (response->streamed) {
			if (!ce_download_finish(&download))
				show_message(window, L"Could not save the download.");
			ce_http_close(loaded);
			show_address(current.url);
			set_title(window);
		} else if (is_download(response->header)) {
			save_response(window, response);
			ce_http_close(loaded);
			show_address(current.url);
			set_title(window);
		} else if (display_page(window, response->url, response->header, response->body,
					response->length, pending_navigation)) {
			clear_displayed_response();
			displayed_request = loaded;
		} else {
			ce_http_close(loaded);
			set_title(window);
		}
		note_heap();
	} else if (stage == CE_HTTP_AUTH) {
		authenticate(window);
	} else if (stage == CE_HTTP_FAILED) {
		int detail;
		enum ce_http_error error = ce_http_error(pending_request, &detail);
		const WCHAR *message = request_error(error);
		WCHAR tls_message[96];

		if (error == CE_HTTP_TLS_ERROR &&
		    ce_utf8_to_wide(ce_tls_error_text(detail), tls_message, sizeof_array(tls_message)))
			message = tls_message;
		if (error == CE_HTTP_TOO_LARGE)
			message = download.file ? L"The download exceeds 16 MiB." :
				L"The page or compressed response exceeds 512 KiB.";
		cancel_request(window);
		if (error != CE_HTTP_CANCELLED)
			show_message(window, message);
	} else if (stage == CE_HTTP_RECEIVE) {
		unsigned long received = ce_http_received(pending_request);

		if (stage != last_stage || received < last_received || received - last_received >= 512) {
			WCHAR status[48];

			last_stage = stage;
			last_received = received;
			wsprintfW(status, L"Receiving %lu bytes", received);
			display_title(window, status);
		}
	} else if (stage == CE_HTTP_TLS) {
		show_securing_progress(window, now);
	} else if (stage != last_stage) {
		static const WCHAR *status[] = {
			L"Finding server", L"Connecting", NULL,
			L"Sending request"
		};

		last_stage = stage;
		display_title(window, status[stage]);
	}
	if (deferred_relayout || deferred_memory_release || deferred_close) {
		++page_modal_depth;
		end_page_action(window);
	}
}

static int same_resource(const char *first, const char *second)
{
	size_t length = strcspn(first, "#");

	return length == strcspn(second, "#") && !memcmp(first, second, length);
}

static int alternative_scheme(const char *url)
{
	return !c_strncasecmp(url, "gopher://", 9) || !c_strncasecmp(url, "gemini://", 9);
}

static void start_alternate(HWND window, const char *url, int navigation, int private_input)
{
	char address[URL_CAPACITY];

	if (strlen(url) >= sizeof(address)) {
		show_message(window, L"The address is too long.");
		return;
	}
	strcpy(address, url);
	ce_http_disconnect_idle();
	pending_navigation = navigation;
	alternate_private = private_input;
	alternate_pending = ce_alternate_start(address, &ce_gemini_tls_backend, GetTickCount());
	if (!alternate_pending) {
		show_message(window, L"Out of memory.");
	} else if (!start_activity_timer(window)) {
		cancel_request(window);
		show_message(window, L"Could not start the request.");
	} else {
		if (private_input)
			ce_alternate_set_private(alternate_pending);
		last_stage = CE_HTTP_FAILED;
		display_title(window, L"Finding server");
	}
}

static void answer_alternate(HWND window, struct ce_alternate_request *request, int private_input)
{
	const char *reply;
	int secret = 0;

	begin_page_action(window);
	reply = ce_alternate_input(request, &secret);
	if (reply) {
		WCHAR prompt[160], answer[160] = L"";
		char utf8[480], url[URL_CAPACITY];

		if (!ce_utf8_to_wide(reply, prompt, sizeof_array(prompt)))
			memcpy(prompt, L"Enter a value", sizeof(L"Enter a value"));
		if (ce_browser_text(window, browser_instance, prompt, answer, sizeof_array(answer),
				    secret, 0)) {
			if (ce_wide_to_utf8(answer, utf8, sizeof(utf8)) &&
			    ce_alternate_query(request, utf8, url, sizeof(url)))
				start_alternate(window, url, pending_navigation, private_input || secret);
			else
				show_message(window, L"The response is too long.");
		}
		clear_private(answer, sizeof(answer));
		clear_private(utf8, sizeof(utf8));
		clear_private(url, sizeof(url));
	} else {
		const char *redirect = ce_alternate_redirect(request);

		if (redirect && (!c_strncasecmp(redirect, "https://", 8) ||
				 !c_strncasecmp(redirect, "http://", 7)) &&
		    MessageBox(window, L"This Gemini page redirects to a web address. Open it?",
			       APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES)
			open_url(window, redirect, pending_navigation);
	}
	end_page_action(window);
}

static void step_alternate(HWND window, unsigned long now)
{
	struct ce_alternate_request *request = alternate_pending;
	enum ce_http_stage stage = ce_alternate_step(request, now);

	if (stage == CE_HTTP_COMPLETE) {
		const struct ce_http_response *response = ce_alternate_response(request);
		char safe_url[URL_CAPACITY];
		const char *address = response->url;

		alternate_pending = NULL;
		if (alternate_private) {
			size_t length = strcspn(address, "?#");

			if (length >= sizeof(safe_url)) {
				ce_alternate_close(request);
				set_title(window);
				show_message(window, L"The address is too long.");
				return;
			}
			memcpy(safe_url, address, length);
			safe_url[length] = 0;
			address = safe_url;
		}
		if (is_download(response->header)) {
			save_response(window, response);
		} else if (display_page(window, address, response->header, response->body,
					response->length, pending_navigation)) {
			clear_displayed_response();
			alternate_displayed = request;
			return;
		}
		ce_alternate_close(request);
		show_address(current.url);
		set_title(window);
	} else if (stage == CE_HTTP_AUTH) {
		alternate_pending = NULL;
		set_title(window);
		answer_alternate(window, request, alternate_private);
		ce_alternate_close(request);
	} else if (stage == CE_HTTP_FAILED) {
		int detail;
		enum ce_http_error error = ce_alternate_error(request, &detail);
		const char *message = ce_alternate_message(request);
		const WCHAR *display = request_error(error);
		WCHAR text[250];

		if (error == CE_HTTP_TLS_ERROR)
			message = ce_gemini_tls_error_text(detail);
		if (message && ce_utf8_to_wide(message, text, sizeof_array(text)))
			display = text;
		cancel_request(window);
		show_message(window, display);
	} else if (stage == CE_HTTP_TLS) {
		show_securing_progress(window, now);
	} else if (stage != last_stage) {
		static const WCHAR *status[] = {
			L"Finding server", L"Connecting", NULL,
			L"Sending request", L"Receiving page"
		};

		last_stage = stage;
		display_title(window, status[stage]);
	}
}

static void open_url_body(HWND window, const char *url, int navigation, const char *body,
			  unsigned int body_length, const char *content_type)
{
	if (!finish_form_edit(window, 1))
		return;
	if (navigation != NAV_RELAYOUT) {
		stop_image_request();
		ce_stylesheets_cancel(stylesheets);
		cancel_request(window);
	}
	if (!body && displayed_response() && same_resource(current.url, url) &&
	    (navigation == NAV_RELAYOUT || strcmp(current.url, url))) {
		const struct ce_http_response *response = displayed_response();

		display_page(window, url, response->header, response->body,
			     response->length, navigation);
	} else if (!c_strncasecmp(url, "http://", 7) || !c_strncasecmp(url, "https://", 8)) {
		char stable_url[URL_CAPACITY];
		unsigned long now = GetTickCount();
		struct ce_http_body_sink sink;

		if (navigation == NAV_RELAYOUT)
			return;
		if (strlen(url) >= sizeof(stable_url)) {
			show_message(window, L"The address is too long.");
			return;
		}
		strcpy(stable_url, url);
		pending_navigation = navigation;
		sink.context = window;
		sink.begin = start_download;
		sink.write = write_download;
		pending_request = ce_http_start_with_sink(stable_url, &ce_http_tls_backend, now,
							 current.url, body, body_length, content_type,
							 &cookies, &sink);
		if (!pending_request) {
			show_message(window, L"Out of memory.");
		} else if (!start_activity_timer(window)) {
			cancel_request(window);
			show_message(window, L"Could not start the request.");
		} else {
			last_stage = CE_HTTP_FAILED;
			step_request(window, now);
		}
	} else if (!body && alternative_scheme(url)) {
		if (navigation != NAV_RELAYOUT)
			start_alternate(window, url, navigation, 0);
	} else if (body) {
		show_message(window, L"Forms can submit to web addresses only.");
	} else {
		open_local(window, url, navigation);
	}
}

static void open_url(HWND window, const char *url, int navigation)
{
	open_url_body(window, url, navigation, NULL, 0, NULL);
}

static void choose_file(HWND window)
{
	OPENFILENAME choice;
	WCHAR path[MAX_PATH];
	char url[URL_CAPACITY];

	memset(&choice, 0, sizeof(choice));
	path[0] = 0;
	choice.lStructSize = sizeof(choice);
	choice.hwndOwner = window;
	choice.lpstrFilter = L"HTML files\0*.htm;*.html\0All files\0*.*\0";
	choice.lpstrFile = path;
	choice.nMaxFile = sizeof_array(path);
	choice.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
	if (GetOpenFileName(&choice) && file_url(path, url))
		open_url(window, url, NAV_OPEN);
}

static void visit_history(HWND window, int index)
{
	const struct ce_location *location = ce_history_at(&history, index);

	if (location && index != history.selected)
		open_url(window, location->url, index);
}

static void show_history(HWND window)
{
	const char *entries[CE_HISTORY_LIMIT];
	int index = 0;
	int item;

	for (item = 0; item < recent_history.count; ++item) {
		const struct ce_location *location = ce_history_at(&recent_history,
								 recent_history.count - 1 - item);

		entries[item] = location->title[0] ? location->title : location->url;
	}
	begin_page_action(window);
	if (ce_browser_choose(window, browser_instance, L"History", entries,
			      recent_history.count, &index, 0)) {
		const struct ce_location *location = ce_history_at(&recent_history,
								 recent_history.count - 1 - index);

		if (location)
			open_url(window, location->url, NAV_OPEN);
	}
	end_page_action(window);
}

static void show_bookmarks(HWND window)
{
	const char *entries[CE_BOOKMARK_LIMIT];
	int index = 0;
	unsigned int item;
	unsigned int count;
	int action;

	do {
		count = ce_library_count(library);
		if (!count) {
			show_message(window, L"No bookmarks yet.");
			return;
		}
		for (item = 0; item < count; ++item) {
			const char *title = ce_library_title(library, item);

			entries[item] = *title ? title : ce_library_url(library, item);
		}
		action = ce_browser_choose(window, browser_instance, L"Bookmarks", entries, count, &index, 1);
		if (action == 1)
			open_url(window, ce_library_url(library, index), NAV_OPEN);
		else if (action == 2 && !ce_library_remove(library, index)) {
			show_message(window, L"Could not remove the bookmark.");
			return;
		}
	} while (action == 2 && ce_library_count(library));
}

static void add_bookmark(HWND window)
{
	WCHAR title[CE_LIBRARY_TITLE_SIZE];
	char label[CE_LIBRARY_TITLE_SIZE];

	if (!page)
		return;
	title[0] = 0;
	if (!ce_utf8_to_wide(current.title, title, sizeof_array(title)))
		title[0] = 0;
	begin_page_action(window);
	if (ce_browser_text(window, browser_instance, L"Add Bookmark", title, sizeof_array(title), 0, 0)) {
		if (!ce_wide_to_utf8(title, label, sizeof(label)) ||
		    !ce_library_add(library, current.url, label))
			show_message(window, L"Could not save the bookmark.");
	}
	end_page_action(window);
}

static void find_text(HWND window, int again)
{
	struct ce_match result;

	if (!page)
		return;
	if (!again || !*search_text) {
		int accepted;

		begin_page_action(window);
		accepted = ce_browser_text(window, browser_instance, L"Find", search_text,
					   sizeof_array(search_text), 0, 0);
		end_page_action(window);
		if (!accepted)
			return;
	}
	if (ce_browser_find(page, search_text, again && has_match ? &search_match : NULL, &result)) {
		struct ce_match old_match = search_match;
		int old_has_match = has_match;
		int old_active = current.active;
		int old_top = current.top;

		search_match = result;
		has_match = 1;
		current.active = -1;
		if (result.row < current.top || result.row >= current.top + rows)
			current.top = result.row;
		scroll_page(window, old_top);
		invalidate_link(window, old_active);
		if (old_has_match)
			invalidate_cells(window, old_match.column, old_match.row, old_match.width, 1);
		invalidate_cells(window, result.column, result.row, result.width, 1);
	} else {
		if (!again && has_match) {
			has_match = 0;
			invalidate_cells(window, search_match.column, search_match.row, search_match.width, 1);
		}
		show_message(window, L"No matching text.");
	}
}

static void open_address(HWND window)
{
	WCHAR address[ADDRESS_CAPACITY + 1];
	WCHAR *start = address;
	char url[URL_CAPACITY];
	int length = GetWindowText(address_entry, address, sizeof_array(address));

	while (length > 0 && address[length - 1] == L' ')
		address[--length] = 0;
	while (*start == L' ')
		++start;
	if (!*start) {
		if (address_editing)
			SetFocus(address_entry);
		return;
	}

	SetFocus(window);
	finish_address(window);
	if (*start == L'\\' || *start == L'/') {
		if (file_url(start, url))
			open_url(window, url, NAV_OPEN);
		else
			show_message(window, L"Invalid file path.");
	} else if (ce_wide_to_utf8(start, url + 7, sizeof(url) - 7)) {
		if (strstr(url + 7, "://"))
			open_url(window, url + 7, NAV_OPEN);
		else {
			memcpy(url, "http://", 7);
			open_url(window, url, NAV_OPEN);
		}
	} else {
		show_message(window, L"The address is too long.");
	}
}

static void network_menu(HWND window)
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

static void dial_profile(HWND window, const WCHAR *profile)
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

static void disconnect_profile(HWND window)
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

static void activity_tick(HWND window)
{
	unsigned long now = GetTickCount();
	time_t wall = time(NULL);
	int wake_gap = now - last_activity_tick >= WAKE_GAP ||
		(wall > 0 && last_activity_time > 0 && wall > last_activity_time &&
		 (unsigned long)(wall - last_activity_time) >= WAKE_GAP / 1000);

	last_activity_tick = now;
	last_activity_time = wall;
	if (wake_gap)
		ce_http_disconnect_idle();
	if (wake_gap)
		ce_stylesheets_cancel(stylesheets);
	if (wake_gap && image_request) {
		stop_image_request();
		++next_image;
	}
	if (wake_gap && loading_page()) {
		cancel_request(window);
		show_message(window, L"The connection stopped while pElinks was inactive.");
	}
	if (dial_link.hanging_up || (loading_page() && dial_link.connection)) {
		DWORD error;

		if (ce_ras_check(&dial_link, &error) == CE_RAS_FAILED && loading_page()) {
			cancel_request(window);
			show_message(window, L"The network connection was interrupted.");
		}
	}
	if (pending_request)
		step_request(window, now);
	else if (alternate_pending)
		step_alternate(window, now);
	else if (!dial_link.hanging_up && styles_pending()) {
		stylesheets_changed |= ce_stylesheets_step(stylesheets, &ce_http_tls_backend, now);
		if (!ce_stylesheets_pending(stylesheets) && stylesheets_changed && displayed_request &&
		    !ce_page_has_form_edits(page) && !form_entry)
			open_url(window, current.url, NAV_RELAYOUT);
	}
	else if (!dial_link.hanging_up && images_pending())
		step_images(window, now);
	update_toolbar();
	if (!loading_content() && !dial_link.hanging_up && !ce_http_idle(now))
		KillTimer(window, ACTIVITY_TIMER);
}

static void move_focus(HWND window, int step)
{
	int count = ce_page_link_count(page);
	int row;
	int old_active = current.active;
	int old_top = current.top;

	if (count <= 0)
		return;
	current.active += step;
	if (current.active < 0)
		current.active = count - 1;
	else if (current.active >= count)
		current.active = 0;
	row = ce_page_link_row(page, current.active);
	if (row < current.top)
		current.top = row;
	else if (row >= current.top + rows)
		current.top = row - rows + 1;
	scroll_page(window, old_top);
	if (old_active != current.active) {
		invalidate_link(window, old_active);
		invalidate_link(window, current.active);
	}
}

static int text_field(const struct el_form_control *control)
{
	return control && control->mode == FORM_MODE_NORMAL &&
		(control->type == FC_TEXT || control->type == FC_PASSWORD ||
		 control->type == FC_TEXTAREA);
}

static int edit_text_field(HWND window, const struct el_form_control *control,
			   const POINT *pointer)
{
	WCHAR text[FORM_TEXT_LIMIT * 2 + 1];
	char *original;
	struct el_box bounds;
	RECT area;
	DWORD style = WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL;
	int left, top, right, bottom;
	int limit = FORM_TEXT_LIMIT;
	int end;

	if (!ce_page_link_bounds(page, current.active, &bounds))
		return 0;
	if (!pointer) {
		int old_top = current.top;

		current.top = int_min(bounds.y, int_max(current.top, bounds.y + bounds.height - rows));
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
	if (!original || !ce_utf8_to_wide(original, text, sizeof_array(text))) {
		free(original);
		show_message(window, L"The form field is too long.");
		return 0;
	}
	free(original);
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
		if (write >= sizeof_array(text)) {
			show_message(window, L"The form field is too long.");
			return 0;
		}
		limit = int_min(FORM_TEXT_LIMIT * 2, limit + write - read);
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
		show_message(window, L"Could not open the form field.");
		return 0;
	}
	form_entry_link = current.active;
	SendMessage(form_entry, WM_SETFONT, (WPARAM)font, FALSE);
	if (!SetWindowText(form_entry, text)) {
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

static void edit_form(HWND window, const struct el_form_control *control)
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
	case FC_SUBMIT: {
		struct ce_form_submission submission;

		if (!ce_page_form_submit(page, control, &submission)) {
			if (submission.upload_error == CE_FORM_UPLOAD_TOO_LARGE)
				show_message(window, L"The upload exceeds 128 KiB.");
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
		} else {
			open_url_body(window, submission.url, NAV_OPEN, submission.body,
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

static void follow_link(HWND window, const POINT *pointer)
{
	const char *url;
	const struct el_form_control *control;

	if (current.active < 0)
		return;
	url = ce_page_link(page, current.active);
	if (url) {
		if (c_strncasecmp(current.url, "file:", 5) &&
		    !c_strncasecmp(url, "file:", 5))
			return;
		open_url(window, url, NAV_OPEN);
		return;
	}
	control = ce_page_form_control(page, current.active);
	if (text_field(control))
		edit_text_field(window, control, pointer);
	else if (control && control->mode == FORM_MODE_NORMAL)
		edit_form(window, control);
}

static void toggle_images(HWND window)
{
	if (loading_page())
		return;
	show_images = !show_images;
	if (!show_images)
		stop_image_request();
	if (!page)
		return;
	if (show_images == page_images_enabled) {
		if (images_pending())
			start_activity_timer(window);
		return;
	}
	if (ce_page_has_form_edits(page) ||
	    (!displayed_response() && c_strncasecmp(current.url, "file:", 5))) {
		show_message(window, L"The image setting applies to the next page.");
		return;
	}
	open_url(window, current.url, NAV_RELAYOUT);
}

static int save_settings(HWND window)
{
	if (ce_state_write(CE_STATE_SETTINGS, &settings, sizeof(settings)))
		return 1;
	show_message(window, L"Could not save settings.");
	return 0;
}

static void set_proxy(HWND window)
{
	WCHAR text[260];
	char proxy[sizeof(settings.proxy)];

	if (!ce_utf8_to_wide(settings.proxy, text, sizeof_array(text)))
		text[0] = 0;
	begin_page_action(window);
	if (ce_browser_text(window, browser_instance, L"Proxy host[:port] (empty for Direct)",
			    text, sizeof_array(text), 0, 0)) {
		memset(proxy, 0, sizeof(proxy));
		if (!ce_wide_to_utf8(text, proxy, sizeof(proxy)) || !ce_http_set_proxy(proxy)) {
			show_message(window, L"Enter a host name and optional port.");
		} else {
			char old_proxy[sizeof(settings.proxy)];

			memcpy(old_proxy, settings.proxy, sizeof(old_proxy));
			memcpy(settings.proxy, proxy, sizeof(settings.proxy));
			if (!save_settings(window)) {
				memcpy(settings.proxy, old_proxy, sizeof(settings.proxy));
				ce_http_set_proxy(old_proxy);
			}
			stop_image_request();
			ce_stylesheets_cancel(stylesheets);
		}
	}
	end_page_action(window);
}

static void toggle_privacy(HWND window, unsigned int *setting, enum ce_state_file kind)
{
	int saved;

	if (*setting && !ce_state_clear(kind)) {
		show_message(window, L"Could not remove saved browsing data.");
		return;
	}
	if (!*setting) {
		saved = kind == CE_STATE_HISTORY ?
			!recent_history.count || ce_history_save(&recent_history) :
			ce_cookie_save(cookies, 1);
		if (!saved) {
			show_message(window, L"Could not save browsing data.");
			return;
		}
	}
	*setting = !*setting;
	if (!save_settings(window)) {
		if (*setting)
			ce_state_clear(kind);
		*setting = !*setting;
	}
}

static void toggle_page_style(HWND window, unsigned int *setting)
{
	*setting = !*setting;
	if (!save_settings(window)) {
		*setting = !*setting;
		return;
	}
	++style_revision;
	if (!settings.css || !settings.external_css) {
		ce_stylesheets_close(stylesheets);
		stylesheets = NULL;
		stylesheets_changed = 0;
	}
	if (loading_page() || !page)
		return;
	if (ce_page_has_form_edits(page) ||
	    (!displayed_response() && c_strncasecmp(current.url, "file:", 5))) {
		show_message(window, L"The style setting applies to the next page.");
		return;
	}
	open_url(window, current.url, NAV_RELAYOUT);
}

static void clear_history(HWND window)
{
	int tab;

	memset(&recent_history, 0, sizeof(recent_history));
	memset(&history, 0, sizeof(history));
	for (tab = 0; tab < tab_count; ++tab)
		memset(&tabs[tab].history, 0, sizeof(tabs[tab].history));
	update_toolbar();
	if (!ce_state_clear(CE_STATE_HISTORY))
		show_message(window, L"Could not remove saved history.");
}

static void clear_cookies(HWND window)
{
	begin_page_action(window);
	ce_cookie_free(cookies);
	cookies = NULL;
	if (!ce_state_clear(CE_STATE_COOKIES))
		show_message(window, L"Could not remove saved cookies.");
	end_page_action(window);
}

static void switch_tab(HWND window, int destination, int closing)
{
	struct browser_tab *source = &tabs[active_tab];
	struct browser_tab *target = &tabs[destination];

	if (!finish_form_edit(window, 1))
		return;
	cancel_request(window);
	stop_image_request();
	ce_stylesheets_cancel(stylesheets);
	if (closing) {
		clear_images();
		ce_close_page(page);
		clear_displayed_response();
		ce_stylesheets_close(stylesheets);
	} else {
		source->page = page;
		source->response = displayed_request;
		source->alternate = alternate_displayed;
		source->stylesheets = stylesheets;
		source->stylesheets_changed = stylesheets_changed;
		source->page_style_revision = page_style_revision;
		source->location = current;
		source->history = history;
		memcpy(source->bitmaps, image_bitmaps, sizeof(image_bitmaps));
		source->next_image = next_image;
		source->page_images_enabled = page_images_enabled;
	}
	page = target->page;
	displayed_request = target->response;
	alternate_displayed = target->alternate;
	stylesheets = target->stylesheets;
	stylesheets_changed = target->stylesheets_changed;
	page_style_revision = target->page_style_revision;
	current = target->location;
	history = target->history;
	memcpy(image_bitmaps, target->bitmaps, sizeof(image_bitmaps));
	next_image = target->next_image;
	page_images_enabled = target->page_images_enabled;
	memset(target, 0, sizeof(*target));
	if (closing) {
		--tab_count;
		memmove(source, source + 1, (tab_count - active_tab) * sizeof(*source));
		memset(&tabs[tab_count], 0, sizeof(*source));
		if (destination > active_tab)
			--destination;
	}
	active_tab = destination;
	has_match = 0;
	finish_address(window);
	show_address(current.url);
	set_title(window);
	refresh_page(window);
#ifdef PELINKS_WINDOWS_MOBILE
	if (page && columns != ce_page_render_width(page))
		PostMessage(window, MOBILE_REFLOW, 0, 0);
	else
#endif
	if (page && !ce_page_has_form_edits(page) &&
	    (page_style_revision != style_revision || page_images_enabled != show_images) &&
	    (displayed_response() || !c_strncasecmp(current.url, "file:", 5)))
		open_url(window, current.url, NAV_RELAYOUT);
	if (images_pending() || styles_pending())
		start_activity_timer(window);
}

static void new_tab(HWND window)
{
	if (tab_count == TAB_LIMIT)
		return;
	switch_tab(window, tab_count, 0);
	if (active_tab == tab_count) {
		++tab_count;
		edit_address(window);
	}
}

static void choose_tab(HWND window)
{
	const char *entries[TAB_LIMIT];
	int tab, selected = active_tab;

	for (tab = 0; tab < tab_count; ++tab) {
		const struct ce_location *location = tab == active_tab ? &current : &tabs[tab].location;

		entries[tab] = location->title[0] ? location->title :
			       location->url[0] ? location->url : "New Tab";
	}
	begin_page_action(window);
	if (ce_browser_choose(window, browser_instance, L"Tabs", entries, tab_count, &selected, 0) &&
	    selected != active_tab)
		switch_tab(window, selected, 0);
	end_page_action(window);
}

static HMENU make_file_menu(void)
{
	HMENU file = CreatePopupMenu();

	if (file) {
		AppendMenu(file, MF_STRING, COMMAND_OPEN_LOCAL, L"Open File...");
		AppendMenu(file, displayed_response() ? MF_STRING : MF_GRAYED, COMMAND_SAVE, L"Save Page...");
	}
	return file;
}

static void file_menu(HWND window)
{
	HMENU menu = make_file_menu();
#ifndef PELINKS_WINDOWS_MOBILE
	POINT point;
#endif

	if (!menu)
		return;
	SetFocus(window);
#ifdef PELINKS_WINDOWS_MOBILE
	mobile_popup(window, menu, COMMAND_FILE);
#else
	point.x = 0;
	point.y = TOOLBAR_HEIGHT - 1;
	ClientToScreen(toolbar_button(COMMAND_FILE)->window, &point);
	TrackPopupMenuEx(menu, TPM_LEFTALIGN | TPM_TOPALIGN, point.x, point.y, window, NULL);
#endif
	DestroyMenu(menu);
}

static void add_view_menu(HMENU menu)
{
	HMENU view = CreatePopupMenu();

	if (!view)
		return;
	AppendMenu(view, (loading_page() ? MF_GRAYED : MF_STRING) |
		   (show_images ? MF_CHECKED : MF_UNCHECKED), COMMAND_IMAGES, L"Show Images");
	AppendMenu(view, settings.css ? MF_CHECKED : MF_UNCHECKED, COMMAND_CSS, L"Use Page Styles");
	AppendMenu(view, (settings.external_css ? MF_CHECKED : MF_UNCHECKED) |
		   (settings.css ? MF_ENABLED : MF_GRAYED), COMMAND_EXTERNAL_CSS, L"Load External Stylesheets");
	if (!AppendMenu(menu, MF_POPUP, (UINT)view, L"View"))
		DestroyMenu(view);
}

#ifdef PELINKS_WINDOWS_MOBILE
static void add_toolbar_menu(HMENU settings_menu)
{
	HMENU toolbar = CreatePopupMenu();
	int bottom = (toolbar_settings & TOOLBAR_BOTTOM) != 0;
	int two_rows = (toolbar_settings & TOOLBAR_TWO_ROWS) != 0;

	if (!toolbar)
		return;
	AppendMenu(toolbar, bottom ? MF_UNCHECKED : MF_CHECKED, COMMAND_TOOLBAR_TOP, L"Top");
	AppendMenu(toolbar, bottom ? MF_CHECKED : MF_UNCHECKED, COMMAND_TOOLBAR_BOTTOM, L"Bottom");
	AppendMenu(toolbar, MF_SEPARATOR, 0, NULL);
	AppendMenu(toolbar, two_rows ? MF_UNCHECKED : MF_CHECKED, COMMAND_TOOLBAR_ONE_ROW, L"One Row");
	AppendMenu(toolbar, two_rows ? MF_CHECKED : MF_UNCHECKED, COMMAND_TOOLBAR_TWO_ROWS, L"Two Rows");
	if (!AppendMenu(settings_menu, MF_POPUP, (UINT)toolbar, L"Toolbar"))
		DestroyMenu(toolbar);
}

static int resize_mobile_window(HWND window);

static void set_toolbar_option(HWND window, unsigned int bit, int enabled)
{
	unsigned int next = enabled ? toolbar_settings | bit : toolbar_settings & ~bit;
	RECT area;

	if (toolbar_settings == next)
		return;
	if (!ce_state_write(CE_STATE_TOOLBAR, &next, sizeof(next))) {
		show_message(window, L"Could not save toolbar settings.");
		return;
	}
	toolbar_settings = next;
	update_toolbar();
	if (!resize_mobile_window(window)) {
		GetClientRect(window, &area);
		SendMessage(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(area.right, area.bottom));
	}
	InvalidateRect(window, NULL, FALSE);
}
#endif

static void add_settings_menu(HMENU menu)
{
	HMENU options = CreatePopupMenu();

	if (!options)
		return;
	AppendMenu(options, MF_STRING, COMMAND_PROXY, L"Proxy...");
#ifdef PELINKS_WINDOWS_MOBILE
	add_toolbar_menu(options);
#endif
	AppendMenu(options, MF_SEPARATOR, 0, NULL);
	AppendMenu(options, settings.save_history ? MF_CHECKED : MF_UNCHECKED,
		   COMMAND_SAVE_HISTORY, L"Save Browsing History");
	AppendMenu(options, settings.keep_cookies ? MF_CHECKED : MF_UNCHECKED,
		   COMMAND_KEEP_COOKIES, L"Keep Cookies Between Sessions");
	AppendMenu(options, MF_STRING, COMMAND_CLEAR_HISTORY, L"Clear History");
	AppendMenu(options, MF_STRING, COMMAND_CLEAR_COOKIES, L"Clear Cookies");
	AppendMenu(options, MF_SEPARATOR, 0, NULL);
	AppendMenu(options, MF_STRING, COMMAND_CLEAR_GEMINI, L"Clear Gemini Trust...");
	if (!AppendMenu(menu, MF_POPUP, (UINT)options, L"Settings"))
		DestroyMenu(options);
}

static void browse_menu(HWND window)
{
	HMENU menu = CreatePopupMenu();
	HMENU bookmarks, tab_menu;
#ifdef PELINKS_WINDOWS_MOBILE
	HMENU file;
#else
	POINT point;
#endif

	if (!menu)
		return;
#ifdef PELINKS_WINDOWS_MOBILE
	file = make_file_menu();
	if (file && !AppendMenu(menu, MF_POPUP, (UINT)file, L"File"))
		DestroyMenu(file);
#else
	AppendMenu(menu, history.selected > 0 ? MF_STRING : MF_GRAYED, COMMAND_BACK, L"Back");
	AppendMenu(menu, history.selected + 1 < history.count ? MF_STRING : MF_GRAYED,
		   COMMAND_FORWARD, L"Forward");
#endif
	AppendMenu(menu, recent_history.count ? MF_STRING : MF_GRAYED, COMMAND_HISTORY, L"History...");
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	bookmarks = CreatePopupMenu();
	if (bookmarks) {
		AppendMenu(bookmarks, MF_STRING, COMMAND_BOOKMARKS, L"Open...");
		AppendMenu(bookmarks, page ? MF_STRING : MF_GRAYED, COMMAND_ADD_BOOKMARK, L"Add...");
		AppendMenu(bookmarks, MF_STRING, COMMAND_IMPORT_BOOKMARKS, L"Import XBEL...");
		AppendMenu(bookmarks, ce_library_count(library) ? MF_STRING : MF_GRAYED,
			   COMMAND_EXPORT_BOOKMARKS, L"Export XBEL...");
		if (!AppendMenu(menu, MF_POPUP, (UINT)bookmarks, L"Bookmarks"))
			DestroyMenu(bookmarks);
	}
	AppendMenu(menu, page ? MF_STRING : MF_GRAYED, COMMAND_FIND, L"Find...");
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	tab_menu = CreatePopupMenu();
	if (tab_menu) {
		AppendMenu(tab_menu, tab_count < TAB_LIMIT ? MF_STRING : MF_GRAYED, COMMAND_TAB_NEW, L"New");
		AppendMenu(tab_menu, tab_count > 1 ? MF_STRING : MF_GRAYED, COMMAND_TAB_SWITCH, L"Switch...");
		AppendMenu(tab_menu, tab_count > 1 ? MF_STRING : MF_GRAYED, COMMAND_TAB_CLOSE, L"Close");
		if (!AppendMenu(menu, MF_POPUP, (UINT)tab_menu, L"Tabs"))
			DestroyMenu(tab_menu);
	}
	add_view_menu(menu);
	add_settings_menu(menu);
#ifdef PELINKS_WINDOWS_MOBILE
	AppendMenu(menu, MF_SEPARATOR, 0, NULL);
	AppendMenu(menu, MF_STRING, COMMAND_CONNECT, L"Connect...");
	AppendMenu(menu, MF_STRING, COMMAND_CLOSE, L"Close");
	SetFocus(window);
	mobile_popup(window, menu, COMMAND_BROWSE);
#else
	point.x = 0;
	point.y = TOOLBAR_HEIGHT - 1;
	ClientToScreen(toolbar_button(COMMAND_CLOSE)->window, &point);
	SetFocus(window);
	TrackPopupMenuEx(menu, TPM_RIGHTALIGN | TPM_TOPALIGN, point.x, point.y, window, NULL);
#endif
	DestroyMenu(menu);
}

static COLORREF ce_colour(unsigned int index)
{
	color_T rgb = get_term_color16(index);
	return RGB(rgb >> 16, rgb >> 8, rgb);
}

static WCHAR cell_glyph(const struct screen_char *cell)
{
	static const WCHAR borders[] = {
		0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
		0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
		0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
		0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
		0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b,
		0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580
	};

	if ((cell->attr & SCREEN_ATTR_FRAME) && cell->data >= 176 &&
	    cell->data < 176 + sizeof_array(borders))
		return borders[cell->data - 176];
	if (cell->data == UCS_NO_CHAR)
		return ' ';
	return cell->data <= 0xffff ? (WCHAR)cell->data : 0xfffd;
}

static int cell_highlighted(int column, int row)
{
	return (current.active >= 0 && ce_page_link_has_cell(page, current.active, column, row)) ||
	       (has_match && search_match.row == row && column >= search_match.column &&
		column < search_match.column + search_match.width);
}

static void paint_images(HDC dc, const RECT *dirty, const RECT *page_area)
{
	HDC memory = NULL;
	int index;

	if (!page_images_enabled || !page)
		return;
	for (index = 0; index < ce_page_image_count(page); ++index) {
		const struct ce_inline_image *image;
		int x, y, left, top, right, bottom;
		HGDIOBJ original;

		if (!image_bitmaps[index])
			continue;
		image = ce_page_image(page, index);
		x = image->column * cell_width;
		y = page_area->top + (image->row - current.top) * cell_height;
		left = int_max(dirty->left, x);
		top = int_max(int_max(dirty->top, page_area->top), y);
		right = int_min(dirty->right, x + image->columns * cell_width);
		bottom = int_min(int_min(dirty->bottom, int_min(page_area->bottom, page_area->top + rows * cell_height)),
				 y + image->rows * cell_height);
		if (left >= right || top >= bottom)
			continue;
		if (!memory)
			memory = CreateCompatibleDC(dc);
		if (!memory)
			break;
		original = SelectObject(memory, image_bitmaps[index]);
		if (original) {
			BitBlt(dc, left, top, right - left, bottom - top,
			       memory, left - x, top - y, SRCCOPY);
			SelectObject(memory, original);
		}
	}
	if (memory)
		DeleteDC(memory);
}

static void paint_page(HWND window)
{
	PAINTSTRUCT paint;
	HDC dc = BeginPaint(window, &paint);
	HGDIOBJ old_font = SelectObject(dc, font);
	HBRUSH background = GetSysColorBrush(COLOR_WINDOW);
	RECT dirty = paint.rcPaint;
	RECT blank = dirty;
	RECT area;
	WCHAR glyphs[TEXT_RUN_LIMIT];
	int advances[TEXT_RUN_LIMIT];
	int first_row, row_end, row, i;

	for (i = 0; i < TEXT_RUN_LIMIT; ++i)
		advances[i] = cell_width;
	page_rectangle(window, &area);
	first_row = int_max(0, dirty.top - area.top) / cell_height;
	row_end = int_min(rows, (int_max(0, int_min(dirty.bottom, area.bottom) - area.top) +
				 cell_height - 1) / cell_height);
	blank.bottom = int_min(dirty.bottom, area.top);
	if (blank.top < blank.bottom) {
#ifndef PELINKS_WINDOWS_MOBILE
		RECT title_area;
#endif

		FillRect(dc, &blank, background);
#ifndef PELINKS_WINDOWS_MOBILE
		if (!address_editing) {
			GetClientRect(window, &title_area);
			title_area.left = 3;
			title_area.right = header_title_width(title_area.right);
			title_area.bottom = NAV_HEIGHT;
			SetTextColor(dc, RGB(0, 0, 0));
			SetBkColor(dc, RGB(255, 255, 255));
			ExtTextOut(dc, title_area.left, int_max(1, (NAV_HEIGHT - cell_height) / 2),
				   ETO_CLIPPED, &title_area, header_title, header_title_length, NULL);
		}
#endif
	}

	for (row = first_row; row < row_end; ++row) {
		unsigned int length = 0;
		int document_row = current.top + row;
		const struct screen_char *cells = page ? ce_page_row(page, document_row, &length) : NULL;
		int first_column = int_max(0, dirty.left) / cell_width;
		int column_end = int_min(int_min(columns, length),
					 (dirty.right + cell_width - 1) / cell_width);
		int column = first_column;
		RECT rectangle;

		rectangle.left = first_column * cell_width;
		rectangle.top = area.top + row * cell_height;
		rectangle.bottom = int_min(area.bottom, rectangle.top + cell_height);
		while (column < column_end) {
			const struct screen_char *cell = &cells[column];
			int fore = cell->c.color[0] & 15;
			int back = TERM_COLOR_BACKGROUND_16(cell->c.color);
			int selected = cell_highlighted(column, document_row);
			int count = 1;

			glyphs[0] = cell_glyph(cell);
			/* Draw plain text together and keep other glyphs clipped to their cells. */
			if (fixed_pitch && !selected && glyphs[0] >= ' ' && glyphs[0] <= '~') {
				while (count < TEXT_RUN_LIMIT && column + count < column_end) {
					const struct screen_char *next = &cells[column + count];
					WCHAR glyph = cell_glyph(next);

					if (glyph < ' ' || glyph > '~' || (next->c.color[0] & 15) != fore ||
					    TERM_COLOR_BACKGROUND_16(next->c.color) != back ||
					    cell_highlighted(column + count, document_row))
						break;
					glyphs[count++] = glyph;
				}
			}
			rectangle.right = rectangle.left + count * cell_width;
			SetTextColor(dc, selected ? RGB(255, 255, 255) : ce_colour(fore));
			SetBkColor(dc, selected ? RGB(0, 0, 0) :
				   (back == 7 ? RGB(255, 255, 255) : ce_colour(back)));
			ExtTextOut(dc, rectangle.left, rectangle.top, ETO_OPAQUE | ETO_CLIPPED,
				   &rectangle, glyphs, count, count > 1 ? advances : NULL);
			rectangle.left = rectangle.right;
			column += count;
		}
		rectangle.left = int_max(dirty.left, rectangle.left);
		rectangle.right = dirty.right;
		if (rectangle.left < rectangle.right)
			FillRect(dc, &rectangle, background);
	}

	blank.top = int_max(dirty.top, int_min(area.bottom, area.top + rows * cell_height));
	blank.bottom = dirty.bottom;
	if (blank.top < blank.bottom)
		FillRect(dc, &blank, background);

	paint_images(dc, &dirty, &area);
	if (old_font)
		SelectObject(dc, old_font);
	EndPaint(window, &paint);
}

static int create_controls(HWND window)
{
	unsigned int index;

	address_entry = CreateWindow(L"EDIT", L"", WS_CHILD | WS_BORDER | ES_AUTOHSCROLL,
				     0, 0, 0, 0, window, (HMENU)CONTROL_ADDRESS, NULL, NULL);
	address_button = CreateWindow(L"BUTTON", L"Address...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
				      0, 0, 0, 0, window, (HMENU)COMMAND_ADDRESS, NULL, NULL);
	if (!address_entry || !address_button)
		return 0;
	page_scroll = CreateWindow(L"SCROLLBAR", L"", WS_CHILD | SBS_VERT,
				   0, 0, 0, 0, window, NULL, NULL, NULL);
	if (!page_scroll)
		return 0;
	for (index = 0; index < sizeof_array(toolbar_buttons); ++index) {
		struct toolbar_button *button = &toolbar_buttons[index];

		button->window = CreateWindow(L"BUTTON", button->name, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
					      0, 0, 0, 0, window, (HMENU)button->command, NULL, NULL);
		if (!button->window)
			return 0;
		button->enabled = 1;
	}
	SendMessage(address_entry, EM_LIMITTEXT, ADDRESS_CAPACITY, 0);
	update_toolbar();
	return 1;
}

static void layout_header(int width, int height)
{
	int x = header_buttons_start(width);
#ifdef PELINKS_WINDOWS_MOBILE
	unsigned int slot = 0;
	int button_width = mobile_toolbar_button_width(width);
	int button_step = button_width + TOOLBAR_GAP;
	int left = mobile_toolbar_left(width, button_width);
	int two_rows = (toolbar_settings & TOOLBAR_TWO_ROWS) != 0;
	int address_y = address_row_y(height);
	int second_y = toolbar_settings & TOOLBAR_BOTTOM ? address_y - TOOLBAR_HEIGHT :
		address_y + TOOLBAR_HEIGHT;
#else
	int span = width - x - 1;
#endif
	unsigned int index;

	layout_address(width, height);
	for (index = 0; index < sizeof_array(toolbar_buttons); ++index) {
#ifdef PELINKS_WINDOWS_MOBILE
		struct toolbar_button *button = &toolbar_buttons[index];
		int start, top = address_y;

		if (button->command == COMMAND_GO || (!two_rows && button->command == COMMAND_BROWSE)) {
			start = x + (button->command == COMMAND_BROWSE ? button_step : 0);
		} else if (two_rows) {
			start = left + slot++ * button_step;
			top = second_y;
		} else if (index < 2) {
			start = left + index * button_step;
		} else {
			ShowWindow(button->window, SW_HIDE);
			continue;
		}
		MoveWindow(button->window, start, top + 1, button_width,
			   TOOLBAR_HEIGHT - 2, TRUE);
		ShowWindow(button->window, SW_SHOWNA);
#else
		int start = x + index * span / sizeof_array(toolbar_buttons);
		int end = x + (index + 1) * span / sizeof_array(toolbar_buttons);

		MoveWindow(toolbar_buttons[index].window, start, 1, int_max(1, end - start - 1),
			   TOOLBAR_HEIGHT - 2, TRUE);
#endif
	}
}

#ifdef PELINKS_WINDOWS_MOBILE
static void position_form_entry(HWND window)
{
	struct el_box bounds;
	RECT area;
	int left, top, right, bottom;

	if (!ce_page_link_bounds(page, form_entry_link, &bounds))
		return;
	current.top = int_min(bounds.y, int_max(current.top, bounds.y + bounds.height - rows));
	current.top = int_max(0, int_min(current.top, scroll_limit()));
	page_rectangle(window, &area);
	left = int_max(area.left, int_min(area.right - cell_width, bounds.x * cell_width));
	top = int_max(area.top, area.top + (bounds.y - current.top) * cell_height);
	right = int_min(area.right, int_max(left + cell_width, (bounds.x + bounds.width) * cell_width));
	bottom = int_min(area.bottom, area.top + (bounds.y + bounds.height - current.top) * cell_height);
	MoveWindow(form_entry, left, top, int_max(1, right - left), int_max(1, bottom - top), TRUE);
}

static int resize_mobile_window(HWND window)
{
	RECT desired, current_rect;

	ce_mobile_work_area(&desired, (toolbar_settings & TOOLBAR_BOTTOM) != 0);
	return GetWindowRect(window, &current_rect) && !EqualRect(&desired, &current_rect) &&
		MoveWindow(window, desired.left, desired.top, desired.right - desired.left,
			   desired.bottom - desired.top, TRUE);
}
#endif

static int header_control(HWND control)
{
	unsigned int index;

	if (control == address_entry || control == address_button)
		return 1;
	for (index = 0; index < sizeof_array(toolbar_buttons); ++index)
		if (control == toolbar_buttons[index].window)
			return 1;
	return 0;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message,
				    WPARAM wparam, LPARAM lparam)
{
	switch (message) {
	case WM_CREATE: {
		HDC dc = GetDC(window);
		HGDIOBJ original = SelectObject(dc, font);
		TEXTMETRIC metrics;

		if (GetTextMetrics(dc, &metrics)) {
			cell_width = int_max(1, metrics.tmAveCharWidth);
			cell_height = int_max(1, metrics.tmHeight + metrics.tmExternalLeading);
			fixed_pitch = !(metrics.tmPitchAndFamily & TMPF_FIXED_PITCH) && !metrics.tmOverhang;
		}
		if (original)
			SelectObject(dc, original);
		ReleaseDC(window, dc);
		return create_controls(window) ? 0 : -1;
	}
	case WM_SIZE: {
		int width = LOWORD(lparam);
		int height = HIWORD(lparam);
		RECT area;
#ifndef PELINKS_WINDOWS_MOBILE
		int new_width;
		int saved = finish_form_edit(window, 1);
#endif

		layout_header(width, height);
		page_rectangle(window, &area);
		MoveWindow(page_scroll, area.right, area.top, width - area.right,
			   area.bottom - area.top, TRUE);
		rows = int_max(1, (area.bottom - area.top) / cell_height);
#ifdef PELINKS_WINDOWS_MOBILE
		columns = int_max(10, (area.right - area.left) / cell_width);
		if (page && columns != ce_page_render_width(page)) {
			if (page_modal_depth)
				deferred_relayout = 1;
			else
				PostMessage(window, MOBILE_REFLOW, 0, 0);
		}
		if (form_entry)
			position_form_entry(window);
#else
		new_width = int_max(10, (area.right - area.left) / cell_width);
		if (new_width != columns) {
			columns = new_width;
			if (page && page_modal_depth)
				deferred_relayout = 1;
			else if (page && saved && !ce_page_has_form_edits(page))
				open_url(window, current.url, NAV_RELAYOUT);
		}
#endif
		refresh_page(window);
		return 0;
	}
#ifdef PELINKS_WINDOWS_MOBILE
	case MOBILE_REFLOW:
		if (page && columns != ce_page_render_width(page)) {
			const struct ce_http_response *response = displayed_response();
			unsigned int length;
			char *source = ce_page_local_source(page, &length);

			if (page_modal_depth)
				deferred_relayout = 1;
			else if (response)
				display_page(window, current.url, response->header, response->body,
					     response->length, NAV_RELAYOUT);
			else if (source)
				display_page(window, current.url, NULL, source, length, NAV_RELAYOUT);
		}
		return 0;
	case WM_ACTIVATE:
		if (LOWORD(wparam) != WA_INACTIVE)
			PostMessage(window, MOBILE_RESTORE_EDITOR, 0, 0);
		break;
	case MOBILE_RESTORE_EDITOR:
		if (GetActiveWindow() == window && !page_modal_depth) {
			HWND editor = form_entry ? form_entry : address_editing ? address_entry : NULL;

			if (toolbar_settings & TOOLBAR_BOTTOM)
				resize_mobile_window(window);
			if (editor) {
				SetFocus(editor);
				ce_mobile_keyboard(1);
			}
		}
		return 0;
	case WM_DISPLAYCHANGE:
	case WM_SETTINGCHANGE:
		resize_mobile_window(window);
		return 0;
#endif
	case WM_VSCROLL: {
		int old_top = current.top;

		if (page_modal_depth || !finish_form_edit(window, 1))
			return 0;
		finish_address(window);
		switch (LOWORD(wparam)) {
		case SB_LINEUP: --current.top; break;
		case SB_LINEDOWN: ++current.top; break;
		case SB_PAGEUP: current.top -= int_max(1, rows - 1); break;
		case SB_PAGEDOWN: current.top += int_max(1, rows - 1); break;
		case SB_TOP: current.top = 0; break;
		case SB_BOTTOM: current.top = scroll_limit(); break;
		case SB_ENDSCROLL:
			/* A tap gives the bar focus; hand it back so the keys keep working. */
			if (GetFocus() == page_scroll)
				SetFocus(window);
			return 0;
		case SB_THUMBPOSITION:
		case SB_THUMBTRACK: {
			SCROLLINFO bar = { 0 };

			bar.cbSize = sizeof(bar);
			bar.fMask = SIF_TRACKPOS;
			if (GetScrollInfo(page_scroll, SB_CTL, &bar))
				current.top = bar.nTrackPos;
			else
				current.top = HIWORD(wparam);
			break;
		}
		default: return 0;
		}
		scroll_page(window, old_top);
		return 0;
	}
	case WM_DRAWITEM: {
		const DRAWITEMSTRUCT *item = (const DRAWITEMSTRUCT *)lparam;
		struct toolbar_button *button = item->CtlType == ODT_BUTTON ? toolbar_button(item->CtlID) : NULL;

		if (button && item->hwndItem == button->window) {
#ifdef PELINKS_WINDOWS_MOBILE
			ce_toolbar_draw(item, button->icon);
#else
			ce_toolbar_draw(item, address_editing && item->CtlID == COMMAND_GO ?
					CE_TOOLBAR_GO : button->icon);
#endif
			return TRUE;
		}
		break;
	}
	case WM_COMMAND: {
		unsigned int command = LOWORD(wparam);

		if (page_modal_depth)
			return 0;
		if (command == COMMAND_CLOSE)
			return SendMessage(window, WM_CLOSE, 0, 0);
#ifdef PELINKS_WINDOWS_MOBILE
		if (command == CONTROL_ADDRESS || command == CONTROL_FORM_EDIT ||
		    (command == COMMAND_GO && HIWORD(wparam) != BN_CLICKED))
			return 0;
#else
		if (command == CONTROL_ADDRESS) {
			if (HIWORD(wparam) == EN_KILLFOCUS)
				PostMessage(window, FINISH_ADDRESS_EDIT, 0, 0);
			return 0;
		}
		if (command == COMMAND_GO && HIWORD(wparam) != BN_CLICKED) {
			if (HIWORD(wparam) == BN_KILLFOCUS)
				PostMessage(window, FINISH_ADDRESS_EDIT, 0, 0);
			return 0;
		}
		if (command == CONTROL_FORM_EDIT) {
			if (form_entry && !form_entry_busy && HIWORD(wparam) == EN_KILLFOCUS)
				PostMessage(window, FINISH_FORM_EDIT, 0, lparam);
			return 0;
		}
#endif
		if (command < COMMAND_GO)
			break;
		if (!finish_form_edit(window, 1))
			return 0;
		if (command != COMMAND_GO && command != COMMAND_ADDRESS) {
			finish_address(window);
			if (lparam && toolbar_button(command))
				SetFocus(window);
		}
		switch (command) {
		case COMMAND_ADDRESS: edit_address(window); return 0;
		case COMMAND_GO:
			if (address_editing)
				open_address(window);
#ifdef PELINKS_WINDOWS_MOBILE
			else if (toolbar_button(COMMAND_GO)->icon == CE_TOOLBAR_STOP) {
				SetFocus(window);
				stop_loading(window);
			}
#endif
			else if (*current.url) {
				SetFocus(window);
				open_url(window, current.url, history.count ? history.selected : NAV_OPEN);
			} else
				edit_address(window);
			return 0;
		case COMMAND_STOP: stop_loading(window); return 0;
		case COMMAND_FILE: file_menu(window); return 0;
#ifdef PELINKS_WINDOWS_MOBILE
		case COMMAND_TOOLBAR_TOP: set_toolbar_option(window, TOOLBAR_BOTTOM, 0); return 0;
		case COMMAND_TOOLBAR_BOTTOM: set_toolbar_option(window, TOOLBAR_BOTTOM, 1); return 0;
		case COMMAND_TOOLBAR_ONE_ROW: set_toolbar_option(window, TOOLBAR_TWO_ROWS, 0); return 0;
		case COMMAND_TOOLBAR_TWO_ROWS: set_toolbar_option(window, TOOLBAR_TWO_ROWS, 1); return 0;
#endif
		case COMMAND_OPEN_LOCAL: choose_file(window); return 0;
		case COMMAND_CONNECT: network_menu(window); return 0;
		case COMMAND_DISCONNECT: disconnect_profile(window); return 0;
		case COMMAND_RECONNECT: {
			WCHAR profile[RAS_MaxEntryName + 1];

			if (ce_utf8_to_wide(ce_library_profile(library), profile, sizeof_array(profile)))
				dial_profile(window, profile);
			return 0;
		}
		case COMMAND_BROWSE: browse_menu(window); return 0;
		case COMMAND_BACK: visit_history(window, history.selected - 1); return 0;
		case COMMAND_FORWARD: visit_history(window, history.selected + 1); return 0;
		case COMMAND_HISTORY: show_history(window); return 0;
		case COMMAND_BOOKMARKS: show_bookmarks(window); return 0;
		case COMMAND_ADD_BOOKMARK: add_bookmark(window); return 0;
		case COMMAND_FIND: find_text(window, 0); return 0;
		case COMMAND_IMAGES: toggle_images(window); return 0;
		case COMMAND_SAVE: save_current(window); return 0;
		case COMMAND_PROXY: set_proxy(window); return 0;
		case COMMAND_SAVE_HISTORY:
			toggle_privacy(window, &settings.save_history, CE_STATE_HISTORY);
			return 0;
		case COMMAND_KEEP_COOKIES:
			toggle_privacy(window, &settings.keep_cookies, CE_STATE_COOKIES);
			return 0;
		case COMMAND_CLEAR_HISTORY:
			begin_page_action(window);
			clear_history(window);
			end_page_action(window);
			return 0;
		case COMMAND_CLEAR_COOKIES: clear_cookies(window); return 0;
		case COMMAND_CLEAR_GEMINI:
			begin_page_action(window);
			if (MessageBox(window, L"Clear all remembered Gemini certificates?",
				       APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES &&
			    !ce_gemini_clear_pins())
				show_message(window, L"Could not clear Gemini trust.");
			end_page_action(window);
			return 0;
		case COMMAND_CSS: toggle_page_style(window, &settings.css); return 0;
		case COMMAND_EXTERNAL_CSS: toggle_page_style(window, &settings.external_css); return 0;
		case COMMAND_TAB_NEW: new_tab(window); return 0;
		case COMMAND_TAB_SWITCH: choose_tab(window); return 0;
		case COMMAND_TAB_CLOSE:
			if (tab_count > 1)
				switch_tab(window, active_tab ? active_tab - 1 : 1, 1);
			return 0;
		case COMMAND_IMPORT_BOOKMARKS:
		case COMMAND_EXPORT_BOOKMARKS:
			begin_page_action(window);
			if (command == COMMAND_IMPORT_BOOKMARKS)
				ce_browser_xbel_import(window, library);
			else
				ce_browser_xbel_export(window, library);
			end_page_action(window);
			return 0;
		}
		if (command >= COMMAND_PROFILE && command - COMMAND_PROFILE < network_profile_count) {
			dial_profile(window, network_profiles[command - COMMAND_PROFILE].szEntryName);
			return 0;
		}
		break;
	}
#ifndef PELINKS_WINDOWS_MOBILE
	case FINISH_FORM_EDIT:
		if (form_entry && (HWND)lparam == form_entry && GetFocus() != form_entry)
			finish_form_edit(window, 1);
		return 0;
	case FINISH_ADDRESS_EDIT:
		if (GetFocus() != address_entry && GetFocus() != toolbar_button(COMMAND_GO)->window)
			finish_address(window);
		return 0;
#endif
	case WM_TIMER:
		if (wparam == ACTIVITY_TIMER) {
			if (!page_modal_depth)
				activity_tick(window);
			return 0;
		}
		break;
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		paint_page(window);
		return 0;
	case WM_HIBERNATE:
		if (page_modal_depth) {
			deferred_memory_release = 1;
		} else {
			if (loading_page())
				cancel_request(window);
			release_idle_memory(window);
		}
		return 0;
	case WM_CHAR:
		if (page_modal_depth)
			return 0;
		if (wparam == '/' || wparam == ('F' & 0x1f)) {
			find_text(window, 0);
			return 0;
		}
		break;
	case WM_KEYDOWN: {
		int old_top = current.top;

		if (page_modal_depth)
			return 0;
		if (GetKeyState(VK_CONTROL) < 0) {
			switch (wparam) {
			case 'B': show_bookmarks(window); return 0;
			case 'D': add_bookmark(window); return 0;
			case 'H': show_history(window); return 0;
			case 'S': save_current(window); return 0;
			case 'T': return SendMessage(window, WM_COMMAND, COMMAND_TAB_NEW, 0);
			case 'W': return SendMessage(window, WM_COMMAND, COMMAND_TAB_CLOSE, 0);
			case VK_LEFT: visit_history(window, history.selected - 1); return 0;
			case VK_RIGHT: visit_history(window, history.selected + 1); return 0;
			}
		}
		if (wparam == VK_F3) {
			find_text(window, 1);
			return 0;
		}
		if ((wparam == 'O' && (GetKeyState(VK_CONTROL) < 0)) || wparam == VK_F2) {
			choose_file(window);
			return 0;
		}
		if (wparam == 'L' && GetKeyState(VK_CONTROL) < 0) {
			edit_address(window);
			return 0;
		}
		if (wparam == VK_ESCAPE && address_editing) {
			finish_address(window);
			return 0;
		}
		if (wparam == VK_ESCAPE && loading_content()) {
			stop_loading(window);
			return 0;
		}
		if (!page)
			break;
		switch (wparam) {
		case VK_TAB: {
			const struct el_form_control *control;

			move_focus(window, GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
			control = ce_page_form_control(page, current.active);
			if (text_field(control))
				edit_text_field(window, control, NULL);
			return 0;
		}
		case VK_RETURN:
			follow_link(window, NULL);
			return 0;
		case VK_RIGHT:
			visit_history(window, history.selected + 1);
			return 0;
		case VK_BACK:
		case VK_LEFT:
			visit_history(window, history.selected - 1);
			return 0;
		case VK_UP: --current.top; break;
		case VK_DOWN: ++current.top; break;
		case VK_PRIOR: current.top -= rows - 1; break;
		case VK_NEXT: current.top += rows - 1; break;
		case VK_HOME: current.top = 0; break;
		case VK_END: current.top = scroll_limit(); break;
		default:
			return DefWindowProc(window, message, wparam, lparam);
		}
		scroll_page(window, old_top);
		return 0;
	}
	case WM_LBUTTONDOWN: {
		RECT area;
		int y = HIWORD(lparam);

		if (page_modal_depth)
			return 0;
		if (!finish_form_edit(window, 1))
			return 0;
		SetFocus(window);
		finish_address(window);
		page_rectangle(window, &area);
		if (page && y >= area.top && y < area.bottom) {
			POINT pointer;
			int link = ce_page_link_at(page, LOWORD(lparam) / cell_width,
						   current.top + (y - area.top) / cell_height);
			int old_active = current.active;

			current.active = link;
			if (old_active != link) {
				invalidate_link(window, old_active);
				invalidate_link(window, link);
			}
			pointer.x = LOWORD(lparam);
			pointer.y = HIWORD(lparam);
			follow_link(window, &pointer);
		}
		return 0;
	}
	case WM_CLOSE: {
		DWORD error;

		if (page_modal_depth) {
			deferred_close = 1;
			return 0;
		}
		finish_form_edit(window, 0);
#ifdef PELINKS_WINDOWS_MOBILE
		finish_address(window);
#endif
		ce_ras_check(&dial_link, &error);
		if (dial_link.owned && !dial_link.hanging_up &&
		    MessageBox(window, L"Disconnect from Remote Networking?",
							 APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES)
			ce_ras_disconnect(&dial_link);
		break;
	}
	case WM_DESTROY: {
		int tab, image;

		KillTimer(window, ACTIVITY_TIMER);
		free(network_profiles);
		ce_library_close(library);
		if (settings.keep_cookies)
			ce_cookie_save(cookies, 0);
		ce_cookie_free(cookies);
		ce_http_close(pending_request);
		ce_alternate_close(alternate_pending);
		ce_download_cancel(&download);
		clear_displayed_response();
		ce_stylesheets_close(stylesheets);
		clear_images();
		for (tab = 0; tab < tab_count; ++tab) {
			struct browser_tab *parked = &tabs[tab];

			for (image = 0; image < CE_PAGE_IMAGE_LIMIT; ++image) {
				if (parked->bitmaps[image])
					DeleteObject(parked->bitmaps[image]);
			}
			ce_http_close(parked->response);
			ce_alternate_close(parked->alternate);
			ce_stylesheets_close(parked->stylesheets);
			ce_close_page(parked->page);
		}
		ce_http_disconnect_idle();
		ce_http_clear_auth();
		ce_tls_shutdown();
		ce_close_page(page);
		PostQuitMessage(0);
		return 0;
	}
	}
	return DefWindowProc(window, message, wparam, lparam);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR arguments, int show)
{
	static WNDCLASS window_class;
	static LOGFONT layout;
	LPCWSTR icon_resource = MAKEINTRESOURCE(1);
	HICON small_icon;
	HWND window;
	MSG message;
	int result;
	RECT area;
	DWORD style = WS_BORDER | WS_SYSMENU | WS_CLIPCHILDREN;
	WCHAR launch[ADDRESS_CAPACITY + 1];
	char url[URL_CAPACITY];

	(void)previous;
	(void)show;
#ifdef PELINKS_WINDOWS_MOBILE
	if (!ce_net_startup()) {
		show_message(NULL, L"Could not start TCP/IP.");
		return 1;
	}
#endif
	ce_heap_init();
	ce_tls_adopt_install_seed();
	browser_instance = instance;
	library = ce_library_open();
	ce_state_read(CE_STATE_SETTINGS, &settings, sizeof(settings));
#ifdef PELINKS_WINDOWS_MOBILE
	ce_state_read(CE_STATE_TOOLBAR, &toolbar_settings, sizeof(toolbar_settings));
	toolbar_settings &= TOOLBAR_BOTTOM | TOOLBAR_TWO_ROWS;
#endif
	if (settings.proxy[sizeof(settings.proxy) - 1] || !ce_http_set_proxy(settings.proxy))
		memset(settings.proxy, 0, sizeof(settings.proxy));
	if (settings.save_history)
		ce_history_load(&recent_history);
	if (settings.keep_cookies)
		cookies = ce_cookie_load();
	layout.lfHeight = -12;
	layout.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
	memcpy(layout.lfFaceName, L"Courier New", sizeof(L"Courier New"));
	font = CreateFontIndirect(&layout);
	if (!font)
		font = (HFONT)GetStockObject(SYSTEM_FONT);

	window_class.lpfnWndProc = window_proc;
	window_class.hInstance = instance;
	window_class.hIcon = LoadIcon(instance, icon_resource);
	window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
	window_class.lpszClassName = L"pElinks";
	if (!RegisterClass(&window_class))
		return 1;

#ifdef PELINKS_WINDOWS_MOBILE
	ce_mobile_work_area(&area, (toolbar_settings & TOOLBAR_BOTTOM) != 0);
#else
	if (!SystemParametersInfo(SPI_GETWORKAREA, 0, &area, 0)) {
		area.left = area.top = 0;
		area.right = GetSystemMetrics(SM_CXSCREEN);
		area.bottom = GetSystemMetrics(SM_CYSCREEN);
	}
#endif
	window = CreateWindowEx(WS_EX_NODRAG, window_class.lpszClassName, APP_NAME, style,
				area.left, area.top, area.right - area.left, area.bottom - area.top,
				NULL, NULL, instance, NULL);
	if (!window)
		return 1;
	small_icon = (HICON)LoadImage(instance, icon_resource, IMAGE_ICON, 16, 16, 0);
	if (small_icon)
		SendMessage(window, WM_SETICON, ICON_SMALL, (LPARAM)small_icon);
	ShowWindow(window, SW_SHOW);
	MoveWindow(window, area.left, area.top, area.right - area.left,
		   area.bottom - area.top, TRUE);
	if (*arguments) {
		unsigned int length;
		int quoted = *arguments == L'"';

		if (quoted)
			++arguments;
		for (length = 0; arguments[length] && (!quoted || arguments[length] != L'"') &&
		     length < sizeof_array(launch) - 1; ++length)
			launch[length] = arguments[length];
		launch[length] = 0;
		if (*launch == L'\\' || *launch == L'/') {
			if (file_url(launch, url))
				open_url(window, url, NAV_OPEN);
		} else {
			SetWindowText(address_entry, launch);
			open_address(window);
		}
	}
	UpdateWindow(window);
	while ((result = GetMessage(&message, NULL, 0, 0)) > 0) {
		int child = header_control(message.hwnd);

		if (form_entry && message.hwnd == form_entry && message.message == WM_KEYDOWN) {
			const struct el_form_control *control = ce_page_form_control(page, form_entry_link);
			WPARAM key = message.wParam;

			if (key == VK_ESCAPE) {
				finish_form_edit(window, 0);
				continue;
			}
			if (key == VK_RETURN && control && control->type != FC_TEXTAREA) {
				finish_form_edit(window, 1);
				continue;
			}
			if (key == VK_TAB || key == VK_F2 || key == VK_F3 ||
			    (GetKeyState(VK_CONTROL) < 0 &&
			     (key == 'F' || key == 'L' || key == 'O'))) {
				if (finish_form_edit(window, 1)) {
					if (key == 'F')
						find_text(window, 0);
					else
						SendMessage(window, WM_KEYDOWN, key, message.lParam);
				}
				continue;
			}
		}
		if (child && message.message == WM_CHAR && message.wParam == ('F' & 0x1f)) {
			SendMessage(window, WM_CHAR, message.wParam, message.lParam);
			continue;
		}
		if (child && message.message == WM_KEYDOWN) {
			if (message.hwnd == address_entry && message.wParam == VK_RETURN) {
				open_address(window);
				continue;
			}
			if (message.wParam == VK_ESCAPE) {
				SetFocus(window);
				SendMessage(window, WM_KEYDOWN, message.wParam, message.lParam);
				continue;
			}
			if (message.wParam == VK_F2 || message.wParam == VK_F3 ||
			    (GetKeyState(VK_CONTROL) < 0 &&
			     (message.wParam == 'B' || message.wParam == 'D' ||
			      message.wParam == 'H' || message.wParam == 'L' || message.wParam == 'O' ||
			      message.wParam == 'S' || message.wParam == 'T' || message.wParam == 'W' ||
			      message.wParam == VK_LEFT || message.wParam == VK_RIGHT))) {
				SendMessage(window, WM_KEYDOWN, message.wParam, message.lParam);
				continue;
			}
		}
		TranslateMessage(&message);
		DispatchMessage(&message);
	}
	if (font != (HFONT)GetStockObject(SYSTEM_FONT))
		DeleteObject(font);
	if (small_icon)
		DestroyIcon(small_icon);
	return result < 0 ? 1 : (int)message.wParam;
}
