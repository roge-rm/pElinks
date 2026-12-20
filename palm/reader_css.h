#ifndef PELINKS_PALM_READER_CSS_H
#define PELINKS_PALM_READER_CSS_H

struct palm_slice {
	const char *start;
	unsigned int length;
};

enum palm_css_display {
	PALM_CSS_DEFAULT, PALM_CSS_INLINE, PALM_CSS_BLOCK, PALM_CSS_NONE
};

struct palm_css_style {
	unsigned char display;
	unsigned char bold;
	unsigned char preserve_space;
};

struct palm_css;

struct palm_css *palm_css_create(void);
void palm_css_free(struct palm_css *css);
void palm_css_parse(struct palm_css *css, struct palm_slice source);
void palm_css_apply(const struct palm_css *css, struct palm_slice tag,
		    struct palm_slice id, struct palm_slice classes,
		    struct palm_slice inline_style, struct palm_css_style *style);

#endif
