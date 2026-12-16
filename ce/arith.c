/* SHCL passes 64-bit values by address and returns the result address. */
struct words {
	unsigned long low;
	unsigned long high;
};

static unsigned long divide_word(unsigned long numerator, unsigned long divisor,
				unsigned long *remainder)
{
	unsigned long bit = 1;
	unsigned long quotient = 0;

	if (divisor == 0) {
		*remainder = numerator;
		return ~0UL;
	}
	while (divisor <= (numerator >> 1)) {
		divisor <<= 1;
		bit <<= 1;
	}
	while (bit != 0) {
		if (numerator >= divisor) {
			numerator -= divisor;
			quotient |= bit;
		}
		divisor >>= 1;
		bit >>= 1;
	}
	*remainder = numerator;
	return quotient;
}

unsigned long _divlu(unsigned long a, unsigned long b)
{
	unsigned long remainder;
	return divide_word(a, b, &remainder);
}

unsigned long _modlu(unsigned long a, unsigned long b)
{
	unsigned long remainder;
	divide_word(a, b, &remainder);
	return remainder;
}

static unsigned long magnitude(long value)
{
	return value < 0 ? 0UL - (unsigned long)value : (unsigned long)value;
}

long _divls(long a, long b)
{
	unsigned long quotient = _divlu(magnitude(a), magnitude(b));

	return (a < 0) == (b < 0) ? (long)quotient : (long)(0UL - quotient);
}

long _modls(long a, long b)
{
	unsigned long remainder = _modlu(magnitude(a), magnitude(b));

	return a < 0 ? (long)(0UL - remainder) : (long)remainder;
}

static int compare_words(const struct words *a, const struct words *b)
{
	if (a->high != b->high)
		return a->high > b->high ? 1 : -1;
	if (a->low != b->low)
		return a->low > b->low ? 1 : -1;
	return 0;
}

static void subtract(struct words *a, const struct words *b)
{
	a->high -= b->high + (a->low < b->low);
	a->low -= b->low;
}

static void divide_words(struct words *quotient, struct words *remainder,
			 const struct words *numerator, const struct words *divisor)
{
	struct words q = { 0, 0 };
	struct words r = { 0, 0 };
	int index;

	if (!numerator->high && !divisor->high) {
		q.low = divide_word(numerator->low, divisor->low, &r.low);
	} else {
		for (index = 63; index >= 0; --index) {
			unsigned long carry = r.high >> 31;
			unsigned long input = index >= 32 ?
				numerator->high >> (index - 32) : numerator->low >> index;

			r.high = (r.high << 1) | (r.low >> 31);
			r.low = (r.low << 1) | (input & 1);
			if (carry || compare_words(&r, divisor) >= 0) {
				subtract(&r, divisor);
				if (index >= 32)
					q.high |= 1UL << (index - 32);
				else
					q.low |= 1UL << index;
			}
		}
	}
	*quotient = q;
	*remainder = r;
}

struct words *_divui64(struct words *result, const struct words *a, const struct words *b)
{
	struct words remainder;
	divide_words(result, &remainder, a, b);
	return result;
}

struct words *_modui64(struct words *result, const struct words *a, const struct words *b)
{
	struct words quotient;
	divide_words(&quotient, result, a, b);
	return result;
}

struct words *_negi64(struct words *result, const struct words *value)
{
	unsigned long low = 0UL - value->low;

	result->high = ~value->high + (low == 0);
	result->low = low;
	return result;
}

int _lti64(const struct words *a, const struct words *b)
{
	if ((a->high ^ b->high) & 0x80000000UL)
		return (a->high & 0x80000000UL) != 0;
	return compare_words(a, b) < 0;
}

int _gtui64(const struct words *a, const struct words *b)
{
	return compare_words(a, b) > 0;
}

struct words *_itoui64(struct words *result, int value)
{
	result->low = (unsigned long)value;
	result->high = value < 0 ? ~0UL : 0;
	return result;
}

struct words *_itoi64(struct words *result, int value)
{
	_itoui64(result, value);
	return result;
}

struct words *_uitoui64(struct words *result, unsigned int value)
{
	result->low = value;
	result->high = 0;
	return result;
}

unsigned int _ui64toui(const struct words *value)
{
	return (unsigned int)value->low;
}

struct words *_uitoi64(struct words *result, unsigned int value)
{
	_uitoui64(result, value);
	return result;
}

int _i64toi(const struct words *value)
{
	return (int)value->low;
}

int _eqi64(const struct words *a, const struct words *b)
{
	return compare_words(a, b) == 0;
}

int _nei64(const struct words *a, const struct words *b)
{
	return compare_words(a, b) != 0;
}

int _gei64(const struct words *a, const struct words *b)
{
	return !_lti64(a, b);
}

struct words *_divi64(struct words *result, const struct words *a, const struct words *b)
{
	struct words dividend;
	struct words divisor;
	int negative = (int)((a->high ^ b->high) >> 31);

	if ((long)a->high < 0) {
		_negi64(&dividend, a);
		a = &dividend;
	}
	if ((long)b->high < 0) {
		_negi64(&divisor, b);
		b = &divisor;
	}
	_divui64(result, a, b);
	if (negative)
		_negi64(result, result);
	return result;
}

struct words *_modi64(struct words *result, const struct words *a, const struct words *b)
{
	struct words dividend;
	struct words divisor;
	int negative = (long)a->high < 0;

	if (negative) {
		_negi64(&dividend, a);
		a = &dividend;
	}
	if ((long)b->high < 0) {
		_negi64(&divisor, b);
		b = &divisor;
	}
	_modui64(result, a, b);
	if (negative)
		_negi64(result, result);
	return result;
}

struct words *_muli64(struct words *result, const struct words *a, const struct words *b)
{
	struct words product = { 0, 0 };
	struct words multiplier = *a;
	unsigned long digit;
	int index;

	for (index = 0; index < 64; ++index) {
		digit = index < 32 ? b->low >> index : b->high >> (index - 32);
		if (digit & 1) {
			unsigned long low = product.low + multiplier.low;

			product.high += multiplier.high + (low < product.low);
			product.low = low;
		}
		multiplier.high = (multiplier.high << 1) | (multiplier.low >> 31);
		multiplier.low <<= 1;
	}
	*result = product;
	return result;
}

struct words *_subi64(struct words *result, const struct words *a, const struct words *b)
{
	struct words difference = *a;
	subtract(&difference, b);
	*result = difference;
	return result;
}

int _geui64(const struct words *a, const struct words *b)
{
	return compare_words(a, b) >= 0;
}

int _ui64toi(const struct words *value)
{
	return (int)value->low;
}

struct words *_subui64(struct words *result, const struct words *a, const struct words *b)
{
	return _subi64(result, a, b);
}
