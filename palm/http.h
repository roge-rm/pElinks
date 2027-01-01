#ifndef PELINKS_PALM_HTTP_H
#define PELINKS_PALM_HTTP_H

#include <PalmOS.h>

#define PALM_URL_CAPACITY 512
/* A longer urlencoded form doesn't fit in one MemPtrNew block with its NUL. */
#define PALM_POST_LIMIT 65000UL

struct palm_http;
struct article;
Boolean palm_http_is_article(const struct palm_http *request);
Boolean palm_http_select_part(struct palm_http *request, UInt16 part);
struct article *palm_http_take_article(struct palm_http *request);
void palm_http_reader(Boolean enabled);
void palm_http_pollen_raw(Boolean enabled);

enum palm_http_asset {
	PALM_HTTP_PAGE,
	PALM_HTTP_IMAGE,
	PALM_HTTP_STYLESHEET
};

void palm_http_use_pollen(Boolean enabled);
Boolean palm_http_set_proxy(const Char *address);

enum palm_http_state {
	PALM_HTTP_PENDING,
	PALM_HTTP_INPUT,
	PALM_HTTP_DOWNLOAD,
	PALM_HTTP_AUTH,
	PALM_HTTP_DONE,
	PALM_HTTP_FAILED
};

/* The output buffer must not overlap either input. */
Boolean palm_url_resolve(const Char *base, const Char *reference,
			 Char output[PALM_URL_CAPACITY]);

/* Low_memory tells whether more free memory could let it start. */
struct palm_http *palm_http_start(const Char *url, const Char **error, Boolean *low_memory);
/* On success the request takes ownership of the MemPtrNew buffer, here and for multipart. */
struct palm_http *palm_http_start_post(const Char *url, Char *body, UInt32 length, const Char **error);
struct palm_http *palm_http_start_multipart(const Char *url, Char *body, UInt32 length,
					  const Char *content_type, const Char **error);
struct palm_http *palm_http_start_asset(const Char *url, enum palm_http_asset asset,
					const Char **error);
/*
 * A NULL url means the user chose the address, so every cookie for it is sent, also after
 * redirects.
 */
void palm_http_set_origin(struct palm_http *request, const Char *url);
enum palm_http_state palm_http_step(struct palm_http *request);
/*
 * After a page failed because memory ran out, more free memory can let it load. Returns
 * false when it can't, or when loading again would send a form twice.
 */
Boolean palm_http_can_retry(const struct palm_http *request);
void palm_http_retry(struct palm_http *request);
/* Changes each time the connection makes progress. */
UInt32 palm_http_activity(const struct palm_http *request);
void palm_http_close(struct palm_http *request);
Boolean palm_http_download(struct palm_http *request, const Char *path, const Char **error);
/* Fill a PALM_URL_CAPACITY buffer and report whether the file is installable. */
Boolean palm_http_download_path(const struct palm_http *request, Char *path);
const Char *palm_http_saved(const struct palm_http *request);
UInt32 palm_http_downloaded(const struct palm_http *request);
void palm_http_auth_host(const struct palm_http *request, Char host[PALM_URL_CAPACITY]);
Boolean palm_http_auth_encrypted(const struct palm_http *request);
Boolean palm_http_authorize(struct palm_http *request, const Char *user, const Char *password);
void palm_http_clear_auth(void);
void palm_http_private_query(struct palm_http *request);

const Char *palm_http_url(const struct palm_http *request);
const Char *palm_http_body(const struct palm_http *request);
#ifdef PALM_OS5
const Char *palm_http_gemini_input(const struct palm_http *request, Boolean *secret);
#endif
Char *palm_http_take_body(struct palm_http *request);
UInt16 palm_http_length(const struct palm_http *request);
Boolean palm_http_is_html(const struct palm_http *request);
/* The server closed early and gave no length to check the page against. */
Boolean palm_http_incomplete(const struct palm_http *request);
const Char *palm_http_error(const struct palm_http *request);

#endif
