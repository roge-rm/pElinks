#include "../tls_platform.c"
#include "test.h"

int main(void)
{
	unsigned char seed[CE_TLS_SEED_SIZE] = { 1 }, first[CE_TLS_PERSONAL_SIZE], second[CE_TLS_PERSONAL_SIZE];
	DWORD count;
	void *file;

	CHECK(!ce_tls_open_seed(seed));
	file = CreateFile(L"\\app\\pElinks.seed", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	WriteFile(file, seed, sizeof(seed), &count, NULL);
	CloseHandle(file);
	file = ce_tls_open_seed(seed);
	CHECK(file);
	ce_tls_personalise(file, first);
	ce_tls_personalise(file, second);
	CHECK(!memcmp(first, second, sizeof(first)));
	fake_ticks += 1;
	ce_tls_personalise(file, second);
	CHECK(memcmp(first, second, sizeof(first)));
	/* Writing the new seed still starts at the beginning of the file. */
	seed[0] = 2;
	CHECK(ce_tls_replace_seed(file, seed));
	ce_tls_close_file(file);
	CHECK(fake_files[0].size == sizeof(seed) && fake_files[0].data[0] == 2);
	return PASSED();
}
