#include <stdarg.h>
#include <windows.h>

struct handle {
	struct fake_file *file;
	DWORD position;
	/* The access and share flags use the same bits. */
	DWORD access, share;
};

struct fake_file fake_files[FAKE_FILES];
static struct handle handles[16];
static DWORD last_error, next_id;
int fake_disk_space = -1;
int fake_renames = -1;
DWORD fake_ticks;
char fake_message[512];
const WCHAR *fake_choice;

static int same(const WCHAR *a, const WCHAR *b)
{
	while (*a && *a == *b)
		++a, ++b;
	return *a == *b;
}

static void copy(WCHAR *to, const WCHAR *from)
{
	while ((*to++ = *from++))
		;
}

struct fake_file *fake_find(const WCHAR *path)
{
	int index;

	for (index = 0; index < FAKE_FILES; ++index)
		if (fake_files[index].used && same(fake_files[index].path, path))
			return &fake_files[index];
	return NULL;
}

void fake_reset(void)
{
	memset(fake_files, 0, sizeof(fake_files));
	memset(handles, 0, sizeof(handles));
	fake_disk_space = fake_renames = -1;
	fake_message[0] = 0;
}

HANDLE CreateFile(const WCHAR *path, DWORD access, DWORD share, void *security,
		  DWORD mode, DWORD flags, HANDLE template)
{
	struct fake_file *file = fake_find(path);
	int index;

	last_error = 0;
	if (mode == OPEN_EXISTING && !file) {
		last_error = ERROR_FILE_NOT_FOUND;
		return INVALID_HANDLE_VALUE;
	}
	for (index = 0; file && index < 16; ++index) {
		if (handles[index].file == file && ((access & ~handles[index].share) ||
						    (handles[index].access & ~share))) {
			last_error = ERROR_SHARING_VIOLATION;
			return INVALID_HANDLE_VALUE;
		}
	}
	if (mode == CREATE_NEW && file) {
		last_error = ERROR_FILE_EXISTS;
		return INVALID_HANDLE_VALUE;
	}
	for (index = 0; !file && index < FAKE_FILES; ++index) {
		if (!fake_files[index].used) {
			file = &fake_files[index];
			file->used = 1;
			file->id = ++next_id;
			copy(file->path, path);
		}
	}
	if (mode != OPEN_EXISTING)
		file->size = 0;
	for (index = 0; index < 16; ++index) {
		if (!handles[index].file) {
			handles[index].file = file;
			handles[index].position = 0;
			handles[index].access = access;
			handles[index].share = share;
			return &handles[index];
		}
	}
	return INVALID_HANDLE_VALUE;
}

BOOL ReadFile(HANDLE opened, void *data, DWORD size, DWORD *count, void *overlapped)
{
	struct handle *handle = opened;
	DWORD left = handle->file->size - handle->position;

	*count = size < left ? size : left;
	memcpy(data, handle->file->data + handle->position, *count);
	handle->position += *count;
	return 1;
}

BOOL WriteFile(HANDLE opened, const void *data, DWORD size, DWORD *count, void *overlapped)
{
	struct handle *handle = opened;

	*count = 0;
	if (fake_disk_space >= 0 && size > (DWORD)fake_disk_space)
		return 0;
	if (handle->position + size > sizeof(handle->file->data))
		return 0;
	if (fake_disk_space >= 0)
		fake_disk_space -= size;
	memcpy(handle->file->data + handle->position, data, size);
	handle->position += size;
	if (handle->position > handle->file->size)
		handle->file->size = handle->position;
	*count = size;
	return 1;
}

BOOL FlushFileBuffers(HANDLE file) { return 1; }

BOOL CloseHandle(HANDLE file)
{
	((struct handle *)file)->file = NULL;
	return 1;
}

DWORD GetFileSize(HANDLE file, DWORD *high) { return ((struct handle *)file)->file->size; }

DWORD SetFilePointer(HANDLE file, LONG offset, LONG *high, DWORD from)
{
	struct handle *handle = file;

	return handle->position = from == FILE_BEGIN ? offset : handle->position + offset;
}

DWORD GetFileAttributes(const WCHAR *path)
{
	last_error = ERROR_FILE_NOT_FOUND;
	return fake_find(path) ? FILE_ATTRIBUTE_NORMAL : 0xffffffffU;
}

BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *info)
{
	memset(info, 0, sizeof(*info));
	info->nFileIndexLow = ((struct handle *)file)->file->id;
	info->nFileSizeLow = ((struct handle *)file)->file->size;
	info->dwVolumeSerialNumber = 42;
	return 1;
}

BOOL DeleteFile(const WCHAR *path)
{
	struct fake_file *file = fake_find(path);

	last_error = ERROR_FILE_NOT_FOUND;
	if (file)
		file->used = 0;
	return file != NULL;
}

BOOL MoveFile(const WCHAR *from, const WCHAR *to)
{
	struct fake_file *file = fake_find(from);

	last_error = ERROR_ACCESS_DENIED;
	if (!file || fake_find(to) || !fake_renames)
		return 0;
	if (fake_renames > 0)
		--fake_renames;
	copy(file->path, to);
	return 1;
}

BOOL CreateDirectory(const WCHAR *path, void *security) { return 1; }
DWORD GetLastError(void) { return last_error; }

DWORD GetModuleFileName(HANDLE module, WCHAR *path, DWORD capacity)
{
	copy(path, L"\\app\\pElinks.exe");
	return 16;
}

void GetSystemTime(SYSTEMTIME *time)
{
	memset(time, 0, sizeof(*time));
	time->wYear = 2026;
	time->wMonth = time->wDay = 1;
}

DWORD GetTickCount(void) { return fake_ticks; }
void GlobalMemoryStatus(MEMORYSTATUS *status) { }

BOOL SystemParametersInfo(UINT action, UINT parameter, void *data, UINT flags)
{
	copy(data, L"HP 360LX");
	return 1;
}

int MessageBox(HWND owner, const WCHAR *text, const WCHAR *title, UINT flags)
{
	size_t index = 0;

	for (; text[index] && index < sizeof(fake_message) - 1; ++index)
		fake_message[index] = (char)text[index];
	fake_message[index] = 0;
	return 1;
}

HWND SetFocus(HWND window) { return window; }

/* Only %s and %u, as the tested files use. */
int wsprintf(WCHAR *out, const WCHAR *format, ...)
{
	WCHAR *start = out;
	va_list arguments;

	va_start(arguments, format);
	for (; *format; ++format) {
		if (*format == '%' && format[1] == 's') {
			const WCHAR *text = va_arg(arguments, const WCHAR *);

			while (*text)
				*out++ = *text++;
			++format;
		} else if (*format == '%' && format[1] == 'u') {
			char number[12], *digit = number;

			snprintf(number, sizeof(number), "%u", va_arg(arguments, unsigned int));
			while (*digit)
				*out++ = *digit++;
			++format;
		} else {
			*out++ = *format;
		}
	}
	va_end(arguments);
	*out = 0;
	return out - start;
}

BOOL GetSaveFileName(OPENFILENAME *choice)
{
	copy(choice->lpstrFile, fake_choice);
	return 1;
}

BOOL GetOpenFileName(OPENFILENAME *choice) { return GetSaveFileName(choice); }
