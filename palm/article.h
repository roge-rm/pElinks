#ifndef PELINKS_ARTICLE_H
#define PELINKS_ARTICLE_H

#include <PalmOS.h>

struct article;
struct article *article_open(Boolean gzip, const Char **error);
Boolean article_write(struct article *a, const Char *data, UInt16 length, const Char **error);
Boolean article_finish(struct article *a, const Char **error);
UInt16 article_count(const struct article *a);
Char *article_read(struct article *a, UInt16 part, UInt16 *length);
void article_close(struct article *a);

#endif
