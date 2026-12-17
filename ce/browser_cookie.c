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

#define COOKIE_COUNT 20
#define COOKIE_HOST_SIZE 254
#define COOKIE_PATH_SIZE 128
#define COOKIE_NAME_SIZE 64
#define COOKIE_VALUE_SIZE 384

enum cookie_policy {
	COOKIE_LAX,
	COOKIE_STRICT,
	COOKIE_NONE
};

struct ce_cookie {
	char host[COOKIE_HOST_SIZE];
	char path[COOKIE_PATH_SIZE];
	char name[COOKIE_NAME_SIZE];
	char value[COOKIE_VALUE_SIZE];
	time_t expires;
	int secure;
	enum cookie_policy policy;
};

struct cookie_data {
	struct ce_cookie cookies[COOKIE_COUNT];
	int count;
};

struct ce_cookie_jar {
	struct cookie_data saved;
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
		if ((unsigned char)*pos <= ' ' || (unsigned char)*pos >= 127 ||
		    strchr("\",;\\", *pos))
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

static void default_path(struct ce_cookie *cookie, const struct uri *uri)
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

static int parse(struct ce_cookie *cookie, const struct uri *uri, char *source, time_t now)
{
	struct cookie_str part;
	char *next;
	int explicit_domain = 0;
	int explicit_path = 0;
	int has_age = 0;
	time_t expiry = 0;

	memset(cookie, 0, sizeof(*cookie));
	if (!parse_cookie_str(&part, source) || !is_name(part.str, part.nam_end) ||
	    !is_value(part.val_start, part.val_end) ||
	    !copy_range(cookie->name, sizeof(cookie->name), part.str, part.nam_end) ||
	    !copy_range(cookie->value, sizeof(cookie->value), part.val_start, part.val_end) ||
	    !copy_range(cookie->host, sizeof(cookie->host), uri->host, uri->host + uri->hostlen))
		return 0;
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

			explicit_domain = 1;
			if (domain < part.val_end && *domain == '.')
				++domain;
			/* Keep cookies on their exact host. */
			if ((unsigned int)(part.val_end - domain) != uri->hostlen ||
			    c_strncasecmp(domain, uri->host, uri->hostlen))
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

static void remove_cookie(struct ce_cookie_jar *jar, int index)
{
	struct cookie_data *data = &jar->saved;

	--data->count;
	memmove(data->cookies + index, data->cookies + index + 1,
		(data->count - index) * sizeof(*data->cookies));
	jar->dirty = 1;
}

static void apply(struct ce_cookie_jar **jar_ptr, const struct uri *uri, char *value, time_t now)
{
	struct ce_cookie cookie;
	struct ce_cookie_jar *jar = *jar_ptr;
	int i;

	if (!parse(&cookie, uri, value, now))
		return;
	if (!jar) {
		jar = calloc(1, sizeof(*jar));
		if (!jar)
			return;
		*jar_ptr = jar;
	}

	if (uri->protocol != PROTOCOL_HTTPS) {
		for (i = 0; i < jar->saved.count; ++i) {
			const struct ce_cookie *original = &jar->saved.cookies[i];

			if (original->secure && (!original->expires || original->expires > now) &&
			    matches_host(original, uri) && !strcmp(original->name, cookie.name))
				return;
		}
	}
	for (i = 0; i < jar->saved.count; ++i) {
		if (matches_host(&jar->saved.cookies[i], uri) &&
		    !strcmp(jar->saved.cookies[i].name, cookie.name) &&
		    !strcmp(jar->saved.cookies[i].path, cookie.path)) {
			remove_cookie(jar, i);
			break;
		}
	}
	if (cookie.expires && cookie.expires <= now)
		return;
	if (jar->saved.count == COOKIE_COUNT)
		remove_cookie(jar, 0);
	jar->saved.cookies[jar->saved.count++] = cookie;
	jar->dirty = 1;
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
	int i;
	int count = 0;

	if (!jar)
		return 1;
	for (i = 0; i < jar->saved.count; ++i) {
		const struct ce_cookie *cookie = &jar->saved.cookies[i];

		if ((cookie->expires && cookie->expires <= now) ||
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
	free(jar);
}

struct ce_cookie_jar *ce_cookie_load(void)
{
	struct ce_cookie_jar *jar = calloc(1, sizeof(*jar));
	time_t now = time(NULL);
	int i;

	if (!jar)
		return NULL;
	if (!ce_state_read(CE_STATE_COOKIES, &jar->saved, sizeof(jar->saved)) ||
	    jar->saved.count < 0 || jar->saved.count > COOKIE_COUNT) {
		free(jar);
		return NULL;
	}
	for (i = jar->saved.count - 1; i >= 0; --i) {
		const struct ce_cookie *cookie = &jar->saved.cookies[i];

		if (!cookie->expires || cookie->expires <= now || !cookie->host[0] ||
		    cookie->host[COOKIE_HOST_SIZE - 1] || cookie->path[0] != '/' ||
		    cookie->path[COOKIE_PATH_SIZE - 1] || !cookie->name[0] ||
		    cookie->name[COOKIE_NAME_SIZE - 1] || cookie->value[COOKIE_VALUE_SIZE - 1] ||
		    cookie->policy < COOKIE_LAX || cookie->policy > COOKIE_NONE)
			remove_cookie(jar, i);
	}
	return jar;
}

int ce_cookie_save(struct ce_cookie_jar *jar, int force)
{
	struct cookie_data *data;
	time_t now = time(NULL);
	int i, success;

	if (!jar || (!jar->dirty && !force))
		return 1;
	data = calloc(1, sizeof(*data));
	if (!data)
		return 0;
	for (i = 0; i < jar->saved.count; ++i) {
		const struct ce_cookie *cookie = &jar->saved.cookies[i];

		if (cookie->expires && cookie->expires > now)
			data->cookies[data->count++] = *cookie;
	}
	success = data->count ? ce_state_write(CE_STATE_COOKIES, data, sizeof(*data)) :
		ce_state_clear(CE_STATE_COOKIES);
	free(data);
	if (success)
		jar->dirty = 0;
	return success;
}
