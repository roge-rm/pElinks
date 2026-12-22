#include <windows.h>
#include <winsock.h>
#include <stdlib.h>
#include <string.h>

#include "compat/stdlib_extra.h"
#include "net.h"

#define MAX_DNS_WORKERS 4

struct ce_dns_query {
	HANDLE thread;
	LONG references;
	unsigned long addresses[CE_DNS_ADDRESSES];
	int count;
	int error;
	char host[256];
};

static LONG dns_workers;

#ifdef PELINKS_WINDOWS_MOBILE
int ce_net_startup(void)
{
	WSADATA data;

	return WSAStartup(MAKEWORD(1, 1), &data) == 0;
}
#endif

static void release_query(struct ce_dns_query *query)
{
	if (InterlockedDecrement(&query->references) == 0)
		free(query);
}

static DWORD WINAPI resolve_host(LPVOID parameter)
{
	struct ce_dns_query *query = parameter;
	struct hostent *host = gethostbyname(query->host);

	if (!host) {
		int error = WSAGetLastError();

		if (error)
			query->error = error;
	} else if (host->h_addrtype == AF_INET &&
		   host->h_length == sizeof(query->addresses[0])) {
		char **address = host->h_addr_list;

		while (*address && query->count < CE_DNS_ADDRESSES) {
			memcpy(&query->addresses[query->count++], *address,
			       sizeof(query->addresses[0]));
			++address;
		}
	}

	InterlockedDecrement(&dns_workers);
	release_query(query);
	return 0;
}

struct ce_dns_query *ce_dns_start(const char *host, int *error)
{
	struct ce_dns_query *query;
	size_t length = strlen(host);
	unsigned long address;

	if (!length || length >= sizeof(query->host)) {
		*error = WSAEINVAL;
		return NULL;
	}
	query = calloc(1, sizeof(*query));
	if (!query) {
		*error = WSAENOBUFS;
		return NULL;
	}
	query->references = 1;
	query->error = WSAHOST_NOT_FOUND;
	address = inet_addr(host);
	if (address != INADDR_NONE) {
		query->addresses[0] = address;
		query->count = 1;
		return query;
	}

	/* CE's synchronous resolver can outlive the request that started it. */
	if (InterlockedIncrement(&dns_workers) > MAX_DNS_WORKERS) {
		InterlockedDecrement(&dns_workers);
		free(query);
		*error = WSAEWOULDBLOCK;
		return NULL;
	}
	memcpy(query->host, host, length + 1);
	query->references = 2;
	query->thread = CreateThread(NULL, 0, resolve_host, query, 0, NULL);
	if (!query->thread) {
		*error = GetLastError();
		InterlockedDecrement(&dns_workers);
		free(query);
		return NULL;
	}
	return query;
}

enum ce_net_state ce_dns_result(struct ce_dns_query *query,
			      unsigned long addresses[CE_DNS_ADDRESSES],
			      int *count, int *error)
{
	if (query->thread) {
		DWORD state = WaitForSingleObject(query->thread, 0);

		if (state == WAIT_TIMEOUT)
			return CE_NET_PENDING;
		if (state != WAIT_OBJECT_0) {
			*error = GetLastError();
			return CE_NET_FAILED;
		}
	}
	if (!query->count) {
		*error = query->error;
		return CE_NET_FAILED;
	}
	*count = query->count;
	memcpy(addresses, query->addresses, query->count * sizeof(addresses[0]));
	return CE_NET_READY;
}

void ce_dns_close(struct ce_dns_query *query)
{
	if (!query)
		return;
	if (query->thread)
		CloseHandle(query->thread);
	release_query(query);
}

