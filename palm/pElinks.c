#include <PalmOS.h>
#include <Chars.h>
#include <VFSMgr.h>

#include "../version.h"
#include "http.h"
#include "article.h"
#include "cookie.h"
#include "local.h"
#ifdef PALM_OS5
#include "arm_tls.h"
#include "gemini.h"
#endif
#include "pollen.h"
#include "reader.h"
#include "reader_image.h"
#include "reader_multipart.h"
#include "resources.h"
#include "secret.h"
#include "xbel.h"

#define APP_CREATOR 'pEln'
#define PREF_ID 0
#define PREF_VERSION 1
#define BROWSER_PREF_ID 1
#define POLLEN_RAW 16U
#define HISTORY_PREF_ID 2
#define COOKIE_PREF_ID 3
#define BOOKMARK_LIMIT 8
#define HISTORY_LIMIT 8
#define TAB_LIMIT 4
#define FIND_CAPACITY 64
#define TITLE_CAPACITY PALM_BOOKMARK_TITLE_SIZE

/* Five-way Navigator key codes from the Palm OS 5 SDK. */
#ifndef vchrRockerUp
#define vchrRockerUp 0x0132
#define vchrRockerDown 0x0133
#define vchrRockerLeft 0x0134
#define vchrRockerRight 0x0135
#define vchrRockerCenter 0x0136
#endif

/* Palm OS 5 input-area calls, guarded by the Pen Input Manager feature. */
#define PINS_TRAP(selector) _SYSTEM_API(_CALL_WITH_SELECTOR)(_SYSTEM_TABLE, 0xA470, selector)
#define pinCreator 'pins'
#define pinFtrAPIVersion 1
#define pinAPIVersion1_1 0x01103000UL
#define frmDIAPolicyCustom 1
#define pinInputTriggerEnabled 0
#define pinInputAreaUser 5
#define winDisplayChangedEvent 0x4101

Err PINSetInputAreaState(UInt16 state) PINS_TRAP(0);
Err PINSetInputTriggerState(UInt16 state) PINS_TRAP(2);
Err WinSetConstraintsSize(WinHandle window, Coord min_height, Coord preferred_height,
                         Coord max_height, Coord min_width, Coord preferred_width,
                         Coord max_width) PINS_TRAP(13);
Err FrmSetDIAPolicyAttr(FormPtr form, UInt16 policy) PINS_TRAP(14);

enum navigation {
	NAV_OPEN,
	NAV_HISTORY,
	NAV_RELOAD
};

/*
 * In the history, a row counts text only, since images load again later. Places on one
 * loaded page share its document number.
 */
struct location {
	Char url[PALM_URL_CAPACITY];
	Int16 row;
	Boolean at_image;
	UInt16 document, part;
};

struct preferences {
	UInt16 count;
	struct palm_bookmark bookmarks[BOOKMARK_LIMIT];
};

enum https_mode {
	HTTPS_DEFAULT,
	HTTPS_PAIRED,
	HTTPS_PLAIN
};

static struct browser_preferences {
	UInt16 https_mode;
	UInt16 reader_options;
	Boolean save_history;
	Boolean keep_cookies;
	Char identity[17];
	UInt8 key[16];
	Char proxy[128];
} browser_preferences;

/* Let the linker place the history. Local BSS and UI code exceed a 68k word displacement. */
struct saved_history {
	UInt16 count;
	Char urls[HISTORY_LIMIT][PALM_URL_CAPACITY];
} palm_recent;

struct parked_tab {
	struct article *article;
	struct palm_page *page;
	Boolean html;
	Boolean incomplete;
	struct location current;
	struct location history[HISTORY_LIMIT];
	UInt16 history_count;
	UInt16 history_position;
	Char find_text[FIND_CAPACITY];
	Int16 matched_row;
	Int16 matched_column;
};

static struct parked_tab *tabs[TAB_LIMIT];
static UInt16 tab_count = 1, active_tab;

unsigned int palm_reader_options;

static FormType *main_form;
static struct palm_http *request;
static struct palm_http *page_response;
static struct palm_sheets *page_sheets;
static enum palm_http_asset request_asset;
static unsigned int asset_next, load_options;
static struct palm_page *page;
static struct article *article;
static UInt16 response_part;
static Boolean page_html, page_incomplete;
static struct location current;
static UInt16 last_document;
/*
 * Where the page was opened, to stay there while images load above it. Shown is -1 once
 * the user moves.
 */
static struct {
	Int16 row;
	Int16 shown;
	Boolean at_image;
} opened;
static struct location history[HISTORY_LIMIT];
static struct preferences preferences;
static UInt16 history_count, history_position, requested_position;
static enum navigation pending_navigation;
static Boolean input_area;
static Coord cell_height, screen_width, screen_height, page_width, page_height;
static UInt8 glyph_widths[256], bold_glyph_widths[256];
static Int16 visible_rows;
static Int16 matched_row = -1, matched_column;
static Char find_text[FIND_CAPACITY];
static const Char *status;
static Char transfer_status[42];
static UInt32 transfer_display;

static void remember_url(const Char *url);

static void copy_text(Char *target, const Char *source, UInt16 capacity)
{
	UInt16 length = StrLen(source);

	if (length >= capacity)
		length = capacity - 1;
	MemMove(target, source, length);
	target[length] = 0;
}

static Int16 last_row(void)
{
	Int16 row = page ? palm_page_lines(page) - visible_rows : 0;

	return row > 0 ? row : 0;
}

static void draw_text(const Char *text, Int16 length, Coord x, Coord y, Coord width)
{
	Boolean fits;

	FntCharsInWidth(text, &width, &length, &fits);
	if (length)
		WinDrawChars(text, length, x, y);
}

static void enable_button(UInt16 id, Boolean enabled)
{
	ControlType *button = FrmGetObjectPtr(main_form, FrmGetObjectIndex(main_form, id));

	if (CtlEnabled(button) != enabled) {
		CtlSetEnabled(button, enabled);
		CtlDrawControl(button);
	}
}

static void draw_image_row(BitmapPtr bitmap, Coord y, int part)
{
	RectangleType clip, previous;

	WinGetClip(&previous);
	RctSetRectangle(&clip, PageLeft, y, page_width, cell_height);
	WinClipRectangle(&clip);
	WinSetClip(&clip);
	WinDrawBitmap(bitmap, PageLeft, y - part * cell_height);
	WinSetClip(&previous);
}

static UInt8 page_char_width(Int16 row, UInt16 column, UInt8 character)
{
	return palm_page_bold(page, row, column) ? bold_glyph_widths[character] : glyph_widths[character];
}

static void draw_page(void)
{
	RectangleType area;
	Coord y;
	Int16 row, maximum;
	UInt16 find_length = StrLen(find_text);
	FontID old_font;
	ScrollBarType *bar;
	const Char *caption = status;
	const Char *title = NULL;

	enable_button(MainBackButton, request || history_position > 0);
	enable_button(MainForwardButton, !request && history_position + 1 < history_count);
	enable_button(MainReloadButton, *current.url != 0);
	enable_button(MainFindButton, page != NULL);
	enable_button(MainBookmarksButton, preferences.count > 0);
	enable_button(MainStopButton, request != NULL);
	maximum = last_row();
	if (page && current.row > maximum)
		current.row = maximum;
	if (current.row < 0)
		current.row = 0;
	RctSetRectangle(&area, PageLeft, PageTop, page_width, page_height);
	WinEraseRectangle(&area, 0);
	old_font = FntSetFont(stdFont);
	for (row = current.row, y = PageTop; page && row < palm_page_lines(page) &&
	     row - current.row < visible_rows; ++row, y += cell_height) {
		int length, part;
		struct palm_reader_image *image = palm_page_image_at(page, row, &part);
		const Char *line;
		Coord x = PageLeft;
		UInt16 column;
		FontID font = stdFont;

		if (image) {
			draw_image_row(image->bitmap, y, part);
			continue;
		}
		line = palm_page_line(page, row, &length);
		for (column = 0; column < length; ++column) {
			Boolean bold = palm_page_bold(page, row, column);
			const UInt8 *widths = bold ? bold_glyph_widths : glyph_widths;
			Coord width = widths[(UInt8)line[column]];
			FontID next_font = bold ? boldFont : stdFont;
			const Char *field;
			Boolean linked = palm_page_link(page, row, column, &field) != NULL;
			UInt16 next = column + 1;

			if (font != next_font) {
				FntSetFont(next_font);
				font = next_font;
			}
			/* Keep links, Find matches and non-ASCII text on the per-cell path. */
			if (!linked && row != matched_row && line[column] >= ' ' && line[column] <= '~') {
				while (next < length && line[next] >= ' ' && line[next] <= '~' &&
				       palm_page_bold(page, row, next) == bold &&
				       !palm_page_link(page, row, next, &field)) {
					width += widths[(UInt8)line[next]];
					++next;
				}
			}
			WinDrawChars(line + column, next - column, x, y);
			if (linked)
				WinDrawLine(x, y + cell_height - 1, x + width - 1, y + cell_height - 1);
			if (row == matched_row && column >= matched_column &&
			    column < matched_column + find_length) {
				RctSetRectangle(&area, x, y, width, cell_height);
				WinInvertRectangle(&area, 0);
			}
			x += width;
			column = next - 1;
		}
		if (font != stdFont)
			FntSetFont(stdFont);
	}
	bar = FrmGetObjectPtr(main_form, FrmGetObjectIndex(main_form, MainScrollBar));
	SclSetScrollBar(bar, page ? current.row : 0, 0, maximum, visible_rows);
	SclDrawScrollBar(bar);

	if (page) {
		title = palm_page_title(page);
		if (!title || !*title)
			title = current.url;
	}
	if (screen_width > 160) {
		Coord width = screen_width - 160;

		RctSetRectangle(&area, 0, 0, width, PageTop);
		WinEraseRectangle(&area, 0);
		if (!title)
			title = "pElinks";
		FntSetFont(boldFont);
		draw_text(title, StrLen(title), 2, (PageTop - FntLineHeight()) / 2, width - 4);
		FntSetFont(stdFont);
	} else if (!caption) {
		caption = title;
	}

	RctSetRectangle(&area, 2, screen_height - 11, screen_width - 4, 11);
	WinEraseRectangle(&area, 0);
	if (caption)
		draw_text(caption, StrLen(caption), 2, screen_height - 11, screen_width - 4);
	FntSetFont(old_font);
}

