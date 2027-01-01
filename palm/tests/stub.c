#include "test.h"
#include "../transport.h"
#include "../arm_tls.h"
#include "../local.h"
#include "../download.h"
#include "../pollen.h"

UInt32 stub_heap = 200000, stub_used;
UInt32 stub_ticks, stub_seconds = 3900000000UL;

union header {
	UInt32 size;
	long double align;
};

static void *new_block(UInt32 size)
{
	union header *block;

	if (stub_used + size > stub_heap)
		return NULL;
	block = malloc(sizeof(*block) + size);
	block->size = size;
	stub_used += size;
	memset(block + 1, 0xa5, size);
	return block + 1;
}

void *MemPtrNew(UInt32 size)
{
	return size > 65505 ? NULL : new_block(size);
}

void *MemChunkNew(UInt16 heap, UInt32 size, UInt16 flags)
{
	(void)heap;
	CHECK(flags & memNewChunkFlagNonMovable);
	return size > 65505 && !(flags & 0x1000) ? NULL : new_block(size);
}

Err MemPtrFree(void *memory)
{
	union header *block = (union header *)memory - 1;

	stub_used -= block->size;
	free(block);
	return errNone;
}

/* Only shrinking is safe for a block in use. */
Err MemPtrResize(void *memory, UInt32 size)
{
	union header *block = (union header *)memory - 1;

	CHECK(size <= block->size);
	stub_used -= block->size - size;
	block->size = size;
	return errNone;
}

Err MemHeapFreeBytes(UInt16 heap, UInt32 *free_bytes, UInt32 *largest)
{
	(void)heap;
	*free_bytes = *largest = stub_heap - stub_used;
	return errNone;
}

Err FtrGet(UInt32 creator, UInt16 number, unsigned long *value)
{
	(void)creator;
	(void)number;
	*value = sysMakeROMVersion(5, 0, 0, 0, 0);
	return errNone;
}

static UInt8 preference[65536];
static UInt16 preference_size;
static Int16 preference_version = noPreferenceFound;

Int16 PrefGetAppPreferences(UInt32 creator, UInt16 id, void *data, UInt16 *size, Boolean saved)
{
	(void)creator;
	(void)id;
	(void)saved;
	if (data)
		memcpy(data, preference, *size < preference_size ? *size : preference_size);
	*size = preference_size;
	return preference_version;
}

void PrefSetAppPreferences(UInt32 creator, UInt16 id, Int16 version, const void *data, UInt16 size,
			   Boolean saved)
{
	(void)creator;
	(void)id;
	(void)saved;
	preference_version = size ? version : noPreferenceFound;
	preference_size = size;
	if (size)
		memcpy(preference, data, size);
}

struct stub_record {
	UInt32 size;
	UInt8 data[512];
};

static struct stub_database {
	Boolean exists;
	UInt16 count;
	UInt32 type, creator;
	struct stub_record *records[64];
} database;

LocalID DmFindDatabase(UInt16 card, const Char *name)
{
	(void)card;
	(void)name;
	return database.exists;
}

Err DmCreateDatabase(UInt16 card, const Char *name, UInt32 creator, UInt32 type, Boolean resource)
{
	(void)card;
	(void)name;
	(void)resource;
	database.exists = true;
	database.type = type;
	database.creator = creator;
	return errNone;
}

Err DmDeleteDatabase(UInt16 card, LocalID id)
{
	(void)card;
	(void)id;
	while (database.count)
		DmRemoveRecord(&database, 0);
	database.exists = false;
	return errNone;
}

Err DmDatabaseInfo(UInt16 card, LocalID id, void *name, void *attributes, void *version, void *created,
		   void *modified, void *backup, void *number, void *info, void *sort, UInt32 *type,
		   UInt32 *creator)
{
	(void)card, (void)id, (void)name, (void)attributes, (void)version, (void)created;
	(void)modified, (void)backup, (void)number, (void)info, (void)sort;
	*type = database.type;
	*creator = database.creator;
	return errNone;
}

