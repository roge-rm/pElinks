#include <windows.h>
#include <string.h>

#include "browser_instance.h"

#define LAUNCH_MAGIC 0x704c4e4bUL

#ifdef PELINKS_WINDOWS_MOBILE
/* Held until the window closes. */
static HANDLE running;

/* Returns 1 if another copy is running. The window is NULL while it starts. */
static int find_first(HWND *window)
{
	running = CreateMutex(NULL, FALSE, L"pElinks running");
	if (!running || GetLastError() != ERROR_ALREADY_EXISTS)
		return 0;
	*window = FindWindow(L"pElinks", NULL);
	return 1;
}
#else
/* The CE 2.0 ROM ordinals for CreateMutex and FindWindow aren't known. An open
 * file does the job of the mutex and holds the window handle. The second file
 * is for when another program has the first one open. */
static const WCHAR *const lock_paths[] = {
	L"\\My Documents\\pElinks\\running", L"\\My Documents\\pElinks\\running2"
};
#define LOCK_COUNT (sizeof(lock_paths) / sizeof(*lock_paths))

/* The file is empty while a copy starts. The window is NULL once it has closed. */
struct lock_record {
	DWORD magic;
	HWND window;
};

/* Held until the window closes. */
static HANDLE running;

static HANDLE open_lock(unsigned int index, DWORD mode)
{
	return CreateFile(lock_paths[index], GENERIC_WRITE, FILE_SHARE_READ, NULL, mode,
			  FILE_ATTRIBUTE_NORMAL, NULL);
}

static void write_lock(HWND window)
{
	struct lock_record record;
	DWORD size;

	record.magic = LAUNCH_MAGIC;
	record.window = window;
	SetFilePointer(running, 0, NULL, FILE_BEGIN);
	WriteFile(running, &record, sizeof(record), &size, NULL);
	FlushFileBuffers(running);
}

/* Returns 1 if a copy of pElinks holds the file, and 0 if it's free or another program has it. */
static int copy_holds(unsigned int index, HWND *window)
{
	struct lock_record record;
	HANDLE file = open_lock(index, OPEN_EXISTING);
	DWORD size;
	int read;

	if (file != INVALID_HANDLE_VALUE) {
		CloseHandle(file);
		return 0;
	}
	if (GetLastError() != ERROR_SHARING_VIOLATION)
		return 0;
	file = CreateFile(lock_paths[index], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
			  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return 0;
	read = ReadFile(file, &record, sizeof(record), &size, NULL);
	CloseHandle(file);
	if (!read)
		return 0;
	if (!size)
		return 1;
	/* After a crash the handle can be dead or belong to another program. */
	if (size != sizeof(record) || record.magic != LAUNCH_MAGIC || !record.window ||
	    GetWindowLong(record.window, GWL_USERDATA) != (LONG)LAUNCH_MAGIC)
		return 0;
	*window = record.window;
	return 1;
}

/* Returns 1 if another copy is running. The window is NULL while it starts. */
static int find_first(HWND *window)
{
	unsigned int index, held;

	CreateDirectory(L"\\My Documents\\pElinks", NULL);
	for (held = 0; held < LOCK_COUNT; ++held) {
		HANDLE file = open_lock(held, CREATE_ALWAYS);

		if (file != INVALID_HANDLE_VALUE) {
			running = file;
			break;
		}
		if (copy_holds(held, window))
			return 1;
	}
	/* A copy can hold the other file if this one was taken when it started. */
	for (index = 0; index < LOCK_COUNT; ++index) {
		if (index != held && copy_holds(index, window))
			return 1;
	}
	return 0;
}
#endif

int ce_instance_claim(const WCHAR *address)
{
	COPYDATASTRUCT copy;
	HWND window;
	unsigned int length;
	int attempt;

	for (length = 0; address[length]; ++length)
		;
	copy.dwData = LAUNCH_MAGIC;
	copy.cbData = (length + 1) * sizeof(*address);
	copy.lpData = (void *)address;
	/* A copy that is closing doesn't answer, and is gone by the next attempt. */
	for (attempt = 0; attempt < 3; ++attempt) {
		window = NULL;
		if (!find_first(&window))
			return 1;
		ce_instance_release();
		if (!window)
			return 0;
#ifdef PELINKS_WINDOWS_MOBILE
		/* The low bit brings up the window's open dialog, if there is one. */
		SetForegroundWindow((HWND)((ULONG)window | 1));
#endif
		if (SendMessage(window, WM_COPYDATA, 0, (LPARAM)&copy) == CE_INSTANCE_ANSWER)
			return 0;
	}
#ifdef PELINKS_WINDOWS_MOBILE
	/* Only pElinks makes the mutex. */
	return 0;
#else
	return 1;
#endif
}

void ce_instance_ready(HWND window)
{
#ifdef PELINKS_WINDOWS_MOBILE
	(void)window;
#else
	SetWindowLong(window, GWL_USERDATA, (LONG)LAUNCH_MAGIC);
	if (running)
		write_lock(window);
#endif
}

int ce_instance_address(const COPYDATASTRUCT *copy, WCHAR *address, unsigned int capacity)
{
	unsigned int length = copy->cbData / sizeof(*address);

	if (copy->dwData != LAUNCH_MAGIC)
		return 0;
	/* One without an address leaves an earlier one waiting. */
	if (length > 1 && length <= capacity) {
		memcpy(address, copy->lpData, length * sizeof(*address));
		address[length - 1] = 0;
	}
	return CE_INSTANCE_ANSWER;
}

void ce_instance_release(void)
{
	if (running) {
#ifndef PELINKS_WINDOWS_MOBILE
		write_lock(NULL);
#endif
		CloseHandle(running);
	}
	running = NULL;
}
