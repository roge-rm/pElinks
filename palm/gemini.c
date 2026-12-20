#include "gemini.h"

#define GEMINI_HEADER_LIMIT 1029

static Boolean valid_meta(const UInt8 *text, const UInt8 *end)
{
	while (text < end) {
		UInt8 first = *text++;
		UInt16 remaining;
		UInt8 minimum = 0x80, maximum = 0xbf;

		if (first >= ' ' && first < 127)
			continue;
		if (first >= 0xc2 && first <= 0xdf) {
			remaining = 1;
			if (first == 0xc2)
				minimum = 0xa0;
		} else if (first >= 0xe0 && first <= 0xef) {
			remaining = 2;
			if (first == 0xe0)
				minimum = 0xa0;
			if (first == 0xed)
				maximum = 0x9f;
		} else if (first >= 0xf0 && first <= 0xf4) {
			remaining = 3;
			if (first == 0xf0)
				minimum = 0x90;
			if (first == 0xf4)
				maximum = 0x8f;
		} else {
			return false;
		}
		if (end - text < remaining || *text < minimum || *text > maximum)
			return false;
		++text;
		while (--remaining) {
			UInt8 next = *text++;

			if (next < 0x80 || next > 0xbf)
				return false;
		}
	}
	return true;
}

Boolean palm_gemini_status(Char *line, UInt16 length, UInt16 *status, Char **meta)
{
	if (length < 4 || length > GEMINI_HEADER_LIMIT || line[length - 2] != '\r' ||
	    line[length - 1] != '\n' || line[0] < '1' || line[0] > '6' ||
	    line[1] < '0' || line[1] > '9' ||
	    (length == 4 ? line[0] < '4' : line[2] != ' '))
		return false;
	if (length > 4 && !valid_meta((UInt8 *)line + 3, (UInt8 *)line + length - 2))
		return false;
	*status = (line[0] - '0') * 10 + line[1] - '0';
	line[length - 2] = 0;
	*meta = line + (length == 4 ? 2 : 3);
	return *status >= 40 || **meta;
}

struct html_output {
	Char *data;
	UInt16 used;
	UInt16 capacity;
	Boolean failed;
};

static void add(struct html_output *out, const Char *text, UInt16 count)
{
	if (count > out->capacity - out->used) {
		out->failed = true;
		return;
	}
	if (out->data)
		MemMove(out->data + out->used, text, count);
	out->used += count;
}

static void escaped(struct html_output *out, const Char *text, const Char *end)
{
	while (text < end && !out->failed) {
		switch (*text) {
		case '&': add(out, "&amp;", 5); break;
		case '<': add(out, "&lt;", 4); break;
		case '>': add(out, "&gt;", 4); break;
		case '"': add(out, "&quot;", 6); break;
		case 0: add(out, "?", 1); break;
		default: add(out, text, 1); break;
		}
		++text;
	}
}

static const Char *skip_space(const Char *text, const Char *end)
{
	while (text < end && (*text == ' ' || *text == '\t'))
		++text;
	return text;
}

static void render_link(struct html_output *out, const Char *text, const Char *end)
{
	const Char *url = skip_space(text, end);
	const Char *stop = url;
	const Char *label;

	while (stop < end && (UInt8)*stop > ' ' && (UInt8)*stop != 127)
		++stop;
	if (url == stop)
		return;
	label = skip_space(stop, end);
	add(out, "<p><a href=\"", 12);
	escaped(out, url, stop);
	add(out, "\">", 2);
	if (label == end)
		escaped(out, url, stop);
	else
		escaped(out, label, end);
	add(out, "</a></p>", 8);
}

static void render(struct html_output *out, const Char *text, const Char *end)
{
	Boolean pre = false;
	Boolean list = false;

	while (text < end && !out->failed) {
		const Char *stop = text;
		const Char *line_end;
		UInt16 length;
		Boolean bullet;

		while (stop < end && *stop != '\n')
			++stop;
		line_end = stop;
		if (line_end > text && line_end[-1] == '\r')
			--line_end;
		length = line_end - text;
		bullet = !pre && length >= 2 && text[0] == '*' && text[1] == ' ';
		if (list && !bullet)
			add(out, "</ul>", 5);
		else if (!list && bullet)
			add(out, "<ul>", 4);
		list = bullet;

		if (length >= 3 && text[0] == '`' && text[1] == '`' && text[2] == '`') {
			if (pre)
				add(out, "</pre>", 6);
			else
				add(out, "<pre>", 5);
			pre = !pre;
		} else if (pre) {
			escaped(out, text, line_end);
			add(out, "\n", 1);
		} else if (length >= 2 && text[0] == '=' && text[1] == '>') {
			render_link(out, text + 2, line_end);
		} else if (bullet) {
			add(out, "<li>", 4);
			escaped(out, text + 2, line_end);
			add(out, "</li>", 5);
		} else if (length && text[0] == '#') {
			Char tag[5] = {'<', 'h', '1', '>', 0};
			Char close[6] = {'<', '/', 'h', '1', '>', 0};
			const Char *content = text + 1;
			while (content < line_end && *content == '#' && content - text < 3)
				++content;
			tag[2] = close[3] = '0' + (content - text);
			add(out, tag, 4);
			escaped(out, skip_space(content, line_end), line_end);
			add(out, close, 5);
		} else if (length && text[0] == '>') {
			add(out, "<blockquote>", 12);
			escaped(out, skip_space(text + 1, line_end), line_end);
			add(out, "</blockquote>", 13);
		} else {
			add(out, "<p>", 3);
			escaped(out, text, line_end);
			add(out, "</p>", 4);
		}
		text = stop == end ? end : stop + 1;
	}
	if (pre)
		add(out, "</pre>", 6);
	if (list)
		add(out, "</ul>", 5);
}

