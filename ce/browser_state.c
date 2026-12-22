#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "compat/stdlib_extra.h"
#include "browser_state.h"

static const WCHAR directory[] = L"\\My Documents\\pElinks";
static const WCHAR *const names[][2] = {
	{L"\\My Documents\\pElinks\\settings.0", L"\\My Documents\\pElinks\\settings.1"},
	{L"\\My Documents\\pElinks\\history.0", L"\\My Documents\\pElinks\\history.1"},
	{L"\\My Documents\\pElinks\\cookies.0", L"\\My Documents\\pElinks\\cookies.1"},
	{L"\\My Documents\\pElinks\\gemini.0", L"\\My Documents\\pElinks\\gemini.1"},
#ifdef PELINKS_WINDOWS_MOBILE
	{L"\\My Documents\\pElinks\\toolbar.0", L"\\My Documents\\pElinks\\toolbar.1"}
#endif
};

struct state_header {
	DWORD magic;
	DWORD sequence;
	DWORD checksum;
};

#define STATE_MAGIC 0x31534550UL
#define CHECKSUM_START 2166136261UL

static DWORD add_checksum(DWORD hash, const void *data, size_t size)
{
	const unsigned char *bytes = data;

	while (size--) {
		hash ^= *bytes++;
		hash *= 16777619UL;
	}
	return hash;
}

/* Checks a slot and leaves the file at the start of its data. */
static HANDLE open_slot(enum ce_state_file kind, int slot, struct state_header *header, DWORD *size)
{
	unsigned char block[256];
	DWORD count, left, hash;
	HANDLE file = CreateFile(names[kind][slot], GENERIC_READ, FILE_SHARE_READ, NULL,
				 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

	if (file == INVALID_HANDLE_VALUE)
		return file;
	left = GetFileSize(file, NULL);
	if (left == 0xffffffffUL || left < sizeof(*header) ||
	    !ReadFile(file, header, sizeof(*header), &count, NULL) ||
	    count != sizeof(*header) || header->magic != STATE_MAGIC + kind)
		goto failed;
	left -= sizeof(*header);
	*size = left;
	hash = CHECKSUM_START ^ header->sequence;
	while (left) {
		DWORD wanted = left < sizeof(block) ? left : sizeof(block);

		if (!ReadFile(file, block, wanted, &count, NULL) || count != wanted)
			goto failed;
		hash = add_checksum(hash, block, count);
		left -= count;
	}
	if (hash == header->checksum &&
	    SetFilePointer(file, sizeof(*header), NULL, FILE_BEGIN) == sizeof(*header))
		return file;

failed:
	CloseHandle(file);
	return INVALID_HANDLE_VALUE;
}

static int slot_exists(enum ce_state_file kind, int slot)
{
	DWORD error;

	if (GetFileAttributes(names[kind][slot]) != 0xffffffffUL)
		return 1;
	error = GetLastError();
	return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

struct slots {
	int good[2];
	int damaged;
	int latest;
	DWORD sequence;
	DWORD size;
};

/* A nonzero size skips slots that hold a different amount of data. */
static void inspect(enum ce_state_file kind, size_t wanted, struct slots *slots)
{
	struct state_header header;
	DWORD size;
	int slot;

	slots->damaged = 0;
	slots->latest = -1;
	slots->sequence = slots->size = 0;
	for (slot = 0; slot < 2; ++slot) {
		HANDLE file = open_slot(kind, slot, &header, &size);

		slots->good[slot] = file != INVALID_HANDLE_VALUE;
		if (file != INVALID_HANDLE_VALUE)
			CloseHandle(file);
		if (slots->good[slot] && wanted && size != wanted)
			slots->good[slot] = 0;
		if (!slots->good[slot]) {
			slots->damaged |= slot_exists(kind, slot);
		} else if (slots->latest < 0 || (LONG)(header.sequence - slots->sequence) > 0) {
			slots->latest = slot;
			slots->sequence = header.sequence;
			slots->size = size;
		}
	}
}

static int read_slot(enum ce_state_file kind, int slot, void *data, DWORD size)
{
	struct state_header header;
	DWORD stored, count;
	int success;
	HANDLE file = open_slot(kind, slot, &header, &stored);

	if (file == INVALID_HANDLE_VALUE)
		return 0;
	success = stored == size && ReadFile(file, data, size, &count, NULL) && count == size;
	CloseHandle(file);
	return success;
}

int ce_state_read(enum ce_state_file kind, void *data, size_t size)
{
	struct slots slots;
	void *copy;
	int success;

	inspect(kind, size, &slots);
	/* An unreadable trust slot may contain a newer pin. */
	if (slots.latest < 0 || (kind == CE_STATE_GEMINI && slots.damaged))
		return 0;
	copy = malloc(size);
	if (!copy)
		return 0;
	success = read_slot(kind, slots.latest, copy, size);
	if (success)
		memcpy(data, copy, size);
	free(copy);
	return success;
}

void *ce_state_load(enum ce_state_file kind, size_t limit, size_t *size)
{
	struct slots slots;
	void *data;

	inspect(kind, 0, &slots);
	if (slots.latest < 0 || !slots.size || slots.size > limit)
		return NULL;
	data = malloc(slots.size);
	if (data && !read_slot(kind, slots.latest, data, slots.size)) {
		free(data);
		data = NULL;
	}
	*size = slots.size;
	return data;
}

int ce_state_exists(enum ce_state_file kind)
{
	return slot_exists(kind, 0) || slot_exists(kind, 1);
}

int ce_state_damaged(enum ce_state_file kind, size_t size)
{
	struct slots slots;

	inspect(kind, size, &slots);
	if (!slots.damaged)
		return 0;
	return slots.latest < 0 ? CE_STATE_LOST : CE_STATE_OLDER_COPY;
}

int ce_state_recover(enum ce_state_file kind, size_t size)
{
	struct slots slots;
	int slot, success = 1;

	inspect(kind, size, &slots);
	for (slot = 0; slot < 2; ++slot) {
		if (!slots.good[slot] && slot_exists(kind, slot) && !DeleteFile(names[kind][slot]))
			success = 0;
	}
	return success;
}

int ce_state_write(enum ce_state_file kind, const void *data, size_t size)
{
	DWORD count;
	struct slots slots;
	struct state_header header;
	HANDLE file;
	int slot, success;

	inspect(kind, 0, &slots);
	if (kind == CE_STATE_GEMINI && slots.damaged)
		return 0;
	slot = slots.latest == 0;
	if (!CreateDirectory(directory, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
		return 0;
	file = CreateFile(names[kind][slot], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
			  FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return 0;
	header.magic = STATE_MAGIC + kind;
	header.sequence = slots.sequence + 1;
	header.checksum = add_checksum(CHECKSUM_START ^ header.sequence, data, size);
	success = WriteFile(file, &header, sizeof(header), &count, NULL) &&
		count == sizeof(header) && WriteFile(file, data, size, &count, NULL) &&
		count == size && FlushFileBuffers(file);
	CloseHandle(file);
	/* The other slot still holds the last good copy. */
	if (!success)
		DeleteFile(names[kind][slot]);
	return success;
}

int ce_state_clear(enum ce_state_file kind)
{
	int slot, success = 1;

	for (slot = 0; slot < 2; ++slot) {
		if (!DeleteFile(names[kind][slot])) {
			DWORD error = GetLastError();

			if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
				success = 0;
		}
	}
	return success;
}
