/* The few Windows types and calls the tested files use. Files are kept in memory. */
#ifndef PELINKS_FAKE_WINDOWS_H
#define PELINKS_FAKE_WINDOWS_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef unsigned int DWORD, UINT;
typedef int LONG, BOOL;
typedef unsigned short WORD;
typedef wchar_t WCHAR;
typedef void *HANDLE, *HWND, *LPVOID;
typedef DWORD *LPDWORD;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;
typedef struct { DWORD dwLength, words[7]; } MEMORYSTATUS;
typedef struct {
	DWORD dwFileAttributes;
	FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks;
	DWORD nFileIndexHigh, nFileIndexLow, dwOID;
} BY_HANDLE_FILE_INFORMATION;
typedef struct {
	DWORD lStructSize;
	HWND hwndOwner;
	const WCHAR *lpstrTitle, *lpstrFilter;
	WCHAR *lpstrFile;
	DWORD nMaxFile, Flags;
} OPENFILENAME;

typedef long LPARAM, LRESULT;
typedef unsigned long WPARAM;
typedef struct { DWORD dwData, cbData; void *lpData; } COPYDATASTRUCT;

#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define MAX_PATH 260
#define GENERIC_READ 1
#define GENERIC_WRITE 2
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_SHARING_VIOLATION 32
#define ERROR_FILE_EXISTS 80
#define ERROR_ALREADY_EXISTS 183
#define OFN_OVERWRITEPROMPT 1
#define OFN_PATHMUSTEXIST 2
#define OFN_FILEMUSTEXIST 4
#define MB_OK 0
#define MB_ICONEXCLAMATION 0x30
#define WM_COPYDATA 0x4a
#define GWL_USERDATA -21
#define SPI_GETOEMINFO 258

HANDLE CreateFile(const WCHAR *path, DWORD access, DWORD share, void *security,
		  DWORD mode, DWORD flags, HANDLE template);
BOOL ReadFile(HANDLE file, void *data, DWORD size, DWORD *count, void *overlapped);
BOOL WriteFile(HANDLE file, const void *data, DWORD size, DWORD *count, void *overlapped);
BOOL FlushFileBuffers(HANDLE file);
BOOL CloseHandle(HANDLE file);
DWORD GetFileSize(HANDLE file, DWORD *high);
DWORD SetFilePointer(HANDLE file, LONG offset, LONG *high, DWORD from);
DWORD GetFileAttributes(const WCHAR *path);
BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION *info);
BOOL DeleteFile(const WCHAR *path);
BOOL MoveFile(const WCHAR *from, const WCHAR *to);
BOOL CreateDirectory(const WCHAR *path, void *security);
DWORD GetLastError(void);
DWORD GetModuleFileName(HANDLE module, WCHAR *path, DWORD capacity);
void GetSystemTime(SYSTEMTIME *time);
DWORD GetTickCount(void);
void GlobalMemoryStatus(MEMORYSTATUS *status);
BOOL SystemParametersInfo(UINT action, UINT parameter, void *data, UINT flags);
int MessageBox(HWND owner, const WCHAR *text, const WCHAR *title, UINT flags);
HWND SetFocus(HWND window);
/* The instance test has its own. */
LONG GetWindowLong(HWND window, int index);
LONG SetWindowLong(HWND window, int index, LONG value);
LRESULT SendMessage(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
int wsprintf(WCHAR *out, const WCHAR *format, ...);
BOOL GetSaveFileName(OPENFILENAME *choice);
BOOL GetOpenFileName(OPENFILENAME *choice);

/* Controls for the tests. */
#define FAKE_FILES 16
struct fake_file {
	WCHAR path[MAX_PATH];
	unsigned char data[256 * 1024];
	DWORD size;
	DWORD id;
	int used;
};
extern struct fake_file fake_files[FAKE_FILES];
/* Bytes left before writes fail. Negative is unlimited. */
extern int fake_disk_space;
/* The number of renames that work before the rest fail. Negative is unlimited. */
extern int fake_renames;
extern DWORD fake_ticks;
extern char fake_message[512];
extern const WCHAR *fake_choice;
struct fake_file *fake_find(const WCHAR *path);
void fake_reset(void);

#endif
