#include "arm_tls.h"
#include "arm/bridge.h"
#include "gemini.h"

#define ARM_CHUNK_LARGE 0x1000
#define ARM_CPU_MASK 0x00F00000UL
#define PALM_EPOCH 2082844800UL
#define TLS_HEAP_LIMIT (128UL * 1024)

typedef UInt32 NativeFn(const void *emulator, void *data, void *call68k);
UInt32 PceNativeCall(NativeFn *fn, void *data) SYS_TRAP(0xA45A);

struct arm_tls {
	MemPtr image;
	UInt32 image_size;
	NativeFn *entry;
	DmOpenRef roots;
	const Char *error;
	Boolean *low_memory;
	Boolean no_room;
	UInt32 heap_used;
	UInt16 netlib;
	NetSocketRef socket;
	UInt16 port;
	Boolean gemini;
	Char host[netDNSMaxDomainName + 1];
};

struct allocation {
	MemPtr raw;
	UInt32 size;
};

/* The 68k callback runs only inside a native call. */
static struct arm_tls *active;

Boolean palm_arm_tls_supported(void)
{
	UInt32 rom = 0, cpu = 0;

	FtrGet(sysFtrCreator, sysFtrNumROMVersion, &rom);
	if (rom < sysMakeROMVersion(5, 0, 0, sysROMStageRelease, 0))
		return false;
	FtrGet(sysFtrCreator, sysFtrNumProcessorID, &cpu);
	return (cpu & ARM_CPU_MASK) != 0;
}

static UInt32 be32(const UInt8 *bytes)
{
	return ((UInt32)bytes[0] << 24) | ((UInt32)bytes[1] << 16) |
	       ((UInt32)bytes[2] << 8) | bytes[3];
}

static UInt32 copy_resource(DmResType type, UInt16 id, UInt8 *data, UInt32 room)
{
	MemHandle handle = DmGetResource(type, id);
	UInt32 size;
	MemPtr bytes;

	if (!handle)
		return 0;
	size = MemHandleSize(handle);
	if (size <= room && (bytes = MemHandleLock(handle)) != NULL) {
		MemMove(data, bytes, size);
		MemHandleUnlock(handle);
	} else {
		size = 0;
	}
	DmReleaseResource(handle);
	return size;
}

static Boolean relocate(UInt8 *image, UInt32 size, UInt32 pieces, UInt32 expected)
{
	UInt32 piece;

	for (piece = 1; piece <= pieces; ++piece) {
		MemHandle handle = DmGetResource('armr', piece);
		const UInt8 *data;
		UInt32 bytes, i;

		if (!handle)
			return false;
		bytes = MemHandleSize(handle);
		data = MemHandleLock(handle);
		if (!data || (bytes & 3)) {
			if (data)
				MemHandleUnlock(handle);
			DmReleaseResource(handle);
			return false;
		}
		for (i = 0; i < bytes; i += 4) {
			UInt32 offset = be32(data + i);
			UInt8 *word;
			UInt32 address;

			if (offset > size - 4 || !expected)
				break;
			word = image + offset;
			address = (UInt32)word[0] | ((UInt32)word[1] << 8) |
				  ((UInt32)word[2] << 16) | ((UInt32)word[3] << 24);
			address += (UInt32)image;
			word[0] = (UInt8)address;
			word[1] = (UInt8)(address >> 8);
			word[2] = (UInt8)(address >> 16);
			word[3] = (UInt8)(address >> 24);
			--expected;
		}
		MemHandleUnlock(handle);
		DmReleaseResource(handle);
		if (i != bytes)
			return false;
	}
	return !expected;
}

static Boolean flush_image(UInt8 *image, UInt32 size)
{
	MemHandle handle = DmGetResource('armf', 0);
	MemPtr code;
	UInt32 range[2];
	Boolean valid;

	if (!handle)
		return false;
	code = MemHandleLock(handle);
	valid = code && !((UInt32)code & 3);
	if (valid) {
		range[0] = (UInt32)image;
		range[1] = size;
		PceNativeCall((NativeFn *)code, range);
	}
	if (code)
		MemHandleUnlock(handle);
	DmReleaseResource(handle);
	return valid;
}

