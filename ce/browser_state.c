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

static DWORD checksum(const void *data, size_t size, DWORD sequence)
{
	const unsigned char *bytes = data;
	DWORD hash = 2166136261UL ^ sequence;

	while (size--) {
		hash ^= *bytes++;
		hash *= 16777619UL;
	}
	return hash;
}

static int read_slot(enum ce_state_file kind, int slot, void *data, size_t size,
		     struct state_header *header)
{
	DWORD count;
	int success;
	HANDLE file = CreateFile(names[kind][slot], GENERIC_READ, FILE_SHARE_READ, NULL,
				 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

	if (file == INVALID_HANDLE_VALUE)
		return 0;
	success = GetFileSize(file, NULL) == sizeof(*header) + size &&
		ReadFile(file, header, sizeof(*header), &count, NULL) &&
		count == sizeof(*header) && header->magic == STATE_MAGIC + kind &&
		ReadFile(file, data, size, &count, NULL) && count == size &&
		header->checksum == checksum(data, size, header->sequence);
	CloseHandle(file);
	return success;
}

static int slot_exists(enum ce_state_file kind, int slot)
{
	DWORD error;

	if (GetFileAttributes(names[kind][slot]) != 0xffffffffUL)
		return 1;
	error = GetLastError();
	return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

static int latest(enum ce_state_file kind, void *first, void *second, size_t size,
		  DWORD *sequence)
{
	struct state_header a, b;
	int has_first = read_slot(kind, 0, first, size, &a);
	int has_second = read_slot(kind, 1, second, size, &b);

	*sequence = 0;
	/* An unreadable trust slot may contain a newer pin. */
	if (kind == CE_STATE_GEMINI && ((!has_first && slot_exists(kind, 0)) ||
				      (!has_second && slot_exists(kind, 1))))
		return -1;
	if (has_second && (!has_first || (LONG)(b.sequence - a.sequence) > 0)) {
		*sequence = b.sequence;
		return 1;
	}
	if (has_first) {
		*sequence = a.sequence;
		return 0;
	}
	return -1;
}

int ce_state_read(enum ce_state_file kind, void *data, size_t size)
{
	void *scratch = malloc(size * 2);
	DWORD sequence;
	int slot;

	if (!scratch)
		return 0;
	slot = latest(kind, scratch, (char *)scratch + size, size, &sequence);
	if (slot >= 0)
		memcpy(data, (char *)scratch + slot * size, size);
	free(scratch);
	return slot >= 0;
}

int ce_state_exists(enum ce_state_file kind)
{
	return slot_exists(kind, 0) || slot_exists(kind, 1);
}

int ce_state_write(enum ce_state_file kind, const void *data, size_t size)
{
	void *scratch = malloc(size * 2);
	DWORD count, sequence;
	struct state_header header;
	HANDLE file;
	int slot, success;

	if (!scratch)
		return 0;
	slot = latest(kind, scratch, (char *)scratch + size, size, &sequence) == 0;
	free(scratch);
	if (!CreateDirectory(directory, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
		return 0;
	file = CreateFile(names[kind][slot], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
			  FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return 0;
	header.magic = STATE_MAGIC + kind;
	header.sequence = sequence + 1;
	header.checksum = checksum(data, size, header.sequence);
	success = WriteFile(file, &header, sizeof(header), &count, NULL) &&
		count == sizeof(header) && WriteFile(file, data, size, &count, NULL) &&
		count == size && FlushFileBuffers(file);
	CloseHandle(file);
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
