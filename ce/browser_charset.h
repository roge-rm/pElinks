#ifndef PELINKS_CE_BROWSER_CHARSET_H
#define PELINKS_CE_BROWSER_CHARSET_H

#define CE_CHARSET_TAG_SIZE 120

/* A character cut short at the end still counts. */
int ce_charset_is_utf8(const char *text, unsigned int length);

/* Makes the tag that keeps the charset from the header of a page that names
 * none or another one. Returns the offset to put it at, ahead of the page's own.
 * The tag is empty if the page needs none. */
unsigned int ce_charset_tag(char *header, char *body, unsigned int length,
			    char tag[CE_CHARSET_TAG_SIZE]);

#endif