static const Char *load_image(struct arm_tls *state)
{
	static const Char corrupt[] = "Could not load the Palm OS 5 TLS module.";
	UInt8 header[28];
	UInt8 *image;
	UInt32 image_size, bss, entry, pieces, id, offset = 0;

	if (copy_resource('armh', 0, header, sizeof(header)) != sizeof(header) ||
	    be32(header) != ARM_IMAGE_MAGIC)
		return corrupt;
	image_size = be32(header + 4);
	bss = be32(header + 8);
	entry = be32(header + 12);
	pieces = be32(header + 16);
	if (image_size < 4 || image_size > 1024UL * 1024 || bss > 128UL * 1024 ||
	    entry >= image_size || !pieces || pieces > 65535 || be32(header + 24) > 65535)
		return corrupt;

	/* The owner is 0 on Palm OS 5. The request frees this on every exit. */
	state->image_size = image_size + bss + 7;
	state->image = MemChunkNew(0, state->image_size,
				   memNewChunkFlagNonMovable | ARM_CHUNK_LARGE);
	if (!state->image) {
		*state->low_memory = true;
		return "Not enough memory for TLS.";
	}
	image = (UInt8 *)(((UInt32)state->image + 7) & ~7UL);
	for (id = 1; id <= pieces; ++id) {
		UInt32 bytes = copy_resource('armc', id, image + offset, image_size - offset);

		if (!bytes)
			return corrupt;
		offset += bytes;
	}
	if (offset != image_size ||
	    !relocate(image, image_size, be32(header + 24), be32(header + 20)))
		return corrupt;
	MemSet(image + image_size, bss, 0);
	if (!flush_image(image, image_size))
		return corrupt;
	state->entry = (NativeFn *)(image + entry);
	return NULL;
}

static DmOpenRef open_database(const Char *name, UInt32 type, UInt16 mode)
{
	LocalID id = DmFindDatabase(0, name);
	UInt32 creator = 0, found_type = 0;

	if (!id || DmDatabaseInfo(0, id, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
				  NULL, NULL, &found_type, &creator) != errNone ||
	    found_type != type || creator != 'pEln')
		return NULL;
	return DmOpenDatabase(0, id, mode);
}

static Boolean open_roots(struct arm_tls *state)
{
	MemHandle handle;
	const Char *magic;
	Boolean valid;

	state->roots = open_database("pElinks CA Roots", 'plCA', dmModeReadOnly);
	if (!state->roots || DmNumRecords(state->roots) < 2)
		return false;
	handle = DmQueryRecord(state->roots, 0);
	if (!handle || MemHandleSize(handle) != sizeof(ARM_CA_MAGIC) - 1)
		return false;
	magic = MemHandleLock(handle);
	if (!magic)
		return false;
	valid = MemCmp(magic, ARM_CA_MAGIC, sizeof(ARM_CA_MAGIC) - 1) == 0;
	MemHandleUnlock(handle);
	return valid;
}

static Int32 find_root(DmOpenRef roots, const UInt8 *key, UInt16 index)
{
	UInt16 count = DmNumRecords(roots);

	for (; index < count; ++index) {
		MemHandle handle = DmQueryRecord(roots, index);
		const UInt8 *record;
		UInt32 size;

		if (!handle)
			return ARM_BAD_CA_BUNDLE;
		size = MemHandleSize(handle);
		if (size <= ARM_CA_KEY_SIZE || size > ARM_CA_KEY_SIZE + ARM_CA_MAX_SIZE)
			return ARM_BAD_CA_BUNDLE;
		record = MemHandleLock(handle);
		if (!record)
			return ARM_BAD_CA_BUNDLE;
		if (!MemCmp(record, key, ARM_CA_KEY_SIZE)) {
			MemHandleUnlock(handle);
			return index;
		}
		MemHandleUnlock(handle);
	}
	return 0;
}

