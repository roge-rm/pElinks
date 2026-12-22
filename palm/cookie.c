#include <stdlib.h>
#include <string.h>

#ifdef __palmos__
#include <PalmOS.h>
#endif

#include "cookie.h"

#define COOKIE_COUNT 24
#define COOKIE_BUDGET 8192U
#define HOST_SIZE 254
#define PATH_SIZE 128
#define NAME_SIZE 64
#define VALUE_SIZE 1025
#define LAST_TIME 0xffffffffUL
#define COOKIE_VERSION 1

enum {
	COOKIE_LAX = 0,
	COOKIE_STRICT = 1,
	COOKIE_NONE = 2,
	COOKIE_POLICY = 3,
	COOKIE_SECURE = 4
};

struct cookie {
	unsigned long expires;
	unsigned short size;
	unsigned short path;
	unsigned short name;
	unsigned short value;
	unsigned char flags;
	char text[1];
};

struct cookie_parts {
	const char *host, *path, *name, *value;
	unsigned int host_length, path_length, name_length, value_length;
	unsigned long expires;
	unsigned char flags;
};

static struct cookie *jar[COOKIE_COUNT];
static unsigned int count, used;
static int dirty;

static int space(char c)
{
	return c == ' ' || c == '\t';
}

static unsigned char fold(unsigned char c)
{
	return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int insensitive(const char *left, const char *right, unsigned int length)
{
	unsigned int i;

	for (i = 0; i < length; ++i)
		if (fold(left[i]) != fold(right[i]))
			return 0;
	return 1;
}

static int same(const char *start, const char *end, const char *word)
{
	unsigned int length = end - start;

	return length == strlen(word) && insensitive(start, word, length);
}

static int digit(char c)
{
	return c >= '0' && c <= '9';
}

static int valid_host(const char *start, unsigned int length)
{
	const char *end = start + length;

	if (!length || length >= HOST_SIZE)
		return 0;
	for (; start < end; ++start) {
		unsigned char c = fold(*start);

		if (!(c >= 'a' && c <= 'z') && !digit(c) && c != '-' && c != '.' && c != '_')
			return 0;
	}
	return 1;
}

static int valid_path(const char *start, unsigned int length)
{
	const char *end = start + length;

	if (!length || length >= PATH_SIZE || *start != '/')
		return 0;
	for (; start < end; ++start)
		if ((unsigned char)*start < ' ' || (unsigned char)*start >= 127 || *start == ';')
			return 0;
	return 1;
}

static int valid_name(const char *start, unsigned int length)
{
	const char *end = start + length;

	if (!length || length >= NAME_SIZE)
		return 0;
	for (; start < end; ++start)
		if ((unsigned char)*start <= ' ' || (unsigned char)*start >= 127 ||
		    strchr("()<>@,;:\\\"/[]?={}", *start))
			return 0;
	return 1;
}

static int valid_value(const char *start, unsigned int length)
{
	const char *end = start + length;

	if (length >= VALUE_SIZE)
		return 0;
	if (length >= 2 && *start == '"' && end[-1] == '"') {
		++start;
		--end;
	}
	for (; start < end; ++start)
		if ((unsigned char)*start <= ' ' || (unsigned char)*start >= 127 ||
		    strchr("\",;\\", *start))
			return 0;
	return 1;
}

static unsigned int resource_length(const char *path, unsigned int length)
{
	unsigned int i;

	for (i = 0; i < length; ++i)
		if (path[i] == '?' || path[i] == '#')
			return i;
	return length;
}

static void default_path(struct cookie_parts *cookie, const char *path, unsigned int length)
{
	length = resource_length(path, length);
	while (length > 1 && path[length - 1] != '/')
		--length;
	if (length < 2) {
		cookie->path = "/";
		cookie->path_length = 1;
	} else {
		cookie->path = path;
		cookie->path_length = length - 1;
	}
}

static int date_delimiter(unsigned char c)
{
	return c == '\t' || (c >= ' ' && c <= '/') || (c >= ';' && c <= '@') ||
	       (c >= '[' && c <= '`') || (c >= '{' && c <= '~');
}

static int date_number(const char **start, const char *end, unsigned int minimum,
		       unsigned int maximum)
{
	const char *pos = *start;
	unsigned int length = 0, value = 0;

	while (pos < end && digit(*pos) && length < maximum) {
		value = value * 10 + *pos++ - '0';
		++length;
	}
	if (length < minimum || (pos < end && digit(*pos)))
		return -1;
	*start = pos;
	return value;
}

static int date_time(const char *start, const char *end, unsigned long *time)
{
	int hour, minute, second;

	hour = date_number(&start, end, 1, 2);
	if (hour < 0 || hour > 23 || start == end || *start++ != ':')
		return 0;
	minute = date_number(&start, end, 1, 2);
	if (minute < 0 || minute > 59 || start == end || *start++ != ':')
		return 0;
	second = date_number(&start, end, 1, 2);
	if (second < 0 || second > 59 || start != end)
		return 0;
	*time = hour * 3600UL + minute * 60UL + second;
	return 1;
}

static int date_month(const char *start, const char *end)
{
	static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
	int month;

	if (end - start < 3)
		return -1;
	for (month = 0; month < 12; ++month)
		if (insensitive(start, months + month * 3, 3))
			return month;
	return -1;
}

static int leap(int year)
{
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static unsigned long expire_date(const char *pos, const char *end)
{
	static const unsigned char days_in_month[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int day = -1, month = -1, year = -1, i, have_time = 0;
	unsigned long time = 0, days = 0;

	while (pos < end) {
		const char *start;
		const char *number;

		while (pos < end && date_delimiter(*pos))
			++pos;
		start = pos;
		while (pos < end && !date_delimiter(*pos))
			++pos;
		if (start == pos)
			break;
		number = start;
		if (!have_time && date_time(start, pos, &time))
			have_time = 1;
		else if (day < 0 && date_number(&number, pos, 1, 2) >= 0 && number == pos) {
			number = start;
			day = date_number(&number, pos, 1, 2);
		} else if (month < 0 && date_month(start, pos) >= 0) {
			month = date_month(start, pos);
		} else if (year < 0) {
			number = start;
			year = date_number(&number, pos, 2, 4);
			if (number != pos)
				year = -1;
		}
	}
	if (year >= 70 && year < 100)
		year += 1900;
	else if (year >= 0 && year < 70)
		year += 2000;
	if (year < 1601 || month < 0 || day < 1 || !have_time ||
	    day > days_in_month[month] + (month == 1 && leap(year)))
		return 0;
	if (year < 1904)
		return 1;
	if (year > 2040)
		return LAST_TIME;
	for (i = 1904; i < year; ++i)
		days += 365 + leap(i);
	for (i = 0; i < month; ++i)
		days += days_in_month[i] + (i == 1 && leap(year));
	days += day - 1;
	if (days > (LAST_TIME - time) / 86400UL)
		return LAST_TIME;
	time += days * 86400UL;
	return time ? time : 1;
}

static int max_age(const char *pos, const char *end, unsigned long now, unsigned long *expiry)
{
	unsigned long seconds = 0;
	int negative = pos < end && *pos == '-';

	if (negative)
		++pos;
	if (pos == end)
		return 0;
	for (; pos < end; ++pos) {
		if (!digit(*pos))
			return 0;
		if (seconds > (LAST_TIME - (*pos - '0')) / 10UL)
			seconds = LAST_TIME;
		else
			seconds = seconds * 10UL + *pos - '0';
	}
	if (negative || !seconds)
		*expiry = 1;
	else if (seconds > LAST_TIME - now)
		*expiry = LAST_TIME;
	else
		*expiry = now + seconds;
	return 1;
}

static const char *trim(const char *start, const char *end)
{
	while (end > start && space(end[-1]))
		--end;
	return end;
}

static int prefix(const char *name, unsigned int length, const char *word)
{
	unsigned int size = strlen(word);

	return length >= size && insensitive(name, word, size);
}

static int valid_parts(const struct cookie_parts *cookie)
{
	return valid_host(cookie->host, cookie->host_length) &&
	       valid_path(cookie->path, cookie->path_length) &&
	       valid_name(cookie->name, cookie->name_length) &&
	       valid_value(cookie->value, cookie->value_length) &&
	       ((cookie->flags & COOKIE_POLICY) != COOKIE_NONE || (cookie->flags & COOKIE_SECURE)) &&
	       (!prefix(cookie->name, cookie->name_length, "__Secure-") || (cookie->flags & COOKIE_SECURE)) &&
	       (!prefix(cookie->name, cookie->name_length, "__Host-") ||
		((cookie->flags & COOKIE_SECURE) && cookie->path_length == 1));
}

/* A parent domain ends at a dot in the host. IP addresses have no parent. */
static int parent_domain(const struct cookie_parts *cookie, const char *domain, unsigned int length)
{
	unsigned int start = cookie->host_length - length;

	return length < cookie->host_length && cookie->host[start - 1] == '.' &&
	       !digit(cookie->host[cookie->host_length - 1]) &&
	       insensitive(domain, cookie->host + start, length);
}

static int parse_cookie(struct cookie_parts *cookie, const char *source,
			int secure, const char *path, unsigned int path_length, unsigned long now)
{
	const char *pos = source;
	int first = 1, explicit_domain = 0, explicit_path = 0;
	unsigned long age = 0;

	default_path(cookie, path, path_length);
	for (;;) {
		const char *stop = strchr(pos, ';');
		const char *end = stop ? stop : pos + strlen(pos);
		const char *equals, *name_end, *value, *value_end;

		while (pos < end && space(*pos))
			++pos;
		equals = memchr(pos, '=', end - pos);
		name_end = trim(pos, equals ? equals : end);
		value = equals ? equals + 1 : end;
		while (value < end && space(*value))
			++value;
		value_end = trim(value, end);
		if (first) {
			if (!equals)
				return 0;
			cookie->name = pos;
			cookie->name_length = name_end - pos;
			cookie->value = value;
			cookie->value_length = value_end - value;
			first = 0;
		} else if (same(pos, name_end, "secure")) {
			cookie->flags |= COOKIE_SECURE;
		} else if (same(pos, name_end, "domain")) {
			explicit_domain = 1;
			if (value < value_end && *value == '.')
				++value;
			/* A cookie for a parent domain stays with the host that set it. */
			if (value < value_end && !parent_domain(cookie, value, value_end - value) &&
			    (value_end - value != cookie->host_length ||
			     !insensitive(value, cookie->host, cookie->host_length)))
				return 0;
		} else if (same(pos, name_end, "path") && value < value_end && *value == '/') {
			explicit_path = 1;
			cookie->path = value;
			cookie->path_length = value_end - value;
		} else if (same(pos, name_end, "expires")) {
			unsigned long date = expire_date(value, value_end);

			if (date)
				cookie->expires = date;
		} else if (same(pos, name_end, "max-age")) {
			max_age(value, value_end, now, &age);
		} else if (same(pos, name_end, "samesite")) {
			cookie->flags &= ~COOKIE_POLICY;
			if (same(value, value_end, "strict"))
				cookie->flags |= COOKIE_STRICT;
			else if (same(value, value_end, "none"))
				cookie->flags |= COOKIE_NONE;
		}
		if (!stop)
			break;
		pos = stop + 1;
	}
	if (age)
		cookie->expires = age;
	return (secure || !(cookie->flags & COOKIE_SECURE)) &&
	       (!prefix(cookie->name, cookie->name_length, "__Host-") || (!explicit_domain && explicit_path)) &&
	       valid_parts(cookie);
}

static int host_matches(const struct cookie *cookie, const char *host, unsigned int length)
{
	return cookie->path == length + 1 && insensitive(cookie->text, host, length);
}

static int path_matches(const struct cookie *cookie, const char *path, unsigned int length)
{
	unsigned int size = cookie->name - cookie->path - 1;
	const char *value = cookie->text + cookie->path;

	return size == 1 || (size <= length && !memcmp(value, path, size) &&
	       (size == length || value[size - 1] == '/' || path[size] == '/'));
}

static void remove_cookie(unsigned int index)
{
	struct cookie *cookie = jar[index];

	used -= cookie->size;
	memset(cookie, 0, cookie->size);
	free(cookie);
	--count;
	memmove(jar + index, jar + index + 1, (count - index) * sizeof(*jar));
	jar[count] = NULL;
	dirty = 1;
}

static void expire(unsigned long now)
{
	unsigned int i = count;

	while (i > 0) {
		const struct cookie *cookie = jar[--i];

		if (cookie->expires && (cookie->expires == 1 || cookie->expires <= now))
			remove_cookie(i);
	}
}

/* Make room from the same host first, then from the oldest cookie. */
static void evict(const char *host, unsigned int length)
{
	unsigned int i;

	for (i = 0; i < count; ++i)
		if (host_matches(jar[i], host, length))
			break;
	remove_cookie(i < count ? i : 0);
}

static unsigned short copy_part(char *dest, unsigned short at, const char *source, unsigned int length)
{
	memcpy(dest + at, source, length);
	at += length;
	dest[at++] = 0;
	return at;
}

static void retain(const struct cookie_parts *parts, int secure, unsigned long now)
{
	unsigned int i, original = COOKIE_COUNT;
	unsigned int size;
	struct cookie *cookie;

	expire(now);
	for (i = 0; i < count; ++i) {
		cookie = jar[i];
		if (!host_matches(cookie, parts->host, parts->host_length) ||
		    (unsigned int)(cookie->value - cookie->name) != parts->name_length + 1 ||
		    memcmp(cookie->text + cookie->name, parts->name, parts->name_length))
			continue;
		if (!secure && (cookie->flags & COOKIE_SECURE))
			return;
		if ((unsigned int)(cookie->name - cookie->path) == parts->path_length + 1 &&
		    !memcmp(cookie->text + cookie->path, parts->path, parts->path_length))
			original = i;
	}
	if (parts->expires && (parts->expires == 1 || parts->expires <= now)) {
		if (original < count)
			remove_cookie(original);
		return;
	}
	size = sizeof(*cookie) + parts->host_length + parts->path_length +
	       parts->name_length + parts->value_length + 3;
	cookie = malloc(size);
	if (!cookie)
		return;
	cookie->expires = parts->expires;
	cookie->size = size;
	cookie->flags = parts->flags;
	cookie->path = copy_part(cookie->text, 0, parts->host, parts->host_length);
	cookie->name = copy_part(cookie->text, cookie->path, parts->path, parts->path_length);
	cookie->value = copy_part(cookie->text, cookie->name, parts->name, parts->name_length);
	copy_part(cookie->text, cookie->value, parts->value, parts->value_length);
	if (original < count)
		remove_cookie(original);
	while (count == COOKIE_COUNT || size + used > COOKIE_BUDGET)
		evict(parts->host, parts->host_length);
	jar[count++] = cookie;
	used += size;
	dirty = 1;
}

void palm_cookie_receive(const char *host, unsigned int host_length,
			 const char *path, unsigned int path_length, int secure,
			 const char *value, unsigned long now)
{
	struct cookie_parts parts;

	memset(&parts, 0, sizeof(parts));
	parts.host = host;
	parts.host_length = host_length;
	if (parse_cookie(&parts, value, secure, path, path_length, now))
		retain(&parts, secure, now);
}

unsigned int palm_cookie_header(char *out, unsigned int capacity,
				const char *host, unsigned int host_length,
				const char *path, unsigned int path_length, int secure,
				int same_origin, int post, unsigned long now)
{
	unsigned int i, matches[COOKIE_COUNT], found = 0, length = 0;

	if (!capacity)
		return 0;
	*out = 0;
	expire(now);
	path_length = resource_length(path, path_length);
	for (i = 0; i < count; ++i) {
		const struct cookie *cookie = jar[i];
		unsigned int position = found;
		unsigned int scope = cookie->name - cookie->path;

		if ((!secure && (cookie->flags & COOKIE_SECURE)) ||
		    (!same_origin && ((cookie->flags & COOKIE_POLICY) == COOKIE_STRICT ||
				      (post && (cookie->flags & COOKIE_POLICY) == COOKIE_LAX))) ||
		    !host_matches(cookie, host, host_length) || !path_matches(cookie, path, path_length))
			continue;
		while (position > 0) {
			const struct cookie *previous = jar[matches[position - 1]];

			if ((unsigned int)(previous->name - previous->path) >= scope)
				break;
			matches[position] = matches[position - 1];
			--position;
		}
		matches[position] = i;
		++found;
	}
	for (i = 0; i < found; ++i) {
		const struct cookie *cookie = jar[matches[i]];
		const char *name = cookie->text + cookie->name;
		const char *value = cookie->text + cookie->value;
		unsigned int name_length = cookie->value - cookie->name - 1;
		unsigned int value_length = strlen(value);
		const char *prefix_text = length ? "; " : "Cookie: ";
		unsigned int prefix_length = length ? 2 : 8;

		if (length + prefix_length + name_length + 1 + value_length + 3 > capacity)
			continue;
		memcpy(out + length, prefix_text, prefix_length);
		length += prefix_length;
		memcpy(out + length, name, name_length);
		length += name_length;
		out[length++] = '=';
		memcpy(out + length, value, value_length);
		length += value_length;
	}
	if (length) {
		out[length++] = '\r';
		out[length++] = '\n';
		out[length] = 0;
	}
	return length;
}

void palm_cookie_close(void)
{
	while (count)
		remove_cookie(count - 1);
	dirty = 0;
}

#ifdef __palmos__
unsigned long palm_cookie_now(void)
{
	unsigned long time = TimGetSeconds(), version;
	long offset;

	if (FtrGet(sysFtrCreator, sysFtrNumROMVersion, &version) != errNone ||
	    version < sysMakeROMVersion(4, 0, 0, sysROMStageDevelopment, 0))
		return time;
	offset = ((long)(short)PrefGetPreference(prefTimeZone) +
		  (short)PrefGetPreference(prefDaylightSavingAdjustment)) * 60;
	if (offset > 0)
		return time >= (unsigned long)offset ? time - offset : 0;
	return LAST_TIME - time >= (unsigned long)-offset ? time - offset : LAST_TIME;
}

static unsigned long read_time(const unsigned char *data)
{
	return (unsigned long)data[0] << 24 | (unsigned long)data[1] << 16 |
	       (unsigned long)data[2] << 8 | data[3];
}

static int read_part(const unsigned char **pos, const unsigned char *end,
		     const char **value, unsigned int *length)
{
	const unsigned char *next = memchr(*pos, 0, end - *pos);

	if (!next)
		return 0;
	*value = (const char *)*pos;
	*length = next - *pos;
	*pos = next + 1;
	return 1;
}

/* Saved cookies are a timestamp and flags followed by four NUL-terminated strings. */
void palm_cookie_load(unsigned long creator, unsigned short preference, unsigned long now)
{
	UInt16 size = 0, actual;
	unsigned char *data;
	const unsigned char *pos, *end;

	palm_cookie_close();
	if (PrefGetAppPreferences(creator, preference, NULL, &size, true) != COOKIE_VERSION ||
	    !size || size > COOKIE_BUDGET)
		return;
	data = malloc(size);
	if (!data)
		return;
	actual = size;
	if (PrefGetAppPreferences(creator, preference, data, &actual, true) == COOKIE_VERSION && actual == size) {
		end = data + size;
		pos = data;
		while (end - pos >= 5) {
			struct cookie_parts parts;

			parts.expires = read_time(pos);
			parts.flags = pos[4];
			pos += 5;
			if (!read_part(&pos, end, &parts.host, &parts.host_length) ||
			    !read_part(&pos, end, &parts.path, &parts.path_length) ||
			    !read_part(&pos, end, &parts.name, &parts.name_length) ||
			    !read_part(&pos, end, &parts.value, &parts.value_length))
				break;
			if (parts.expires > now && (parts.flags & ~7) == 0 &&
			    (parts.flags & COOKIE_POLICY) != COOKIE_POLICY && valid_parts(&parts))
				retain(&parts, 1, now);
		}
	}
	memset(data, 0, size);
	free(data);
	dirty = 0;
}

void palm_cookie_save(unsigned long creator, unsigned short preference, unsigned long now)
{
	unsigned int i, size = 0;
	unsigned char *data, *pos;

	expire(now);
	if (!dirty)
		return;
	for (i = 0; i < count; ++i)
		if (jar[i]->expires)
			size += 5 + jar[i]->value + strlen(jar[i]->text + jar[i]->value) + 1;
	if (!size) {
		/* A session cookie never gets written to preferences. */
		palm_cookie_forget_saved(creator, preference);
		dirty = 0;
		return;
	}
	data = malloc(size);
	if (!data)
		return;
	pos = data;
	for (i = 0; i < count; ++i) {
		const struct cookie *cookie = jar[i];
		unsigned int length;

		if (!cookie->expires)
			continue;
		length = cookie->value + strlen(cookie->text + cookie->value) + 1;
		pos[0] = cookie->expires >> 24;
		pos[1] = cookie->expires >> 16;
		pos[2] = cookie->expires >> 8;
		pos[3] = cookie->expires;
		pos[4] = cookie->flags;
		memcpy(pos + 5, cookie->text, length);
		pos += 5 + length;
	}
	PrefSetAppPreferences(creator, preference, COOKIE_VERSION, data, size, true);
	memset(data, 0, size);
	free(data);
	dirty = 0;
}

void palm_cookie_forget_saved(unsigned long creator, unsigned short preference)
{
	PrefSetAppPreferences(creator, preference, 0, NULL, 0, true);
	dirty = 1;
}

void palm_cookie_clear(unsigned long creator, unsigned short preference)
{
	palm_cookie_forget_saved(creator, preference);
	palm_cookie_close();
}
#endif
