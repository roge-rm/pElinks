#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "page_store.h"

struct ce_page_store {
	HANDLE file;
	WCHAR name[32];
};

struct ce_page_store *ce_store_open(void)
{
	struct ce_page_store *store = malloc(sizeof(*store));
	int i;

	if (!store)
		return NULL;
	memcpy(store->name, L"\\pElinks00.tmp", sizeof(L"\\pElinks00.tmp"));
	for (i = 0; i < 32; ++i) {
		store->name[8] = L'0' + i / 10;
		store->name[9] = L'0' + i % 10;
		store->file = CreateFile(store->name, GENERIC_READ | GENERIC_WRITE, 0, NULL,
					 CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (store->file != INVALID_HANDLE_VALUE)
			return store;
		if (GetLastError() != ERROR_FILE_EXISTS && GetLastError() != ERROR_ALREADY_EXISTS)
			break;
	}
	free(store);
	return NULL;
}

int ce_store_write(struct ce_page_store *store, const char *bytes, int length)
{
	DWORD count;

	return WriteFile(store->file, bytes, length, &count, NULL) && count == (DWORD)length;
}

int ce_store_read(struct ce_page_store *store, int offset, char *bytes, int length)
{
	DWORD count;

	return SetFilePointer(store->file, offset, NULL, FILE_BEGIN) == (DWORD)offset &&
		ReadFile(store->file, bytes, length, &count, NULL) && count == (DWORD)length;
}

void ce_store_close(struct ce_page_store *store)
{
	if (store) {
		CloseHandle(store->file);
		DeleteFile(store->name);
		free(store);
	}
}
