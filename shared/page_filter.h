#ifndef PELINKS_PAGE_FILTER_H
#define PELINKS_PAGE_FILTER_H

/* Zero once per response. Only names are buffered, so a large attribute
   can be kept or discarded without allocating space for the tag. */
struct page_filter {
	unsigned int used, length, match, pre;
	unsigned char mode, closing, keep, attr, quote, space, literal;
	const char *raw;
	char name[32], out[512];
};

enum pf_mode {
	PF_TEXT, PF_LT, PF_BANG, PF_DASH, PF_COMMENT, PF_NAME, PF_GAP,
	PF_ATTR, PF_AFTER, PF_VALUE, PF_QUOTED, PF_UNQUOTED, PF_RAW
};

typedef int (*pf_writer)(void *, const char *, unsigned int);

static int page_filter_finish(struct page_filter *s, pf_writer emit, void *ctx)
{
	if (s->mode == PF_LT) {
		s->out[s->used++] = '<';
		s->mode = PF_TEXT;
	}
	if (s->used && !emit(ctx, s->out, s->used))
		return 0;
	s->used = 0;
	return 1;
}

static int pf_space(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static char pf_lower(char c)
{
	return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int pf_in(const struct page_filter *s, const char *words)
{
	unsigned int i;
	while (*words) {
		for (i = 0; i < s->length && words[i] == s->name[i]; ++i)
			;
		if (i == s->length && (!words[i] || words[i] == ' '))
			return 1;
		while (*words && *words != ' ')
			++words;
		if (*words)
			++words;
	}
	return 0;
}

static void pf_tag(struct page_filter *s)
{
	s->keep = !pf_in(s, "script style template link basefont source path");
	if (s->closing)
		return;
	if (pf_in(s, "script"))
		s->raw = "</script";
	else if (pf_in(s, "style"))
		s->raw = "</style";
	else if (pf_in(s, "template"))
		s->raw = "</template";
	else if (pf_in(s, "textarea"))
		s->raw = "</textarea";
	else if (pf_in(s, "title"))
		s->raw = "</title";
	s->literal = s->keep;
}

static int page_filter_feed(struct page_filter *s, const char *data, unsigned int n,
			    pf_writer emit, void *ctx)
{
	unsigned int i;
	char c;
#define PF_PUT(ch) do { \
	s->out[s->used++] = (ch); \
	if (s->used == sizeof(s->out)) { \
		if (!emit(ctx, s->out, s->used)) return 0; \
		s->used = 0; \
	} \
} while (0)
	while (n--) {
		c = *data++;
again:
		switch (s->mode) {
		case PF_TEXT:
			if (c == '<') {
				s->mode = PF_LT;
				s->closing = 0;
			} else if (!s->pre && pf_space(c)) {
				if (!s->space)
					PF_PUT(' ');
				s->space = 1;
			} else {
				PF_PUT(c);
				s->space = 0;
			}
			break;
		case PF_LT:
			if (!s->closing && c == '/') {
				s->closing = 1;
			} else if (!s->closing && (c == '!' || c == '?')) {
				s->mode = PF_BANG;
			} else if (pf_lower(c) >= 'a' && pf_lower(c) <= 'z') {
				s->mode = PF_NAME;
				s->length = 0;
				goto again;
			} else {
				PF_PUT('<');
				if (s->closing)
					PF_PUT('/');
				s->space = 0;
				s->mode = PF_TEXT;
				goto again;
			}
			break;
		case PF_BANG:
		case PF_DASH:
			if (c == '-') {
				s->mode = s->mode == PF_BANG ? PF_DASH : PF_COMMENT;
				s->match = 0;
			} else {
				s->keep = 0;
				s->mode = PF_GAP;
				goto again;
			}
			break;
		case PF_COMMENT:
			if (c == '-' && s->match < 2)
				++s->match;
			else if (c != '-') {
				if (s->match == 2 && c == '>')
					s->mode = PF_TEXT;
				s->match = 0;
			}
			break;
		case PF_NAME:
		case PF_ATTR:
			if (!pf_space(c) && c != '>' && c != '/' && c != '=') {
				if (s->length < sizeof(s->name))
					s->name[s->length++] = pf_lower(c);
				break;
			}
			if (s->mode == PF_NAME) {
				pf_tag(s);
				if (pf_in(s, "pre"))
					s->pre = !s->closing;
				if (s->keep) {
					PF_PUT('<');
					if (s->closing)
						PF_PUT('/');
				}
				s->mode = PF_GAP;
			} else {
				s->attr = s->keep && !s->closing && pf_in(s,
					"href src alt id name value type action method enctype checked selected "
					"disabled multiple readonly required placeholder label form formaction "
					"formmethod formenctype formnovalidate novalidate accept-charset "
					"charset http-equiv content colspan rowspan usemap coords shape start");
				if (s->attr)
					PF_PUT(' ');
				s->mode = PF_AFTER;
			}
			if (s->mode == PF_GAP ? s->keep : s->attr)
				for (i = 0; i < s->length; ++i)
					PF_PUT(s->name[i]);
			goto again;
		case PF_AFTER:
			if (pf_space(c))
				break;
			if (c == '=') {
				if (s->attr)
					PF_PUT('=');
				s->mode = PF_VALUE;
				break;
			}
			s->mode = PF_GAP;
			goto again;
		case PF_GAP:
			if (c == '>') {
				if (s->keep) {
					PF_PUT('>');
					s->space = 0;
				}
				s->mode = s->raw ? PF_RAW : PF_TEXT;
				s->match = 0;
			} else if (!pf_space(c) && c != '/' && c != '=') {
				s->mode = PF_ATTR;
				s->length = 0;
				goto again;
			}
			break;
		case PF_VALUE:
			if (pf_space(c))
				break;
			if (c == '"' || c == '\'') {
				s->mode = PF_QUOTED;
				s->quote = (unsigned char)c;
				if (s->attr)
					PF_PUT(c);
			} else {
				s->mode = PF_UNQUOTED;
				goto again;
			}
			break;
		case PF_QUOTED:
			if (s->attr)
				PF_PUT(c);
			if ((unsigned char)c == s->quote)
				s->mode = PF_GAP;
			break;
		case PF_UNQUOTED:
			if (pf_space(c) || c == '>') {
				s->mode = PF_GAP;
				goto again;
			}
			if (s->attr)
				PF_PUT(c);
			break;
		case PF_RAW:
			if (s->literal)
				PF_PUT(c);
			if (!s->raw[s->match] && (pf_space(c) || c == '>' || c == '/')) {
				s->keep = s->literal;
				s->closing = 1;
				s->raw = 0;
				s->mode = PF_GAP;
				if (c == '>')
					s->mode = PF_TEXT;
			} else if (s->raw[s->match] && pf_lower(c) == s->raw[s->match]) {
				++s->match;
			} else {
				s->match = c == '<';
			}
			break;
		}
	}
#undef PF_PUT
	return 1;
}

#endif