DmOpenRef DmOpenDatabase(UInt16 card, LocalID id, UInt16 mode)
{
	(void)card;
	(void)id;
	(void)mode;
	return &database;
}

Err DmCloseDatabase(DmOpenRef open)
{
	(void)open;
	return errNone;
}

UInt16 DmNumRecords(DmOpenRef open)
{
	return open->count;
}

MemHandle DmQueryRecord(DmOpenRef open, UInt16 index)
{
	return index < open->count ? open->records[index] : NULL;
}

MemHandle DmNewRecord(DmOpenRef open, UInt16 *index, UInt32 size)
{
	CHECK(*index >= open->count && open->count < 64 && size <= sizeof(open->records[0]->data));
	*index = open->count++;
	open->records[*index] = calloc(1, sizeof(struct stub_record));
	open->records[*index]->size = size;
	return open->records[*index];
}

Err DmReleaseRecord(DmOpenRef open, UInt16 index, Boolean dirty)
{
	(void)dirty;
	return index < open->count ? errNone : 1;
}

Err DmRemoveRecord(DmOpenRef open, UInt16 index)
{
	CHECK(index < open->count);
	free(open->records[index]);
	--open->count;
	memmove(open->records + index, open->records + index + 1,
		(open->count - index) * sizeof(open->records[0]));
	return errNone;
}

Err DmWrite(void *record, UInt32 offset, const void *data, UInt32 size)
{
	memcpy((UInt8 *)record + offset, data, size);
	return errNone;
}

UInt32 MemHandleSize(MemHandle handle)
{
	return handle->size;
}

void *MemHandleLock(MemHandle handle)
{
	return handle->data;
}

void stub_add_record(const void *data, UInt32 size)
{
	UInt16 index = dmMaxRecordIndex;

	DmWrite(DmNewRecord(&database, &index, size)->data, 0, data, size);
}

UInt16 stub_answer, stub_alert;
int stub_alerts;
Char stub_alert_text[2][512];

UInt16 FrmCustomAlert(UInt16 id, const Char *first, const Char *second, const Char *third)
{
	(void)third;
	stub_alert = id;
	++stub_alerts;
	strcpy(stub_alert_text[0], first);
	strcpy(stub_alert_text[1], second);
	return stub_answer;
}

static struct reply {
	const Char *data;
	long length;
	enum stub_end end;
} replies[8];
static int reply_count;
static long position;
static Char looked_up[256];

Char stub_sent[8][70000];
Char stub_hosts[8][256];
int stub_connections;

void stub_reply(const Char *data, long length, enum stub_end end)
{
	replies[reply_count].data = data;
	replies[reply_count].length = length < 0 ? (long)strlen(data) : length;
	replies[reply_count++].end = end;
}

static Boolean abortive;
int stub_aborts;

void stub_reset(void)
{
	reply_count = stub_connections = stub_aborts = 0;
	memset(stub_sent, 0, sizeof(stub_sent));
}

/* Counts closes that let Palm OS free the connection at once. */
void stub_option(int option, const void *value)
{
	const NetSocketLingerType *linger = value;

	if (option == netSocketOptSockLinger)
		abortive = linger->onOff && !linger->time;
}

void stub_close(void)
{
	stub_aborts += abortive;
	abortive = false;
}

NetIPAddr NetLibAddrAToIN(UInt16 ref, const Char *name)
{
	(void)ref;
	strcpy(looked_up, name);
	return 1;
}

Int16 NetLibSocketConnect(UInt16 ref, NetSocketRef socket, void *address, Int16 size, Int32 timeout,
			  Err *error)
{
	(void)ref, (void)socket, (void)address, (void)size, (void)timeout;
	*error = errNone;
	CHECK(stub_connections < reply_count);
	strcpy(stub_hosts[stub_connections++], looked_up);
	position = 0;
	return 0;
}

