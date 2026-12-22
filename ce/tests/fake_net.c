#include <string.h>

#include "fake_net.h"

const struct fake_reply *fake_replies;
int fake_connections;
int fake_read_size;
int fake_stalled = -1;
char fake_sent[8][16384];
static int position;

void fake_net_reset(const struct fake_reply *replies)
{
	ce_http_disconnect_idle();
	fake_replies = replies;
	fake_connections = 0;
	fake_read_size = 4096;
	fake_stalled = -1;
	memset(fake_sent, 0, sizeof(fake_sent));
}

struct ce_dns_query *ce_dns_start(const char *host, int *error) { return (struct ce_dns_query *)1; }

enum ce_net_state ce_dns_result(struct ce_dns_query *query, unsigned long addresses[CE_DNS_ADDRESSES],
				int *count, int *error)
{
	addresses[0] = 1;
	*count = 1;
	return fake_stalled == CE_HTTP_DNS ? CE_NET_PENDING : CE_NET_READY;
}

void ce_dns_close(struct ce_dns_query *query) { }

enum ce_net_state ce_net_connect(unsigned long address, unsigned short port, ce_socket *connection, int *error)
{
	*connection = ++fake_connections;
	position = 0;
	return fake_stalled == CE_HTTP_CONNECT ? CE_NET_PENDING : CE_NET_READY;
}

enum ce_net_state ce_net_connect_result(ce_socket connection, int *error)
{
	return fake_stalled == CE_HTTP_CONNECT ? CE_NET_PENDING : CE_NET_READY;
}
void ce_net_close(ce_socket connection) { }
/* Idle connections count as closed, so each request gets its own reply. */
int ce_net_poll(ce_socket connection, int interests, int *error) { return 1; }
int ce_net_would_block(int error) { return 0; }

int ce_net_read(ce_socket connection, void *data, int length, int *error)
{
	const struct fake_reply *reply = &fake_replies[connection - 1];
	int total = reply->length ? reply->length : (int)strlen(reply->data);

	if (length > fake_read_size)
		length = fake_read_size;
	if (length > total - position)
		length = total - position;
	memcpy(data, reply->data + position, length);
	position += length;
	return length;
}

int ce_net_write(ce_socket connection, const void *data, int length, int *error)
{
	strncat(fake_sent[connection - 1], data, length);
	return length;
}

static ce_socket secured;

static void *tls_open(ce_socket socket, const char *host, unsigned short port, int *error)
{
	secured = socket;
	return &secured;
}

static enum ce_net_state tls_handshake(void *context, int *error)
{
	if (fake_stalled == CE_HTTP_TLS)
		return CE_NET_PENDING;
	*error = fake_replies[secured - 1].tls_error;
	return *error ? CE_NET_FAILED : CE_NET_READY;
}

static int tls_read(void *context, void *data, int length, int *error)
{
	int count = ce_net_read(secured, data, length, error);

	if (!count && fake_replies[secured - 1].cut_off) {
		*error = -1;
		return CE_HTTP_CUT_OFF;
	}
	return count;
}

static int tls_write(void *context, const void *data, int length, int *error)
{
	return ce_net_write(secured, data, length, error);
}

static void tls_close(void *context) { }

const struct ce_http_tls fake_tls = { tls_open, tls_handshake, tls_read, tls_write, tls_close };
