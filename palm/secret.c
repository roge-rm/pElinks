#include "secret.h"
#include "secret_ids.h"

#define DANA_VIRTUAL_KEY 0x2000
#define DANA_RETURN 0x40
#define DANA_ESCAPE 0x48
#define DANA_BACKSPACE 0x03
#define KEY_COUNT (SecretKeyLast - SecretKeyFirst + 1)

enum keyboard_page { Lower, Upper, Symbols };
enum prompt_result { Typing, Accepted, Cancelled };

struct secret_prompt {
	FormPtr form;
	Char *value;
	UInt16 count;
	UInt16 capacity;
	enum keyboard_page page;
	enum prompt_result result;
	Char key[KEY_COUNT][2];
};

static const Char keyboard[][KEY_COUNT + 1] = {
	"1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm,./",
	"!@#$%^&*()" "QWERTYUIOP" "ASDFGHJKL_" "ZXCVBNM<>?",
	"`~[]{}\\|+=" "';\":,./<>?" "!@#$%^&*()" "0123456789"
};

static void draw_mask(struct secret_prompt *prompt)
{
	RectangleType bounds;
	Char marks[40];
	FontID font = FntSetFont(stdFont);
	UInt16 max_marks, count;
	Coord width = FntCharWidth('*');

	FrmGetObjectBounds(prompt->form, FrmGetObjectIndex(prompt->form, SecretMask), &bounds);
	WinEraseRectangle(&bounds, 0);
	WinDrawRectangleFrame(simpleFrame, &bounds);
	max_marks = (bounds.extent.x - 6) / width;
	if (max_marks > sizeof(marks))
		max_marks = sizeof(marks);
	count = prompt->count < max_marks ? prompt->count : max_marks;
	MemSet(marks, count, '*');
	if (count)
		WinDrawChars(marks, count, bounds.topLeft.x + 3, bounds.topLeft.y + 2);
	FntSetFont(font);
}

static void set_keyboard(struct secret_prompt *prompt)
{
	UInt16 i;
	ControlPtr control;

	for (i = 0; i < KEY_COUNT; ++i) {
		prompt->key[i][0] = keyboard[prompt->page][i];
		control = FrmGetObjectPtr(prompt->form, FrmGetObjectIndex(prompt->form, SecretKeyFirst + i));
		CtlSetLabel(control, prompt->key[i]);
	}
}

static void edit(struct secret_prompt *prompt, WChar ch)
{
	if (ch == chrBackspace) {
		if (prompt->count)
			prompt->value[--prompt->count] = 0;
	} else if (ch >= ' ' && ch <= '~' && prompt->count < prompt->capacity - 1) {
		prompt->value[prompt->count++] = ch;
		prompt->value[prompt->count] = 0;
	}
	draw_mask(prompt);
}

static Boolean keyboard_event(struct secret_prompt *prompt, const EventType *event)
{
	WChar ch = event->data.keyDown.chr;

	if (ch == DANA_VIRTUAL_KEY) {
		switch (event->data.keyDown.keyCode & 0xff) {
		case DANA_RETURN: ch = chrCarriageReturn; break;
		case DANA_ESCAPE: ch = chrEscape; break;
		case DANA_BACKSPACE: ch = chrBackspace; break;
		default: return false;
		}
	}
	if (ch == chrCarriageReturn || ch == chrLineFeed)
		prompt->result = Accepted;
	else if (ch == chrEscape)
		prompt->result = Cancelled;
	else if (ch == chrBackspace || (ch >= ' ' && ch <= '~' &&
		 !(event->data.keyDown.modifiers & commandKeyMask)))
		edit(prompt, ch);
	else
		return false;
	return true;
}

static void control_event(struct secret_prompt *prompt, UInt16 id)
{
	switch (id) {
	case SecretOK:
		prompt->result = Accepted;
		break;
	case SecretCancel:
		prompt->result = Cancelled;
		break;
	case SecretDelete:
		edit(prompt, chrBackspace);
		break;
	case SecretSpace:
		edit(prompt, ' ');
		break;
	case SecretShift:
		prompt->page = prompt->page == Upper ? Lower : Upper;
		set_keyboard(prompt);
		break;
	case SecretSymbols:
		prompt->page = prompt->page == Symbols ? Lower : Symbols;
		set_keyboard(prompt);
		break;
	default:
		if (id >= SecretKeyFirst && id <= SecretKeyLast)
			edit(prompt, keyboard[prompt->page][id - SecretKeyFirst]);
		break;
	}
}

static void draw(struct secret_prompt *prompt)
{
	FrmDrawForm(prompt->form);
	draw_mask(prompt);
}

Boolean palm_secret_prompt(const Char *title, Char *value, UInt16 capacity)
{
	FormPtr previous;
	struct secret_prompt prompt;
	EventType event;
	Char caption[81];
	Int16 title_length;
	Coord width = 130;
	Boolean fits;
	Boolean defer = false;

	if (!value || !capacity)
		return false;
	MemSet(value, capacity, 0);
	MemSet(&prompt, sizeof(prompt), 0);
	prompt.form = FrmInitForm(SecretForm);
	if (!prompt.form)
		return false;
	prompt.value = value;
	prompt.capacity = capacity;
	if (title && *title) {
		FontID font = FntSetFont(boldFont);

		title_length = StrLen(title);
		if (title_length >= sizeof(caption))
			title_length = sizeof(caption) - 1;
		FntCharsInWidth(title, &width, &title_length, &fits);
		FntSetFont(font);
		MemMove(caption, title, title_length);
		caption[title_length] = 0;
		FrmSetTitle(prompt.form, caption);
	}
	previous = FrmGetActiveForm();
	FrmSetActiveForm(prompt.form);
	set_keyboard(&prompt);
	draw(&prompt);
	while (prompt.result == Typing) {
		EvtGetEvent(&event, evtWaitForever);
		switch (event.eType) {
		case appStopEvent:
		case frmLoadEvent:
		case frmGotoEvent:
		case frmOpenEvent:
		case frmCloseEvent:
		case frmSaveEvent:
			defer = true;
			prompt.result = Cancelled;
			continue;
		case frmUpdateEvent:
			if (event.data.frmUpdate.formID == SecretForm)
				draw(&prompt);
			continue;
		case keyDownEvent:
			if (keyboard_event(&prompt, &event))
				continue;
			break;
		case ctlSelectEvent:
			control_event(&prompt, event.data.ctlSelect.controlID);
			continue;
		default:
			break;
		}
		if (!SysHandleEvent(&event))
			FrmDispatchEvent(&event);
	}
	FrmEraseForm(prompt.form);
	FrmDeleteForm(prompt.form);
	if (previous)
		FrmSetActiveForm(previous);
	if (defer)
		EvtAddEventToQueue(&event);
	if (prompt.result != Accepted)
		MemSet(value, capacity, 0);
	return prompt.result == Accepted;
}