Char *palm_gemtext_to_html(const Char *text, UInt16 length, UInt16 capacity, UInt16 *out_len)
{
	struct html_output out;

	if (length >= 3 && !MemCmp(text, "\xef\xbb\xbf", 3)) {
		text += 3;
		length -= 3;
	}
	MemSet(&out, sizeof(out), 0);
	out.capacity = capacity;
	render(&out, text, text + length);
	if (out.failed)
		return NULL;
	out.data = MemPtrNew((UInt32)out.used + 1);
	if (!out.data)
		return NULL;
	out.capacity = out.used;
	out.used = 0;
	render(&out, text, text + length);
	out.data[out.used] = 0;
	*out_len = out.used;
	return out.data;
}

#ifdef PALM_OS5
#include "arm/bridge.h"

#define PIN_DB_NAME "pElinks Gemini Pins"
#define PIN_DB_TYPE 'plGP'
#define PIN_CREATOR 'pEln'
#define PIN_COUNT_MAX 32
#define PIN_HOST_SIZE 256

struct gemini_pin {
	Char host[PIN_HOST_SIZE];
	UInt8 port[2];
	UInt8 fingerprint[ARM_FINGERPRINT_SIZE];
};

enum pin_result { PIN_OK, PIN_UNAVAILABLE, PIN_CHANGED, PIN_FULL };

const Char *palm_gemini_authenticate(const Char *host, UInt16 port, const UInt8 *fingerprint)
{
	static const Char unavailable[] = "Could not save Gemini trust.";
	LocalID id = DmFindDatabase(0, PIN_DB_NAME);
	DmOpenRef db;
	UInt32 type = 0, creator = 0;
	struct gemini_pin key;
	UInt16 count, index;
	enum pin_result result = PIN_UNAVAILABLE;

	if (!*host || StrLen(host) >= sizeof(key.host))
		return unavailable;
	MemSet(&key, sizeof(key), 0);
	for (index = 0; host[index]; ++index) {
		Char c = host[index];

		key.host[index] = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
	}
	key.port[0] = port >> 8;
	key.port[1] = port;
	MemMove(key.fingerprint, fingerprint, sizeof(key.fingerprint));

	if (!id) {
		if (DmCreateDatabase(0, PIN_DB_NAME, PIN_CREATOR, PIN_DB_TYPE, false) != errNone)
			return unavailable;
		id = DmFindDatabase(0, PIN_DB_NAME);
	}
	if (!id || DmDatabaseInfo(0, id, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
				  NULL, NULL, &type, &creator) != errNone ||
	    type != PIN_DB_TYPE || creator != PIN_CREATOR)
		return unavailable;
	db = DmOpenDatabase(0, id, dmModeReadWrite);
	if (!db)
		return unavailable;

	count = DmNumRecords(db);
	if (count > PIN_COUNT_MAX)
		goto done;
	for (index = 0; index < count; ++index) {
		MemHandle handle = DmQueryRecord(db, index);
		const struct gemini_pin *pin;
		Boolean matches;

		if (!handle || MemHandleSize(handle) != sizeof(*pin))
			goto done;
		pin = MemHandleLock(handle);
		if (!pin)
			goto done;
		matches = !MemCmp(pin->host, key.host, sizeof(key.host)) &&
			  !MemCmp(pin->port, key.port, sizeof(key.port));
		if (matches) {
			if (MemCmp(pin->fingerprint, fingerprint, sizeof(key.fingerprint)))
				result = PIN_CHANGED;
			else
				result = PIN_OK;
		}
		MemHandleUnlock(handle);
		if (matches)
			goto done;
	}

	if (count == PIN_COUNT_MAX) {
		result = PIN_FULL;
	} else {
		MemHandle handle = DmNewRecord(db, &index, sizeof(key));
		MemPtr pin;

		if (!handle)
			goto done;
		pin = MemHandleLock(handle);
		if (pin) {
			if (DmWrite(pin, 0, &key, sizeof(key)) == errNone)
				result = PIN_OK;
			MemHandleUnlock(handle);
		}
		if (DmReleaseRecord(db, index, result == PIN_OK) != errNone)
			result = PIN_UNAVAILABLE;
		if (result != PIN_OK)
			DmRemoveRecord(db, index);
	}
done:
	if (DmCloseDatabase(db) != errNone)
		return unavailable;
	switch (result) {
	case PIN_OK: return NULL;
	case PIN_CHANGED: return "The Gemini certificate changed.";
	case PIN_FULL: return "Gemini trust list is full.";
	default: return unavailable;
	}
}

Boolean palm_gemini_forget_pins(void)
{
	LocalID id = DmFindDatabase(0, PIN_DB_NAME);
	UInt32 type = 0, creator = 0;

	if (!id)
		return true;
	return DmDatabaseInfo(0, id, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
			      NULL, NULL, &type, &creator) == errNone &&
	       type == PIN_DB_TYPE && creator == PIN_CREATOR &&
	       DmDeleteDatabase(0, id) == errNone;
}
#endif
