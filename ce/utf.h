#ifndef PELINKS_UTF_H
#define PELINKS_UTF_H

int ce_utf8_to_wide(const char *source, WCHAR *destination, size_t capacity);
int ce_wide_to_utf8(const WCHAR *source, char *destination, size_t capacity);
#endif
