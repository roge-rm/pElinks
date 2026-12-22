#include <stdlib.h>
#include <string.h>

#include "elinks.h"
#include "cookies/parser.h"
#include "protocol/date.h"
#include "protocol/header.h"
#include "protocol/uri.h"
#include "util/string.h"

#include "browser_cookie.h"
#include "browser_state.h"

#define COOKIE_HOST_SIZE 254
#define COOKIE_PATH_SIZE 128
#define COOKIE_NAME_SIZE 64
#define COOKIE_VALUE_SIZE 4097
/* One host stays below the 8 KB header line that servers commonly accept. */
#define COOKIE_HOST_COUNT 24
#define COOKIE_HOST_BUDGET 7168U
#define COOKIE_BUDGET 32768U

/* The first byte of an old file is part of a host name. */
#define COOKIE_MAGIC "\001PC2"
#define COOKIE_MAGIC_SIZE 4
#define COOKIE_RECORD_SIZE 5
#define COOKIE_SECURE 4
/* Every record costs more than this in the budget. */
#define COOKIE_FILE_LIMIT (COOKIE_MAGIC_SIZE + COOKIE_BUDGET)

enum cookie_policy {
	COOKIE_LAX,
	COOKIE_STRICT,
	COOKIE_NONE
};

/* The strings follow the structure in one allocation, in this order. */
struct ce_cookie {
	struct ce_cookie *next;
	time_t expires;
	int secure;
	enum cookie_policy policy;
	unsigned int size;
	const char *host;
	const char *path;
	const char *name;
	const char *value;
};

/* Pointers go into the received header, except for the path and host. */
struct parsed_cookie {
	char host[COOKIE_HOST_SIZE];
	char path[COOKIE_PATH_SIZE];
	char name[COOKIE_NAME_SIZE];
	const char *value;
	const char *value_end;
	time_t expires;
	int secure;
	enum cookie_policy policy;
};

/* The file layout up to 0.12.2. */
struct old_cookie {
	char host[COOKIE_HOST_SIZE];
	char path[COOKIE_PATH_SIZE];
	char name[COOKIE_NAME_SIZE];
	char value[384];
	time_t expires;
	int secure;
	enum cookie_policy policy;
};

struct old_cookies {
	struct old_cookie cookies[20];
	int count;
};

struct ce_cookie_jar {
	/* Oldest first. */
	struct ce_cookie *first;
	unsigned int size;
	int dirty;
};

static int is_name(const char *pos, const char *end)
{
	for (; pos < end; ++pos) {
		if ((unsigned char)*pos <= ' ' || (unsigned char)*pos >= 127 ||
		    strchr("()<>@,;:\\\"/[]?={}=", *pos))
			return 0;
	}
	return 1;
}

static int is_value(const char *pos, const char *end)
{
	if (end - pos >= 2 && *pos == '"' && end[-1] == '"') {
		++pos;
		--end;
	}
	for (; pos < end; ++pos) {
		if ((unsigned char)*pos < ' ' || (unsigned char)*pos >= 127 ||
		    strchr("\";\\", *pos))
			return 0;
	}
	return 1;
}

static int copy_range(char *out, size_t capacity, const char *start, const char *end)
{
	size_t length = end - start;

	if (length >= capacity)
		return 0;
	memcpy(out, start, length);
	out[length] = 0;
	return 1;
}

static int attribute(const struct cookie_str *part, const char *name)
{
	return (size_t)(part->nam_end - part->str) == strlen(name) &&
		!c_strncasecmp(part->str, name, part->nam_end - part->str);
}

static int attr_value(const struct cookie_str *part, const char *value)
{
	return (size_t)(part->val_end - part->val_start) == strlen(value) &&
		!c_strncasecmp(part->val_start, value, part->val_end - part->val_start);
}

static unsigned int path_length(const struct uri *uri)
{
	const char *query = memchr(uri->data, '?', uri->datalen);

	return query ? (unsigned int)(query - uri->data) : uri->datalen;
}

