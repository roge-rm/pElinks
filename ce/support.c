#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "elinks.h"
#include "config/options.h"
#include "intl/charsets.h"
#include "util/string.h"

#include "utf.h"

struct option *config_options;

union option_value *get_opt_(struct option *tree, const char *name, struct session *session)
{
	static union option_value disabled;
	static union option_value string;

	(void)tree;
	(void)session;
	if (!strcmp(name, "document.browse.images.image_link_prefix")) {
		string.string = "[";
		return &string;
	}
	if (!strcmp(name, "document.browse.images.image_link_suffix")) {
		string.string = "]";
		return &string;
	}
	if (!strcmp(name, "document.browse.links.label_key")) {
		string.string = "";
		return &string;
	}
	return &disabled;
}

const char *get_default_protocol(void)
{
	return "http://";
}

void elinks_error(const char *format, ...)
{
	(void)format;
	OutputDebugString(L"peLinks: ELinks error\r\n");
}

char *expand_tilde(const char *path)
{
	return stracpy(path);
}

int file_exists(const char *path)
{
	WCHAR wide[MAX_PATH];

	if (!ce_utf8_to_wide(path, wide, MAX_PATH))
		return 0;
	return GetFileAttributes(wide) != 0xffffffffUL;
}

char *get_extension_content_type(char *extension)
{
	if (!c_strcasecmp(extension, ".png"))
		return stracpy("image/png");
	if (!c_strcasecmp(extension, ".jpg") || !c_strcasecmp(extension, ".jpeg"))
		return stracpy("image/jpeg");
	if (!c_strcasecmp(extension, ".gif"))
		return stracpy("image/gif");
	return NULL;
}

FILE *fopen(const char *path, const char *mode)
{
	WCHAR wide[MAX_PATH];
	HANDLE file;

	if (strcmp(mode, "rb") && strcmp(mode, "r"))
		return NULL;
	if (!ce_utf8_to_wide(path, wide, MAX_PATH))
		return NULL;
	file = CreateFile(wide, GENERIC_READ, FILE_SHARE_READ, NULL,
			  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	return file == INVALID_HANDLE_VALUE ? NULL : (FILE *)file;
}

int fclose(FILE *file)
{
	return CloseHandle((HANDLE)file) ? 0 : EOF;
}

size_t fread(void *destination, size_t size, size_t count, FILE *file)
{
	DWORD read;

	if (!size || count > (size_t)-1 / size)
		return 0;
	if (!ReadFile((HANDLE)file, destination, size * count, &read, NULL))
		return 0;
	return read / size;
}

int fseek(FILE *file, long offset, int origin)
{
	DWORD method;

	switch (origin) {
	case SEEK_SET: method = FILE_BEGIN; break;
	case SEEK_CUR: method = FILE_CURRENT; break;
	case SEEK_END: method = FILE_END; break;
	default: return -1;
	}
	return SetFilePointer((HANDLE)file, offset, NULL, method) == 0xffffffffUL ? -1 : 0;
}

long ftell(FILE *file)
{
	return (long)SetFilePointer((HANDLE)file, 0, NULL, FILE_CURRENT);
}

time_t time(time_t *out)
{
	SYSTEMTIME now;
	FILETIME file;
	unsigned __int64 ticks = 0;
	time_t result = (time_t)-1;

	GetSystemTime(&now);
	if (SystemTimeToFileTime(&now, &file)) {
		memcpy(&ticks, &file, sizeof(ticks));
		if (ticks >= 116444736000000000ui64)
			result = (time_t)((ticks - 116444736000000000ui64) / 10000000);
	}
	if (out)
		*out = result;
	return result;
}

int ce_utf8_to_wide(const char *source, WCHAR *destination, size_t capacity)
{
	char *current = (char *)source;
	const char *end = source + strlen(source);
	size_t size = 0;

	while (current < end) {
		unicode_val_T value = utf8_to_unicode(&current, end);
		int words = needs_utf16_surrogates(value) ? 2 : 1;

		if (value == UCS_NO_CHAR || size + words >= capacity)
			return 0;
		if (words == 2) {
			destination[size++] = (WCHAR)get_utf16_high_surrogate(value);
			value = get_utf16_low_surrogate(value);
		}
		destination[size++] = (WCHAR)value;
	}
	if (size >= capacity)
		return 0;
	destination[size] = 0;
	return 1;
}

int ce_wide_to_utf8(const WCHAR *source, char *destination, size_t capacity)
{
	size_t size = 0;

	while (*source) {
		unicode_val_T value = *source++;
		const char *bytes;
		size_t length;

		if (is_utf16_high_surrogate(value) && is_utf16_low_surrogate(*source)) {
			value = join_utf16_surrogates(value, *source);
			++source;
		} else if (is_utf16_surrogate(value)) {
			return 0;
		}
		bytes = encode_utf8(value);
		length = strlen(bytes);
		if (size + length >= capacity)
			return 0;
		memcpy(destination + size, bytes, length);
		size += length;
	}
	if (size >= capacity)
		return 0;
	destination[size] = 0;
	return 1;
}
