#ifndef PELINKS_FAKE_NET_H
#define PELINKS_FAKE_NET_H

#include "http.h"

/* What each connection replies with, in order. */
struct fake_reply {
	const char *data;
	/* 0 uses strlen. */
	int length;
	/* TLS ends without a close_notify. */
	int cut_off;
	/* The handshake fails with this error. */
	int tls_error;
};

extern const struct fake_reply *fake_replies;
extern int fake_connections;
extern int fake_read_size;
/* CE_HTTP_DNS, CE_HTTP_CONNECT or CE_HTTP_TLS never finishes. -1 is none. */
extern int fake_stalled;
extern char fake_sent[8][16384];
extern const struct ce_http_tls fake_tls;
void fake_net_reset(const struct fake_reply *replies);

#endif
