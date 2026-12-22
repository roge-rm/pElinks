#ifndef PELINKS_PALM_BLOCK_H
#define PELINKS_PALM_BLOCK_H

#include <PalmOS.h>

#define PALM_BLOCK_SMALL 65000UL
#define PALM_BLOCK_LARGE 0x1000

/*
 * MemPtrNew has no blocks over 64 KB. A large one has no owner, so Palm OS doesn't free it
 * when the app ends. The caller frees either kind with MemPtrFree.
 */
static MemPtr block_new(UInt32 size)
{
	return size <= PALM_BLOCK_SMALL ? MemPtrNew(size) :
	       MemChunkNew(0, size, memNewChunkFlagNonMovable | PALM_BLOCK_LARGE);
}

#endif
