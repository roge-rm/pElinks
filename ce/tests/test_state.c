#include <windows.h>

#include "browser_state.h"
#include "test.h"

static const WCHAR *slots[] = {
	L"\\My Documents\\pElinks\\settings.0", L"\\My Documents\\pElinks\\settings.1"
};

/* The 0.12.2 format: magic, sequence and FNV-1a checksum, then the data. */
static void write_old(int slot, unsigned int sequence, const char *data, unsigned int size)
{
	struct fake_file *file = &fake_files[slot];
	unsigned int hash = 2166136261U ^ sequence, magic = 0x31534550U, i;

	for (i = 0; i < size; ++i)
		hash = (hash ^ (unsigned char)data[i]) * 16777619U;
	memcpy(file->path, slots[slot], 33 * sizeof(WCHAR));
	file->used = 1;
	memcpy(file->data, &magic, 4);
	memcpy(file->data + 4, &sequence, 4);
	memcpy(file->data + 8, &hash, 4);
	memcpy(file->data + 12, data, size);
	file->size = 12 + size;
}

static void expect(const char *text)
{
	char data[4];

	CHECK(ce_state_read(CE_STATE_SETTINGS, data, 4) && !memcmp(data, text, 4));
}

int main(void)
{
	char data[4] = "keep";
	void *loaded;
	size_t size;

	CHECK(!ce_state_read(CE_STATE_SETTINGS, data, 4) && !memcmp(data, "keep", 4));
	CHECK(!ce_state_exists(CE_STATE_SETTINGS));
	write_old(0, 6, "old0", 4);
	write_old(1, 7, "old1", 4);
	expect("old1");
	CHECK(ce_state_write(CE_STATE_SETTINGS, "new2", 4));
	expect("new2");
	CHECK(!memcmp(fake_find(slots[1])->data + 12, "old1", 4));

	/* A failed write deletes its slot and keeps the last good one. */
	fake_disk_space = 13;
	CHECK(!ce_state_write(CE_STATE_SETTINGS, "new3", 4));
	fake_disk_space = -1;
	CHECK(!fake_find(slots[1]) && !ce_state_damaged(CE_STATE_SETTINGS, 4));
	expect("new2");

	CHECK(ce_state_write(CE_STATE_SETTINGS, "new3", 4));
	fake_find(slots[1])->data[13] ^= 1;
	expect("new2");
	CHECK(ce_state_damaged(CE_STATE_SETTINGS, 4) == CE_STATE_OLDER_COPY);
	CHECK(ce_state_recover(CE_STATE_SETTINGS, 4) && !fake_find(slots[1]));
	expect("new2");
	fake_find(slots[0])->size = 14;
	CHECK(ce_state_damaged(CE_STATE_SETTINGS, 4) == CE_STATE_LOST);
	CHECK(!ce_state_read(CE_STATE_SETTINGS, data, 4));

	/* The sequence wraps and carries over between sizes. */
	write_old(0, 0xffffffffU, "last", 4);
	CHECK(ce_state_write(CE_STATE_SETTINGS, "longer data", 11));
	expect("last");
	loaded = ce_state_load(CE_STATE_SETTINGS, 100, &size);
	CHECK(loaded && size == 11 && !memcmp(loaded, "longer data", 11));
	free(loaded);
	CHECK(!ce_state_load(CE_STATE_SETTINGS, 10, &size));
	CHECK(ce_state_clear(CE_STATE_SETTINGS) && !ce_state_exists(CE_STATE_SETTINGS));
	return PASSED();
}
