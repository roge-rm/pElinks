#include <stdlib.h>
#include <string.h>

#include "reader_css.h"

#define RULE_LIMIT 96
#define SELECTOR_LIMIT 96

#define DISPLAY 0
#define BOLD 1
#define WHITE_SPACE 2
#define PROPERTY_COUNT 3

struct declarations {
	unsigned char values[PROPERTY_COUNT];
	unsigned char present;
	unsigned char important;
};

struct rule {
	struct palm_slice selector;
	struct declarations style;
	unsigned int specificity;
};

struct palm_css {
	struct rule rules[RULE_LIMIT];
	unsigned int count;
};

static int space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

static unsigned char fold(unsigned char c)
{
	return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static struct palm_slice slice(const char *start, const char *end)
{
	struct palm_slice value;

	while (start < end && space(*start))
		++start;
	while (end > start && space(end[-1]))
		--end;
	value.start = start;
	value.length = end - start;
	return value;
}

static int equal(struct palm_slice value, const char *word)
{
	unsigned int i;

	for (i = 0; i < value.length && word[i] && fold(value.start[i]) == word[i]; ++i)
		;
	return i == value.length && !word[i];
}

static int match(struct palm_slice value, const char *name, unsigned int length, int caseless)
{
	unsigned int i;

	if (value.length != length)
		return 0;
	if (!caseless)
		return !memcmp(value.start, name, length);
	for (i = 0; i < length; ++i)
		if (fold(value.start[i]) != fold(name[i]))
			return 0;
	return 1;
}

static const char *comment_end(const char *pos, const char *end)
{
	pos += 2;
	while (end - pos >= 2 && (pos[0] != '*' || pos[1] != '/'))
		++pos;
	return end - pos >= 2 ? pos + 2 : end;
}

static const char *skip(const char *pos, const char *end)
{
	while (pos < end) {
		if (space(*pos))
			++pos;
		else if (end - pos >= 2 && pos[0] == '/' && pos[1] == '*')
			pos = comment_end(pos, end);
		else
			break;
	}
	return pos;
}

/* Ignore delimiters inside strings, comments and function arguments. */
static const char *delimiter(const char *pos, const char *end, const char *stops)
{
	unsigned int parens = 0;
	char quote = 0;

	while (pos < end) {
		char c = *pos;

		if (c == '\\' && end - pos > 1) {
			++pos;
		} else if (quote) {
			if (c == quote)
				quote = 0;
		} else if (c == '"' || c == '\'') {
			quote = c;
		} else if (end - pos >= 2 && c == '/' && pos[1] == '*') {
			pos = comment_end(pos, end);
			continue;
		} else if (c == '(') {
			++parens;
		} else if (c == ')' && parens) {
			--parens;
		} else if (!parens && strchr(stops, c) && c) {
			break;
		}
		++pos;
	}
	return pos;
}

static int property(struct palm_slice name, struct palm_slice value, unsigned char *result)
{
	if (equal(name, "display")) {
		if (equal(value, "none")) *result = PALM_CSS_NONE;
		else if (equal(value, "inline") || equal(value, "inline-block")) *result = PALM_CSS_INLINE;
		else if (equal(value, "block") || equal(value, "list-item")) *result = PALM_CSS_BLOCK;
		else return -1;
		return DISPLAY;
	}
	if (equal(name, "font-weight")) {
		if (equal(value, "bold") || equal(value, "bolder") ||
		    (value.length == 3 && value.start[0] >= '6' && value.start[0] <= '9' &&
		     value.start[1] == '0' && value.start[2] == '0')) *result = 1;
		else if (equal(value, "normal") || equal(value, "lighter") ||
			 (value.length == 3 && value.start[0] >= '1' && value.start[0] <= '5' &&
			  value.start[1] == '0' && value.start[2] == '0')) *result = 0;
		else return -1;
		return BOLD;
	}
	if (equal(name, "white-space")) {
		if (equal(value, "pre") || equal(value, "pre-wrap")) *result = 1;
		else if (equal(value, "normal")) *result = 0;
		else return -1;
		return WHITE_SPACE;
	}
	return -1;
}

static struct declarations declarations(struct palm_slice source)
{
	struct declarations style;
	const char *pos = source.start;
	const char *end;

	memset(&style, 0, sizeof(style));
	if (!source.length)
		return style;
	end = pos + source.length;
	while ((pos = skip(pos, end)) < end) {
		const char *close = delimiter(pos, end, ";");
		const char *colon = delimiter(pos, close, ":");

		if (colon < close) {
			const char *bang = delimiter(colon + 1, close, "!");
			struct palm_slice name = slice(pos, colon);
			struct palm_slice value = slice(skip(colon + 1, bang), bang);
			unsigned char result;
			int index = property(name, value, &result);
			int important = bang < close && equal(slice(skip(bang + 1, close), close), "important");

			if (index >= 0 && (bang == close || important) &&
			    (important || !(style.important & (1 << index)))) {
				style.present |= 1 << index;
				if (important)
					style.important |= 1 << index;
				style.values[index] = result;
			}
		}
		pos = close < end ? close + 1 : end;
	}
	return style;
}

static int identifier(unsigned char c)
{
	c = fold(c);
	return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
}

static int has_class(struct palm_slice classes, const char *name, unsigned int length)
{
	const char *pos = classes.start;
	const char *end;

	if (!classes.length)
		return 0;
	end = pos + classes.length;
	while (pos < end) {
		const char *start;

		while (pos < end && space(*pos))
			++pos;
		start = pos;
		while (pos < end && !space(*pos))
			++pos;
		if (pos - start == length && !memcmp(start, name, length))
			return 1;
	}
	return 0;
}

/* Type, class and ID selectors can be combined on one element. */
static int selector(struct palm_slice value, struct palm_slice tag,
		    struct palm_slice id, struct palm_slice classes, int check)
{
	const char *pos = value.start;
	const char *end = pos + value.length;
	int score = 0;
	int first = 1;

	while (pos < end) {
		const char *start;
		char kind = *pos;

		if (kind == '#' || kind == '.')
			++pos;
		else if (kind == '*' && first) {
			first = 0;
			++pos;
			continue;
		} else if (!first) {
			return -1;
		}
		start = pos;
		while (pos < end && identifier(*pos))
			++pos;
		if (pos == start)
			return -1;
		if (kind == '#') {
			if (check && !match(id, start, pos - start, 0))
				return -1;
			score += 100;
		} else if (kind == '.') {
			if (check && !has_class(classes, start, pos - start))
				return -1;
			score += 10;
		} else {
			if (check && !match(tag, start, pos - start, 1))
				return -1;
			++score;
		}
		first = 0;
	}
	return first ? -1 : score;
}

struct palm_css *palm_css_create(void)
{
	return calloc(1, sizeof(struct palm_css));
}

void palm_css_free(struct palm_css *css)
{
	free(css);
}

static const char *block_end(const char *open, const char *end)
{
	const char *pos = open + 1;
	unsigned int nesting = 1;

	while ((pos = delimiter(pos, end, "{}")) < end) {
		if (*pos++ == '{')
			++nesting;
		else if (!--nesting)
			return pos - 1;
	}
	return end;
}

static void parse(struct palm_css *css, const char *pos, const char *end, int nested)
{
	while (css->count < RULE_LIMIT && (pos = skip(pos, end)) < end) {
		const char *open = delimiter(pos, end, "{;}");
		const char *close;
		struct declarations properties;

		if (open == end)
			return;
		if (*open != '{') {
			pos = open + 1;
			continue;
		}
		close = block_end(open, end);
		if (close == end)
			return;
		if (*pos == '@') {
			if (!nested && open - pos >= 6 && !memcmp(pos, "@media", 6) &&
			    open - pos > 6 && space(pos[6])) {
				struct palm_slice media = slice(pos + 7, open);

				if (equal(media, "all") || equal(media, "screen") || equal(media, "handheld"))
					parse(css, open + 1, close, 1);
			}
			pos = close + 1;
			continue;
		}
		properties = declarations(slice(open + 1, close));
		while (pos < open && properties.present && css->count < RULE_LIMIT) {
			const char *comma = delimiter(pos, open, ",");
			struct palm_slice part = slice(pos, comma);
			int score = part.length && part.length <= SELECTOR_LIMIT ?
				selector(part, part, part, part, 0) : -1;

			if (score >= 0) {
				struct rule *rule = &css->rules[css->count++];

				rule->selector = part;
				rule->style = properties;
				rule->specificity = score;
			}
			pos = comma < open ? comma + 1 : open;
		}
		pos = close + 1;
	}
}

void palm_css_parse(struct palm_css *css, struct palm_slice source)
{
	if (css && source.length)
		parse(css, source.start, source.start + source.length, 0);
}

static void apply(struct palm_css_style *style, const struct declarations *properties,
		  unsigned int specificity, unsigned int *scores)
{
	unsigned char *values[PROPERTY_COUNT];
	unsigned int i;

	values[DISPLAY] = &style->display;
	values[BOLD] = &style->bold;
	values[WHITE_SPACE] = &style->preserve_space;
	for (i = 0; i < PROPERTY_COUNT; ++i) {
		unsigned int mask = 1 << i;
		unsigned int score = specificity + (properties->important & mask ? 24000 : 0);

		if ((properties->present & mask) && score >= scores[i]) {
			*values[i] = properties->values[i];
			scores[i] = score;
		}
	}
}

void palm_css_apply(const struct palm_css *css, struct palm_slice tag,
		    struct palm_slice id, struct palm_slice classes,
		    struct palm_slice inline_style, struct palm_css_style *style)
{
	unsigned int scores[PROPERTY_COUNT] = { 0 };
	unsigned int i;

	for (i = 0; css && i < css->count; ++i) {
		const struct rule *rule = &css->rules[i];

		if (selector(rule->selector, tag, id, classes, 1) >= 0)
			apply(style, &rule->style, rule->specificity, scores);
	}
	if (inline_style.length) {
		struct declarations properties = declarations(inline_style);

		apply(style, &properties, 12000, scores);
	}
}
