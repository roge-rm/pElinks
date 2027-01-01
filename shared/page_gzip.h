#ifndef PAGE_GZIP_H
#define PAGE_GZIP_H

/* RFC 1951 and 1952. The caller zeroes the state and limits the expanded
 * bytes in emit. Only commit the result after page_gzip_finish succeeds. */
struct pg_tree {
	unsigned short count[16], symbol[288];
};

struct pg_stream {
	unsigned long crc, total, bits;
	unsigned int have, phase, flags, index, final_block, remaining;
	unsigned int literals, distances, codes, repeat, extra, length, distance;
	unsigned int position, pending;
	struct pg_tree lit, dist;
	unsigned char lengths[320];
	unsigned char window[32768];
};

static unsigned long page_gzip_size(void)
{
	return sizeof(struct pg_stream);
}

static unsigned long pg_crc(unsigned long crc, unsigned int byte)
{
	static const unsigned long table[16] = {
		0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
		0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
		0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
		0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
	};
	crc ^= byte;
	crc = (crc >> 4) ^ table[crc & 15];
	return (crc >> 4) ^ table[crc & 15];
}

/* Sort symbols by code length, rejecting overfull and incomplete trees.
 * A distance alphabet may be empty when the block has only literals. */
static int pg_build(struct pg_tree *tree, unsigned char *lens, unsigned int n, int codes)
{
	unsigned short offset[16];
	unsigned int i, left = 1, used = 0;

	for (i = 0; i <= 15; i++)
		tree->count[i] = 0;
	for (i = 0; i < n; i++)
		tree->count[lens[i]]++;
	for (i = 1; i <= 15; i++) {
		left <<= 1;
		if (left < tree->count[i])
			return 0;
		left -= tree->count[i];
		offset[i] = used;
		used += tree->count[i];
	}
	if (left && (codes || used != tree->count[1] || used > 1))
		return 0;
	for (i = 0; i < n; i++)
		if (lens[i])
			tree->symbol[offset[lens[i]]++] = i;
	return 1;
}

/* Leave partial codes in the input buffer until the next byte arrives. */
static int pg_decode(struct pg_stream *s, const struct pg_tree *tree)
{
	unsigned int i, code = 0, base = 0;
	unsigned long bits = s->bits;

	for (i = 1; i <= 15; i++) {
		if (i > s->have)
			return -1;
		code = (code << 1) | (bits & 1);
		bits >>= 1;
		if (code < tree->count[i]) {
			s->bits = bits;
			s->have -= i;
			return tree->symbol[base + code];
		}
		base += tree->count[i];
		code -= tree->count[i];
	}
	return -2;
}

enum pg_phase {
	PG_HEADER, PG_OPTIONS, PG_EXTRA_SIZE, PG_EXTRA, PG_STRING, PG_HCRC,
	PG_BLOCK, PG_SIZE, PG_INVERSE, PG_STORED, PG_COUNTS, PG_CODES,
	PG_LENGTHS, PG_REPEAT, PG_LITERAL, PG_LENGTH, PG_DISTANCE, PG_OFFSET,
	PG_END, PG_TRAILER, PG_DONE
};

typedef int (*pg_emit_fn)(void *, const char *, unsigned int);

static int pg_flush(struct pg_stream *s, pg_emit_fn emit, void *ctx)
{
	if (s->pending && !emit(ctx, (const char *)s->window + s->position - s->pending, s->pending))
		return 0;
	s->pending = 0;
	return 1;
}

static int pg_put(struct pg_stream *s, unsigned int c, pg_emit_fn emit, void *ctx)
{
	s->window[s->position++] = c;
	s->crc = pg_crc(s->crc, c);
	s->total++;
	if (++s->pending == 512 || s->position == 32768U) {
		if (!pg_flush(s, emit, ctx))
			return 0;
		s->position &= 32767;
	}
	return 1;
}

