#ifndef PELINKS_CE_JAPANESE_H
#define PELINKS_CE_JAPANESE_H

enum ce_japanese {
	CE_JAPANESE_NONE,
	CE_SHIFT_JIS,
	CE_EUC_JP
};

/* Takes an index into the ELinks list of character sets. */
enum ce_japanese ce_japanese_charset(int codepage);

/* Returns the text in UTF-8, which the caller frees, or NULL without memory.
 * A byte that isn't part of a character becomes U+FFFD. */
char *ce_japanese_decode(enum ce_japanese charset, const char *text, unsigned int length,
			 unsigned int *decoded_length);

/* From UTF-8. A character the set lacks becomes &#number; as in other browsers. */
char *ce_japanese_encode(enum ce_japanese charset, const char *text);

/* Returns the address with the characters after its ? as escaped bytes in this set, or NULL if
 * there are none or without memory. The path stays in UTF-8, as in other browsers. */
char *ce_japanese_address(enum ce_japanese charset, const char *address);

/* True for the first byte of a pair in Shift_JIS. The second can be an ASCII value. */
int ce_shift_jis_lead(unsigned char byte);

#endif
