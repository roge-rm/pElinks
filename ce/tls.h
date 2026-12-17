#ifndef PELINKS_CE_TLS_H
#define PELINKS_CE_TLS_H

#include "http.h"

extern const struct ce_http_tls ce_http_tls_backend;
extern const struct ce_http_tls ce_gemini_tls_backend;
const char *ce_tls_error_text(int error);
const char *ce_gemini_tls_error_text(int error);
int ce_gemini_clear_pins(void);
void ce_tls_shutdown(void);

#endif