static int page_gzip_feed(void *state, const char *data, unsigned long n,
			  pg_emit_fn emit, void *ctx)
{
	static const unsigned char order[19] = {
		16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
	};
	struct pg_stream *s = (struct pg_stream *)state;
	unsigned int v, i, count;
	int symbol;

#define PG_TAKE(k) do { \
	if (s->have < (k)) goto more; \
	v = s->bits & ((1UL << (k)) - 1); \
	s->bits >>= (k); s->have -= (k); \
} while (0)
	for (;;) {
		switch (s->phase) {
		case PG_HEADER:
			PG_TAKE(8);
			if ((!s->index && v != 31) || (s->index == 1 && v != 139) ||
			    (s->index == 2 && v != 8) || (s->index == 3 && (v & 224)))
				return 0;
			if (!s->index)
				s->crc = 0xffffffffUL;
			if (s->index == 3)
				s->flags = v;
			s->crc = pg_crc(s->crc, v);
			if (++s->index == 10)
				s->phase = PG_OPTIONS;
			break;
		case PG_OPTIONS:
			if (s->flags & 4) {
				s->flags &= ~4;
				s->phase = PG_EXTRA_SIZE;
			} else if (s->flags & 24) {
				s->flags &= (s->flags & 8) ? ~8 : ~16;
				s->phase = PG_STRING;
			} else if (s->flags & 2) {
				s->phase = PG_HCRC;
			} else {
				s->crc = 0xffffffffUL;
				s->phase = PG_BLOCK;
			}
			break;
		case PG_EXTRA_SIZE:
			PG_TAKE(16);
			s->crc = pg_crc(pg_crc(s->crc, v & 255), v >> 8);
			s->remaining = v;
			s->phase = v ? PG_EXTRA : PG_OPTIONS;
			break;
		case PG_EXTRA:
		case PG_STRING:
			PG_TAKE(8);
			s->crc = pg_crc(s->crc, v);
			if (s->phase == PG_STRING ? !v : !--s->remaining)
				s->phase = PG_OPTIONS;
			break;
		case PG_HCRC:
			PG_TAKE(16);
			if (v != (~s->crc & 65535UL))
				return 0;
			s->flags = 0;
			s->phase = PG_OPTIONS;
			break;
		case PG_BLOCK:
			PG_TAKE(3);
			s->final_block = v & 1;
			switch (v >> 1) {
			case 0:
				s->have = s->bits = 0;
				s->phase = PG_SIZE;
				break;
			case 1:
				for (i = 0; i < 288; i++)
					s->lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
				pg_build(&s->lit, s->lengths, 288, 0);
				for (i = 0; i < 32; i++)
					s->lengths[i] = 5;
				pg_build(&s->dist, s->lengths, 32, 0);
				s->phase = PG_LITERAL;
				break;
			case 2:
				s->phase = PG_COUNTS;
				break;
			default:
				return 0;
			}
			break;
		case PG_SIZE:
			PG_TAKE(16);
			s->remaining = v;
			s->phase = PG_INVERSE;
			break;
		case PG_INVERSE:
			PG_TAKE(16);
			if ((v ^ s->remaining) != 65535U)
				return 0;
			s->phase = s->remaining ? PG_STORED : PG_END;
			break;
		case PG_STORED:
			PG_TAKE(8);
			if (!pg_put(s, v, emit, ctx))
				return 0;
			if (!--s->remaining)
				s->phase = PG_END;
			break;
		case PG_COUNTS:
			PG_TAKE(14);
			s->literals = 257 + (v & 31);
			s->distances = 1 + ((v >> 5) & 31);
			s->codes = 4 + (v >> 10);
			if (s->literals > 286)
				return 0;
			for (i = 0; i < 19; i++)
				s->lengths[i] = 0;
			s->index = 0;
			s->phase = PG_CODES;
			break;
		case PG_CODES:
			PG_TAKE(3);
			s->lengths[order[s->index++]] = v;
			if (s->index == s->codes) {
				if (!pg_build(&s->lit, s->lengths, 19, 1))
					return 0;
				s->index = 0;
				s->phase = PG_LENGTHS;
			}
			break;
		case PG_LENGTHS:
			if (s->index == s->literals + s->distances) {
				if (!s->lengths[256] || !pg_build(&s->lit, s->lengths, s->literals, 0) ||
				    !pg_build(&s->dist, s->lengths + s->literals, s->distances, 0))
					return 0;
				s->phase = PG_LITERAL;
				break;
			}
			symbol = pg_decode(s, &s->lit);
			if (symbol == -1)
				goto more;
			if (symbol < 0 || (symbol == 16 && !s->index))
				return 0;
			if (symbol < 16)
				s->lengths[s->index++] = symbol;
			else {
				s->repeat = symbol;
				s->extra = symbol == 16 ? 2 : symbol == 17 ? 3 : 7;
				s->phase = PG_REPEAT;
			}
			break;
		case PG_REPEAT:
			PG_TAKE(s->extra);
			count = v + (s->repeat == 18 ? 11 : 3);
			if (count + s->index > s->literals + s->distances)
				return 0;
			v = s->repeat == 16 ? s->lengths[s->index - 1] : 0;
			while (count--)
				s->lengths[s->index++] = v;
			s->phase = PG_LENGTHS;
			break;
		case PG_LITERAL:
			symbol = pg_decode(s, &s->lit);
			if (symbol == -1)
				goto more;
			if (symbol < 0 || symbol > 285)
				return 0;
			if (symbol < 256) {
				if (!pg_put(s, symbol, emit, ctx))
					return 0;
			} else if (symbol == 256) {
				s->phase = PG_END;
			} else {
				i = symbol - 257;
				s->extra = i < 8 || i == 28 ? 0 : (i >> 2) - 1;
				s->length = i == 28 ? 258 : i < 8 ? i + 3 :
					3 + ((4 + (i & 3)) << s->extra);
				s->phase = PG_LENGTH;
			}
			break;
		case PG_LENGTH:
			PG_TAKE(s->extra);
			s->length += v;
			s->phase = PG_DISTANCE;
			break;
		case PG_DISTANCE:
			symbol = pg_decode(s, &s->dist);
			if (symbol == -1)
				goto more;
			if (symbol < 0 || symbol > 29)
				return 0;
			i = symbol;
			s->extra = i < 4 ? 0 : (i >> 1) - 1;
			s->distance = i < 4 ? i + 1 : 1 + ((2 + (i & 1)) << s->extra);
			s->phase = PG_OFFSET;
			break;
		case PG_OFFSET:
			PG_TAKE(s->extra);
			s->distance += v;
			if (s->distance > s->total)
				return 0;
			while (s->length) {
				v = s->window[(s->position - s->distance) & 32767];
				if (!pg_put(s, v, emit, ctx))
					return 0;
				s->length--;
			}
			s->phase = PG_LITERAL;
			break;
		case PG_END:
			if (s->final_block) {
				s->have = s->bits = s->index = 0;
				s->phase = PG_TRAILER;
			} else
				s->phase = PG_BLOCK;
			break;
		case PG_TRAILER:
			PG_TAKE(8);
			if (v != (((s->index < 4 ? ~s->crc : s->total) >>
				   ((s->index & 3) * 8)) & 255))
				return 0;
			if (++s->index == 8)
				s->phase = PG_DONE;
			break;
		default:
			return !n && pg_flush(s, emit, ctx);
		}
		continue;
more:
		if (!n)
			return pg_flush(s, emit, ctx);
		s->bits |= (unsigned long)(unsigned char)*data++ << s->have;
		s->have += 8;
		n--;
	}
#undef PG_TAKE
}

static int page_gzip_finish(void *state)
{
	return ((struct pg_stream *)state)->phase == PG_DONE;
}

#endif