enum ce_net_state ce_net_connect(unsigned long address, unsigned short port,
				ce_socket *connection, int *error)
{
	struct sockaddr_in endpoint;
	SOCKET handle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	u_long nonblocking = 1;

	*connection = CE_SOCKET_INVALID;
	if (handle == INVALID_SOCKET) {
		*error = WSAGetLastError();
		return CE_NET_FAILED;
	}

	if (ioctlsocket(handle, FIONBIO, &nonblocking) != SOCKET_ERROR) {
		memset(&endpoint, 0, sizeof(endpoint));
		endpoint.sin_family = AF_INET;
		endpoint.sin_port = htons(port);
		endpoint.sin_addr.s_addr = address;
		if (connect(handle, (struct sockaddr *)&endpoint, sizeof(endpoint)) == 0) {
			*connection = handle;
			return CE_NET_READY;
		}
		*error = WSAGetLastError();
		if (*error == WSAEWOULDBLOCK || *error == WSAEINPROGRESS) {
			*connection = handle;
			return CE_NET_PENDING;
		}
	} else {
		*error = WSAGetLastError();
	}
	closesocket(handle);
	return CE_NET_FAILED;
}

enum ce_net_state ce_net_connect_result(ce_socket connection, int *error)
{
	SOCKET handle = (SOCKET)connection;
	fd_set writes, exceptions;
	struct timeval zero = { 0, 0 };
	int length = sizeof(*error);
	int ready;

	FD_ZERO(&writes);
	FD_ZERO(&exceptions);
	FD_SET(handle, &writes);
	FD_SET(handle, &exceptions);
	ready = select(0, NULL, &writes, &exceptions, &zero);
	if (!ready)
		return CE_NET_PENDING;
	if (ready == SOCKET_ERROR ||
	    (FD_ISSET(handle, &exceptions) &&
	     getsockopt(handle, SOL_SOCKET, SO_ERROR, (char *)error, &length) == SOCKET_ERROR)) {
		*error = WSAGetLastError();
		return CE_NET_FAILED;
	}
	if (FD_ISSET(handle, &exceptions)) {
		if (!*error)
			*error = WSAECONNABORTED;
		return CE_NET_FAILED;
	}
	return CE_NET_READY;
}

void ce_net_close(ce_socket connection)
{
	if (connection != CE_SOCKET_INVALID)
		closesocket((SOCKET)connection);
}

int ce_net_poll(ce_socket connection, int interests, int *error)
{
	SOCKET handle = (SOCKET)connection;
	fd_set reads, writes;
	fd_set *read_set = NULL;
	fd_set *write_set = NULL;
	struct timeval zero = { 0, 0 };
	int ready = 0;

	if (interests & CE_NET_READABLE) {
		FD_ZERO(&reads);
		FD_SET(handle, &reads);
		read_set = &reads;
	}
	if (interests & CE_NET_WRITABLE) {
		FD_ZERO(&writes);
		FD_SET(handle, &writes);
		write_set = &writes;
	}
	if (!read_set && !write_set)
		return 0;
	if (select(0, read_set, write_set, NULL, &zero) == SOCKET_ERROR) {
		*error = WSAGetLastError();
		return -1;
	}
	if (read_set && FD_ISSET(handle, read_set))
		ready |= CE_NET_READABLE;
	if (write_set && FD_ISSET(handle, write_set))
		ready |= CE_NET_WRITABLE;
	return ready;
}

int ce_net_read(ce_socket connection, void *data, int length, int *error)
{
	int count = ce_net_poll(connection, CE_NET_READABLE, error);

	if (count <= 0) {
		if (!count)
			*error = WSAEWOULDBLOCK;
		return SOCKET_ERROR;
	}
	count = recv((SOCKET)connection, data, length, 0);
	if (count == SOCKET_ERROR)
		*error = WSAGetLastError();
	return count;
}

int ce_net_write(ce_socket connection, const void *data, int length, int *error)
{
	int count = ce_net_poll(connection, CE_NET_WRITABLE, error);

	if (count <= 0) {
		if (!count)
			*error = WSAEWOULDBLOCK;
		return SOCKET_ERROR;
	}
	count = send((SOCKET)connection, data, length, 0);
	if (count == SOCKET_ERROR)
		*error = WSAGetLastError();
	return count;
}

int ce_net_would_block(int error)
{
	return error == WSAEWOULDBLOCK;
}
