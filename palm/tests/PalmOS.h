#ifndef PELINKS_TEST_PALMOS_H
#define PELINKS_TEST_PALMOS_H

/* The few Palm OS types and calls the network code uses, for tests on the build host. */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef char Char;
typedef uint8_t UInt8;
typedef int8_t Int8;
typedef uint16_t UInt16;
typedef int16_t Int16;
typedef uint32_t UInt32;
typedef int32_t Int32;
typedef UInt8 Boolean;
typedef UInt16 Err;
typedef void *MemPtr;
typedef struct stub_record *MemHandle;
typedef UInt32 LocalID;
typedef struct stub_database *DmOpenRef;

#define true 1
#define false 0
#define errNone 0

/* Memory: a small heap whose free space the tests can check and set. */
extern UInt32 stub_heap, stub_used;
void *MemPtrNew(UInt32 size);
#define memNewChunkFlagNonMovable 0x0200
void *MemChunkNew(UInt16 heap, UInt32 size, UInt16 flags);
Err MemPtrFree(void *memory);
Err MemPtrResize(void *memory, UInt32 size);
#define MemPtrHeapID(memory) ((void)(memory), 0)
Err MemHeapFreeBytes(UInt16 heap, UInt32 *free_bytes, UInt32 *largest);
#define MemMove(to, from, size) memmove(to, from, size)
#define MemSet(memory, size, value) memset(memory, value, size)
#define MemCmp memcmp
/* Palm libc and Palm OS share a heap, so either can free the other's blocks. */
#ifdef TEST_PALM_LIBC
#define free(memory) MemPtrFree(memory)
#endif
UInt32 MemHandleSize(MemHandle handle);
void *MemHandleLock(MemHandle handle);
#define MemHandleUnlock(handle) ((void)(handle))

#define StrLen(text) ((UInt16)strlen(text))
#define StrCopy strcpy
#define StrCat strcat
#define StrCompare strcmp
#define StrNCompare strncmp
#define StrNCaselessCompare strncasecmp
#define StrStr strstr
#define StrPrintF sprintf

/* The app never relies on StrChr finding the terminator. */
static inline Char *StrChr(const Char *text, int letter)
{
	return letter ? strchr(text, letter) : NULL;
}

extern UInt32 stub_ticks, stub_seconds;
#define TimGetTicks() stub_ticks
#define TimGetSeconds() stub_seconds
#define SysTicksPerSecond() 100

#define sysFtrCreator 0
#define sysFtrNumROMVersion 1
#define sysROMStageDevelopment 0
#define sysMakeROMVersion(major, minor, fix, stage, build) ((UInt32)(major) << 24 | (UInt32)(minor) << 20)
Err FtrGet(UInt32 creator, UInt16 number, unsigned long *value);
#define prefTimeZone 0
#define prefDaylightSavingAdjustment 1
#define PrefGetPreference(choice) 0
#define noPreferenceFound (-1)
Int16 PrefGetAppPreferences(UInt32 creator, UInt16 id, void *data, UInt16 *size, Boolean saved);
void PrefSetAppPreferences(UInt32 creator, UInt16 id, Int16 version, const void *data, UInt16 size,
			   Boolean saved);

#define dmMaxRecordIndex 0xffff
#define dmModeReadWrite 3
LocalID DmFindDatabase(UInt16 card, const Char *name);
Err DmCreateDatabase(UInt16 card, const Char *name, UInt32 creator, UInt32 type, Boolean resource);
Err DmDeleteDatabase(UInt16 card, LocalID id);
Err DmDatabaseInfo(UInt16 card, LocalID id, void *name, void *attributes, void *version, void *created,
		   void *modified, void *backup, void *number, void *info, void *sort, UInt32 *type,
		   UInt32 *creator);
DmOpenRef DmOpenDatabase(UInt16 card, LocalID id, UInt16 mode);
Err DmCloseDatabase(DmOpenRef database);
UInt16 DmNumRecords(DmOpenRef database);
MemHandle DmQueryRecord(DmOpenRef database, UInt16 index);
MemHandle DmNewRecord(DmOpenRef database, UInt16 *index, UInt32 size);
Err DmReleaseRecord(DmOpenRef database, UInt16 index, Boolean dirty);
Err DmRemoveRecord(DmOpenRef database, UInt16 index);
Err DmWrite(void *record, UInt32 offset, const void *data, UInt32 size);

UInt16 FrmCustomAlert(UInt16 id, const Char *first, const Char *second, const Char *third);

#endif
