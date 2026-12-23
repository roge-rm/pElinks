#ifndef PELINKS_TEST_H
#define PELINKS_TEST_H

#include <stdlib.h>
#include "PalmOS.h"

#define CHECK(condition) do { \
	if (!(condition)) { \
		printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
		exit(1); \
	} \
} while (0)

enum stub_end { END_CLEAN, END_CUT, END_WAIT };

/* The next connections get these replies in order. */
void stub_reply(const Char *data, long length, enum stub_end end);
void stub_reset(void);
extern UInt16 stub_pollen_port;
extern Char stub_sent[8][70000];
extern Char stub_hosts[8][256];
extern int stub_connections;
extern int stub_aborts;
/* The free memory a secure connection needs. */
extern UInt32 stub_secure_size;

/* The answer to the next alerts, and what the last one said. */
extern UInt16 stub_answer, stub_alert;
extern int stub_alerts;
extern Char stub_alert_text[2][512];

/* Add a record to the open database as an earlier version would have saved it. */
void stub_add_record(const void *data, UInt32 size);

#endif