static void default_path(struct parsed_cookie *cookie, const struct uri *uri)
{
	unsigned int length = path_length(uri);

	while (length && uri->data[length - 1] != '/')
		--length;
	cookie->path[0] = '/';
	if (!length || !copy_range(cookie->path + 1, sizeof(cookie->path) - 1,
				    uri->data, uri->data + length - 1))
		cookie->path[1] = 0;
}

static int matches_host(const struct ce_cookie *cookie, const struct uri *uri)
{
	return strlen(cookie->host) == uri->hostlen &&
		!c_strncasecmp(cookie->host, uri->host, uri->hostlen);
}

static int valid_value(const char *start, const char *end)
{
	return end - start < COOKIE_VALUE_SIZE && is_value(start, end);
}

/* The Domain is this host or one of its parents. The cookie still stays on this host. */
static int domain_covers(const char *domain, unsigned int length, const struct uri *uri)
{
	const char *end = uri->host + uri->hostlen;
	unsigned int index;

	if (length > uri->hostlen || c_strncasecmp(domain, end - length, length))
		return 0;
	if (length == uri->hostlen)
		return 1;
	/* Part of a numeric address is not a parent. */
	for (index = 0; index < uri->hostlen; ++index)
		if ((uri->host[index] < '0' || uri->host[index] > '9') && uri->host[index] != '.')
			break;
	return index < uri->hostlen && end[-(int)length - 1] == '.';
}

static int max_age(const struct cookie_str *part, time_t now, time_t *expiry)
{
	const char *scan = part->val_start;
	unsigned long seconds = 0;
	int negative = scan < part->val_end && *scan == '-';

	if (negative)
		++scan;
	if (scan == part->val_end)
		return 0;
	for (; scan < part->val_end; ++scan) {
		if (*scan < '0' || *scan > '9')
			return 0;
		if (seconds <= 214748364UL)
			seconds = seconds * 10 + (*scan - '0');
	}
	if (negative || !seconds)
		*expiry = -1;
	else if (seconds >= 0x7fffffffUL - (unsigned long)now)
		*expiry = 0x7fffffffL;
	else
		*expiry = now + (time_t)seconds;
	return 1;
}

/* The value is checked later, as a bad one still replaces the old cookie. */
static int parse(struct parsed_cookie *cookie, const struct uri *uri, char *source, time_t now)
{
	struct cookie_str part;
	char *next;
	int explicit_domain = 0;
	int explicit_path = 0;
	int has_age = 0;
	time_t expiry = 0;

	memset(cookie, 0, sizeof(*cookie));
	if (!parse_cookie_str(&part, source) || !is_name(part.str, part.nam_end) ||
	    !copy_range(cookie->name, sizeof(cookie->name), part.str, part.nam_end) ||
	    !copy_range(cookie->host, sizeof(cookie->host), uri->host, uri->host + uri->hostlen))
		return 0;
	cookie->value = part.val_start;
	cookie->value_end = part.val_end;
	default_path(cookie, uri);
	next = strchr(source, ';');
	while (next) {
		char *start = next + 1;

		next = strchr(start, ';');
		while (*start == ' ' || *start == '\t')
			++start;
		if (!parse_cookie_str(&part, start))
			continue;
		if (attribute(&part, "secure")) {
			cookie->secure = 1;
		} else if (attribute(&part, "domain")) {
			const char *domain = part.val_start;

			if (domain < part.val_end && *domain == '.')
				++domain;
			if (domain == part.val_end)
				continue;
			explicit_domain = 1;
			if (!domain_covers(domain, part.val_end - domain, uri))
				return 0;
		} else if (attribute(&part, "path") && part.val_start < part.val_end &&
			   *part.val_start == '/') {
			explicit_path = 1;
			if (!copy_range(cookie->path, sizeof(cookie->path), part.val_start, part.val_end))
				return 0;
		} else if (attribute(&part, "max-age")) {
			if (max_age(&part, now, &expiry))
				has_age = 1;
		} else if (attribute(&part, "expires")) {
			char *value = part.val_start;
			time_t parsed = parse_date(&value, part.val_end, 0, 1);

			if (parsed >= 0)
				cookie->expires = parsed ? parsed : -1;
		} else if (attribute(&part, "samesite")) {
			if (attr_value(&part, "strict"))
				cookie->policy = COOKIE_STRICT;
			else if (attr_value(&part, "none"))
				cookie->policy = COOKIE_NONE;
			else
				cookie->policy = COOKIE_LAX;
		}
	}
	if (has_age)
		cookie->expires = expiry;
	if ((cookie->secure && uri->protocol != PROTOCOL_HTTPS) ||
	    (cookie->policy == COOKIE_NONE && !cookie->secure) ||
	    (!strncmp(cookie->name, "__Secure-", 9) && !cookie->secure) ||
	    (!strncmp(cookie->name, "__Host-", 7) &&
	     (!cookie->secure || explicit_domain || !explicit_path || strcmp(cookie->path, "/"))))
		return 0;
	return 1;
}