static Int32 read_root(DmOpenRef roots, UInt16 index, UInt8 *output)
{
	MemHandle handle = DmQueryRecord(roots, index);
	const UInt8 *record;
	UInt32 size;

	if (!handle)
		return ARM_BAD_CA_BUNDLE;
	size = MemHandleSize(handle);
	if (size <= ARM_CA_KEY_SIZE || size > ARM_CA_KEY_SIZE + ARM_CA_MAX_SIZE)
		return ARM_BAD_CA_BUNDLE;
	size -= ARM_CA_KEY_SIZE;
	if (output) {
		record = MemHandleLock(handle);
		if (!record)
			return ARM_BAD_CA_BUNDLE;
		MemMove(output, record + ARM_CA_KEY_SIZE, size);
		MemHandleUnlock(handle);
	}
	return size;
}

static Int32 seed_record(Boolean save, UInt8 *seed)
{
	DmOpenRef db;
	MemHandle handle;
	UInt8 *record;
	UInt16 index;
	Int32 status = save ? ARM_SEED_SAVE_FAILED : ARM_BAD_SEED;
	UInt8 different = 0;

	db = open_database("pElinks TLS Seed", 'plSD', save ? dmModeReadWrite : dmModeReadOnly);
	if (!db)
		return status;
	if (DmNumRecords(db) != 1)
		goto done;
	handle = save ? DmGetRecord(db, 0) : DmQueryRecord(db, 0);
	if (!handle)
		goto done;
	if (MemHandleSize(handle) == ARM_SEED_SIZE && (record = MemHandleLock(handle)) != NULL) {
		if (save) {
			if (DmWrite(record, 0, seed, ARM_SEED_SIZE) == errNone)
				status = ARM_READY;
		} else {
			for (index = 1; index < ARM_SEED_SIZE; ++index)
				different |= record[index] ^ record[0];
			if (different) {
				MemMove(seed, record, ARM_SEED_SIZE);
				status = ARM_READY;
			}
		}
		MemHandleUnlock(handle);
	}
	if (save && DmReleaseRecord(db, 0, status == ARM_READY) != errNone)
		status = ARM_SEED_SAVE_FAILED;
done:
	if (DmCloseDatabase(db) != errNone)
		status = save ? ARM_SEED_SAVE_FAILED : ARM_BAD_SEED;
	return status;
}

static Int32 device_details(UInt8 *output)
{
	UInt32 clock[2];
	UInt8 *serial = NULL;
	UInt16 size = 0;

	clock[0] = TimGetSeconds();
	clock[1] = TimGetTicks();
	MemMove(output, clock, sizeof(clock));
	if (SysGetROMToken(0, sysROMTokenSnum, &serial, &size) == errNone && serial) {
		if (size > ARM_DEVICE_SIZE - sizeof(clock))
			size = ARM_DEVICE_SIZE - sizeof(clock);
		MemMove(output + sizeof(clock), serial, size);
	}
	return ARM_READY;
}

static Int32 socket_io(struct arm_tls *state, Boolean sending, void *buffer, UInt32 size)
{
	Int32 slice = SysTicksPerSecond() / 10;
	Err error = errNone;
	Int16 result;

	if (!slice)
		slice = 1;
	if (!size || size > 32767)
		return ARM_FAILED;
	if (sending)
		result = NetLibSend(state->netlib, state->socket, buffer, size, 0, NULL, 0, slice, &error);
	else
		result = NetLibReceive(state->netlib, state->socket, buffer, size, 0, NULL, NULL, slice, &error);
	if (result >= 0)
		return result;
	if (!sending && error == netErrSocketInputShutdown)
		return 0;
	return error == netErrWouldBlock || error == netErrTimeout ? ARM_AGAIN : ARM_FAILED;
}

