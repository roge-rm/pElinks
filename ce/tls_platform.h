#ifndef PELINKS_CE_TLS_PLATFORM_H
#define PELINKS_CE_TLS_PLATFORM_H

#define CE_TLS_SEED_SIZE 48
#define CE_TLS_PERSONAL_SIZE 128
#define CE_TLS_BUNDLE_SIZE_MAX (512UL * 1024)

void ce_tls_adopt_install_seed(void);
void *ce_tls_open_seed(unsigned char seed[CE_TLS_SEED_SIZE]);
/* Fills in the time, ticks and what identifies this device and seed file. */
void ce_tls_personalise(void *file, unsigned char data[CE_TLS_PERSONAL_SIZE]);
int ce_tls_replace_seed(void *file, const unsigned char seed[CE_TLS_SEED_SIZE]);
void *ce_tls_open_bundle(void);
int ce_tls_read_file(void *file, void *data, unsigned long bytes);
int ce_tls_skip_file(void *file, unsigned long bytes);
int ce_tls_rewind_bundle(void *file, unsigned long offset);
unsigned long ce_tls_file_size(void *file);
void ce_tls_close_file(void *file);
unsigned long ce_tls_epoch(unsigned int year, unsigned int month, unsigned int day,
			  unsigned int hour, unsigned int minute, unsigned int second);
unsigned long ce_tls_time(unsigned long *result);
unsigned long ce_tls_ticks(void);

#endif
