#ifndef PELINKS_PALM_POLLEN_H
#define PELINKS_PALM_POLLEN_H

#include <PalmOS.h>

#define PALM_POLLEN_HOST "192.168.250.1"
#define PALM_POLLEN_PORT 4443
#define PALM_POLLEN_PAIRED_PORT 4444
#define PALM_POLLEN_ID_SIZE 17
#define PALM_POLLEN_KEY_SIZE 16

struct palm_secure_ops;
extern const struct palm_secure_ops palm_pollen_ops;

UInt16 palm_pollen_port(void);
Boolean palm_pollen_pairing(Char *identity, UInt8 *key);
Boolean palm_pollen_decode_key(const Char *text, UInt8 *key);

#endif