static UInt32 allocate(struct arm_tls *state, UInt32 size)
{
	MemPtr raw;
	struct allocation *header;
	UInt8 *buffer;

	if (size + sizeof(*header) + 7 < size ||
	    size + sizeof(*header) + 7 > TLS_HEAP_LIMIT - state->heap_used)
		return 0;
	raw = MemPtrNew(size + sizeof(*header) + 7);
	if (!raw) {
		state->no_room = true;
		return 0;
	}
	buffer = (UInt8 *)(((UInt32)raw + sizeof(*header) + 7) & ~7UL);
	header = (struct allocation *)buffer - 1;
	header->raw = raw;
	header->size = size + sizeof(*header) + 7;
	state->heap_used += header->size;
	MemSet(buffer, size, 0);
	return (UInt32)buffer;
}

static UInt32 native_callback(UInt32 operation, UInt32 first, UInt32 second)
{
	switch (operation) {
	case ARM_SEND:
	case ARM_RECEIVE:
		return socket_io(active, operation == ARM_SEND, (void *)first, second);
	case ARM_TIME: {
		Int32 offset = (Int32)PrefGetPreference(prefTimeZone) +
			       (Int32)PrefGetPreference(prefDaylightSavingAdjustment);
		UInt32 time = TimGetSeconds();

		return time < PALM_EPOCH + 86400UL ? 0 : time - PALM_EPOCH - offset * 60;
	}
	case ARM_ALLOC:
		return allocate(active, first);
	case ARM_FREE: {
		struct allocation *header = (struct allocation *)first - 1;
		MemPtr raw = header->raw;
		UInt32 size = header->size;

		active->heap_used -= size;
		MemSet(raw, size, 0);
		MemPtrFree(raw);
		return 0;
	}
	case ARM_CA_FIND:
		return find_root(active->roots, (const UInt8 *)first, second);
	case ARM_CA_READ:
		return read_root(active->roots, first, (UInt8 *)second);
	case ARM_SEED_READ:
	case ARM_SEED_SAVE:
		return seed_record(operation == ARM_SEED_SAVE, (UInt8 *)first);
	case ARM_DEVICE:
		return device_details((UInt8 *)first);
	}
	return ARM_FAILED;
}

static Int32 native_call(struct arm_tls *state, UInt32 op, const void *data, UInt16 len)
{
	UInt32 args[4];
	Int32 result;

	args[0] = op;
	args[1] = (UInt32)data;
	args[2] = len;
	args[3] = (UInt32)native_callback;
	active = state;
	result = (Int32)PceNativeCall(state->entry, args);
	active = NULL;
	return result;
}

static const Char *explain(Int32 status)
{
	switch (status) {
	case ARM_BAD_SEED:
		return "Install a private pElinks TLS seed.";
	case ARM_SEED_SAVE_FAILED:
		return "Could not update the TLS seed.";
	case ARM_BAD_CLOCK:
		return "Set the Palm date, time and time zone.";
	case ARM_BAD_CA_BUNDLE:
		return "Install the pElinks CA roots.";
	case ARM_NO_MEMORY:
		return "Not enough memory for TLS.";
	case ARM_BAD_HOSTNAME:
		return "The certificate does not match the host.";
	case ARM_BAD_CERT_DATE:
		return "Check the Palm clock and certificate dates.";
	case ARM_BAD_CHAIN:
		return "The certificate is not trusted.";
	case ARM_TRUNCATED:
		return "The TLS connection ended early.";
	default:
		return "Could not establish or use the TLS connection.";
	}
}

static const Char *failure(struct arm_tls *state, Int32 status)
{
	/* Mbed TLS doesn't always say that memory was the cause. */
	if (state->no_room && (status == ARM_NO_MEMORY || status == ARM_FAILED))
		*state->low_memory = true;
	return explain(status);
}

