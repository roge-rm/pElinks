#ifndef PELINKS_CE_BROWSER_WINDOW_H
#define PELINKS_CE_BROWSER_WINDOW_H

/* What the files that make up the browser window share. */

#include <windows.h>
#include <time.h>

#include "browser_history.h"
#include "browser_toolbar.h"
#include "library.h"
#include "net_ras.h"

struct ce_page;
struct ce_stylesheets;
struct el_form_control;

#define URL_CAPACITY CE_LIBRARY_URL_SIZE
#ifdef PELINKS_WINDOWS_MOBILE
#define TOOLBAR_HEIGHT 28
#else
#define TOOLBAR_HEIGHT 24
#endif
#define ACTIVITY_TIMER 1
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
#define COMMAND_PREVIOUS_PART 138
#define COMMAND_NEXT_PART 139
#define COMMAND_PROFILE 200

struct toolbar_button {
	unsigned int command;
	enum ce_toolbar_icon icon;
	const WCHAR *name;
	HWND window;
	int enabled;
};

/* pElinks.c */
extern struct ce_page *page;
extern int next_image;
extern struct ce_stylesheets *stylesheets;
extern int stylesheets_changed;
extern struct ce_location current;
extern struct ce_library *library;
extern HINSTANCE browser_instance;
extern int rows;
extern int cell_width;
extern int cell_height;
extern HFONT font;
extern unsigned long last_activity_tick;
extern time_t last_activity_time;

int message_box(HWND window, const WCHAR *message, UINT flags);
void show_message(HWND window, const WCHAR *message);
void begin_page_action(HWND window);
void end_page_action(HWND window);
int loading_page(void);
void cancel_request(HWND window);
void stop_image_request(void);
BOOL start_activity_timer(HWND window);
void set_title(HWND window);
void show_address(const char *url);
int clear_rows(void);
int scroll_limit(void);
void scroll_page(HWND window, int old_top);
void page_rectangle(HWND window, RECT *rectangle);
void invalidate_link(HWND window, int link);
void open_url_from(HWND window, const char *url, int navigation, const char *origin,
		   const char *body, unsigned int body_length, const char *content_type);
#ifdef PELINKS_WINDOWS_MOBILE
extern unsigned int toolbar_settings;
void mobile_popup(HWND window, HMENU menu, unsigned int command);
#else
struct toolbar_button *toolbar_button(unsigned int command);
#endif

/* browser_edit.c */
extern HWND form_entry;
extern int form_entry_link;
extern int form_entry_busy;

int text_field(const struct el_form_control *control);
void edit_form(HWND window, const struct el_form_control *control);
int edit_text_field(HWND window, const struct el_form_control *control, const POINT *pointer);
/* Closes the text field. Returns 0 if its text could not be kept. */
int finish_form_edit(HWND window, int save);
#ifdef PELINKS_WINDOWS_MOBILE
void position_form_entry(HWND window);
#endif

/* browser_network.c */
extern struct ce_ras_link dial_link;
extern RASENTRYNAME *network_profiles;
extern DWORD network_profile_count;

void network_menu(HWND window);
void dial_profile(HWND window, const WCHAR *profile);
void disconnect_profile(HWND window);

#endif
