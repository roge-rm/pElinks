#ifndef PELINKS_CE_NET_H
#define PELINKS_CE_NET_H

typedef unsigned long ce_socket;
#define CE_SOCKET_INVALID ((ce_socket)-1)

#ifdef PELINKS_WINDOWS_MOBILE
int ce_net_startup(void);
#endif

#define CE_DNS_ADDRESSES 8
struct ce_dns_query;

enum ce_net_state {
	CE_NET_FAILED = -1,
	CE_NET_PENDING = 0,
	CE_NET_READY = 1
};

enum ce_net_interest {
	CE_NET_READABLE = 1,
	CE_NET_WRITABLE = 2
};

/* Addresses are IPv4 in network byte order. Close also cancels a lookup. */
struct ce_dns_query *ce_dns_start(const char *host, int *error);
enum ce_net_state ce_dns_result(struct ce_dns_query *query,
			      unsigned long addresses[CE_DNS_ADDRESSES],
			      int *count, int *error);
void ce_dns_close(struct ce_dns_query *query);

/* A pending connection is completed by polling ce_net_connect_result. */
enum ce_net_state ce_net_connect(unsigned long address, unsigned short port,
				ce_socket *connection, int *error);
enum ce_net_state ce_net_connect_result(ce_socket connection, int *error);
void ce_net_close(ce_socket connection);

/* Poll returns the ready interests, zero while waiting, or -1 on error.
 * Read and write return a byte count, or -1 with a Winsock error.
 */
int ce_net_poll(ce_socket connection, int interests, int *error);
int ce_net_read(ce_socket connection, void *data, int length, int *error);
int ce_net_write(ce_socket connection, const void *data, int length, int *error);
int ce_net_would_block(int error);

#endif
