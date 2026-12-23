#include <stdlib.h>
#include <string.h>

#include "elinks.h"

#include "intl/charsets.h"
#include "util/snprintf.h"
#include "util/string.h"

#include "japanese.h"
#include "japanese_table.inc"

#define CELLS 94
/* EUC-JP has the first 94 rows. Rows 89 to 92 repeat characters from the last ones. */
#define EUC_ROWS 94
#define REPEATED_FIRST 88
#define REPEATED_END 92
#define PRIVATE_FIRST 94
#define PRIVATE_END 114
#define ROWS ((int)sizeof(japanese_rows))

enum ce_japanese ce_japanese_charset(int codepage)
{
	if (codepage < 0)
		return CE_JAPANESE_NONE;
	return codepage == get_cp_index("shift_jis") ? CE_SHIFT_JIS :
		codepage == get_cp_index("euc-jp") ? CE_EUC_JP : CE_JAPANESE_NONE;
}

int ce_shift_jis_lead(unsigned char byte)
{
	return (byte >= 0x81 && byte <= 0x9f) || (byte >= 0xe0 && byte <= 0xfc);
}

static unicode_val_T table_value(int row, int cell)
{
	unicode_val_T value;

	if (row >= PRIVATE_FIRST && row < PRIVATE_END)
		return 0xe000 + (row - PRIVATE_FIRST) * CELLS + cell;
	value = japanese_rows[row] ? japanese_table[(japanese_rows[row] - 1) * CELLS + cell] : 0;
	return value ? value : UCS_REPLACEMENT_CHARACTER;
}

static unicode_val_T next_shift_jis(const unsigned char **scan, const unsigned char *end)
{
	unsigned char lead = *(*scan)++;
	unsigned char trail;
	unicode_val_T value = UCS_REPLACEMENT_CHARACTER;

	if (lead < 0x80)
		return lead;
	if (lead >= 0xa1 && lead <= 0xdf)
		return 0xff61 + lead - 0xa1;
	if (!ce_shift_jis_lead(lead) || *scan == end)
		return value;
	trail = **scan;
	if (trail >= 0x40 && trail != 0x7f && trail <= 0xfc) {
		int row = (lead - (lead < 0xa0 ? 0x81 : 0xc1)) * 2;

		value = trail >= 0x9f ? table_value(row + 1, trail - 0x9f) :
			table_value(row, trail - (trail < 0x7f ? 0x40 : 0x41));
	}
	/* An ASCII byte after a bad one may be the start of a tag. */
	if (value != UCS_REPLACEMENT_CHARACTER || trail >= 0x80)
		++*scan;
	return value;
}

static int euc_byte(const unsigned char *scan, const unsigned char *end)
{
	return scan < end && *scan >= 0xa1 && *scan <= 0xfe;
}

static unicode_val_T next_euc(const unsigned char **scan, const unsigned char *end)
{
	unsigned char lead = *(*scan)++;
	unsigned char trail;

	if (lead < 0x80)
		return lead;
	if (lead == 0x8f && euc_byte(*scan, end)) {
		/* JIS X 0212, which has no table here. */
		++*scan;
		if (euc_byte(*scan, end))
			++*scan;
		return UCS_REPLACEMENT_CHARACTER;
	}
	if ((lead != 0x8e && (lead < 0xa1 || lead > 0xfe)) || !euc_byte(*scan, end))
		return UCS_REPLACEMENT_CHARACTER;
	trail = *(*scan)++;
	if (lead == 0x8e)
		return trail <= 0xdf ? 0xff61 + trail - 0xa1 : UCS_REPLACEMENT_CHARACTER;
	return table_value(lead - 0xa1, trail - 0xa1);
}

char *ce_japanese_decode(enum ce_japanese charset, const char *text, unsigned int length,
			 unsigned int *decoded_length)
{
	const unsigned char *end = (const unsigned char *)text + length;
	unsigned char *out = NULL;
	unsigned int size;

	/* Measures on the first pass and writes on the second. */
	for (;;) {
		const unsigned char *scan = (const unsigned char *)text;

		size = 0;
		while (scan < end) {
			unicode_val_T value = charset == CE_SHIFT_JIS ? next_shift_jis(&scan, end) : next_euc(&scan, end);
			int count = value < 0x80 ? 1 : value < 0x800 ? 2 : 3;

			if (out) {
				if (count == 1) {
					out[size] = (unsigned char)value;
				} else if (count == 2) {
					out[size] = (unsigned char)(0xc0 | value >> 6);
					out[size + 1] = (unsigned char)(0x80 | (value & 0x3f));
				} else {
					out[size] = (unsigned char)(0xe0 | value >> 12);
					out[size + 1] = (unsigned char)(0x80 | (value >> 6 & 0x3f));
					out[size + 2] = (unsigned char)(0x80 | (value & 0x3f));
				}
			}
			size += count;
		}
		if (out)
			break;
		out = malloc(size + 1);
		if (!out)
			return NULL;
	}
	out[size] = 0;
	*decoded_length = size;
	return (char *)out;
}