static Boolean display_response(void);

static const Char *page_status(void)
{
	if (!page && *current.url)
		return "Reload to open this page.";
	if (page && page_incomplete)
		return "Page may be incomplete.";
	if (page && palm_page_truncated(page))
		return "Page shortened.";
	if (article_count(article) > 1) {
		StrPrintF(transfer_status, "Page %u of %u", current.part + 1, article_count(article));
		return transfer_status;
	}
	return NULL;
}

static void discard_request(void)
{
	palm_http_close(request);
	request = NULL;
	palm_sheets_free(page_sheets);
	page_sheets = NULL;
	palm_http_close(page_response);
	page_response = NULL;
}

static void stop_request(void)
{
	if (!request)
		return;
	if (page_response)
		display_response();
	discard_request();
	status = "Load stopped.";
	draw_page();
}

static void save_location(void)
{
	struct location *entry = &history[history_position];

	if (!history_count)
		return;
	*entry = current;
	if (page) {
		int at_image;

		entry->row = palm_page_text_row(page, current.row, &at_image);
		entry->at_image = at_image;
	}
}

static void add_location(void)
{
	if (history_count)
		history_count = history_position + 1;
	if (history_count == HISTORY_LIMIT) {
		MemMove(history, history + 1, sizeof(history[0]) * (HISTORY_LIMIT - 1));
		--history_count;
	}
	history_position = history_count++;
	save_location();
}

/* Free the page on screen to make room for another. Its address and history stay. */
static Boolean release_page(void)
{
	if (!page || (palm_page_edited(page) && FrmAlert(LowMemoryAlert) != 0))
		return false;
	save_location();
	current = history[history_position];
	palm_page_free(page);
	article_close(article);
	article = NULL;
	page = NULL;
	page_incomplete = false;
	matched_row = -1;
	return true;
}

/* The origin is the page that asked for the address, or NULL when the user chose it. */
static void navigate(const Char *url, enum navigation action, const Char *origin)
{
	const Char *error;
	Boolean low_memory;

	discard_request();
	request = palm_http_start(url, &error, &low_memory);
	if (!request && low_memory && release_page())
		request = palm_http_start(url, &error, &low_memory);
	request_asset = PALM_HTTP_PAGE;
	pending_navigation = action;
	load_options = palm_reader_options;
	status = error;
	if (request) {
		palm_http_set_origin(request, origin);
		status = "Loading...";
	}
	draw_page();
}

static struct palm_page *render_response(void)
{
	return palm_page_render(palm_http_body(page_response), palm_http_length(page_response),
				glyph_widths, bold_glyph_widths, page_width,
				palm_http_is_html(page_response), load_options, page_sheets);
}

static Boolean display_response(void)
{
	const Char *url = palm_http_url(page_response);
	struct palm_page *loaded;
	const Char *anchor;
	Int16 top = 0;
	UInt16 length = palm_http_length(page_response);
	UInt32 version;

	loaded = render_response();
	if (!loaded && page_sheets) {
		palm_sheets_free(page_sheets);
		page_sheets = NULL;
		load_options &= ~PALM_READER_EXTERNAL;
		loaded = render_response();
	}
	if (!loaded && release_page())
		loaded = render_response();
	palm_sheets_free(page_sheets);
	page_sheets = NULL;
	if (!loaded) {
		status = "Not enough memory to open this page.";
		goto done;
	}
	if (FtrGet(sysFileCVFSMgr, vfsFtrIDVersion, &version) == errNone) {
		Char *source = palm_http_take_body(page_response);

		if (source) {
			MemPtrResize(source, (UInt32)length + 1);
			palm_page_set_source(loaded, source, length);
		}
	}
	save_location();
	if (pending_navigation == NAV_OPEN) {
		anchor = StrChr(url, '#');
		if (anchor)
			top = palm_page_anchor(loaded, anchor + 1);
		if (top < 0)
			top = 0;
		opened.at_image = !top;
		current.document = ++last_document;
	} else {
		if (pending_navigation == NAV_HISTORY)
			history_position = requested_position;
		top = history[history_position].row;
		opened.at_image = history[history_position].at_image;
		current.document = history[history_position].document;
	}
	opened.row = top;
	palm_page_free(page);
	article_close(article);
	article = palm_http_take_article(page_response);
	current.part = response_part;
	page = loaded;
	page_html = palm_http_is_html(page_response);
	page_incomplete = palm_http_incomplete(page_response);
	copy_text(current.url, url, sizeof(current.url));
	remember_url(current.url);
	current.row = top < last_row() ? top : last_row();
	opened.shown = current.row;
	if (pending_navigation == NAV_OPEN)
		add_location();
	else
		save_location();
	matched_row = -1;
	status = page_status();

done:
	palm_http_close(page_response);
	page_response = NULL;
	return loaded != NULL;
}

static Boolean start_next_asset(enum palm_http_asset kind)
{
	Char url[PALM_URL_CAPACITY];
	const Char *base = kind == PALM_HTTP_IMAGE ? current.url : palm_http_url(page_response);
	const Char *target, *error;

	for (;;) {
		target = kind == PALM_HTTP_IMAGE ? palm_page_image_url(page, asset_next) :
			 palm_sheets_url(page_sheets, asset_next);
		if (!target)
			return false;
		++asset_next;
		if (!palm_url_resolve(base, target, url) ||
		    (!StrNCaselessCompare(base, "https://", 8) && StrNCaselessCompare(url, "https://", 8)))
			continue;
		request = palm_http_start_asset(url, kind, &error);
		if (request) {
			request_asset = kind;
			return true;
		}
	}
}

static void finish_image(void)
{
	struct palm_reader_image *image;
	Coord width = page_width < 144 ? page_width : 144;
	int row;
	unsigned int rows;

	image = palm_reader_bitmap(palm_http_body(request), palm_http_length(request), width, 96);
	if (!image)
		return;
	rows = (image->height + cell_height - 1) / cell_height;
	if (!palm_page_attach_image(page, asset_next - 1, image, rows, &row)) {
		palm_reader_bitmap_free(image);
		return;
	}
	if (current.row == opened.shown) {
		current.row = palm_page_shown_row(page, opened.row, opened.at_image);
		if (current.row > last_row())
			current.row = last_row();
		opened.shown = current.row;
	} else if (row <= current.row && current.row) {
		current.row += rows;
	}
	if (row <= matched_row)
		matched_row += rows;
}

#ifdef PALM_OS5
static void gemini_input(void);
#endif

static void choose_download(void);
static void sign_in(void);