static void remove_cookie(struct ce_cookie_jar *jar, struct ce_cookie **link)
{
	struct ce_cookie *cookie = *link;

	*link = cookie->next;
	jar->size -= cookie->size;
	free(cookie);
	jar->dirty = 1;
}

static int expired(const struct ce_cookie *cookie, time_t now)
{
	return cookie->expires && cookie->expires <= now;
}

static char *append(char *out, const char *start, size_t length)
{
	memcpy(out, start, length);
	out[length] = 0;
	return out + length + 1;
}

static int store(struct ce_cookie_jar *jar, const struct parsed_cookie *source)
{
	size_t host = strlen(source->host), path = strlen(source->path);
	size_t name = strlen(source->name), value = source->value_end - source->value;
	unsigned int size = sizeof(struct ce_cookie) + host + path + name + value + 4;
	struct ce_cookie *cookie = malloc(size);
	struct ce_cookie **link;
	char *text;

	if (!cookie)
		return 0;
	text = (char *)(cookie + 1);
	cookie->host = text;
	cookie->path = text = append(text, source->host, host);
	cookie->name = text = append(text, source->path, path);
	cookie->value = text = append(text, source->name, name);
	append(text, source->value, value);
	cookie->next = NULL;
	cookie->expires = source->expires;
	cookie->secure = source->secure;
	cookie->policy = source->policy;
	cookie->size = size;
	for (link = &jar->first; *link; link = &(*link)->next)
		;
	*link = cookie;
	jar->size += size;
	jar->dirty = 1;
	return 1;
}

/* Removes the oldest cookies once a host or the jar is over its limit. */
static void make_room(struct ce_cookie_jar *jar, const char *host, time_t now)
{
	struct ce_cookie **link = &jar->first;
	struct ce_cookie *cookie;
	unsigned int count = 0, size = 0;

	while (*link) {
		if (expired(*link, now)) {
			remove_cookie(jar, link);
			continue;
		}
		if (!c_strcasecmp((*link)->host, host)) {
			++count;
			size += (*link)->size;
		}
		link = &(*link)->next;
	}
	for (link = &jar->first; (cookie = *link) != NULL &&
	     (count > COOKIE_HOST_COUNT || size > COOKIE_HOST_BUDGET);) {
		if (c_strcasecmp(cookie->host, host)) {
			link = &cookie->next;
			continue;
		}
		--count;
		size -= cookie->size;
		remove_cookie(jar, link);
	}
	while (jar->size > COOKIE_BUDGET)
		remove_cookie(jar, &jar->first);
}

