#ifndef PELINKS_CE_BROWSER_COOKIE_H
#define PELINKS_CE_BROWSER_COOKIE_H

struct ce_cookie_jar;
struct string;
struct uri;

void ce_cookie_receive(struct ce_cookie_jar **jar, const struct uri *uri, char *headers);
int ce_cookie_add_header(const struct ce_cookie_jar *jar, const struct uri *uri,
			 struct string *headers, int same_origin, int post);
void ce_cookie_free(struct ce_cookie_jar *jar);
struct ce_cookie_jar *ce_cookie_load(void);
int ce_cookie_save(struct ce_cookie_jar *jar, int force);

#endif