static void step_request(void)
{
	static UInt32 activity;
	enum palm_http_state state = palm_http_step(request);

	if (palm_http_activity(request) != activity) {
		activity = palm_http_activity(request);
		EvtResetAutoOffTimer();
	}
	if (state == PALM_HTTP_PENDING) {
		UInt32 kb = palm_http_downloaded(request) / 1024;

		if (kb > transfer_display) {
			transfer_display = kb;
			StrPrintF(transfer_status, "Downloading %lu KiB", (unsigned long)kb);
			status = transfer_status;
			draw_page();
		}
		return;
	}
#ifdef PALM_OS5
	if (state == PALM_HTTP_INPUT) {
		gemini_input();
		return;
	}
#endif
	if (state == PALM_HTTP_AUTH) {
		sign_in();
		return;
	}
	if (state == PALM_HTTP_DOWNLOAD) {
		choose_download();
		return;
	}
	if (state == PALM_HTTP_DONE && palm_http_saved(request)) {
		status = palm_http_saved(request);
		discard_request();
		draw_page();
		return;
	}
	if (request_asset == PALM_HTTP_PAGE && state == PALM_HTTP_DONE) {
		page_response = request;
		request = NULL;
		response_part = 0;
		if (pending_navigation == NAV_HISTORY)
			response_part = history[requested_position].part;
		else if (pending_navigation == NAV_RELOAD)
			response_part = current.part;
		if (response_part && !palm_http_select_part(page_response, response_part))
			response_part = 0;
		asset_next = 0;
		if (palm_http_is_article(page_response))
			load_options = PALM_READER_IMAGES;
		else if (palm_http_is_html(page_response))
			page_sheets = palm_sheets_collect(palm_http_body(page_response),
							 palm_http_length(page_response), load_options);
		if (start_next_asset(PALM_HTTP_STYLESHEET)) {
			status = "Loading stylesheets...";
			draw_page();
			return;
		}
	} else if (request_asset == PALM_HTTP_PAGE) {
		if (palm_http_can_retry(request) && release_page()) {
			palm_http_retry(request);
			status = "Loading...";
			draw_page();
			return;
		}
		status = palm_http_error(request);
		palm_http_close(request);
		request = NULL;
		draw_page();
		return;
	} else {
		if (state == PALM_HTTP_DONE) {
			if (request_asset == PALM_HTTP_STYLESHEET)
				palm_sheets_store(page_sheets, asset_next - 1, palm_http_body(request),
						  palm_http_length(request));
			else
				finish_image();
		}
		palm_http_close(request);
		request = NULL;
		if (request_asset == PALM_HTTP_STYLESHEET && start_next_asset(PALM_HTTP_STYLESHEET))
			return;
	}
	if (page_response) {
		asset_next = 0;
		if (!display_response() || article) {
			draw_page();
			return;
		}
	}
	if (start_next_asset(PALM_HTTP_IMAGE))
		status = "Loading images...";
	else
		status = page_status();
	draw_page();
}

static void size_main_form(void)
{
	static const UInt16 buttons[] = {
		MainAddressButton, MainBackButton, MainForwardButton, MainReloadButton,
		MainFindButton, MainBookmarksButton, MainStopButton
	};
	RectangleType bounds;
	Coord old_width = screen_width ? screen_width : 160;
	unsigned int i;
	UInt32 version;
	Boolean widescreen = FtrGet('WTAP', 2, &version) == errNone;

	screen_width = screen_height = 160;
	if (widescreen || input_area) {
		WinGetDisplayExtent(&screen_width, &screen_height);
		if (!widescreen)
			screen_width = 160;
	}
	page_width = PageWidth + screen_width - 160;
	page_height = PageHeight + screen_height - 160;
	visible_rows = page_height / cell_height;
	if (!widescreen && !input_area)
		return;
	RctSetRectangle(&bounds, 0, 0, screen_width, screen_height);
	WinSetWindowBounds(FrmGetWindowHandle(main_form), &bounds);
	if (old_width != screen_width) {
		for (i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
			UInt16 index = FrmGetObjectIndex(main_form, buttons[i]);
			Coord x, y;

			FrmGetObjectPosition(main_form, index, &x, &y);
			FrmSetObjectPosition(main_form, index, x + screen_width - old_width, y);
		}
	}
	RctSetRectangle(&bounds, PageLeft, PageTop, page_width, page_height);
	FrmSetObjectBounds(main_form, FrmGetObjectIndex(main_form, MainPageGadget), &bounds);
	RctSetRectangle(&bounds, ScrollLeft + screen_width - 160, PageTop, ScrollWidth, page_height);
	FrmSetObjectBounds(main_form, FrmGetObjectIndex(main_form, MainScrollBar), &bounds);
}

static void setup_input_area(FormType *form)
{
	if (!input_area)
		return;
	FrmSetDIAPolicyAttr(form, frmDIAPolicyCustom);
	PINSetInputTriggerState(pinInputTriggerEnabled);
	if (form == main_form) {
		WinSetConstraintsSize(FrmGetWindowHandle(form), 160, 225, 225, 160, 160, 160);
		PINSetInputAreaState(pinInputAreaUser);
	}
}

static void restore_main_form(void)
{
	FrmSetActiveForm(main_form);
	if (input_area) {
		size_main_form();
		FrmDrawForm(main_form);
		draw_page();
	}
}

static void *dialog_object(FormType *dialog, UInt16 id)
{
	return FrmGetObjectPtr(dialog, FrmGetObjectIndex(dialog, id));
}

static UInt16 prompt_accept;
static Boolean proxy_raw;

static Boolean prompt_event(EventPtr event)
{
	if (event->eType != keyDownEvent || (event->data.keyDown.chr != chrLineFeed &&
	    event->data.keyDown.chr != chrCarriageReturn))
		return false;
	CtlHitControl(dialog_object(FrmGetActiveForm(), prompt_accept));
	return true;
}

static Boolean prompt_with_title(UInt16 form_id, UInt16 field_id, UInt16 accept_id,
				 Char *value, UInt16 capacity, const Char *title)
{
	FormType *dialog;
	FieldType *field;
	MemHandle handle;
	Char *text;
	Boolean accepted;

	dialog = FrmInitForm(form_id);
	if (!dialog)
		return false;
	setup_input_area(dialog);
	if (title)
		FrmSetTitle(dialog, (Char *)title);
	field = FrmGetObjectPtr(dialog, FrmGetObjectIndex(dialog, field_id));
	handle = MemHandleNew(StrLen(value) + 1);
	if (!handle) {
		FrmDeleteForm(dialog);
		return false;
	}
	text = MemHandleLock(handle);
	StrCopy(text, value);
	MemHandleUnlock(handle);
	FldSetTextHandle(field, handle);
	FrmSetFocus(dialog, FrmGetObjectIndex(dialog, field_id));
	FldSetSelection(field, 0, StrLen(value));
	/* Return starts a new line in a text area. */
	prompt_accept = accept_id;
	if (form_id != WebTextForm)
		FrmSetEventHandler(dialog, prompt_event);
	if (form_id == ProxyForm)
		CtlSetValue(dialog_object(dialog, ProxyRaw), !!(browser_preferences.reader_options & POLLEN_RAW));
	accepted = FrmDoDialog(dialog) == accept_id;
	if (form_id == ProxyForm && accepted)
		proxy_raw = CtlGetValue(dialog_object(dialog, ProxyRaw));
	text = FldGetTextPtr(field);
	if (accepted) {
		value[0] = 0;
		if (text)
			copy_text(value, text, capacity);
	}
	handle = FldGetTextHandle(field);
	FldSetTextHandle(field, NULL);
	if (handle)
		MemHandleFree(handle);
	FrmDeleteForm(dialog);
	restore_main_form();
	return accepted;
}

static Boolean prompt(UInt16 form_id, UInt16 field_id, UInt16 accept_id,
		      Char *value, UInt16 capacity)
{
	return prompt_with_title(form_id, field_id, accept_id, value, capacity, NULL);
}

static void sign_in(void)
{
	Char user[64] = "", password[64], host[PALM_URL_CAPACITY];
	Boolean accepted;
	UInt16 alert;

	palm_http_auth_host(request, host);
	alert = palm_http_auth_encrypted(request) ? SignInSite : InsecureSignIn;
	if (FrmCustomAlert(alert, host, "", "") != 0) {
		stop_request();
		return;
	}
	if (!prompt_with_title(InputForm, InputField, InputOK, user, sizeof(user), "User name")) {
		stop_request();
		return;
	}
	accepted = palm_secret_prompt("Password", password, sizeof(password));
	restore_main_form();
	if (!accepted) {
		stop_request();
		return;
	}
	accepted = palm_http_authorize(request, user, password);
	MemSet(password, sizeof(password), 0);
	if (accepted) {
		status = "Signing in...";
	} else {
		discard_request();
		status = "Could not start sign-in.";
	}
	draw_page();
}

static void choose_download(void)
{
	Char path[PALM_URL_CAPACITY];
	const Char *error;
	Boolean card = palm_local_available(), install = false;

	if (palm_http_download_path(request, path)) {
		Char label[33];
		UInt16 choice, length = StrLen(path + 1);

		copy_text(label, path + 1, sizeof(label));
		if (length >= sizeof(label)) {
			StrCopy(label + 20, "...");
			StrCopy(label + 23, path + 1 + length - 9);
		}
		choice = FrmCustomAlert(card ? InstallCardAlert : InstallAlert, label, "", "");

		if (choice && (!card || choice != 1)) {
			stop_request();
			return;
		}
		install = choice == 0;
	} else if (!card) {
		discard_request();
		status = "Insert a card to download.";
		draw_page();
		return;
	}
	if (!install && !prompt_with_title(SaveForm, SaveField, SaveOK, path, sizeof(path), "Save download")) {
		stop_request();
		return;
	}
	if (palm_http_download(request, install ? NULL : path, &error)) {
		transfer_display = 0;
		status = "Downloading...";
	} else {
		discard_request();
		status = error;
	}
	draw_page();
}

