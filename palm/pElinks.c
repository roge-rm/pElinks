#include <PalmOS.h>
#include <Chars.h>

#include "http.h"
#include "reader.h"
#include "resources.h"

#define APP_CREATOR 'pEln'
#define PREF_ID 0
#define PREF_VERSION 1
#define BOOKMARK_LIMIT 8
#define HISTORY_LIMIT 8
#define FIND_CAPACITY 64
#define TITLE_CAPACITY 40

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

struct location {
	Char url[PALM_URL_CAPACITY];
	Int16 row;
};

struct bookmark {
	Char title[TITLE_CAPACITY];
	Char url[PALM_URL_CAPACITY];
};

struct preferences {
	UInt16 count;
	struct bookmark bookmarks[BOOKMARK_LIMIT];
};

static FormType *main_form;
static struct palm_http *request;
static struct palm_page *page;
static struct location current;
static struct location history[HISTORY_LIMIT];
static struct preferences preferences;
static UInt16 history_count, history_position, requested_position;
static enum navigation pending_navigation;
static Boolean input_area;
static Coord cell_height, screen_width, screen_height, page_width, page_height;
static UInt8 glyph_widths[256];
static Int16 visible_rows;
static Int16 matched_row = -1, matched_column;
static Char find_text[FIND_CAPACITY];
static const Char *status;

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
	if (current.row > maximum)
		current.row = maximum;
	if (current.row < 0)
		current.row = 0;
	RctSetRectangle(&area, PageLeft, PageTop, page_width, page_height);
	WinEraseRectangle(&area, 0);
	old_font = FntSetFont(stdFont);
	for (row = current.row, y = PageTop; page && row < palm_page_lines(page) &&
	     row - current.row < visible_rows; ++row, y += cell_height) {
		int length;
		const Char *line = palm_page_line(page, row, &length);

		Coord x = PageLeft;
		UInt16 column;

		for (column = 0; column < length; ++column) {
			Coord width = glyph_widths[(UInt8)line[column]];
			const Char *field;

			WinDrawChars(line + column, 1, x, y);
			if (palm_page_link(page, row, column, &field))
				WinDrawLine(x, y + cell_height - 1, x + width - 1, y + cell_height - 1);
			if (row == matched_row && column >= matched_column &&
			    column < matched_column + find_length) {
				RctSetRectangle(&area, x, y, width, cell_height);
				WinInvertRectangle(&area, 0);
			}
			x += width;
		}
	}
	bar = FrmGetObjectPtr(main_form, FrmGetObjectIndex(main_form, MainScrollBar));
	SclSetScrollBar(bar, current.row, 0, maximum, visible_rows);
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

static void stop_request(void)
{
	if (!request)
		return;
	palm_http_close(request);
	request = NULL;
	status = "Load stopped.";
	draw_page();
}

static void save_location(void)
{
	if (history_count)
		history[history_position] = current;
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
	history[history_position] = current;
}

static void navigate(const Char *url, enum navigation action)
{
	const Char *error;

	stop_request();
	request = palm_http_start(url, &error);
	pending_navigation = action;
	status = error;
	if (request)
		status = "Loading...";
	draw_page();
}

static void step_request(void)
{
	enum palm_http_state state = palm_http_step(request);
	const Char *url;
	const Char *anchor;
	Int16 top = 0;
	struct palm_page *loaded;

	if (state == PALM_HTTP_PENDING)
		return;
	if (state == PALM_HTTP_FAILED) {
		status = palm_http_error(request);
	} else {
		url = palm_http_url(request);
		loaded = palm_page_render_width(palm_http_body(request), palm_http_length(request),
						glyph_widths, page_width, palm_http_is_html(request));
		if (!loaded) {
			status = "Not enough memory to open this page.";
		} else {
			save_location();
			if (pending_navigation == NAV_HISTORY) {
				history_position = requested_position;
				top = history[history_position].row;
			} else if (pending_navigation == NAV_RELOAD) {
				top = current.row;
			} else {
				anchor = StrChr(url, '#');
				if (anchor)
					top = palm_page_anchor(loaded, anchor + 1);
			}
			palm_page_free(page);
			page = loaded;
			copy_text(current.url, url, sizeof(current.url));
			current.row = top;
			if (pending_navigation == NAV_OPEN)
				add_location();
			else
				save_location();
			matched_row = -1;
			status = NULL;
			if (palm_page_truncated(page))
				status = "Page shortened.";
		}
	}
	palm_http_close(request);
	request = NULL;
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

static Boolean prompt(UInt16 form_id, UInt16 field_id, UInt16 accept_id,
                      Char *value, UInt16 capacity)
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
	accepted = FrmDoDialog(dialog) == accept_id;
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
	navigate(start, NAV_OPEN);
}

