#ifndef PELINKS_STDLIB_EXTRA_H
#define PELINKS_STDLIB_EXTRA_H
#include <stddef.h>

void *calloc(size_t count, size_t bytes);
void *realloc(void *memory, size_t bytes);
long atol(const char *text);
void *bsearch(const void *key, const void *base, size_t count, size_t size,
	      int (*compare)(const void *, const void *));
void qsort(void *base, size_t count, size_t size,
	   int (*compare)(const void *, const void *));
size_t strcspn(const char *text, const char *reject);
char *basename(char *path);
#endif