Boolean palm_pollen_pairing(Char *identity, UInt8 *key)
{
	if (browser_preferences.https_mode != HTTPS_PAIRED)
		return false;
	StrCopy(identity, browser_preferences.identity);
	MemMove(key, browser_preferences.key, sizeof(browser_preferences.key));
	return true;
}

UInt16 palm_pollen_port(void)
{
	return browser_preferences.https_mode == HTTPS_PAIRED ? PALM_POLLEN_PAIRED_PORT : PALM_POLLEN_PORT;
}

static void apply_browser_preferences(void)
{
	palm_http_use_pollen(browser_preferences.https_mode != HTTPS_DEFAULT);
	palm_reader_options = browser_preferences.reader_options;
	palm_http_reader((palm_reader_options & PALM_READER_MODE) != 0);
	palm_http_set_proxy(browser_preferences.proxy);
	palm_http_pollen_raw(!!(browser_preferences.reader_options & POLLEN_RAW));
}

static void save_recent(void)
{
	Boolean keep = browser_preferences.save_history && palm_recent.count;

	PrefSetAppPreferences(APP_CREATOR, HISTORY_PREF_ID, PREF_VERSION,
			      keep ? &palm_recent : NULL, keep ? sizeof(palm_recent) : 0, true);
}

static void remember_url(const Char *url)
{
	UInt16 index;

	for (index = 0; index < palm_recent.count; ++index)
		if (!StrCompare(url, palm_recent.urls[index]))
			break;
	if (index == HISTORY_LIMIT)
		--index;
	if (index > 0)
		MemMove(palm_recent.urls[1], palm_recent.urls[0], index * PALM_URL_CAPACITY);
	if (index == palm_recent.count && palm_recent.count < HISTORY_LIMIT)
		++palm_recent.count;
	StrCopy(palm_recent.urls[0], url);
	if (browser_preferences.save_history)
		save_recent();
}

static Boolean edit_pairing(struct browser_preferences *edited, const Char *name,
			    const Char *encoded)
{
	UInt16 i;

	if (!name || !*name || StrLen(name) >= sizeof(edited->identity))
		return false;
	for (i = 0; name[i]; ++i)
		if (!((name[i] >= 'a' && name[i] <= 'z') ||
		      (name[i] >= '0' && name[i] <= '9') || name[i] == '-'))
			return false;
	if (encoded && *encoded) {
		UInt8 decoded[PALM_POLLEN_KEY_SIZE];
		Boolean valid = palm_pollen_decode_key(encoded, decoded);

		if (valid)
			MemMove(edited->key, decoded, sizeof(decoded));
		MemSet(decoded, sizeof(decoded), 0);
		if (!valid)
			return false;
	} else if (StrCompare(name, edited->identity)) {
		return false;
	}
	StrCopy(edited->identity, name);
	return true;
}

static void edit_settings(void)
{
	FormType *dialog = FrmInitForm(SettingsForm);
	FieldType *identity, *key;
	MemHandle handle;
	Char *value;
	struct browser_preferences edited = browser_preferences;
	UInt16 selected, i;
	Boolean saved = false;
	static const UInt16 controls[] = { SettingsStyles, SettingsExternal, SettingsImages, SettingsReader };
	static const UInt16 options[] = { PALM_READER_STYLES, PALM_READER_EXTERNAL, PALM_READER_IMAGES, PALM_READER_MODE };

	if (!dialog)
		return;
	setup_input_area(dialog);
	identity = dialog_object(dialog, SettingsIdentity);
	key = dialog_object(dialog, SettingsKey);
	handle = MemHandleNew(StrLen(edited.identity) + 1);
	if (!handle) {
		FrmDeleteForm(dialog);
		return;
	}
	value = MemHandleLock(handle);
	StrCopy(value, edited.identity);
	MemHandleUnlock(handle);
	FldSetTextHandle(identity, handle);
	FrmSetControlGroupSelection(dialog, 1, SettingsDirect + edited.https_mode);
	for (i = 0; i < sizeof(controls) / sizeof(*controls); ++i)
		CtlSetValue(dialog_object(dialog, controls[i]), !!(edited.reader_options & options[i]));
	CtlSetValue(dialog_object(dialog, SettingsHistory), edited.save_history);
	CtlSetValue(dialog_object(dialog, SettingsCookies), edited.keep_cookies);
	while (FrmDoDialog(dialog) == SettingsOK) {
		selected = FrmGetControlGroupSelection(dialog, 1);
		if (selected < FrmGetNumberOfObjects(dialog))
			selected = FrmGetObjectId(dialog, selected);
		edited.https_mode = selected - SettingsDirect;
		if (edited.https_mode > HTTPS_PLAIN)
			edited.https_mode = HTTPS_DEFAULT;
		if (edited.https_mode == HTTPS_PAIRED &&
		    !edit_pairing(&edited, FldGetTextPtr(identity), FldGetTextPtr(key))) {
			FrmAlert(InvalidPairing);
			continue;
		}
		edited.reader_options &= POLLEN_RAW;
		for (i = 0; i < sizeof(controls) / sizeof(*controls); ++i)
			if (CtlGetValue(dialog_object(dialog, controls[i])))
				edited.reader_options |= options[i];
		edited.save_history = CtlGetValue(dialog_object(dialog, SettingsHistory));
		edited.keep_cookies = CtlGetValue(dialog_object(dialog, SettingsCookies));
		saved = true;
		break;
	}
	value = FldGetTextPtr(key);
	if (value)
		MemSet(value, StrLen(value), 0);
	FrmDeleteForm(dialog);
	restore_main_form();
	if (saved) {
		Boolean loading = request != NULL;

		stop_request();
		browser_preferences = edited;
		apply_browser_preferences();
		PrefSetAppPreferences(APP_CREATOR, BROWSER_PREF_ID, PREF_VERSION,
				      &browser_preferences, sizeof(browser_preferences), true);
		save_recent();
		if (!edited.keep_cookies)
			palm_cookie_forget_saved(APP_CREATOR, COOKIE_PREF_ID);
		status = loading ? "Settings saved. Load stopped." : "Settings saved.";
		draw_page();
	}
	MemSet(edited.key, sizeof(edited.key), 0);
}

static void edit_proxy(void)
{
	Char address[sizeof(browser_preferences.proxy)];

	StrCopy(address, browser_preferences.proxy);
	if (!prompt(ProxyForm, ProxyField, ProxyOK, address, sizeof(address)))
		return;
	if (proxy_raw && !*address)
		StrCopy(address, PALM_POLLEN_HOST ":8080");
	if (!palm_http_set_proxy(address)) {
		status = "Enter a proxy hostname and optional port.";
	} else {
		stop_request();
		StrCopy(browser_preferences.proxy, address);
		browser_preferences.reader_options &= ~POLLEN_RAW;
		if (proxy_raw)
			browser_preferences.reader_options |= POLLEN_RAW;
		palm_http_pollen_raw(proxy_raw);
		PrefSetAppPreferences(APP_CREATOR, BROWSER_PREF_ID, PREF_VERSION,
				      &browser_preferences, sizeof(browser_preferences), true);
		status = "Proxy settings saved.";
	}
	draw_page();
}

static void show_history(void)
{
	FormType *dialog;
	ListType *list;
	Char *urls[HISTORY_LIMIT];
	UInt16 i, action;
	Int16 selected;

	if (!palm_recent.count) {
		status = "No history.";
		draw_page();
		return;
	}
	dialog = FrmInitForm(HistoryForm);
	if (!dialog)
		return;
	setup_input_area(dialog);
	list = dialog_object(dialog, HistoryList);
	for (i = 0; i < palm_recent.count; ++i)
		urls[i] = palm_recent.urls[i];
	LstSetListChoices(list, urls, palm_recent.count);
	LstSetSelection(list, 0);
	action = FrmDoDialog(dialog);
	selected = LstGetSelection(list);
	FrmDeleteForm(dialog);
	restore_main_form();
	if (action == HistoryOpen && selected >= 0 && selected < palm_recent.count)
		navigate(palm_recent.urls[selected], NAV_OPEN, NULL);
}

static void open_address(void)
{
	Char address[PALM_URL_CAPACITY];
	Char url[PALM_URL_CAPACITY];
	const Char *start;
	Char *end, *trimmed;

	copy_text(address, current.url, sizeof(address));
	if (!*address)
		StrCopy(address, "http://");
	if (!prompt(AddressForm, AddressField, AddressOK, address, sizeof(address)))
		return;
	trimmed = address;
	while (*trimmed == ' ' || *trimmed == '\t')
		++trimmed;
	end = trimmed + StrLen(trimmed);
	while (end > trimmed && (end[-1] == ' ' || end[-1] == '\t'))
		*--end = 0;
	if (!*trimmed)
		return;
	start = trimmed;
	if (!StrStr(trimmed, "://")) {
		if (StrLen(trimmed) + 7 >= sizeof(url)) {
			status = "Address is too long.";
			draw_page();
			return;
		}
		StrCopy(url, "http://");
		StrCat(url, trimmed);
		start = url;
	}
	navigate(start, NAV_OPEN, NULL);
}

