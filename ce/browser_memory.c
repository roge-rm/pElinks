#include <windows.h>

#include "browser_memory.h"

#define HEAP_LIMIT (3UL * 1024 * 1024)
#define RENDER_LIMIT (1024UL * 1024)
#define SYSTEM_RESERVE (384UL * 1024)

union allocation {
	double alignment;
	size_t length;
};

static HANDLE heap;
static CRITICAL_SECTION heap_lock;
static struct ce_heap_stats heap_stats;
static size_t active_limit = HEAP_LIMIT;
static enum ce_render_failure render_failure;

void ce_heap_init(void)
{
	heap = GetProcessHeap();
	InitializeCriticalSection(&heap_lock);
}

static int can_grow(size_t extra)
{
	return heap_stats.used <= active_limit &&
		extra <= active_limit - heap_stats.used;
}

static void add_usage(size_t length)
{
	heap_stats.used += length;
	if (heap_stats.peak < heap_stats.used)
		heap_stats.peak = heap_stats.used;
}

void *ce_heap_alloc(size_t length, int clear)
{
	union allocation *block = NULL;

	if (!length)
		return NULL;
	EnterCriticalSection(&heap_lock);
	if (length <= HEAP_LIMIT - sizeof(*block)) {
		length += sizeof(*block);
		if (can_grow(length))
			block = HeapAlloc(heap, clear ? HEAP_ZERO_MEMORY : 0, length);
	}
	if (block) {
		block->length = length;
		add_usage(length);
	} else {
		render_failure = CE_RENDER_NO_MEMORY;
	}
	LeaveCriticalSection(&heap_lock);
	return block ? block + 1 : NULL;
}

void ce_heap_free(void *memory)
{
	union allocation *block;
	size_t length;

	if (!memory)
		return;
	block = (union allocation *)memory - 1;
	length = block->length;
	EnterCriticalSection(&heap_lock);
	if (HeapFree(heap, 0, block))
		heap_stats.used -= length;
	LeaveCriticalSection(&heap_lock);
}

void *ce_heap_realloc(void *memory, size_t length)
{
	union allocation *block;
	union allocation *replacement = NULL;
	size_t old_length;

	if (!length) {
		ce_heap_free(memory);
		return NULL;
	}
	if (!memory)
		return ce_heap_alloc(length, 0);
	block = (union allocation *)memory - 1;
	old_length = block->length;
	EnterCriticalSection(&heap_lock);
	if (length <= HEAP_LIMIT - sizeof(*block)) {
		length += sizeof(*block);
		if (length <= old_length || can_grow(length - old_length))
			replacement = HeapReAlloc(heap, 0, block, length);
	}
	if (replacement) {
		replacement->length = length;
		heap_stats.used -= old_length;
		add_usage(length);
	} else {
		render_failure = CE_RENDER_NO_MEMORY;
	}
	LeaveCriticalSection(&heap_lock);
	return replacement ? replacement + 1 : NULL;
}

void ce_heap_measure(struct ce_heap_stats *stats)
{
	EnterCriticalSection(&heap_lock);
	*stats = heap_stats;
	LeaveCriticalSection(&heap_lock);
}

int ce_heap_begin_render(void)
{
	MEMORYSTATUS memory;
	size_t budget = RENDER_LIMIT;

	memory.dwLength = sizeof(memory);
	GlobalMemoryStatus(&memory);
	if (memory.dwAvailPhys <= SYSTEM_RESERVE)
		return 0;
	if (memory.dwAvailPhys - SYSTEM_RESERVE < budget)
		budget = memory.dwAvailPhys - SYSTEM_RESERVE;

	EnterCriticalSection(&heap_lock);
	if (budget > HEAP_LIMIT - heap_stats.used)
		budget = HEAP_LIMIT - heap_stats.used;
	active_limit = heap_stats.used + budget;
	render_failure = CE_RENDER_OK;
	LeaveCriticalSection(&heap_lock);
	return budget != 0;
}

enum ce_render_failure ce_heap_end_render(void)
{
	enum ce_render_failure failure;

	EnterCriticalSection(&heap_lock);
	active_limit = HEAP_LIMIT;
	failure = render_failure;
	LeaveCriticalSection(&heap_lock);
	return failure;
}

int ce_heap_render_failed(void)
{
	/* Rendering and allocation run on the window thread. DNS workers only free. */
	return render_failure != CE_RENDER_OK;
}

void ce_heap_fail_render(enum ce_render_failure reason)
{
	EnterCriticalSection(&heap_lock);
	render_failure = reason;
	LeaveCriticalSection(&heap_lock);
}
