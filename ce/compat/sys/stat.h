#ifndef PELINKS_SYS_STAT_H
#define PELINKS_SYS_STAT_H
#include <sys/types.h>

#define S_ISDIR(mode) (((mode) & 0170000) == 0040000)
#define S_ISREG(mode) (((mode) & 0170000) == 0100000)

struct stat {
	unsigned int st_mode;
	off_t st_size;
};
#endif
