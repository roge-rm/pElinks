#include "pollen.h"
#include "transport.h"

#include "pollen/pm_plat.h"
#include "pollen/pm_psk.h"

#define POLLEN_LINE_MAX 300
#define POLLEN_SEED_DB "pElinks Pollen Seed"
#define PALM_EPOCH_OFFSET 2082844800UL

enum pollen_phase {
	POLLEN_PAIR,
	POLLEN_SEND,
	POLLEN_REPLY,
	POLLEN_READY
};

struct pollen_link {
	UInt16 netlib;
	NetSocketRef socket;
	enum pollen_phase phase;
	const Char *error;
	pm_psk *psk;
	pm_rand random;
	Boolean tried_read;
	UInt16 sent;
	UInt16 size;
	UInt16 available;
	UInt16 used;
	Char command[POLLEN_LINE_MAX + 1];
	UInt8 reply[128];
	UInt16 tx_end;
	UInt16 tx_start;
	UInt16 write_accepted;
	UInt8 *tx;
};

static Int32 socket_slice(void)
{
	Int32 ticks = SysTicksPerSecond() / 10;

	return ticks > 0 ? ticks : 1;
}

static Boolean would_block(Err error)
{
	return error == netErrWouldBlock || error == netErrTimeout;
}

static Int16 link_failed(struct pollen_link *link, const Char *error)
{
	link->error = error;
	return -1;
}

static Int16 socket_read(struct pollen_link *link, void *buf, UInt16 len)
{
	Err error;
	Int16 count = NetLibReceive(link->netlib, link->socket, buf, len, 0,
				    NULL, NULL, socket_slice(), &error);

	if (count >= 0)
		return count;
	if (error == netErrSocketInputShutdown)
		return 0;
	if (would_block(error))
		return -2;
	return link_failed(link, "The connection to Pollen was interrupted.");
}

static Int16 socket_write(struct pollen_link *link, const void *buf, UInt16 len)
{
	Err error;
	Int16 count = NetLibSend(link->netlib, link->socket, (void *)buf, len, 0,
				 NULL, 0, socket_slice(), &error);

	if (count > 0)
		return count;
	if (count < 0 && would_block(error))
		return -2;
	return link_failed(link, "Could not send data to Pollen.");
}

static long paired_recv(void *ctx, void *buf, unsigned long len)
{
	struct pollen_link *link = ctx;
	Int16 count;

	if (link->tried_read || link->tx_end)
		return PM_PSK_PENDING;
	link->tried_read = true;
	count = socket_read(link, buf, (UInt16)len);
	if (count > 0)
		return count;
	if (count == -2)
		return PM_PSK_PENDING;
	return count == 0 ? PM_ERR_CLOSED : PM_ERR_LOST;
}

static int paired_send(void *ctx, const void *buf, unsigned long len)
{
	struct pollen_link *link = ctx;

	if (len > PM_PSK_SBUF - link->tx_end)
		return PM_ERR_NOMEM;
	MemMove(link->tx + link->tx_end, buf, len);
	link->tx_end += (UInt16)len;
	return PM_OK;
}

static Int16 flush_pair(struct pollen_link *link)
{
	Int16 count;

	if (link->tx_end == 0)
		return 1;
	count = socket_write(link, link->tx + link->tx_start, link->tx_end - link->tx_start);
	if (count <= 0)
		return count == -2 ? 0 : -1;
	link->tx_start += count;
	if (link->tx_start != link->tx_end)
		return 0;
	link->tx_start = link->tx_end = 0;
	return 1;
}

static Int16 paired_failure(struct pollen_link *link, long error)
{
	if (link->error)
		return -1;
	if (error == PM_ERR_PAIR)
		return link_failed(link, "Pollen refused the pairing.");
	if (error == PM_ERR_CLOSED)
		return link_failed(link, "Pollen closed the secure link.");
	return link_failed(link, "Could not secure the link to Pollen.");
}

static Int16 link_read(struct pollen_link *link, void *buf, UInt16 len)
{
	long count;
	Int16 flushed;

	if (!link->psk)
		return socket_read(link, buf, len);
	flushed = flush_pair(link);
	if (flushed <= 0)
		return flushed < 0 ? -1 : -2;
	link->tried_read = false;
	count = pm_psk_read(link->psk, buf, len);
	if (count > 0 || (count == PM_ERR_CLOSED && link->psk->eof))
		return count > 0 ? (Int16)count : 0;
	if (count == PM_PSK_PENDING)
		return -2;
	return paired_failure(link, count);
}

static Int16 link_write(struct pollen_link *link, const void *buf, UInt16 len)
{
	Int16 flushed;
	UInt16 accepted;

	if (!link->psk)
		return socket_write(link, buf, len);
	if (link->write_accepted == 0) {
		accepted = len < PM_PSK_SEND_MAX ? len : PM_PSK_SEND_MAX;
		if (pm_psk_write(link->psk, buf, accepted) != PM_OK ||
		    pm_psk_flush(link->psk) != PM_OK)
			return paired_failure(link, PM_ERR_TLS);
		link->write_accepted = accepted;
	}
	flushed = flush_pair(link);
	if (flushed <= 0)
		return flushed < 0 ? -1 : -2;
	accepted = link->write_accepted;
	link->write_accepted = 0;
	return (Int16)accepted;
}

