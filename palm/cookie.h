#ifndef PELINKS_PALM_COOKIE_H
#define PELINKS_PALM_COOKIE_H

/* Times are UTC seconds since 1904, matching Palm OS. */
unsigned long palm_cookie_now(void);
void palm_cookie_receive(const char *host, unsigned int host_length,
			 const char *path, unsigned int path_length, int secure,
			 const char *value, unsigned long now);
unsigned int palm_cookie_header(char *out, unsigned int capacity,
				const char *host, unsigned int host_length,
				const char *path, unsigned int path_length, int secure,
				int same_origin, int post, unsigned long now);
void palm_cookie_load(unsigned long creator, unsigned short preference, unsigned long now);
void palm_cookie_save(unsigned long creator, unsigned short preference, unsigned long now);
void palm_cookie_forget_saved(unsigned long creator, unsigned short preference);
void palm_cookie_clear(unsigned long creator, unsigned short preference);
void palm_cookie_close(void);

#endif
