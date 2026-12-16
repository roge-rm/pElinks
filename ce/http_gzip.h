#ifndef PELINKS_CE_HTTP_GZIP_H
#define PELINKS_CE_HTTP_GZIP_H

#include "http.h"

enum ce_http_error ce_http_gunzip(const char *input, int length, int limit,
				      char **output, int *size);

#endif
