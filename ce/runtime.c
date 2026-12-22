#include <windows.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>

/* The Pocket PC SDK defines these as macros in stdlib.h. */
#ifdef PELINKS_WINDOWS_MOBILE
#undef isalnum
#undef isalpha
#undef iscntrl
#undef isdigit
#undef isprint
#undef isspace
#undef isupper
#undef isxdigit
#endif

#include "browser_memory.h"
#include "compat/ctype.h"
#include "compat/errno.h"
#include "compat/stdlib_extra.h"

#pragma function(memcpy, strcpy)
#ifdef PELINKS_WINDOWS_MOBILE
#pragma function(memset, memcmp, strlen, strcmp)
#endif

int errno;

void *memset(void *destination, int value, size_t length)
{
	unsigned char *byte = destination;

	while (length != 0) {
		*byte++ = (unsigned char)value;
		--length;
	}
	return destination;
}

void *memcpy(void *destination, const void *source, size_t length)
{
	unsigned char *to = destination;
	const unsigned char *from = source;

	while (length != 0) {
		*to++ = *from++;
		--length;
	}
	return destination;
}

void *memmove(void *destination, const void *source, size_t length)
{
	unsigned char *to = destination;
	const unsigned char *from = source;

	if ((unsigned long)to <= (unsigned long)from)
		return memcpy(destination, source, length);
	while (length != 0) {
		--length;
		to[length] = from[length];
	}
	return destination;
}

int memcmp(const void *first, const void *second, size_t length)
{
	const unsigned char *a = first;
	const unsigned char *b = second;

	for (; length != 0; --length, ++a, ++b) {
		if (*a != *b)
			return *a - *b;
	}
	return 0;
}

void *malloc(size_t length)
{
	return ce_heap_alloc(length, 0);
}

void *calloc(size_t count, size_t length)
{
	if (!count || !length || count > (size_t)-1 / length)
		return NULL;
	return ce_heap_alloc(count * length, 1);
}

void free(void *memory)
{
	ce_heap_free(memory);
}

void *realloc(void *memory, size_t length)
{
	return ce_heap_realloc(memory, length);
}

int isupper(int value)
{
	return value >= 'A' && value <= 'Z';
}

int isalpha(int value)
{
	return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
}

int isdigit(int value)
{
	return value >= '0' && value <= '9';
}

int isalnum(int value)
{
	return isalpha(value) || isdigit(value);
}

int iscntrl(int value)
{
	return (value >= 0 && value < ' ') || value == 127;
}

int isprint(int value)
{
	return value >= ' ' && value < 127;
}

int isspace(int value)
{
	return value == ' ' || (value >= '\t' && value <= '\r');
}

