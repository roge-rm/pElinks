#include <windows.h>
#include <commdlg.h>
#include <stdlib.h>
#include <string.h>

#include "browser_form.h"
#include "browser_save.h"
#include "utf.h"

static const WCHAR all_files[] = L"All files\0*.*\0";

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

/* Returns 0 for a missing path, 1 for a file and -1 if it cannot be inspected. */
static int destination_info(const WCHAR *path, BY_HANDLE_FILE_INFORMATION *info)
{
	HANDLE file = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
				 FILE_ATTRIBUTE_NORMAL, NULL);
	int success;

	if (file == INVALID_HANDLE_VALUE) {
		DWORD error = GetLastError();

		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
	}
	memset(info, 0, sizeof(*info));
	success = GetFileInformationByHandle(file, info) &&
		!(info->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
	CloseHandle(file);
	return success ? 1 : -1;
}

static int unchanged(const WCHAR *path, const BY_HANDLE_FILE_INFORMATION *original, int moved)
{
	BY_HANDLE_FILE_INFORMATION info;

	return destination_info(path, &info) == 1 &&
		info.dwVolumeSerialNumber == original->dwVolumeSerialNumber &&
		(moved || (info.nFileIndexHigh == original->nFileIndexHigh &&
			   info.nFileIndexLow == original->nFileIndexLow && info.dwOID == original->dwOID)) &&
		info.nFileSizeHigh == original->nFileSizeHigh &&
		info.nFileSizeLow == original->nFileSizeLow &&
		info.ftCreationTime.dwHighDateTime == original->ftCreationTime.dwHighDateTime &&
		info.ftCreationTime.dwLowDateTime == original->ftCreationTime.dwLowDateTime &&
		info.ftLastWriteTime.dwHighDateTime == original->ftLastWriteTime.dwHighDateTime &&
		info.ftLastWriteTime.dwLowDateTime == original->ftLastWriteTime.dwLowDateTime;
}