static const Char *reply_error(const Char *line)
{
	static const struct {
		const Char *code;
		const Char *message;
	} replies[] = {
		{"OFF", "TLS offload is off on Pollen."},
		{"BUSY", "Pollen is busy."},
		{"BADREQ", "Pollen refused the request."},
		{"DNS", "Pollen could not find the host."},
		{"CONNECT", "Pollen could not connect to the host."},
		{"TIMEOUT", "Pollen did not reach the host in time."},
		{"CLOCK", "Set the date and time on Pollen."},
		{"CERT", "Pollen could not verify the site's certificate."},
		{"TLS", "Pollen could not secure the connection to the site."},
		{"NOWIFI", "Pollen is offline."}
	};
	UInt16 i, length;

	if (StrNCompare(line, "ERR ", 4) == 0) {
		line += 4;
		for (i = 0; i < sizeof(replies) / sizeof(replies[0]); ++i) {
			length = StrLen(replies[i].code);
			if (StrNCompare(line, replies[i].code, length) == 0 &&
			    (line[length] == ' ' || line[length] == '\0'))
				return replies[i].message;
		}
	}
	return "Pollen sent an invalid reply.";
}

static Int16 get_reply(struct pollen_link *link)
{
	Int16 count;
	UInt16 i;
	Char value;

	count = link_read(link, link->reply, sizeof(link->reply));
	if (count < 0)
		return count == -2 ? 0 : -1;
	if (count == 0)
		return link_failed(link, "Pollen closed the connection before replying.");
	for (i = 0; i < (UInt16)count; ++i) {
		value = (Char)link->reply[i];
		if (value == '\n' && link->size > 0 && link->command[link->size - 1] == '\r') {
			link->command[link->size - 1] = '\0';
			if (StrCompare(link->command, "OK") != 0)
				return link_failed(link, reply_error(link->command));
			link->used = i + 1;
			link->available = count;
			link->phase = POLLEN_READY;
			return 1;
		}
		if (link->size == POLLEN_LINE_MAX || value == '\0')
			return link_failed(link, "Pollen sent an invalid reply.");
		link->command[link->size++] = value;
	}
	return 0;
}

static Int16 pollen_step(void *opaque)
{
	struct pollen_link *link = opaque;
	Int16 count;
	int result;

	switch (link->phase) {
	case POLLEN_PAIR:
		count = flush_pair(link);
		if (count <= 0)
			return count;
		link->tried_read = false;
		result = pm_psk_handshake(link->psk);
		if (result == PM_PSK_PENDING)
			return 0;
		if (result != PM_OK)
			return paired_failure(link, result);
		link->phase = POLLEN_SEND;
		return 0;

	case POLLEN_SEND:
		/* Flush the paired handshake before queuing the helper command. */
		count = flush_pair(link);
		if (count <= 0)
			return count;
		count = link_write(link, link->command + link->sent, link->size - link->sent);
		if (count <= 0)
			return count == -2 ? 0 : -1;
		link->sent += count;
		if (link->sent == link->size) {
			link->phase = POLLEN_REPLY;
			link->size = 0;
		}
		return 0;

	case POLLEN_REPLY:
		return get_reply(link);

	case POLLEN_READY:
		return 1;
	}
	return -1;
}

static Int16 pollen_read(void *opaque, void *buf, UInt16 len)
{
	struct pollen_link *link = opaque;
	UInt16 count = link->available - link->used;

	if (count == 0)
		return link_read(link, buf, len);
	if (count > len)
		count = len;
	MemMove(buf, link->reply + link->used, count);
	link->used += count;
	return count;
}

static Int16 pollen_write(void *opaque, const void *buf, UInt16 len)
{
	return link_write(opaque, buf, len);
}

static const Char *pollen_error(void *opaque)
{
	return ((struct pollen_link *)opaque)->error;
}

static void pollen_close(void *opaque)
{
	struct pollen_link *link = opaque;

	if (link->psk) {
		if (link->psk->open && link->tx_end == 0) {
			pm_psk_close(link->psk);
			flush_pair(link);
		}
		pm_wipe(link->psk, sizeof(*link->psk));
		MemPtrFree(link->psk);
	}
	if (link->tx) {
		pm_wipe(link->tx, PM_PSK_SBUF);
		MemPtrFree(link->tx);
	}
	pm_wipe(link, sizeof(*link));
	MemPtrFree(link);
}

