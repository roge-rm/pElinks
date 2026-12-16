#include <windows.h>
#include <commdlg.h>
#include <string.h>

#include "browser_save.h"
#include "utf.h"

static void suggested_name(const char *name, WCHAR path[MAX_PATH])
{
	unsigned int i;

	if (!name || !*name || !ce_utf8_to_wide(name, path, MAX_PATH)) {
		memcpy(path, L"download", sizeof(L"download"));
		return;
	}
	for (i = 0; path[i] && path[i] != '?' && path[i] != '#'; ++i) {
		WCHAR value = path[i];

		if (value < 32 || value == '\\' || value == '/' || value == ':' ||
		    value == '*' || value == '"' || value == '<' || value == '>' || value == '|')
			path[i] = '_';
	}
	while (i && (path[i - 1] == '.' || path[i - 1] == ' '))
		--i;
	path[i] = 0;
	if (!i)
		memcpy(path, L"download", sizeof(L"download"));
}

static int temporary_name(const WCHAR *destination, WCHAR temp[MAX_PATH], int number)
{
	static const WCHAR suffix[] = L".~pl00";
	size_t length;

	for (length = 0; length < MAX_PATH && destination[length]; ++length)
		;
	if (length + sizeof(suffix) / sizeof(suffix[0]) > MAX_PATH)
		return 0;
	memcpy(temp, destination, length * sizeof(WCHAR));
	memcpy(temp + length, suffix, sizeof(suffix));
	temp[length + 4] = L'0' + number / 10;
	temp[length + 5] = L'0' + number % 10;
	return 1;
}

static HANDLE stage(const WCHAR *destination, WCHAR temp[MAX_PATH])
{
	int number;

	for (number = 0; number < 32; ++number) {
		HANDLE file;

		if (!temporary_name(destination, temp, number))
			break;
		file = CreateFile(temp, GENERIC_WRITE, 0, NULL, CREATE_NEW,
				  FILE_ATTRIBUTE_NORMAL, NULL);
		if (file != INVALID_HANDLE_VALUE)
			return file;
		{
			DWORD error = GetLastError();

			if (error != ERROR_ALREADY_EXISTS && error != ERROR_FILE_EXISTS)
				break;
		}
	}
	return INVALID_HANDLE_VALUE;
}

static int replace(const WCHAR *destination, const WCHAR *temp)
{
	WCHAR backup[MAX_PATH];
	DWORD attributes;
	int number;

	if (MoveFile(temp, destination))
		return 1;
	attributes = GetFileAttributes(destination);
	if (attributes == (DWORD)-1 || (attributes & FILE_ATTRIBUTE_DIRECTORY))
		return 0;
	for (number = 32; number < 64; ++number) {
		if (!temporary_name(destination, backup, number))
			return 0;
		if (MoveFile(destination, backup)) {
			/* Keep the original in the backup if rolling back fails. */
			if (!MoveFile(temp, destination)) {
				MoveFile(backup, destination);
				return 0;
			}
			DeleteFile(backup);
			return 1;
		}
		if (GetFileAttributes(backup) == (DWORD)-1)
			return 0;
	}
	return 0;
}

int ce_browser_save(HWND owner, const char *name, const void *content, DWORD length)
{
	OPENFILENAME choice;
	WCHAR path[MAX_PATH];
	WCHAR temp[MAX_PATH];
	HANDLE file;
	DWORD written;
	int success;

	memset(&choice, 0, sizeof(choice));
	suggested_name(name, path);
	choice.lStructSize = sizeof(choice);
	choice.hwndOwner = owner;
	choice.lpstrTitle = L"Save Download";
	choice.lpstrFilter = L"All files\0*.*\0";
	choice.lpstrFile = path;
	choice.nMaxFile = MAX_PATH;
	choice.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
	success = GetSaveFileName(&choice);
	SetFocus(owner);
	if (!success)
		return 0;
	file = stage(path, temp);
	if (file == INVALID_HANDLE_VALUE)
		return -1;
	success = WriteFile(file, content, length, &written, NULL) &&
		written == length && FlushFileBuffers(file);
	CloseHandle(file);
	if (success)
		success = replace(path, temp);
	if (!success)
		DeleteFile(temp);
	return success ? 1 : -1;
}