static int replace(const struct ce_download *download)
{
	const WCHAR *destination = download->path;
	const WCHAR *temp = download->temporary;
	WCHAR backup[MAX_PATH];
	int number;

	if (!download->replace_existing)
		return MoveFile(temp, destination);
	if (!unchanged(destination, &download->original, 0))
		return 0;
	for (number = 32; number < 64; ++number) {
		if (!temporary_name(destination, backup, number))
			return 0;
		if (MoveFile(destination, backup)) {
			/* A rename can change a file's ID on FAT. */
			if (!unchanged(backup, &download->original, 1) || !MoveFile(temp, destination)) {
				/* Keep the original in the backup if rolling back fails. */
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

static int open_destination(struct ce_download *download, HWND owner,
			    const WCHAR *title, const WCHAR *filter, const char *name)
{
	OPENFILENAME choice;
	HANDLE file;
	int success;

	ce_download_cancel(download);
	memset(&choice, 0, sizeof(choice));
	suggested_name(name, download->path);
	choice.lStructSize = sizeof(choice);
	choice.hwndOwner = owner;
	choice.lpstrTitle = title;
	choice.lpstrFilter = filter;
	choice.lpstrFile = download->path;
	choice.nMaxFile = MAX_PATH;
	choice.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
	success = GetSaveFileName(&choice);
	SetFocus(owner);
	if (!success)
		return 0;
	success = destination_info(download->path, &download->original);
	if (success < 0)
		return -1;
	download->replace_existing = success;
	file = stage(download->path, download->temporary);
	if (file == INVALID_HANDLE_VALUE)
		return -1;
	download->file = file;
	return 1;
}

int ce_download_open(struct ce_download *download, HWND owner, const char *name)
{
	return open_destination(download, owner, L"Save Download", all_files, name);
}

int ce_download_write(struct ce_download *download, const void *data, DWORD length)
{
	DWORD written;

	return download->file && (!length ||
		(WriteFile(download->file, data, length, &written, NULL) && written == length));
}

int ce_download_finish(struct ce_download *download)
{
	int success;

	if (!download->file)
		return 0;
	success = FlushFileBuffers(download->file);
	CloseHandle(download->file);
	download->file = NULL;
	if (!success) {
		DeleteFile(download->temporary);
		return 0;
	}
	return replace(download) ? 1 : CE_DOWNLOAD_KEPT;
}

void ce_download_show_kept(HWND owner, const struct ce_download *download)
{
	WCHAR message[MAX_PATH + 64];
	const WCHAR *name = download->temporary;
	const WCHAR *scan;

	for (scan = name; *scan; ++scan)
		if (*scan == L'\\')
			name = scan + 1;
	wsprintf(message, L"The download could not be renamed. It was saved as %s.", name);
	MessageBox(owner, message, L"pElinks", MB_OK | MB_ICONEXCLAMATION);
	SetFocus(owner);
}

void ce_download_cancel(struct ce_download *download)
{
	if (download->file) {
		CloseHandle(download->file);
		DeleteFile(download->temporary);
		download->file = NULL;
	}
}

static int save_content(HWND owner, const WCHAR *title, const WCHAR *filter, const char *name,
			const char *content, DWORD length, const char *tag, DWORD offset)
{
	struct ce_download download = { 0 };
	int opened = open_destination(&download, owner, title, filter, name);
	int finished;

	if (opened <= 0)
		return opened;
	if (!ce_download_write(&download, content, offset) ||
	    !ce_download_write(&download, tag, strlen(tag)) ||
	    !ce_download_write(&download, content + offset, length - offset)) {
		ce_download_cancel(&download);
		return -1;
	}
	finished = ce_download_finish(&download);
	if (finished == CE_DOWNLOAD_KEPT)
		ce_download_show_kept(owner, &download);
	return finished ? 1 : -1;
}

int ce_browser_save_named(HWND owner, const WCHAR *title, const WCHAR *filter,
			  const char *name, const void *content, DWORD length)
{
	return save_content(owner, title, filter, name, content, length, "", 0);
}

int ce_browser_save(HWND owner, const char *name, const void *content, DWORD length,
		    const char *tag, DWORD offset)
{
	return save_content(owner, L"Save Download", all_files, name, content, length, tag, offset);
}

int ce_browser_open_file(HWND owner, const WCHAR *title, const WCHAR *filter, WCHAR path[MAX_PATH])
{
	OPENFILENAME choice;
	int accepted;

	path[0] = 0;
	memset(&choice, 0, sizeof(choice));
	choice.lStructSize = sizeof(choice);
	choice.hwndOwner = owner;
	choice.lpstrTitle = title;
	choice.lpstrFilter = filter;
	choice.lpstrFile = path;
	choice.nMaxFile = MAX_PATH;
	choice.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
	accepted = GetOpenFileName(&choice);
	SetFocus(owner);
	return accepted;
}

static int upload_size(HANDLE file, DWORD limit, DWORD *size)
{
	*size = GetFileSize(file, NULL);
	if (*size == (DWORD)-1)
		return -1;
	return *size > limit ? -2 : 1;
}

int ce_browser_upload_pick(HWND owner, char *path, unsigned int capacity)
{
	WCHAR selected[MAX_PATH];
	HANDLE file;
	DWORD size;
	int result;

	if (!ce_browser_open_file(owner, L"Choose File to Upload", all_files, selected))
		return 0;
	if (!ce_wide_to_utf8(selected, path, capacity))
		return -1;
	file = CreateFile(selected, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
			  FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return -1;
	result = upload_size(file, CE_FORM_UPLOAD_LIMIT, &size);
	CloseHandle(file);
	return result;
}

int ce_browser_upload_read(const char *path, unsigned int limit, char **data, unsigned int *length)
{
	WCHAR selected[MAX_PATH];
	HANDLE file;
	DWORD size, got;
	int result;

	*data = NULL;
	*length = 0;
	if (!ce_utf8_to_wide(path, selected, MAX_PATH))
		return -1;
	file = CreateFile(selected, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
			  FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return -1;
	result = upload_size(file, limit, &size);
	if (result == 1) {
		*data = malloc(size ? size : 1);
		if (!*data || (size && (!ReadFile(file, *data, size, &got, NULL) || got != size))) {
			free(*data);
			*data = NULL;
			result = -1;
		} else {
			*length = size;
		}
	}
	CloseHandle(file);
	return result;
}
