#ifndef EL__OSDEP_SYSTEM_H
#define EL__OSDEP_SYSTEM_H

#if !defined(CONFIG_OS_BEOS) \
     && !defined(CONFIG_OS_DOS) \
     && !defined(CONFIG_OS_OS2) \
     && !defined(CONFIG_OS_RISCOS) \
     && !defined(CONFIG_OS_UNIX) \
     && !defined(CONFIG_OS_WIN32) \
     && !defined(CONFIG_OS_WINCE)

#warning No OS platform defined, maybe config.h was not included

#endif

#include "osdep/beos/overrides.h"
#include "osdep/win32/overrides.h"

#include "osdep/beos/sysinfo.h"
#include "osdep/dos/sysinfo.h"
#include "osdep/os2/sysinfo.h"
#include "osdep/riscos/sysinfo.h"
#include "osdep/unix/sysinfo.h"
#include "osdep/win32/sysinfo.h"

#ifdef CONFIG_OS_WINCE
#define SYSTEM_NAME "Windows CE"
#define SYSTEM_STR "wince"
#define dir_sep(c) ((c) == '/' || (c) == '\\')
#define NO_ASYNC_LOOKUP
#define NO_FG_EXEC
#define NO_FORK_ON_EXIT
#endif

#ifndef HAVE_SA_STORAGE
#define sockaddr_storage sockaddr
#endif

#endif