static Boolean same_document(const Char *a, const Char *b)
{
	while (*a && *a != '#' && *a == *b) {
		++a;
		++b;
	}
	return (!*a || *a == '#') && (!*b || *b == '#');
}

static Boolean show_part(UInt16 part, const Char *fragment)
{
	UInt16 length;
	Char *source;
	struct palm_page *loaded;
	Int16 row;

	if (request || part >= article_count(article))
		return false;
	source = article_read(article, part, &length);
	if (!source)
		return false;
	/* Most parts cannot contain the requested anchor. */
	if (fragment && *fragment && !StrChr(fragment, '%') && !StrChr(fragment, '&') &&
	    !StrStr(source, fragment) && !StrChr(source, '&')) {
		MemPtrFree(source);
		return false;
	}
	loaded = palm_page_render(source, length, glyph_widths, bold_glyph_widths, page_width,
				  true, PALM_READER_IMAGES, NULL);
	if (!loaded) {
		MemPtrFree(source);
		return false;
	}
	palm_page_set_source(loaded, source, length);
	row = fragment ? palm_page_anchor(loaded, fragment) : 0;
	if (row < 0) {
		palm_page_free(loaded);
		return false;
	}
	save_location();
	palm_page_free(page);
	page = loaded;
	current.part = part;
	current.row = row;
	opened.shown = matched_row = -1;
	status = page_status();
	return true;
}

static void turn_page(Int16 direction)
{
	if (!show_part(current.part + direction, NULL))
		status = "Page unavailable.";
	else
		add_location();
	draw_page();
}

static void move_history(Int16 direction)
{
	Int16 target = (Int16)history_position + direction;

	if (request) {
		if (direction < 0)
			stop_request();
		return;
	}
	if (target < 0 || target >= history_count)
		return;
	if (page && history[target].document == current.document) {
		if (history[target].part == current.part)
			save_location();
		else if (!show_part(history[target].part, NULL)) {
			status = "Page unavailable.";
			draw_page();
			return;
		}
		history_position = target;
		current = history[target];
		current.row = palm_page_shown_row(page, current.row, current.at_image);
		opened.shown = -1;
		matched_row = -1;
		status = page_status();
		draw_page();
	} else {
		requested_position = target;
		navigate(history[target].url, NAV_HISTORY, NULL);
	}
}

