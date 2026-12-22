#include <windows.h>
#include <stdlib.h>
#include <string.h>

#include "compat/stdlib_extra.h"

#include "library.h"

struct bookmark {
	char url[CE_LIBRARY_URL_SIZE];
	char title[CE_LIBRARY_TITLE_SIZE];
};

struct library_data {
	DWORD sequence;
	unsigned int count;
	char profile[CE_LIBRARY_PROFILE_SIZE];
	struct bookmark bookmarks[CE_BOOKMARK_LIMIT];
};

struct ce_library {
	int slot;
	struct library_data data;
};

struct ce_library_import {
	struct ce_library *library;
	struct library_data *data;
};

struct library_header {
	DWORD magic;
	DWORD checksum;
};

#define LIBRARY_MAGIC 0x314c4550UL

static const WCHAR directory[] = L"\\My Documents\\pElinks";
static const WCHAR *const files[] = {
	L"\\My Documents\\pElinks\\bookmarks.0",
	L"\\My Documents\\pElinks\\bookmarks.1"
};

static DWORD checksum(const struct library_data *data)
{
	const unsigned char *bytes = (const unsigned char *)data;
	DWORD hash = 2166136261UL;
	unsigned int i;

	for (i = 0; i < sizeof(*data); ++i) {
		hash ^= bytes[i];
		hash *= 16777619UL;
	}
	return hash;
}