static void apply(struct ce_cookie_jar **jar_ptr, const struct uri *uri, char *value, time_t now)
{
	struct parsed_cookie cookie;
	struct ce_cookie_jar *jar = *jar_ptr;
	struct ce_cookie **link;

	if (!parse(&cookie, uri, value, now))
		return;
	if (!jar) {
		jar = calloc(1, sizeof(*jar));
		if (!jar)
			return;
		*jar_ptr = jar;
	}

	if (uri->protocol != PROTOCOL_HTTPS) {
		const struct ce_cookie *original;

		for (original = jar->first; original; original = original->next)
			if (original->secure && !expired(original, now) &&
			    matches_host(original, uri) && !strcmp(original->name, cookie.name))
				return;
	}
	for (link = &jar->first; *link; link = &(*link)->next) {
		if (matches_host(*link, uri) && !strcmp((*link)->name, cookie.name) &&
		    !strcmp((*link)->path, cookie.path)) {
			remove_cookie(jar, link);
			break;
		}
	}
	if ((cookie.expires && cookie.expires <= now) ||
	    !valid_value(cookie.value, cookie.value_end))
		return;
	if (store(jar, &cookie))
		make_room(jar, cookie.host, now);
}

void ce_cookie_receive(struct ce_cookie_jar **jar, const struct uri *uri, char *headers)
{
	char *value;
	char *position = headers;
	time_t now = time(NULL);

	while ((value = parse_header(position, "Set-Cookie", &position)) != NULL) {
		apply(jar, uri, value, now);
		free(value);
	}
}

static int path_matches(const struct ce_cookie *cookie, const struct uri *uri)
{
	unsigned int length = strlen(cookie->path);
	unsigned int resource = path_length(uri);

	if (length == 1)
		return 1;
	--length;
	return length <= resource && !memcmp(cookie->path + 1, uri->data, length) &&
		(length == resource || cookie->path[length] == '/' || uri->data[length] == '/');
}

int ce_cookie_add_header(const struct ce_cookie_jar *jar, const struct uri *uri,
			 struct string *headers, int same_origin, int post)
{
	time_t now = time(NULL);
	const struct ce_cookie *cookie;
	int count = 0;

	if (!jar)
		return 1;
	for (cookie = jar->first; cookie; cookie = cookie->next) {
		if (expired(cookie, now) ||
		    (cookie->secure && uri->protocol != PROTOCOL_HTTPS) ||
		    (!same_origin && (cookie->policy == COOKIE_STRICT ||
				     (cookie->policy == COOKIE_LAX && post))) ||
		    !matches_host(cookie, uri) || !path_matches(cookie, uri))
			continue;
		if (!add_to_string(headers, count ? "; " : "Cookie: ") ||
		    !add_to_string(headers, cookie->name) || !add_char_to_string(headers, '=') ||
		    !add_to_string(headers, cookie->value))
			return 0;
		++count;
	}
	return !count || add_to_string(headers, "\r\n") != NULL;
}

void ce_cookie_free(struct ce_cookie_jar *jar)
{
	if (!jar)
		return;
	while (jar->first)
		remove_cookie(jar, &jar->first);
	free(jar);
}

static void restore(struct ce_cookie_jar *jar, const struct parsed_cookie *cookie, time_t now)
{
	if (!cookie->expires || cookie->expires <= now || !cookie->host[0] || cookie->path[0] != '/' ||
	    !cookie->name[0] || !is_name(cookie->name, cookie->name + strlen(cookie->name)) ||
	    !valid_value(cookie->value, cookie->value_end) || cookie->policy > COOKIE_NONE)
		return;
	store(jar, cookie);
}

static void load_old(struct ce_cookie_jar *jar, const struct old_cookies *old, time_t now)
{
	int i;

	if (old->count < 0 || old->count > (int)(sizeof(old->cookies) / sizeof(old->cookies[0])))
		return;
	for (i = 0; i < old->count; ++i) {
		const struct old_cookie *source = &old->cookies[i];
		const char *end = memchr(source->value, 0, sizeof(source->value));
		struct parsed_cookie cookie;

		if (!end || source->host[COOKIE_HOST_SIZE - 1] || source->path[COOKIE_PATH_SIZE - 1] ||
		    source->name[COOKIE_NAME_SIZE - 1] || source->policy < COOKIE_LAX)
			continue;
		strcpy(cookie.host, source->host);
		strcpy(cookie.path, source->path);
		strcpy(cookie.name, source->name);
		cookie.value = source->value;
		cookie.value_end = end;
		cookie.expires = source->expires;
		cookie.secure = source->secure;
		cookie.policy = source->policy;
		restore(jar, &cookie, now);
	}
}