Int16 NetLibSend(UInt16 ref, NetSocketRef socket, const void *data, UInt16 size, UInt16 flags,
		 void *to, UInt16 to_size, Int32 timeout, Err *error)
{
	(void)ref, (void)socket, (void)flags, (void)to, (void)to_size, (void)timeout;
	*error = errNone;
	CHECK(strlen(stub_sent[stub_connections - 1]) + size < sizeof(stub_sent[0]));
	strncat(stub_sent[stub_connections - 1], data, size);
	return size;
}

Int16 NetLibReceive(UInt16 ref, NetSocketRef socket, void *data, UInt16 size, UInt16 flags,
		    void *from, UInt16 *from_size, Int32 timeout, Err *error)
{
	struct reply *reply = &replies[stub_connections - 1];
	long left = reply->length - position;

	(void)ref, (void)socket, (void)flags, (void)from, (void)from_size, (void)timeout;
	*error = errNone;
	if (!left && reply->end == END_WAIT) {
		*error = netErrTimeout;
		return -1;
	}
	/* An odd size moves the ends of lines around in the reads. */
	if (size > 509)
		size = 509;
	if (left > size)
		left = size;
	memcpy(data, reply->data + position, left);
	position += left;
	return left;
}

UInt32 stub_secure_size;

static void *secure_open(UInt16 netlib, NetSocketRef socket, const Char *host, UInt16 port,
			 const Char **error, Boolean *low_memory)
{
	(void)netlib, (void)socket, (void)port;
	if (stub_heap - stub_used < stub_secure_size) {
		*error = "Not enough memory for TLS.";
		*low_memory = true;
		return NULL;
	}
	strcpy(stub_hosts[stub_connections - 1], host);
	return replies;
}

static Int16 secure_step(void *state)
{
	(void)state;
	return 1;
}

static Int16 secure_read(void *state, void *data, UInt16 size)
{
	Err error;
	Int16 count = NetLibReceive(0, 0, data, size, 0, NULL, NULL, 0, &error);

	(void)state;
	if (count < 0)
		return PALM_IO_PENDING;
	return !count && replies[stub_connections - 1].end == END_CUT ? PALM_IO_TRUNCATED : count;
}

static Int16 secure_write(void *state, const void *data, UInt16 size)
{
	Err error;

	(void)state;
	return NetLibSend(0, 0, data, size, 0, NULL, 0, 0, &error);
}

static const Char *secure_error(void *state)
{
	(void)state;
	return "The TLS connection ended early.";
}

static void secure_close(void *state)
{
	(void)state;
}

const struct palm_secure_ops palm_arm_ops = {
	secure_open, secure_step, secure_read, secure_write, secure_error, secure_close
};
const struct palm_secure_ops palm_arm_gemini_ops = {
	secure_open, secure_step, secure_read, secure_write, secure_error, secure_close
};
const struct palm_secure_ops palm_pollen_ops = {
	secure_open, secure_step, secure_read, secure_write, secure_error, secure_close
};

UInt16 stub_pollen_port = PALM_POLLEN_PORT;

UInt16 palm_pollen_port(void)
{
	return stub_pollen_port;
}

Boolean palm_local_available(void)
{
	return false;
}

Boolean palm_local_resolve(const Char *base, const Char *reference, Char output[PALM_URL_CAPACITY])
{
	(void)base;
	strcpy(output, reference);
	return true;
}

Boolean palm_local_read(const Char *url, enum palm_http_asset asset, Char **body, UInt16 *length,
			Boolean *html, const Char **error)
{
	(void)url, (void)asset, (void)body, (void)length, (void)html;
	*error = "No card.";
	return false;
}

static int download_open;

struct palm_download *palm_download_open(const Char *path, const Char **error)
{
	(void)path, (void)error;
	++download_open;
	return (struct palm_download *)&download_open;
}

Boolean palm_download_write(struct palm_download *download, const void *data, UInt16 length,
			    const Char **error)
{
	(void)download, (void)data, (void)length, (void)error;
	return true;
}

Boolean palm_download_finish(struct palm_download *download, const Char **error)
{
	(void)download, (void)error;
	return true;
}

void palm_download_close(struct palm_download *download)
{
	(void)download;
	--download_open;
}
