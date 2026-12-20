#ifndef PELINKS_CE_BROWSER_STYLES_H
#define PELINKS_CE_BROWSER_STYLES_H

struct ce_http_tls;
struct ce_stylesheets;
struct uri;

struct ce_stylesheets *ce_stylesheets_create(const char *page_url);
void ce_stylesheets_close(struct ce_stylesheets *stylesheets);
void ce_stylesheets_cancel(struct ce_stylesheets *stylesheets);
void ce_stylesheets_stop(struct ce_stylesheets *stylesheets);
int ce_stylesheets_pending(const struct ce_stylesheets *stylesheets);
int ce_stylesheets_step(struct ce_stylesheets *stylesheets, const struct ce_http_tls *tls,
			unsigned long now);
void ce_stylesheets_begin_render(struct ce_stylesheets *stylesheets);
char *ce_stylesheets_get(void *context, struct uri *url, int *length, struct uri **base);

#endif
