#ifndef PELINKS_CE_TEST_H
#define PELINKS_CE_TEST_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
		exit(1); \
	} \
} while (0)

#define PASSED() (printf("%s passed\n", __FILE__), 0)

#endif
