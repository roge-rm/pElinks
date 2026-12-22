#ifndef PELINKS_CE_BROWSER_TEXT_H
#define PELINKS_CE_BROWSER_TEXT_H

/* URLs use buffers of CE_LIBRARY_URL_SIZE bytes. */

/* Reads the path from a local file: address. */
int ce_file_path(const char *url, WCHAR path[MAX_PATH]);
int ce_file_url(const WCHAR *path, char *url);

enum ce_typed_result {
	CE_TYPED_OK,
	CE_TYPED_BAD_PATH,
	CE_TYPED_TOO_LONG
};

/* Turns what the user typed into an address. A path becomes a file: address. */
enum ce_typed_result ce_typed_url(const WCHAR *typed, char *url);

/* True for an address that pElinks can open. */
int ce_url_supported(const char *url);

/* Copies UTF-8 text and ends it with "..." if it needs more than the
 * capacity in bytes or the limit in UTF-16 units. Both count the NUL. */
void ce_shorten_text(const char *text, char *out, size_t capacity, size_t limit);

#endif