static void close_tls(void *data)
{
	struct arm_tls *state = data;

	if (state->entry)
		native_call(state, ARM_CLOSE, NULL, 0);
	if (state->image) {
		MemSet(state->image, state->image_size, 0);
		MemPtrFree(state->image);
	}
	if (state->roots)
		DmCloseDatabase(state->roots);
	MemPtrFree(state);
}

static void *open_connection(UInt16 netlib, NetSocketRef socket, const Char *host, UInt16 port,
			     Boolean gemini, const Char **error, Boolean *low_memory)
{
	struct arm_tls *state;
	Int32 result;

	if (!palm_arm_tls_supported()) {
		*error = "On-device TLS needs an ARM Palm.";
		return NULL;
	}
	if (StrLen(host) > netDNSMaxDomainName) {
		*error = "The address is too long.";
		return NULL;
	}
	state = MemPtrNew(sizeof(*state));
	if (!state) {
		*error = "Not enough memory for TLS.";
		*low_memory = true;
		return NULL;
	}
	MemSet(state, sizeof(*state), 0);
	state->netlib = netlib;
	state->socket = socket;
	state->port = port;
	state->gemini = gemini;
	state->low_memory = low_memory;
	StrCopy(state->host, host);
	if (!gemini && !open_roots(state))
		*error = explain(ARM_BAD_CA_BUNDLE);
	else
		*error = load_image(state);
	if (!*error) {
		result = native_call(state, gemini ? ARM_OPEN_GEMINI : ARM_OPEN, host, 0);
		if (result == ARM_READY)
			return state;
		*error = failure(state, result);
	}
	close_tls(state);
	return NULL;
}

static void *open_tls(UInt16 netlib, NetSocketRef socket, const Char *host, UInt16 port,
		      const Char **error, Boolean *low_memory)
{
	return open_connection(netlib, socket, host, port, false, error, low_memory);
}

static void *open_gemini(UInt16 netlib, NetSocketRef socket, const Char *host, UInt16 port,
			 const Char **error, Boolean *low_memory)
{
	return open_connection(netlib, socket, host, port, true, error, low_memory);
}

static Int16 step_tls(void *data)
{
	struct arm_tls *state = data;
	Int32 result = native_call(state, ARM_HANDSHAKE, NULL, 0);

	if (result == ARM_AGAIN)
		return 0;
	if (result == ARM_READY) {
		UInt8 fingerprint[ARM_FINGERPRINT_SIZE + ARM_EXPIRY_SIZE];

		if (!state->gemini)
			return 1;
		result = native_call(state, ARM_GEMINI_FINGERPRINT, fingerprint, sizeof(fingerprint));
		if (result == ARM_READY) {
			state->error = palm_gemini_authenticate(state->host, state->port, fingerprint);
			return state->error ? -1 : 1;
		}
	}
	state->error = failure(state, result);
	return -1;
}

static Int16 tls_io(struct arm_tls *state, Boolean sending, const void *buffer, UInt16 len)
{
	Int32 result = native_call(state, sending ? ARM_WRITE : ARM_READ, buffer, len);

	if (result >= 0 || result == ARM_AGAIN)
		return result;
	state->error = failure(state, result);
	return result == ARM_TRUNCATED ? PALM_IO_TRUNCATED : PALM_IO_ERROR;
}

static Int16 read_tls(void *data, void *buffer, UInt16 len)
{
	return tls_io(data, false, buffer, len);
}

static Int16 write_tls(void *data, const void *buffer, UInt16 len)
{
	return tls_io(data, true, buffer, len);
}

static const Char *error_tls(void *data)
{
	struct arm_tls *state = data;

	return state->error;
}

const struct palm_secure_ops palm_arm_ops = {
	open_tls, step_tls, read_tls, write_tls, error_tls, close_tls
};

const struct palm_secure_ops palm_arm_gemini_ops = {
	open_gemini, step_tls, read_tls, write_tls, error_tls, close_tls
};