/* Returns the byte after the string, or NULL if it does not fit. */
static const char *read_text(const char *data, const char *end, char *out, size_t capacity)
{
	const char *stop = data ? memchr(data, 0, end - data) : NULL;

	return stop && copy_range(out, capacity, data, stop) ? stop + 1 : NULL;
}

static void load_records(struct ce_cookie_jar *jar, const char *data, const char *end, time_t now)
{
	while (end - data > COOKIE_RECORD_SIZE) {
		const unsigned char *head = (const unsigned char *)data;
		struct parsed_cookie cookie;

		cookie.expires = (time_t)((unsigned long)head[0] | (unsigned long)head[1] << 8 |
					  (unsigned long)head[2] << 16 | (unsigned long)head[3] << 24);
		cookie.secure = (head[4] & COOKIE_SECURE) != 0;
		cookie.policy = (enum cookie_policy)(head[4] & 3);
		data = read_text(data + COOKIE_RECORD_SIZE, end, cookie.host, sizeof(cookie.host));
		data = read_text(data, end, cookie.path, sizeof(cookie.path));
		data = read_text(data, end, cookie.name, sizeof(cookie.name));
		if (!data)
			return;
		cookie.value = data;
		cookie.value_end = memchr(data, 0, end - data);
		if (!cookie.value_end)
			return;
		data = cookie.value_end + 1;
		restore(jar, &cookie, now);
	}
}

struct ce_cookie_jar *ce_cookie_load(void)
{
	struct ce_cookie_jar *jar;
	time_t now = time(NULL);
	size_t size;
	char *data = ce_state_load(CE_STATE_COOKIES, COOKIE_FILE_LIMIT, &size);

	if (!data)
		return NULL;
	jar = calloc(1, sizeof(*jar));
	if (jar) {
		if (size >= COOKIE_MAGIC_SIZE && !memcmp(data, COOKIE_MAGIC, COOKIE_MAGIC_SIZE))
			load_records(jar, data + COOKIE_MAGIC_SIZE, data + size, now);
		else if (size == sizeof(struct old_cookies))
			load_old(jar, (const struct old_cookies *)data, now);
		jar->dirty = 0;
	}
	free(data);
	return jar;
}

int ce_cookie_save(struct ce_cookie_jar *jar, int force)
{
	const struct ce_cookie *cookie;
	time_t now = time(NULL);
	size_t size = COOKIE_MAGIC_SIZE;
	char *data, *out;
	int success;

	if (!jar || (!jar->dirty && !force))
		return 1;
	data = malloc(COOKIE_MAGIC_SIZE + jar->size);
	if (!data)
		return 0;
	memcpy(data, COOKIE_MAGIC, COOKIE_MAGIC_SIZE);
	for (cookie = jar->first; cookie; cookie = cookie->next) {
		unsigned long expires = (unsigned long)cookie->expires;
		size_t length = cookie->size - sizeof(*cookie);

		if (!cookie->expires || expired(cookie, now))
			continue;
		out = data + size;
		out[0] = (char)expires;
		out[1] = (char)(expires >> 8);
		out[2] = (char)(expires >> 16);
		out[3] = (char)(expires >> 24);
		out[4] = (char)(cookie->policy | (cookie->secure ? COOKIE_SECURE : 0));
		memcpy(out + COOKIE_RECORD_SIZE, cookie->host, length);
		size += COOKIE_RECORD_SIZE + length;
	}
	success = size > COOKIE_MAGIC_SIZE ? ce_state_write(CE_STATE_COOKIES, data, size) :
		ce_state_clear(CE_STATE_COOKIES);
	free(data);
	if (success)
		jar->dirty = 0;
	return success;
}