#ifdef PALM_OS5
static Boolean unreserved(UInt8 letter)
{
	return (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') ||
	       (letter >= '0' && letter <= '9') || letter == '-' || letter == '.' ||
	       letter == '_' || letter == '~';
}

static Boolean append_query(Char *url, UInt16 capacity, const Char *field, const Char *text)
{
	static const Char hex[] = "0123456789ABCDEF";
	Char *fragment = StrChr(url, '#');
	UInt16 length;
	UInt16 part;

	if (fragment)
		*fragment = 0;
	length = StrLen(url);
	if (length + 2 >= capacity)
		return false;
	url[length++] = StrChr(url, '?') ? '&' : '?';
	for (part = field ? 0 : 1; part < 2; ++part) {
		const Char *start = part ? text : field;
		while (*start) {
			UInt8 letter = (UInt8)*start++;
			UInt16 bytes = unreserved(letter) ? 1 : 3;

			if (length + bytes + 2 >= capacity)
				return false;
			if (bytes == 1) {
				url[length++] = letter;
			} else {
				url[length++] = '%';
				url[length++] = hex[letter >> 4];
				url[length++] = hex[letter & 15];
			}
		}
		if (!part)
			url[length++] = '=';
	}
	url[length] = 0;
	return true;
}

static void gemini_input(void)
{
	Char title[28], text[128] = "", url[PALM_URL_CAPACITY];
	Char *query;
	Boolean secret, accepted;
	const Char *meta = palm_http_gemini_input(request, &secret);

	copy_text(title, meta, sizeof(title));
	copy_text(url, palm_http_url(request), sizeof(url));
	query = StrChr(url, '?');
	if (query)
		*query = 0;
	if (secret) {
		accepted = palm_secret_prompt(title, text, sizeof(text));
		restore_main_form();
	} else {
		accepted = prompt_with_title(InputForm, InputField, InputOK, text, sizeof(text), title);
	}
	if (!accepted) {
		stop_request();
		return;
	}
	if (append_query(url, sizeof(url), NULL, text)) {
		navigate(url, pending_navigation, current.url);
		if (request && secret)
			palm_http_private_query(request);
	} else {
		discard_request();
		status = "Gemini address is too long.";
		draw_page();
	}
	if (secret) {
		MemSet(text, sizeof(text), 0);
		MemSet(url, sizeof(url), 0);
	}
}
#endif

static void edit_form_text(int control, enum palm_form_kind kind)
{
	Char text[PALM_FORM_EDIT_LIMIT + 1];
	Boolean changed;

	MemSet(text, sizeof(text), 0);
	if (kind == PALM_FORM_PASSWORD) {
		changed = palm_secret_prompt("Password", text, sizeof(text));
		restore_main_form();
	} else {
		if (!palm_page_control_text(page, control, text, sizeof(text)) &&
		    FrmAlert(WebTextPartAlert) != 0)
			return;
		changed = prompt(WebTextForm, WebTextField, WebTextOK, text, sizeof(text));
	}
	if (changed) {
		status = page_status();
		if (!palm_page_control_edit(page, control, text))
			status = "Could not keep this change.";
	}
	MemSet(text, sizeof(text), 0);
}

static void choose_form_option(int control)
{
	Char labels[PALM_FORM_CHOICE_LIMIT][32];
	Char *choices[PALM_FORM_CHOICE_LIMIT];
	FormType *form;
	ListType *list;
	UInt16 i, action;
	Int16 count = palm_page_control_choices(page, control);
	Int16 selection;

	if (!count)
		return;
	form = FrmInitForm(WebChoiceForm);
	if (!form)
		return;
	setup_input_area(form);
	list = FrmGetObjectPtr(form, FrmGetObjectIndex(form, WebChoiceList));
	for (i = 0; i < count; ++i) {
		palm_page_control_option(page, control, i, labels[i], sizeof(labels[i]));
		choices[i] = labels[i];
	}
	LstSetListChoices(list, choices, count);
	LstSetSelection(list, palm_page_control_selection(page, control));
	action = FrmDoDialog(form);
	selection = LstGetSelection(list);
	if (action == WebChoiceOK && selection != noListSelection)
		palm_page_control_select(page, control, selection);
	FrmDeleteForm(form);
	restore_main_form();
}

/* Takes ownership of the body. */
static void navigate_form_post(const Char *url, Char *body, UInt32 length, const Char *content_type)
{
	const Char *error;

	discard_request();
	if (content_type)
		request = palm_http_start_multipart(url, body, length, content_type, &error);
	else
		request = palm_http_start_post(url, body, length, &error);
	request_asset = PALM_HTTP_PAGE;
	pending_navigation = NAV_OPEN;
	load_options = palm_reader_options;
	status = error;
	if (request) {
		palm_http_set_origin(request, current.url);
		status = "Submitting...";
	} else {
		MemSet(body, length, 0);
		MemPtrFree(body);
	}
}

static Boolean form_get_address(const Char *url, const Char *fields, Char *result)
{
	const Char *fragment = StrChr(url, '#');
	const Char *base = fragment ? fragment : url + StrLen(url);
	const Char *query = StrChr(url, '?');
	UInt16 field_length = StrLen(fields), base_length;

	if (query && query < base)
		base = query;
	base_length = base - url;
	if ((UInt32)base_length + field_length + (fragment ? StrLen(fragment) : 0) + 1 >= PALM_URL_CAPACITY)
		return false;
	MemMove(result, url, base_length);
	result[base_length++] = '?';
	MemMove(result + base_length, fields, field_length);
	StrCopy(result + base_length + field_length, fragment ? fragment : "");
	return true;
}

static void submit_form(int control)
{
	Char url[PALM_URL_CAPACITY], address[PALM_URL_CAPACITY];
	Char *fields;
	const Char *action;
	int post, password, multipart, result;
	unsigned long length;
	Boolean secure, web, gopher;

	action = palm_page_form_action(page, control, &post, &password, &multipart);
	if (!action || !palm_url_resolve(current.url, action, url)) {
		status = "This form is unavailable.";
		return;
	}
	secure = !StrNCaselessCompare(url, "https://", 8);
	web = secure || !StrNCaselessCompare(url, "http://", 7);
	gopher = !post && !StrNCaselessCompare(url, "gopher://", 9);
	if ((!web && !gopher) || (!secure && !StrNCaselessCompare(current.url, "https://", 8))) {
		status = "This form address is unavailable.";
		return;
	}
	if (password && (!post || !secure)) {
		status = "Password forms need HTTPS POST.";
		return;
	}
	if (password && browser_preferences.https_mode == HTTPS_PLAIN) {
		status = "Pair Pollen to send a password.";
		return;
	}
	if (multipart) {
		UInt32 size;
		Char content_type[PALM_MULTIPART_TYPE_SIZE];
		const Char *error;

		if (palm_form_multipart(page, control, &fields, &size, content_type, &error))
			navigate_form_post(url, fields, size, content_type);
		else
			status = error;
		return;
	}
	result = palm_page_form_encode(page, control, NULL, 0, &length);
	if (result < 0) {
		status = "Fill in the required fields.";
		return;
	}
	if (!result || (post && length > PALM_POST_LIMIT)) {
		status = "This form is too large.";
		return;
	}
	if (!post && length >= PALM_URL_CAPACITY) {
		status = "This form address is too long.";
		return;
	}
	fields = MemPtrNew(length + 1);
	if (!fields) {
		status = "Not enough memory to send this form.";
		return;
	}
	palm_page_form_encode(page, control, fields, length + 1, &length);
	if (post) {
		navigate_form_post(url, fields, length, NULL);
		return;
	}
	if (form_get_address(url, fields, address))
		navigate(address, NAV_OPEN, current.url);
	else
		status = "This form address is too long.";
	MemSet(fields, length, 0);
	MemPtrFree(fields);
}

static void choose_form_file(int control)
{
	Char path[PALM_URL_CAPACITY];
	const Char *error = NULL;
	Boolean chosen;

	if (*palm_page_control_path(page, control)) {
		UInt16 choice = FrmAlert(WebFileOptions);

		if (choice == 1) {
			palm_page_control_file(page, control, "");
			status = "File cleared.";
			return;
		}
		if (choice != 0)
			return;
	}
	chosen = palm_local_choose_upload(path, &error);
	restore_main_form();
	if (chosen) {
		if (palm_page_control_file(page, control, path))
			status = "File selected.";
		else
			status = "Not enough memory to choose this file.";
	} else if (error) {
		status = error;
	}
}

static void edit_form_control(int control)
{
	enum palm_form_kind kind = palm_page_control_kind(page, control);

	switch (kind) {
	case PALM_FORM_TEXT:
	case PALM_FORM_TEXTAREA:
	case PALM_FORM_PASSWORD:
		edit_form_text(control, kind);
		break;
	case PALM_FORM_CHECK:
	case PALM_FORM_RADIO:
		palm_page_control_toggle(page, control);
		status = page_status();
		break;
	case PALM_FORM_SELECT:
		choose_form_option(control);
		break;
	case PALM_FORM_RESET:
		palm_page_form_reset(page, control);
		status = "Form reset.";
		break;
	case PALM_FORM_SUBMIT:
		submit_form(control);
		break;
	case PALM_FORM_FILE:
		choose_form_file(control);
		break;
	case PALM_FORM_HIDDEN:
		break;
	}
	draw_page();
}

static Boolean follow(Int16 row, Int16 column)
{
	const Char *field, *href;
	const Char *anchor;
	Char url[PALM_URL_CAPACITY];
	int control;

	if (!page)
		return false;
	control = palm_page_control(page, row, column);
	if (control >= 0) {
		edit_form_control(control);
		return true;
	}
	href = palm_page_link(page, row, column, &field);
	if (!href)
		return false;
	if (article && (!StrCompare(href, "#pelinks-next") || !StrCompare(href, "#pelinks-prev"))) {
		turn_page(!StrCompare(href, "#pelinks-next") ? 1 : -1);
		return true;
	}
	if (!palm_url_resolve(current.url, href, url)) {
		status = "Could not open this link.";
		draw_page();
		return true;
	}
	anchor = StrChr(url, '#');
	if (anchor && same_document(url, current.url)) {
		Int16 target = anchor[1] ? palm_page_anchor(page, anchor + 1) : 0;
		UInt16 i;

		if (target < 0 && article) {
			for (i = 0; i < article_count(article); ++i) {
				if (i != current.part && show_part(i, anchor + 1)) {
					copy_text(current.url, url, sizeof(current.url));
					add_location();
					draw_page();
					return true;
				}
			}
		}
		if (target >= 0) {
			save_location();
			copy_text(current.url, url, sizeof(current.url));
			current.row = target;
			opened.shown = -1;
			add_location();
			status = page_status();
			draw_page();
		} else {
			status = "Section not found.";
			draw_page();
		}
	} else {
		navigate(url, NAV_OPEN, current.url);
	}
	return true;
}

static void follow_first_link(void)
{
	Int16 row, column;

	for (row = current.row; page && row < palm_page_lines(page) &&
	     row - current.row < visible_rows; ++row) {
		int length;

		palm_page_line(page, row, &length);
		for (column = 0; column < length; ++column)
			if (follow(row, column))
				return;
	}
}

static void find_in_page(Boolean again)
{
	Int16 count, row, column, searched;
	UInt16 length;

	if (!page)
		return;
	if (!again && !prompt(FindForm, FindField, FindOK, find_text, sizeof(find_text)))
		return;
	length = StrLen(find_text);
	if (!length) {
		matched_row = -1;
		draw_page();
		return;
	}
	count = palm_page_lines(page);
	row = again && matched_row >= 0 ? matched_row : current.row;
	column = again && matched_row >= 0 ? matched_column + 1 : 0;
	for (searched = 0; searched <= count && count; ++searched) {
		const Char *line;
		int line_length;

		line = palm_page_line(page, row, &line_length);
		for (; column + length <= line_length; ++column) {
			if (!StrNCaselessCompare(line + column, find_text, length)) {
				matched_row = current.row = row;
				opened.shown = -1;
				matched_column = column;
				status = page_status();
				draw_page();
				return;
			}
		}
		column = 0;
		row = (row + 1) % count;
	}
	matched_row = -1;
	status = "Text not found.";
	draw_page();
}

static void save_bookmarks(void)
{
	PrefSetAppPreferences(APP_CREATOR, PREF_ID, PREF_VERSION, &preferences, sizeof(preferences), true);
}

static void add_bookmark(void)
{
	struct palm_bookmark *entry;
	UInt16 i;
	const Char *title;

	if (!*current.url)
		return;
	for (i = 0; i < preferences.count; ++i)
		if (!StrCompare(preferences.bookmarks[i].url, current.url))
			break;
	if (i < preferences.count) {
		status = "This page is already bookmarked.";
	} else if (preferences.count == BOOKMARK_LIMIT) {
		status = "Bookmarks are full.";
	} else {
		entry = &preferences.bookmarks[preferences.count++];
		title = page ? palm_page_title(page) : NULL;
		copy_text(entry->title, title && *title ? title : current.url, sizeof(entry->title));
		copy_text(entry->url, current.url, sizeof(entry->url));
		save_bookmarks();
		status = "Bookmark saved.";
	}
	draw_page();
}

static void show_bookmarks(void)
{
	Char *choices[BOOKMARK_LIMIT];
	FormType *dialog;
	ListType *list;
	UInt16 i, action;
	Int16 selected;

	if (!preferences.count) {
		status = "No bookmarks.";
		draw_page();
		return;
	}
	dialog = FrmInitForm(BookmarksForm);
	if (!dialog)
		return;
	setup_input_area(dialog);
	for (i = 0; i < preferences.count; ++i)
		choices[i] = preferences.bookmarks[i].title;
	list = FrmGetObjectPtr(dialog, FrmGetObjectIndex(dialog, BookmarksList));
	LstSetListChoices(list, choices, preferences.count);
	LstSetSelection(list, 0);
	action = FrmDoDialog(dialog);
	selected = LstGetSelection(list);
	FrmDeleteForm(dialog);
	restore_main_form();
	if (selected < 0 || selected >= preferences.count)
		return;
	if (action == BookmarksOpen) {
		navigate(preferences.bookmarks[selected].url, NAV_OPEN, NULL);
	} else if (action == BookmarksRemove) {
		--preferences.count;
		MemMove(preferences.bookmarks + selected, preferences.bookmarks + selected + 1,
			(preferences.count - selected) * sizeof(preferences.bookmarks[0]));
		MemSet(preferences.bookmarks + preferences.count, sizeof(preferences.bookmarks[0]), 0);
		save_bookmarks();
		status = "Bookmark removed.";
		draw_page();
	}
}

static void import_bookmarks(void)
{
	Char path[PALM_URL_CAPACITY];
	const Char *message = NULL;
	UInt16 added, skipped;
	Boolean chosen = palm_local_choose_xbel(path, &message);

	restore_main_form();
	if (!chosen && !message)
		return;
	if (chosen && palm_xbel_import(path, preferences.bookmarks, BOOKMARK_LIMIT,
				      &preferences.count, &added, &skipped, &message)) {
		status = added ? "Bookmarks imported." : "No bookmarks added.";
		if (added)
			save_bookmarks();
		if (skipped) {
			StrPrintF(transfer_status, "%u added, %u left out.", added, skipped);
			status = transfer_status;
		}
	} else {
		status = message;
	}
	draw_page();
}

static void export_bookmarks(void)
{
	Char path[PALM_URL_CAPACITY] = "/bookmarks.xbel";
	const Char *message;

	if (!preferences.count) {
		status = "No bookmarks.";
		draw_page();
		return;
	}
	if (!palm_local_available()) {
		status = "Insert a storage card.";
		draw_page();
		return;
	}
	if (!prompt(SaveForm, SaveField, SaveOK, path, sizeof(path)))
		return;
	if (palm_xbel_export(path, preferences.bookmarks, preferences.count, &message))
		status = "Bookmarks exported.";
	else
		status = message;
	draw_page();
}

static void open_local_page(void)
{
	Char path[PALM_URL_CAPACITY], url[PALM_URL_CAPACITY];
	const Char *message = NULL;
	Boolean chosen = palm_local_choose(path, &message);

	restore_main_form();
	if (chosen && palm_local_url(path, url))
		navigate(url, NAV_OPEN, NULL);
	else if (chosen || message) {
		status = message;
		if (!status)
			status = "Card path is too long.";
		draw_page();
	}
}

static void save_local_page(void)
{
	Char path[PALM_URL_CAPACITY] = "/page.html";
	const Char *source, *message;
	unsigned int length;

	source = palm_page_source(page, &length);
	if (!source) {
		status = "Open a page before saving.";
		draw_page();
		return;
	}
	if (!palm_local_available()) {
		status = "Insert a storage card.";
		draw_page();
		return;
	}
	if (!page_html)
		StrCopy(path, "/page.txt");
	if (!prompt(SaveForm, SaveField, SaveOK, path, sizeof(path)))
		return;
	if (!palm_local_write(path, source, length, &message))
		status = message;
	else
		status = page_incomplete ? "Saved, but may be incomplete." : "Page saved.";
	draw_page();
}

static Boolean park_tab(void)
{
	struct parked_tab *tab = MemPtrNew(sizeof(*tab));

	if (!tab) {
		status = "Not enough memory for another tab.";
		draw_page();
		return false;
	}
	discard_request();
	tab->page = page;
	tab->article = article;
	tab->html = page_html;
	tab->incomplete = page_incomplete;
	tab->current = current;
	MemMove(tab->history, history, sizeof(history));
	tab->history_count = history_count;
	tab->history_position = history_position;
	StrCopy(tab->find_text, find_text);
	tab->matched_row = matched_row;
	tab->matched_column = matched_column;
	tabs[active_tab] = tab;
	return true;
}

static void restore_tab(UInt16 index)
{
	struct parked_tab *tab = tabs[index];

	active_tab = index;
	if (tab) {
		page = tab->page;
		article = tab->article;
		page_html = tab->html;
		page_incomplete = tab->incomplete;
		current = tab->current;
		MemMove(history, tab->history, sizeof(history));
		history_count = tab->history_count;
		history_position = tab->history_position;
		StrCopy(find_text, tab->find_text);
		matched_row = tab->matched_row;
		matched_column = tab->matched_column;
		MemPtrFree(tab);
		tabs[index] = NULL;
	} else {
		page = NULL;
		article = NULL;
		MemSet(&current, sizeof(current), 0);
		history_count = history_position = 0;
		find_text[0] = 0;
		matched_row = -1;
	}
	opened.shown = -1;
	status = page_status();
	if (!page && !*current.url)
		status = "Page > Open address";
	draw_page();
}

static void new_tab(void)
{
	if (tab_count == TAB_LIMIT) {
		status = "All tabs are in use.";
		draw_page();
		return;
	}
	if (park_tab())
		restore_tab(tab_count++);
}

static void switch_tab(void)
{
	FormType *dialog;
	ListType *list;
	const Char *choices[TAB_LIMIT];
	UInt16 index, action;
	Int16 selected;

	if (tab_count < 2) {
		status = "Only one tab is open.";
		draw_page();
		return;
	}
	dialog = FrmInitForm(TabsForm);
	if (!dialog)
		return;
	setup_input_area(dialog);
	list = dialog_object(dialog, TabsList);
	for (index = 0; index < tab_count; ++index) {
		const Char *url = index == active_tab ? current.url : tabs[index]->current.url;

		choices[index] = *url ? url : "New tab";
	}
	LstSetListChoices(list, (Char **)choices, tab_count);
	LstSetSelection(list, active_tab);
	action = FrmDoDialog(dialog);
	selected = LstGetSelection(list);
	FrmDeleteForm(dialog);
	restore_main_form();
	if (action == TabsOpen && selected >= 0 && selected < tab_count && selected != active_tab &&
	    park_tab())
		restore_tab(selected);
}

static void close_tab(void)
{
	UInt16 index = active_tab;

	if (tab_count < 2) {
		status = "Only one tab is open.";
		draw_page();
		return;
	}
	discard_request();
	palm_page_free(page);
	article_close(article);
	--tab_count;
	MemMove(tabs + index, tabs + index + 1, (tab_count - index) * sizeof(tabs[0]));
	tabs[tab_count] = NULL;
	restore_tab(index < tab_count ? index : tab_count - 1);
}

static void free_parked_tabs(void)
{
	UInt16 index;

	for (index = 0; index < tab_count; ++index)
		if (tabs[index]) {
			palm_page_free(tabs[index]->page);
			article_close(tabs[index]->article);
			MemPtrFree(tabs[index]);
			tabs[index] = NULL;
		}
}

static Boolean handle_action(UInt16 id)
{
	switch (id) {
	case MainAddressButton:
	case MenuOpenAddress: open_address(); return true;
	case MainBackButton:
	case MenuBack: move_history(-1); return true;
	case MainForwardButton:
	case MenuForward: move_history(1); return true;
	case MainReloadButton:
	case MenuReload:
		if (*current.url)
			navigate(current.url, NAV_RELOAD, NULL);
		return true;
	case MainFindButton:
	case MenuFind: find_in_page(false); return true;
	case MenuFindNext: find_in_page(true); return true;
	case MainStopButton:
	case MenuStop: stop_request(); return true;
	case MenuAddBookmark: add_bookmark(); return true;
	case MainBookmarksButton:
	case MenuBookmarks: show_bookmarks(); return true;
	case MenuFollowLink: follow_first_link(); return true;
	case MenuLoadImages:
		if (!request) {
			asset_next = 0;
			status = article && start_next_asset(PALM_HTTP_IMAGE) ?
				 "Loading images..." : "No article images.";
			draw_page();
		}
		return true;
	case MenuPollen: navigate("http://" PALM_POLLEN_HOST "/go", NAV_OPEN, NULL); return true;
	case MenuWiki:
		navigate("http://" PALM_POLLEN_HOST "/go?u=https%3A%2F%2Fwww.wikipedia.org%2F", NAV_OPEN, NULL);
		return true;
	case MenuNextPart: turn_page(1); return true;
	case MenuPrevPart: turn_page(-1); return true;
	case MenuSettings: edit_settings(); return true;
	case MenuProxy: edit_proxy(); return true;
	case MenuOpenFile: open_local_page(); return true;
	case MenuSavePage: save_local_page(); return true;
	case MenuImportBookmarks: import_bookmarks(); return true;
	case MenuExportBookmarks: export_bookmarks(); return true;
	case MenuNewTab: new_tab(); return true;
	case MenuSwitchTab: switch_tab(); return true;
	case MenuCloseTab: close_tab(); return true;
	case MenuHistory: show_history(); return true;
	case MenuClearCookies:
		palm_cookie_clear(APP_CREATOR, COOKIE_PREF_ID);
		status = "Cookies cleared.";
		draw_page();
		return true;
	case MenuClearHistory:
		MemSet(&palm_recent, sizeof(palm_recent), 0);
		save_recent();
		status = "History cleared.";
		draw_page();
		return true;
	case MenuClearGemini:
#ifdef PALM_OS5
		if (FrmAlert(ClearGeminiAlert) == 0) {
			stop_request();
			status = "Gemini trust cleared.";
			if (!palm_gemini_forget_pins())
				status = "Could not clear Gemini trust.";
			draw_page();
		}
#else
		status = "Gemini needs the Palm OS 5 build.";
		draw_page();
#endif
		return true;
	case MenuAbout:
		status = "pElinks " PELINKS_VERSION;
		draw_page();
		return true;
	default: return false;
	}
}

static Boolean tap_page(Coord x, Coord y)
{
	Int16 row;
	const Char *line;
	int length, column, part;
	struct palm_reader_image *image;

	if (!page || y < PageTop || y >= PageTop + visible_rows * cell_height ||
	    x < PageLeft || x >= PageLeft + page_width)
		return false;
	row = current.row + (y - PageTop) / cell_height;
	if (row >= palm_page_lines(page))
		return false;
	x -= PageLeft;
	image = palm_page_image_at(page, row, &part);
	if (image)
		return x < image->width && (y - PageTop) % cell_height + part * cell_height < image->height &&
		       follow(row, 0);
	line = palm_page_line(page, row, &length);
	for (column = 0; column < length; ++column) {
		x -= page_char_width(row, column, (UInt8)line[column]);
		if (x < 0)
			return follow(row, column);
	}
	return false;
}

/*
 * The scroll bar ignores a tap that ended before it started to follow the pen, which happens
 * while a page or image loads. Scroll once for a tap at this height.
 */
static void quick_scroll(Coord y)
{
	RectangleType bar;
	Coord trough, thumb, top;
	Int16 maximum = last_row(), rows;

	FrmGetObjectBounds(main_form, FrmGetObjectIndex(main_form, MainScrollBar), &bar);
	y -= bar.topLeft.y;
	if (!maximum || y < 0 || y >= bar.extent.y)
		return;
	/* The size and place of the thumb, as Palm OS draws it. */
	trough = bar.extent.y - 2 * ScrollArrow;
	thumb = (Int32)trough * visible_rows / (maximum + visible_rows);
	if (thumb < ScrollThumb)
		thumb = ScrollThumb;
	top = ScrollArrow + (Int32)(trough - thumb) * current.row / maximum;
	if (y < ScrollArrow)
		rows = -1;
	else if (y >= bar.extent.y - ScrollArrow)
		rows = 1;
	else if (y < top)
		rows = -visible_rows;
	else if (y >= top + thumb)
		rows = visible_rows;
	else
		return;
	current.row += rows;
	opened.shown = -1;
	draw_page();
}

static WChar navigation_key(EventPtr event)
{
	WChar key = event->data.keyDown.chr;
	UInt16 code;

	if (key != 0x0503)
		return key;
	/* Five-way Navigator event used by some Palm OS 5 handhelds. */
	code = event->data.keyDown.keyCode & 0x1f1f;
	if (code == 0x1000)
		return vchrRockerCenter;
	if (!(event->data.keyDown.modifiers & autoRepeatKeyMask))
		code &= code >> 8;
	switch (code & 0x1f) {
	case 1: return vchrRockerUp;
	case 2: return vchrRockerDown;
	case 4: return vchrRockerLeft;
	case 8: return vchrRockerRight;
	default: return key;
	}
}

static Boolean handle_form(EventPtr event)
{
	static Coord pen_y;
	static Boolean scrolled;

	switch ((UInt16)event->eType) {
	case frmOpenEvent:
		setup_input_area(main_form);
		/* Fall through. */
	case winDisplayChangedEvent:
		size_main_form();
		/* Fall through. */
	case frmUpdateEvent:
		FrmDrawForm(main_form);
		draw_page();
		return true;
	case ctlSelectEvent:
		return handle_action(event->data.ctlSelect.controlID);
	case menuEvent:
		return handle_action(event->data.menu.itemID);
	case sclEnterEvent:
		scrolled = false;
		return false;
	case sclExitEvent:
		if (!scrolled)
			quick_scroll(pen_y);
		return false;
	case sclRepeatEvent:
		scrolled = true;
		current.row = event->data.sclRepeat.newValue;
		opened.shown = -1;
		draw_page();
		return false;
	case penDownEvent:
		pen_y = event->screenY;
		return tap_page(event->screenX, event->screenY);
	case keyDownEvent: {
		WChar key = navigation_key(event);

		switch (key) {
		case chrPageUp:
		case chrPageDown:
			if (!request && key == chrPageDown && current.row == last_row() &&
			    current.part + 1 < article_count(article)) {
				turn_page(1);
				return true;
			}
			if (!request && key == chrPageUp && article && current.part && !current.row) {
				turn_page(-1);
				return true;
			}
			if (page)
				current.row += key == chrPageUp ? -visible_rows : visible_rows;
			opened.shown = -1;
			draw_page();
			return true;
		case chrUpArrow:
		case chrDownArrow:
		case vchrRockerUp:
		case vchrRockerDown:
			if (page)
				current.row += key == chrUpArrow || key == vchrRockerUp ? -1 : 1;
			opened.shown = -1;
			draw_page();
			return true;
		case vchrRockerLeft: move_history(-1); return true;
		case vchrRockerRight:
		case chrCarriageReturn:
		case vchrRockerCenter: follow_first_link(); return true;
		case chrEscape: stop_request(); return true;
		}
		break;
	}
	default:
		break;
	}
	return false;
}

static void load_browser_preferences(void)
{
	UInt16 size = sizeof(browser_preferences);
	UInt16 index;

	if (PrefGetAppPreferences(APP_CREATOR, BROWSER_PREF_ID, &browser_preferences,
				  &size, true) != PREF_VERSION ||
	    size != sizeof(browser_preferences) || browser_preferences.https_mode > HTTPS_PLAIN)
		MemSet(&browser_preferences, sizeof(browser_preferences), 0);
	browser_preferences.identity[sizeof(browser_preferences.identity) - 1] = 0;
	browser_preferences.proxy[sizeof(browser_preferences.proxy) - 1] = 0;
	apply_browser_preferences();
	if (browser_preferences.keep_cookies)
		palm_cookie_load(APP_CREATOR, COOKIE_PREF_ID, palm_cookie_now());
	if (!browser_preferences.save_history)
		return;
	size = sizeof(palm_recent);
	if (PrefGetAppPreferences(APP_CREATOR, HISTORY_PREF_ID, &palm_recent, &size, true) != PREF_VERSION ||
	    size != sizeof(palm_recent) || palm_recent.count > HISTORY_LIMIT)
		palm_recent.count = 0;
	for (index = 0; index < palm_recent.count; ++index)
		palm_recent.urls[index][PALM_URL_CAPACITY - 1] = 0;
}

static void load_preferences(void)
{
	UInt16 size = sizeof(preferences);
	UInt16 i;

	if (PrefGetAppPreferences(APP_CREATOR, PREF_ID, &preferences, &size, true) != PREF_VERSION ||
	    size != sizeof(preferences) || preferences.count > BOOKMARK_LIMIT) {
		MemSet(&preferences, sizeof(preferences), 0);
		return;
	}
	for (i = 0; i < preferences.count; ++i) {
		preferences.bookmarks[i].title[TITLE_CAPACITY - 1] = 0;
		preferences.bookmarks[i].url[PALM_URL_CAPACITY - 1] = 0;
	}
}

UInt32 PilotMain(UInt16 command, MemPtr parameters, UInt16 flags)
{
	EventType event;
	UInt32 version;
	UInt16 error;
	Int16 i;
	FontID old_font;

	(void)parameters;
	(void)flags;
	if (command != sysAppLaunchCmdNormalLaunch)
		return errNone;
	if (FtrGet(sysFtrCreator, sysFtrNumROMVersion, &version) != errNone ||
	    version < sysMakeROMVersion(3, 5, 0, sysROMStageDevelopment, 0)) {
		FrmAlert(NeedPalmOS35);
		return sysErrRomIncompatible;
	}
#ifdef PALM_OS5
	if (!palm_arm_tls_supported()) {
		FrmAlert(NeedPalmOS5);
		return sysErrRomIncompatible;
	}
#endif
	input_area = version >= sysMakeROMVersion(5, 0, 0, sysROMStageDevelopment, 0) &&
		     FtrGet(pinCreator, pinFtrAPIVersion, &version) == errNone &&
		     version >= pinAPIVersion1_1;
	load_preferences();
	load_browser_preferences();
	status = "Page > Open address";
	old_font = FntSetFont(stdFont);
	for (i = 0; i < 256; ++i) {
		Coord width = FntCharWidth((Char)i);

		glyph_widths[i] = width > 0 ? width : 1;
	}
	cell_height = FntLineHeight();
	FntSetFont(boldFont);
	for (i = 0; i < 256; ++i) {
		Coord width = FntCharWidth((Char)i);

		bold_glyph_widths[i] = width > 0 ? width : 1;
	}
	if (FntLineHeight() > cell_height)
		cell_height = FntLineHeight();
	FntSetFont(old_font);
	FrmGotoForm(MainForm);
	do {
		EvtGetEvent(&event, request ? 1 : evtWaitForever);
		if (event.eType == frmLoadEvent && event.data.frmLoad.formID == MainForm) {
			main_form = FrmInitForm(MainForm);
			if (!main_form)
				break;
			FrmSetActiveForm(main_form);
			FrmSetEventHandler(main_form, handle_form);
		} else if (!SysHandleEvent(&event) && !MenuHandleEvent(NULL, &event, &error)) {
			FrmDispatchEvent(&event);
		}
		if (event.eType != appStopEvent && request && main_form)
			step_request();
	} while (event.eType != appStopEvent);
	discard_request();
	palm_page_free(page);
	article_close(article);
	free_parked_tabs();
	if (browser_preferences.keep_cookies)
		palm_cookie_save(APP_CREATOR, COOKIE_PREF_ID, palm_cookie_now());
	palm_cookie_close();
	palm_http_clear_auth();
	FrmCloseAllForms();
	return errNone;
}
