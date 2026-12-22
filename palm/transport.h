#ifndef PELINKS_PALM_TRANSPORT_H
#define PELINKS_PALM_TRANSPORT_H

#include <PalmOS.h>
#include <NetMgr.h>

#define PALM_IO_ERROR (-1)
#define PALM_IO_PENDING (-2)
/* The connection closed without saying the data was complete. Reads only. */
#define PALM_IO_TRUNCATED (-3)

struct palm_secure_ops {
	/*
	 * Low_memory becomes true when more free memory could have helped. It has to stay
	 * valid until close, as step can set it too.
	 */
	void *(*open)(UInt16 netlib, NetSocketRef socket, const Char *host, UInt16 port,
		      const Char **error, Boolean *low_memory);
	/* 1 when ready, 0 while waiting, -1 on error. */
	Int16 (*step)(void *state);
	Int16 (*read)(void *state, void *buf, UInt16 len);
	Int16 (*write)(void *state, const void *buf, UInt16 len);
	const Char *(*error)(void *state);
	void (*close)(void *state);
};

extern const struct palm_secure_ops palm_arm_ops;
extern const struct palm_secure_ops palm_pollen_ops;

#endif