/* Returns the number of bytes, 0 if the set lacks the character. */
static int encode_character(enum ce_japanese charset, unicode_val_T value, char bytes[2])
{
	int row, cell;
	int last = charset == CE_SHIFT_JIS ? ROWS : EUC_ROWS;

	if (value == 0x2212)
		value = 0xff0d;
	if (value < 0x80 || value == 0xa5 || value == 0x203e) {
		bytes[0] = (char)(value == 0xa5 ? 0x5c : value == 0x203e ? 0x7e : value);
		return 1;
	}
	if (value >= 0xff61 && value <= 0xff9f) {
		bytes[0] = (char)(charset == CE_SHIFT_JIS ? value - 0xff61 + 0xa1 : 0x8e);
		bytes[1] = (char)(value - 0xff61 + 0xa1);
		return charset == CE_SHIFT_JIS ? 1 : 2;
	}
	if (value > 0xffff || value == UCS_REPLACEMENT_CHARACTER)
		return 0;
	for (row = 0; row < last; ++row) {
		const unsigned short *values;

		if (row >= PRIVATE_FIRST && row < PRIVATE_END) {
			cell = (int)value - 0xe000 - (row - PRIVATE_FIRST) * CELLS;
			if (cell >= 0 && cell < CELLS)
				break;
			continue;
		}
		if (!japanese_rows[row] || (charset == CE_SHIFT_JIS && row >= REPEATED_FIRST && row < REPEATED_END))
			continue;
		values = japanese_table + (japanese_rows[row] - 1) * CELLS;
		for (cell = 0; cell < CELLS && values[cell] != value; ++cell)
			;
		if (cell < CELLS)
			break;
	}
	if (row == last)
		return 0;
	if (charset == CE_EUC_JP) {
		bytes[0] = (char)(row + 0xa1);
		bytes[1] = (char)(cell + 0xa1);
	} else {
		bytes[0] = (char)(row / 2 + (row < 62 ? 0x81 : 0xc1));
		bytes[1] = (char)(row & 1 ? cell + 0x9f : cell + (cell < 63 ? 0x40 : 0x41));
	}
	return 2;
}

char *ce_japanese_encode(enum ce_japanese charset, const char *text)
{
	struct string out;
	char *scan = (char *)text;
	const char *end = text + strlen(text);

	if (!init_string(&out))
		return NULL;
	while (scan < end) {
		char bytes[2], number[16];
		unicode_val_T value = utf8_to_unicode(&scan, end);
		int count;

		if (value == UCS_NO_CHAR)
			break;
		count = encode_character(charset, value, bytes);
		if (!count)
			count = snprintf(number, sizeof(number), "&#%lu;", (unsigned long)value);
		if (!add_bytes_to_string(&out, count > 2 ? number : bytes, count)) {
			done_string(&out);
			return NULL;
		}
	}
	return out.source;
}

char *ce_japanese_address(enum ce_japanese charset, const char *address)
{
	static const char digits[] = "0123456789ABCDEF";
	const char *query = address + strcspn(address, "?#");
	const char *end = query + strcspn(query, "#");
	const char *scan = query;
	struct string out;

	if (*query != '?')
		return NULL;
	while (scan < end && !(*scan & 0x80))
		++scan;
	if (scan == end || !init_string(&out))
		return NULL;
	if (!add_bytes_to_string(&out, address, scan - address))
		goto failed;
	while (scan < end) {
		const char *start = scan;
		char *text, *encoded, *byte;
		int success = 1;

		if (!(*scan & 0x80)) {
			if (!add_char_to_string(&out, *scan++))
				goto failed;
			continue;
		}
		while (scan < end && (*scan & 0x80))
			++scan;
		text = memacpy(start, scan - start);
		encoded = text ? ce_japanese_encode(charset, text) : NULL;
		mem_free_if(text);
		if (!encoded)
			goto failed;
		/* The second byte of a pair can be an ASCII value, so every byte is escaped. */
		for (byte = encoded; success && *byte; ++byte) {
			unsigned char value = (unsigned char)*byte;
			char escaped[3];

			escaped[0] = '%';
			escaped[1] = digits[value >> 4];
			escaped[2] = digits[value & 15];
			success = !!add_bytes_to_string(&out, escaped, sizeof(escaped));
		}
		mem_free(encoded);
		if (!success)
			goto failed;
	}
	if (add_to_string(&out, end))
		return out.source;
failed:
	done_string(&out);
	return NULL;
}
