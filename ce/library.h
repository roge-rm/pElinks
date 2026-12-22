#ifndef PELINKS_CE_LIBRARY_H
#define PELINKS_CE_LIBRARY_H

#define CE_BOOKMARK_LIMIT 24
#define CE_LIBRARY_URL_SIZE 796
#define CE_LIBRARY_TITLE_SIZE 128
#define CE_LIBRARY_PROFILE_SIZE 257

struct ce_library;
struct ce_library_import;

struct ce_library *ce_library_open(void);
void ce_library_close(struct ce_library *library);
unsigned int ce_library_count(const struct ce_library *library);
const char *ce_library_url(const struct ce_library *library, unsigned int index);
const char *ce_library_title(const struct ce_library *library, unsigned int index);
/* An address that is already saved still fits. */
int ce_library_full(const struct ce_library *library, const char *url);
int ce_library_add(struct ce_library *library, const char *url, const char *title);
int ce_library_remove(struct ce_library *library, unsigned int index);
const char *ce_library_profile(const struct ce_library *library);
int ce_library_set_profile(struct ce_library *library, const char *name);

struct ce_library_import *ce_library_import_begin(struct ce_library *library);
/* Returns 1 for a new bookmark, 0 for an existing URL and -1 when full. */
int ce_library_import_add(struct ce_library_import *batch, const char *url, const char *title);
int ce_library_import_end(struct ce_library_import *batch, int commit);

#endif