static Boolean same_document(const Char *a, const Char *b)
{
	while (*a && *a != '#' && *a == *b) {
		++a;
		++b;
	}
	return (!*a || *a == '#') && (!*b || *b == '#');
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
	if (same_document(history[target].url, current.url)) {
		save_location();
		history_position = target;
		current = history[target];
		matched_row = -1;
		status = NULL;
		draw_page();
	} else {
		requested_position = target;
		navigate(history[target].url, NAV_HISTORY);
	}
}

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
	for (part = 0; part < 2; ++part) {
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

static Boolean follow(Int16 row, Int16 column)
{
	const Char *field, *href;
	const Char *anchor;
	Char url[PALM_URL_CAPACITY];

	if (!page)
		return false;
	href = palm_page_link(page, row, column, &field);
	if (!href)
		return false;
	if (!palm_url_resolve(current.url, href, url)) {
		status = "Could not open this link.";
		draw_page();
		return true;
	}
	if (field) {
		Char query[FIND_CAPACITY] = "";

		if (!prompt(FindForm, FindField, FindOK, query, sizeof(query)))
			return true;
		if (!append_query(url, sizeof(url), field, query)) {
			status = "Search address is too long.";
			draw_page();
			return true;
		}
	}
	anchor = StrChr(url, '#');
	if (anchor && same_document(url, current.url)) {
		Int16 target = anchor[1] ? palm_page_anchor(page, anchor + 1) : 0;

		if (target >= 0) {
			save_location();
			copy_text(current.url, url, sizeof(current.url));
			current.row = target;
			add_location();
			status = NULL;
			draw_page();
		} else {
			status = "Section not found.";
			draw_page();
		}
	} else {
		navigate(url, NAV_OPEN);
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
				matched_column = column;
				status = NULL;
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
	struct bookmark *entry;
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
		title = palm_page_title(page);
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
		navigate(preferences.bookmarks[selected].url, NAV_OPEN);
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
			navigate(current.url, NAV_RELOAD);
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
	case MenuAbout:
		status = "pElinks for Palm OS";
		draw_page();
		return true;
	default: return false;
	}
}

static Boolean tap_page(Coord x, Coord y)
{
	Int16 row;
	const Char *line;
	int length, column;

	if (!page || y < PageTop || y >= PageTop + visible_rows * cell_height ||
	    x < PageLeft || x >= PageLeft + page_width)
		return false;
	row = current.row + (y - PageTop) / cell_height;
	if (row >= palm_page_lines(page))
		return false;
	line = palm_page_line(page, row, &length);
	x -= PageLeft;
	for (column = 0; column < length; ++column) {
		x -= glyph_widths[(UInt8)line[column]];
		if (x < 0)
			return follow(row, column);
	}
	return false;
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
	case sclRepeatEvent:
		current.row = event->data.sclRepeat.newValue;
		draw_page();
		return false;
	case penDownEvent:
		return tap_page(event->screenX, event->screenY);
	case keyDownEvent: {
		WChar key = navigation_key(event);

		switch (key) {
		case chrPageUp:
		case chrPageDown:
			current.row += key == chrPageUp ? -visible_rows : visible_rows;
			draw_page();
			return true;
		case vchrRockerUp:
		case vchrRockerDown:
			current.row += key == vchrRockerUp ? -1 : 1;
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
	input_area = version >= sysMakeROMVersion(5, 0, 0, sysROMStageDevelopment, 0) &&
		     FtrGet(pinCreator, pinFtrAPIVersion, &version) == errNone &&
		     version >= pinAPIVersion1_1;
	load_preferences();
	status = "Page > Open address";
	old_font = FntSetFont(stdFont);
	for (i = 0; i < 256; ++i) {
		Coord width = FntCharWidth((Char)i);

		glyph_widths[i] = width > 0 ? width : 1;
	}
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
	palm_http_close(request);
	palm_page_free(page);
	FrmCloseAllForms();
	return errNone;
}