int tolower(int value)
{
	return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

int toupper(int value)
{
	return value >= 'a' && value <= 'z' ? value - ('a' - 'A') : value;
}

int isxdigit(int value)
{
	int lower = tolower(value);

	return isdigit(value) || (lower >= 'a' && lower <= 'f');
}

static unsigned long parse_integer(const char *text, char **end, int base,
				    unsigned long limit, int *overflow)
{
	const char *first = text;
	unsigned long result = 0;
	unsigned long cutoff;
	unsigned long final_digit;

	if (base != 0 && (base < 2 || base > 36)) {
		errno = EINVAL;
		*end = (char *)first;
		return 0;
	}
	if ((base == 0 || base == 16) && text[0] == '0' &&
	    tolower(text[1]) == 'x' && isxdigit(text[2])) {
		base = 16;
		text += 2;
	}
	if (base == 0)
		base = *text == '0' ? 8 : 10;

	cutoff = limit / base;
	final_digit = limit % base;
	while (*text) {
		int lower = tolower((unsigned char)*text);
		unsigned int digit;

		if (isdigit(lower))
			digit = lower - '0';
		else if (lower >= 'a' && lower <= 'z')
			digit = lower - 'a' + 10;
		else
			break;
		if (digit >= (unsigned int)base)
			break;
		if (result > cutoff || (result == cutoff && digit > final_digit)) {
			result = limit;
			*overflow = 1;
			errno = ERANGE;
		} else {
			result = result * base + digit;
		}
		++text;
	}
	*end = (char *)text;
	return result;
}

unsigned long strtoul(const char *text, char **end, int base)
{
	const char *start = text;
	char *last;
	int negative;
	int overflow = 0;
	unsigned long result;

	while (isspace((unsigned char)*text))
		++text;
	negative = *text == '-';
	if (*text == '+' || negative)
		++text;
	result = parse_integer(text, &last, base, ULONG_MAX, &overflow);
	if (end)
		*end = last == text ? (char *)start : last;
	return negative && !overflow ? 0UL - result : result;
}

long strtol(const char *text, char **end, int base)
{
	const char *start = text;
	char *last;
	int negative;
	int overflow = 0;
	unsigned long limit;
	unsigned long result;

	while (isspace((unsigned char)*text))
		++text;
	negative = *text == '-';
	if (*text == '+' || negative)
		++text;
	limit = negative ? 0UL - (unsigned long)LONG_MIN : LONG_MAX;
	result = parse_integer(text, &last, base, limit, &overflow);
	if (end)
		*end = last == text ? (char *)start : last;
	return (long)(negative ? 0UL - result : result);
}

int atoi(const char *text)
{
	return (int)strtol(text, NULL, 10);
}

long atol(const char *text)
{
	return strtol(text, NULL, 10);
}

size_t strlen(const char *text)
{
	const char *end = text;

	while (*end)
		++end;
	return end - text;
}

char *strcpy(char *to, const char *from)
{
	memcpy(to, from, strlen(from) + 1);
	return to;
}

char *strncpy(char *to, const char *from, size_t length)
{
	size_t index = 0;

	for (; index < length && from[index]; ++index)
		to[index] = from[index];
	for (; index < length; ++index)
		to[index] = 0;
	return to;
}

int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b) {
		++a;
		++b;
	}
	return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t count)
{
	while (count && *a && *a == *b) {
		--count;
		++a;
		++b;
	}
	return count ? (unsigned char)*a - (unsigned char)*b : 0;
}

char *strchr(const char *text, int value)
{
	do {
		if (*text == (char)value)
			return (char *)text;
	} while (*text++);
	return NULL;
}

char *strrchr(const char *text, int value)
{
	const char *match = NULL;

	do {
		if (*text == (char)value)
			match = text;
	} while (*text++);
	return (char *)match;
}

size_t strcspn(const char *text, const char *reject)
{
	const char *end = text;

	while (*end && !strchr(reject, *end))
		++end;
	return end - text;
}

size_t strspn(const char *text, const char *accept)
{
	const char *end = text;

	while (*end && strchr(accept, *end))
		++end;
	return end - text;
}

char *strstr(const char *text, const char *part)
{
	size_t length = strlen(part);

	if (!length)
		return (char *)text;
	while (*text) {
		if (!strncmp(text, part, length))
			return (char *)text;
		++text;
	}
	return NULL;
}

char *basename(char *path)
{
	char *name = path;

	while (*path) {
		if (*path == '/' || *path == '\\')
			name = path + 1;
		++path;
	}
	return name;
}

void *bsearch(const void *key, const void *base, size_t count, size_t size,
	      int (*compare)(const void *, const void *))
{
	const char *items = base;

	while (count) {
		size_t offset = count / 2;
		const char *middle = items + offset * size;
		int order = compare(key, middle);

		if (!order)
			return (void *)middle;
		if (order < 0) {
			count = offset;
		} else {
			count -= offset + 1;
			items = middle + size;
		}
	}
	return NULL;
}

static void swap_items(char *a, char *b, size_t size)
{
	while (size--) {
		char value = *a;
		*a++ = *b;
		*b++ = value;
	}
}

static void sort_heap(char *items, size_t root, size_t count, size_t size,
		      int (*compare)(const void *, const void *))
{
	while (root < count / 2) {
		size_t child = root * 2 + 1;

		if (child + 1 < count &&
		    compare(items + child * size, items + (child + 1) * size) < 0)
			++child;
		if (compare(items + root * size, items + child * size) >= 0)
			break;
		swap_items(items + root * size, items + child * size, size);
		root = child;
	}
}

void qsort(void *base, size_t count, size_t size,
	   int (*compare)(const void *, const void *))
{
	char *items = base;
	size_t start = count / 2;

	while (start)
		sort_heap(items, --start, count, size, compare);
	while (count > 1) {
		--count;
		swap_items(items, items + count * size, size);
		sort_heap(items, 0, count, size, compare);
	}
}
