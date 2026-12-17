#ifndef PELINKS_CE_CONFIG_H
#define PELINKS_CE_CONFIG_H

#define CONFIG_OS_WINCE 1
#define CONFIG_UTF8 1
#define CONFIG_CE_OFFLINE 1
#define CONFIG_CE_GZIP 1
#define CONFIG_CSS 1
#define CONFIG_FASTMEM 1
#define CONFIG_SMALL 1

#define SIZEOF_CHAR 1
#define SIZEOF_SHORT 2
#define SIZEOF_INT 4
#define SIZEOF_LONG 4

#define HAVE_STRCHR 1
#define HAVE_MEMMOVE 1
#define HAVE_STRSTR 1
#define HAVE_STDLIB_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_OFF_T 1
#define HAVE_ISDIGIT 1
#define HAVE_STDINT_H 1
#define HAVE_INT32_T 1
#define HAVE_UINT16_T 1
#define HAVE_UINT32_T 1
#define SIZEOF_OFF_T 4

#ifdef CE_PREPROCESS
#include "compat/stdlib_extra.h"
#endif

#define inline __inline
#define NONSTATIC_INLINE

#endif