static int read_slot(int slot, struct library_data *data)
{
	struct library_header header;
	DWORD size;
	unsigned int i;
	int valid;
	HANDLE file = CreateFile(files[slot], GENERIC_READ, FILE_SHARE_READ,
				 NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

	if (file == INVALID_HANDLE_VALUE)
		return 0;
	valid = GetFileSize(file, NULL) == sizeof(header) + sizeof(*data) &&
		ReadFile(file, &header, sizeof(header), &size, NULL) &&
		size == sizeof(header) && header.magic == LIBRARY_MAGIC &&
		ReadFile(file, data, sizeof(*data), &size, NULL) &&
		size == sizeof(*data) && header.checksum == checksum(data);
	CloseHandle(file);

	if (!valid || data->count > CE_BOOKMARK_LIMIT ||
	    data->profile[CE_LIBRARY_PROFILE_SIZE - 1])
		return 0;
	for (i = 0; i < data->count; ++i) {
		const struct bookmark *bookmark = &data->bookmarks[i];

		if (!bookmark->url[0] || bookmark->url[CE_LIBRARY_URL_SIZE - 1] ||
		    bookmark->title[CE_LIBRARY_TITLE_SIZE - 1])
			return 0;
	}
	return 1;
}

static int save(struct ce_library *library, struct library_data *data)
{
	int slot = 1 - library->slot;
	HANDLE file;
	DWORD size;
	int success;
	struct library_header header;

	if (!CreateDirectory(directory, NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
		return 0;
	file = CreateFile(files[slot], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
			  FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return 0;
	data->sequence = library->data.sequence + 1;
	header.magic = LIBRARY_MAGIC;
	header.checksum = checksum(data);

	/* The other slot keeps the last complete copy until this one is flushed. */
	success = WriteFile(file, &header, sizeof(header), &size, NULL) &&
		size == sizeof(header) &&
		WriteFile(file, data, sizeof(*data), &size, NULL) &&
		size == sizeof(*data) && FlushFileBuffers(file);
	CloseHandle(file);
	if (success) {
		library->slot = slot;
		memcpy(&library->data, data, sizeof(*data));
	}
	return success;
}

struct ce_library *ce_library_open(void)
{
	struct ce_library *library = calloc(1, sizeof(*library));
	struct library_data *other;
	int has_first;

	if (!library)
		return NULL;
	other = malloc(sizeof(*other));
	if (!other) {
		free(library);
		return NULL;
	}
	has_first = read_slot(0, &library->data);
	if (!has_first)
		memset(&library->data, 0, sizeof(library->data));
	if (read_slot(1, other) &&
	    (!has_first || (LONG)(other->sequence - library->data.sequence) > 0)) {
		library->slot = 1;
		memcpy(&library->data, other, sizeof(*other));
	}
	free(other);
	return library;
}

void ce_library_close(struct ce_library *library)
{
	free(library);
}

unsigned int ce_library_count(const struct ce_library *library)
{
	return library ? library->data.count : 0;
}

const char *ce_library_url(const struct ce_library *library, unsigned int index)
{
	return index < ce_library_count(library) ? library->data.bookmarks[index].url : NULL;
}

const char *ce_library_title(const struct ce_library *library, unsigned int index)
{
	return index < ce_library_count(library) ? library->data.bookmarks[index].title : NULL;
}

static struct library_data *copy_data(const struct ce_library *library)
{
	struct library_data *copy = malloc(sizeof(*copy));

	if (copy)
		memcpy(copy, &library->data, sizeof(*copy));
	return copy;
}

static unsigned int bookmark_index(const struct library_data *data, const char *url)
{
	unsigned int index;

	for (index = 0; index < data->count; ++index) {
		if (!strcmp(data->bookmarks[index].url, url))
			break;
	}
	return index;
}

static void set_bookmark(struct library_data *data, unsigned int index, const char *url, const char *title)
{
	struct bookmark *bookmark = &data->bookmarks[index];

	memset(bookmark, 0, sizeof(*bookmark));
	strcpy(bookmark->url, url);
	strcpy(bookmark->title, title);
	if (index == data->count)
		++data->count;
}

static int valid_bookmark(const char *url, const char *title)
{
	return url && *url && strlen(url) < CE_LIBRARY_URL_SIZE &&
		title && strlen(title) < CE_LIBRARY_TITLE_SIZE;
}

int ce_library_full(const struct ce_library *library, const char *url)
{
	return library && bookmark_index(&library->data, url) == CE_BOOKMARK_LIMIT;
}

int ce_library_add(struct ce_library *library, const char *url, const char *title)
{
	struct library_data *copy;
	unsigned int index;
	int success;

	if (!library || !valid_bookmark(url, title))
		return 0;
	index = bookmark_index(&library->data, url);
	if (index == CE_BOOKMARK_LIMIT)
		return 0;
	copy = copy_data(library);
	if (!copy)
		return 0;
	set_bookmark(copy, index, url, title);
	success = save(library, copy);
	free(copy);
	return success;
}

int ce_library_remove(struct ce_library *library, unsigned int index)
{
	struct library_data *copy;
	int success;

	if (index >= ce_library_count(library))
		return 0;
	copy = copy_data(library);
	if (!copy)
		return 0;
	--copy->count;
	memmove(copy->bookmarks + index, copy->bookmarks + index + 1,
		(copy->count - index) * sizeof(*copy->bookmarks));
	memset(copy->bookmarks + copy->count, 0, sizeof(*copy->bookmarks));
	success = save(library, copy);
	free(copy);
	return success;
}

const char *ce_library_profile(const struct ce_library *library)
{
	return library ? library->data.profile : "";
}

int ce_library_set_profile(struct ce_library *library, const char *name)
{
	struct library_data *copy;
	int success;

	if (!library || !name || strlen(name) >= CE_LIBRARY_PROFILE_SIZE)
		return 0;
	copy = copy_data(library);
	if (!copy)
		return 0;
	memset(copy->profile, 0, sizeof(copy->profile));
	memcpy(copy->profile, name, strlen(name));
	success = save(library, copy);
	free(copy);
	return success;
}

struct ce_library_import *ce_library_import_begin(struct ce_library *library)
{
	struct ce_library_import *batch;

	if (!library)
		return NULL;
	batch = malloc(sizeof(*batch));
	if (!batch)
		return NULL;
	batch->library = library;
	batch->data = copy_data(library);
	if (!batch->data) {
		free(batch);
		return NULL;
	}
	return batch;
}

int ce_library_import_add(struct ce_library_import *batch, const char *url, const char *title)
{
	unsigned int index;

	if (!valid_bookmark(url, title))
		return -1;
	index = bookmark_index(batch->data, url);
	if (index < batch->data->count)
		return 0;
	if (index == CE_BOOKMARK_LIMIT)
		return -1;
	set_bookmark(batch->data, index, url, title);
	return 1;
}

int ce_library_import_end(struct ce_library_import *batch, int commit)
{
	int success = !commit || batch->data->count == batch->library->data.count ||
		save(batch->library, batch->data);

	free(batch->data);
	free(batch);
	return success;
}
