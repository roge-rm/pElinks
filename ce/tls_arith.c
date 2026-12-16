/* Additional SHCL helpers used by Mbed TLS. The arguments can alias. */
struct words {
	unsigned long low;
	unsigned long high;
};

struct words *_addi64(struct words *result, const struct words *a, const struct words *b)
{
	unsigned long low = a->low + b->low;

	result->high = a->high + b->high + (low < a->low);
	result->low = low;
	return result;
}

struct words *_addui64(struct words *result, const struct words *a, const struct words *b)
{
	return _addi64(result, a, b);
}

struct words *_bandi64(struct words *result, const struct words *a, const struct words *b)
{
	result->low = a->low & b->low;
	result->high = a->high & b->high;
	return result;
}

struct words *_bori64(struct words *result, const struct words *a, const struct words *b)
{
	result->low = a->low | b->low;
	result->high = a->high | b->high;
	return result;
}

struct words *_bxori64(struct words *result, const struct words *a, const struct words *b)
{
	result->low = a->low ^ b->low;
	result->high = a->high ^ b->high;
	return result;
}

int _i64toui(const struct words *value)
{
	return (int)value->low;
}

int _gti64(const struct words *a, const struct words *b)
{
	return a->high == b->high ? a->low > b->low : (long)a->high > (long)b->high;
}

int _ltui64(const struct words *a, const struct words *b)
{
	return a->high == b->high ? a->low < b->low : a->high < b->high;
}

struct words *_lshi64(struct words *result, const struct words *value, unsigned long bits)
{
	unsigned long low = 0;
	unsigned long high = 0;

	if (!bits) {
		*result = *value;
		return result;
	} else if (bits < 32) {
		high = (value->high << bits) | (value->low >> (32 - bits));
		low = value->low << bits;
	} else if (bits < 64) {
		high = value->low << (bits - 32);
	}
	result->low = low;
	result->high = high;
	return result;
}

struct words *_rshui64(struct words *result, const struct words *value, unsigned long bits)
{
	unsigned long low = 0;
	unsigned long high = 0;

	if (!bits) {
		*result = *value;
		return result;
	} else if (bits < 32) {
		low = (value->low >> bits) | (value->high << (32 - bits));
		high = value->high >> bits;
	} else if (bits < 64) {
		low = value->high >> (bits - 32);
	}
	result->low = low;
	result->high = high;
	return result;
}

unsigned long ce_tls_mla(unsigned long *destination, unsigned long source,
			 unsigned long factor, unsigned long carry);

struct words *_mului64(struct words *result, const struct words *a, const struct words *b)
{
	unsigned long low = 0;
	unsigned long high = ce_tls_mla(&low, a->low, b->low, 0);

	high += a->high * b->low + a->low * b->high;
	result->low = low;
	result->high = high;
	return result;
}

struct words *_poaui64(struct words *result, struct words *value)
{
	*result = *value;
	if (++value->low == 0)
		++value->high;
	return result;
}
