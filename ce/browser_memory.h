#ifndef PELINKS_BROWSER_MEMORY_H
#define PELINKS_BROWSER_MEMORY_H

#include <stddef.h>

struct ce_heap_stats {
	size_t used;
	size_t peak;
};

enum ce_render_failure {
	CE_RENDER_OK,
	CE_RENDER_NO_MEMORY,
	CE_RENDER_TOO_TALL,
	CE_RENDER_TOO_WIDE
};

void ce_heap_init(void);
void *ce_heap_alloc(size_t length, int clear);
void *ce_heap_realloc(void *memory, size_t length);
void ce_heap_free(void *memory);
void ce_heap_measure(struct ce_heap_stats *stats);

/* Rendering runs on the window thread and uses one budget at a time. */
int ce_heap_begin_render(void);
int ce_heap_render_failed(void);
enum ce_render_failure ce_heap_end_render(void);
void ce_heap_fail_render(enum ce_render_failure reason);

#define CE_RENDER_MAX_ROWS 2048
#define CE_RENDER_MAX_COLUMNS 1024

#endif
