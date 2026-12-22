#include <windows.h>
#ifdef PELINKS_WINDOWS_MOBILE
#include <winioctl.h>
#endif
#include <string.h>

#include "tls_platform.h"

#ifdef PELINKS_WINDOWS_MOBILE
#ifndef IOCTL_HAL_GET_DEVICEID
#define IOCTL_HAL_GET_DEVICEID 0x01010054UL
#endif
BOOL KernelIoControl(DWORD code, LPVOID input, DWORD input_size, LPVOID output,
		     DWORD output_size, LPDWORD returned);
#endif

static int path_near_executable(WCHAR path[MAX_PATH], const WCHAR *name)
{
	DWORD length = GetModuleFileName(NULL, path, MAX_PATH);
	DWORD index;

	if (!length || length >= MAX_PATH)
		return 0;
	while (length && path[length - 1] != L'\\')
		--length;
	for (index = 0; name[index]; ++index) {
		if (length + index >= MAX_PATH - 1)
			return 0;
		path[length + index] = name[index];
	}
	path[length + index] = 0;
	return 1;
}

static HANDLE open_near_executable(const WCHAR *name, DWORD access, DWORD sharing)
{
	WCHAR path[MAX_PATH];

	if (!path_near_executable(path, name))
		return INVALID_HANDLE_VALUE;
	return CreateFile(path, access, sharing, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

void ce_tls_adopt_install_seed(void)
{
	static const char marker[] = "PELINKS-SEED-TEMPLATE";
	WCHAR staged[MAX_PATH], target[MAX_PATH];
	HANDLE file;
	int valid;
	char prefix[sizeof(marker) - 1];

	if (!path_near_executable(staged, L"pElinks.new") ||
	    !path_near_executable(target, L"pElinks.seed"))
		return;
	file = CreateFile(staged, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return;
	valid = ce_tls_file_size(file) == CE_TLS_SEED_SIZE &&
		ce_tls_read_file(file, prefix, sizeof(prefix)) &&
		memcmp(prefix, marker, sizeof(prefix));
	CloseHandle(file);
	/* Keep the live seed outside the CAB's list of installed files. */
	if (!valid || MoveFile(staged, target))
		return;
	file = CreateFile(target, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return;
	valid = ce_tls_file_size(file) == CE_TLS_SEED_SIZE;
	CloseHandle(file);
	if (valid)
		DeleteFile(staged);
}

void *ce_tls_open_seed(unsigned char seed[CE_TLS_SEED_SIZE])
{
	HANDLE file = open_near_executable(L"pElinks.seed", GENERIC_READ | GENERIC_WRITE, 0);

	if (file == INVALID_HANDLE_VALUE)
		return NULL;
	if (ce_tls_file_size(file) != CE_TLS_SEED_SIZE ||
	    !ce_tls_read_file(file, seed, CE_TLS_SEED_SIZE)) {
		CloseHandle(file);
		return NULL;
	}
	return file;
}

void ce_tls_personalise(void *file, unsigned char data[CE_TLS_PERSONAL_SIZE])
{
	static const char label[16] = "pElinks CE TLS";
	struct {
		SYSTEMTIME time;
		DWORD ticks;
		MEMORYSTATUS memory;
		DWORD volume;
		DWORD id[2];
		FILETIME created;
	} parts;
	BY_HANDLE_FILE_INFORMATION info;
	DWORD device[64];
	unsigned int index;
	unsigned int start = sizeof(label) + sizeof(parts);
#ifdef PELINKS_WINDOWS_MOBILE
	DWORD returned;
#endif

	memset(&parts, 0, sizeof(parts));
	memset(device, 0, sizeof(device));
	GetSystemTime(&parts.time);
	parts.ticks = GetTickCount();
	parts.memory.dwLength = sizeof(parts.memory);
	GlobalMemoryStatus(&parts.memory);
	memset(&info, 0, sizeof(info));
	if (GetFileInformationByHandle(file, &info)) {
		parts.volume = info.dwVolumeSerialNumber;
		parts.id[0] = info.nFileIndexHigh;
		parts.id[1] = info.nFileIndexLow;
		parts.created = info.ftCreationTime;
	}
#ifdef PELINKS_WINDOWS_MOBILE
	device[0] = sizeof(device);
	KernelIoControl(IOCTL_HAL_GET_DEVICEID, NULL, 0, device, sizeof(device), &returned);
#else
	/* The CE 2.0 ROM has no unique ID, only the maker and model. */
	SystemParametersInfo(SPI_GETOEMINFO, sizeof(device) / sizeof(WCHAR), device, 0);
#endif
	memcpy(data, label, sizeof(label));
	memcpy(data + sizeof(label), &parts, sizeof(parts));
	memset(data + start, 0, CE_TLS_PERSONAL_SIZE - start);
	for (index = 0; index < sizeof(device); ++index)
		data[start + index % (CE_TLS_PERSONAL_SIZE - start)] ^= ((unsigned char *)device)[index];
}

int ce_tls_replace_seed(void *file, const unsigned char seed[CE_TLS_SEED_SIZE])
{
	DWORD count;

	return SetFilePointer(file, 0, NULL, FILE_BEGIN) == 0 &&
	       WriteFile(file, seed, CE_TLS_SEED_SIZE, &count, NULL) &&
	       count == CE_TLS_SEED_SIZE && FlushFileBuffers(file);
}

void *ce_tls_open_bundle(void)
{
	HANDLE file = open_near_executable(L"pElinks.ca", GENERIC_READ, FILE_SHARE_READ);

	return file == INVALID_HANDLE_VALUE ? NULL : file;
}

int ce_tls_read_file(void *file, void *data, unsigned long bytes)
{
	DWORD count;

	return ReadFile(file, data, bytes, &count, NULL) && count == bytes;
}

int ce_tls_skip_file(void *file, unsigned long bytes)
{
	return SetFilePointer(file, (LONG)bytes, NULL, FILE_CURRENT) != 0xffffffffUL;
}

int ce_tls_rewind_bundle(void *file, unsigned long offset)
{
	return SetFilePointer(file, (LONG)offset, NULL, FILE_BEGIN) == offset;
}

unsigned long ce_tls_file_size(void *file)
{
	return GetFileSize(file, NULL);
}

void ce_tls_close_file(void *file)
{
	CloseHandle(file);
}

static unsigned long days_before_year(unsigned long year)
{
	unsigned long years = year - 1;

	return years * 365 + years / 4 - years / 100 + years / 400;
}

unsigned long ce_tls_epoch(unsigned int year, unsigned int month, unsigned int day,
			  unsigned int hour, unsigned int minute, unsigned int second)
{
	static const unsigned short month_start[] = {
		0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
	};
	unsigned long days;

	if (year > 2099)
		return 4102444799UL;
	if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
		return 0;
	days = days_before_year(year) - days_before_year(1970);
	days += month_start[month - 1] + day - 1;
	if (month > 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
		++days;
	return ((days * 24 + hour) * 60 + minute) * 60 + second;
}

unsigned long ce_tls_time(unsigned long *result)
{
	SYSTEMTIME time;
	unsigned long seconds = 0;

	GetSystemTime(&time);
	if (time.wYear >= 2020 && time.wYear <= 2099)
		seconds = ce_tls_epoch(time.wYear, time.wMonth, time.wDay, time.wHour,
				      time.wMinute, time.wSecond);
	if (result)
		*result = seconds;
	return seconds;
}

unsigned long ce_tls_ticks(void)
{
	return GetTickCount();
}
