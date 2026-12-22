/* Host versions of what ce/support.c provides. */
#include <stdlib.h>

#include "elinks.h"
#include "config/options.h"
#include "intl/charsets.h"
#include "util/string.h"
#include <windows.h>
#include "browser_memory.h"
#include "utf.h"

int errline;
const char *errfile;
int assert_failed;
struct option *config_options;

void elinks_internal(const char *format, ...) { abort(); }
void elinks_error(const char *format, ...) { abort(); }

union option_value *get_opt_(struct option *tree, const char *name, struct session *session)
{
	static union option_value disabled;
	static union option_value string;

	if (strstr(name, ".image_link_prefix"))
		string.string = "[";
	else if (strstr(name, ".image_link_suffix"))
		string.string = "]";
	else if (strstr(name, ".label_key"))
		string.string = "";
	else
		return &disabled;
	return &string;
}

const char *get_default_protocol(void) { return "http://"; }
char *expand_tilde(const char *path) { return stracpy(path); }
int file_exists(const char *path) { return 0; }
char *get_extension_content_type(char *extension) { return NULL; }

int ce_heap_render_failed(void) { return 0; }
void ce_heap_fail_render(enum ce_render_failure reason) { abort(); }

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
			destination[size++] = get_utf16_high_surrogate(value);
			value = get_utf16_low_surrogate(value);
		}
		destination[size++] = value;
	}
	destination[size] = 0;
	return 1;
}

int ce_wide_to_utf8(const WCHAR *source, char *destination, size_t capacity)
{
	size_t size = 0;

	for (; *source; ++source) {
		const char *bytes = encode_utf8(*source);
		size_t length = strlen(bytes);

		if (size + length >= capacity)
			return 0;
		memcpy(destination + size, bytes, length);
		size += length;
	}
	destination[size] = 0;
	return 1;
}