static Boolean open_pair(struct pollen_link *link, const Char *identity,
			 const UInt8 *key, const Char **error, Boolean *low_memory)
{
	pm_psk_io io;
	UInt8 seed[PM_SEED_LEN];
	UInt32 seed_length;

	link->tx = MemPtrNew(PM_PSK_SBUF);
	if (link->tx)
		link->psk = MemPtrNew(sizeof(*link->psk));
	if (!link->psk || !link->tx) {
		*error = "Not enough memory for the paired Pollen connection.";
		*low_memory = true;
		return false;
	}
	io.recv = paired_recv;
	io.send = paired_send;
	io.ctx = link;
	pm_psk_init(link->psk, &io, &link->random);
	/* Mix the pairing key with the saved state, then advance it before use. */
	seed_length = pm_plat_seed_load(seed, sizeof(seed));
	pm_rand_mix(&link->random, seed, seed_length, key, PALM_POLLEN_KEY_SIZE);
	pm_wipe(seed, sizeof(seed));
	if (pm_rand_refresh(&link->random) != PM_OK) {
		*error = "Could not save the Pollen random seed.";
		return false;
	}
	if (pm_psk_set_key(link->psk, identity, key) != PM_OK) {
		*error = "Enter a valid Pollen pairing.";
		return false;
	}
	/* Use the fast paired mode on 68k devices. */
	pm_psk_set_mode(link->psk, PM_PSK_KE);
	link->phase = POLLEN_PAIR;
	return true;
}

static void *pollen_open(UInt16 netlib, NetSocketRef socket, const Char *host,
			 UInt16 port, const Char **error, Boolean *low_memory)
{
	struct pollen_link *link;
	Char identity[PALM_POLLEN_ID_SIZE], digits[7];
	UInt8 key[PALM_POLLEN_KEY_SIZE];
	UInt16 length = StrLen(host), i;

	if (length == 0 || length > POLLEN_LINE_MAX - 13 || port == 0) {
		*error = "Invalid Pollen destination.";
		return NULL;
	}
	for (i = 0; i < length; ++i) {
		if ((UInt8)host[i] <= ' ' || (UInt8)host[i] >= 127) {
			*error = "Invalid Pollen destination.";
			return NULL;
		}
	}
	link = MemPtrNew(sizeof(*link));
	if (!link) {
		*error = "Not enough memory.";
		*low_memory = true;
		return NULL;
	}
	MemSet(link, sizeof(*link), 0);
	link->netlib = netlib;
	link->socket = socket;
	link->phase = POLLEN_SEND;
	StrIToA(digits, port);
	StrPrintF(link->command, "TLS1 %s %s\r\n", host, digits);
	link->size = StrLen(link->command);
	if (palm_pollen_pairing(identity, key) && !open_pair(link, identity, key, error, low_memory)) {
		pollen_close(link);
		link = NULL;
	}
	pm_wipe(key, sizeof(key));
	return link;
}

Boolean palm_pollen_decode_key(const Char *text, UInt8 *key)
{
	if (pm_b32_key(text, StrLen(text), key) == PM_OK)
		return true;
	pm_wipe(key, PALM_POLLEN_KEY_SIZE);
	return false;
}

unsigned long pm_plat_time(void)
{
	UInt32 now = TimGetSeconds();

	return now >= PALM_EPOCH_OFFSET ? now - PALM_EPOCH_OFFSET : 0;
}

unsigned long pm_plat_entropy(unsigned char *buf, unsigned long len)
{
	UInt32 timing[2];

	timing[0] = TimGetSeconds();
	timing[1] = TimGetTicks();
	if (len > sizeof(timing))
		len = sizeof(timing);
	MemMove(buf, timing, len);
	return len;
}

static DmOpenRef seed_database(Boolean create)
{
	LocalID id = DmFindDatabase(0, POLLEN_SEED_DB);

	if (id == 0 && create &&
	    DmCreateDatabase(0, POLLEN_SEED_DB, 'pEln', 'plsd', false) == errNone)
		id = DmFindDatabase(0, POLLEN_SEED_DB);
	return id == 0 ? NULL : DmOpenDatabase(0, id, create ? dmModeReadWrite : dmModeReadOnly);
}

unsigned long pm_plat_seed_load(unsigned char *buf, unsigned long len)
{
	DmOpenRef db = seed_database(false);
	MemHandle record;
	void *data;
	UInt32 count = 0;

	if (!db)
		return 0;
	record = DmQueryRecord(db, 0);
	if (record && MemHandleSize(record) == len) {
		data = MemHandleLock(record);
		if (data) {
			MemMove(buf, data, len);
			MemHandleUnlock(record);
			count = len;
		}
	}
	DmCloseDatabase(db);
	return count;
}

int pm_plat_seed_save(const unsigned char *buf, unsigned long len)
{
	DmOpenRef db = seed_database(true);
	MemHandle record;
	void *data;
	UInt16 index = 0;
	Err error = dmErrInvalidParam;

	if (!db)
		return PM_ERR_RANDOM;
	record = DmNumRecords(db) == 0 ? DmNewRecord(db, &index, len) : DmGetRecord(db, 0);
	if (record) {
		data = MemHandleSize(record) == len ? MemHandleLock(record) : NULL;
		if (data) {
			error = DmWrite(data, 0, buf, len);
			MemHandleUnlock(record);
		}
		DmReleaseRecord(db, index, error == errNone);
	}
	DmCloseDatabase(db);
	return error == errNone ? PM_OK : PM_ERR_RANDOM;
}

const struct palm_secure_ops palm_pollen_ops = {
	pollen_open, pollen_step, pollen_read, pollen_write, pollen_error, pollen_close
};
