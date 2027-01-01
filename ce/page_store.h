#ifndef PELINKS_CE_PAGE_STORE_H
#define PELINKS_CE_PAGE_STORE_H

struct ce_page_store;
struct ce_page_store *ce_store_open(void);
int ce_store_write(struct ce_page_store *, const char *bytes, int length);
int ce_store_read(struct ce_page_store *, int offset, char *bytes, int length);
void ce_store_close(struct ce_page_store *);

#endif
