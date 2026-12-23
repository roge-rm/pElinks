#ifndef PELINKS_TEST_NETMGR_H
#define PELINKS_TEST_NETMGR_H

#include "PalmOS.h"

typedef Int16 NetSocketRef;
typedef UInt32 NetIPAddr;
typedef UInt32 NetFDSetType;
typedef struct { Int16 family; UInt16 port; NetIPAddr addr; } NetSocketAddrINType;
typedef void NetSocketAddrType;
typedef struct { Int16 onOff; Int16 time; } NetSocketLingerType;
typedef struct { UInt16 addrLen; UInt8 **addrListP; } *NetHostInfoPtr;
typedef struct { UInt8 unused; } NetHostInfoBufType;

enum {
	netErrAlreadyOpen = 1, netErrUserCancel, netErrWouldBlock, netErrTimeout, netErrSocketBusy,
	netErrAlreadyInProgress, netErrSocketAlreadyConnected, netErrSocketInputShutdown
};

#define netDNSMaxDomainName 255
#define netFDSetSize 32
#define netSocketAddrINET 2
#define netSocketTypeStream 1
#define netSocketOptLevelSocket 1
#define netSocketOptSockNonBlocking 1
#define netSocketOptSockLinger 0x80
#define netFDSet(socket, set) (*(set) |= 1U << (socket))
#define netFDIsSet(socket, set) (*(set) >> (socket) & 1)
#define NetHToNS(port) (port)

#define SysLibFind(name, ref) (*(ref) = 1, errNone)
#define NetLibOpen(ref, error) (*(error) = 0, errNone)
#define NetLibClose(ref, immediate) ((void)0)
#define NetLibSocketClose(ref, socket, timeout, error) (stub_close(), *(error) = errNone)
#define NetLibSocketOpen(ref, domain, type, protocol, timeout, error) (*(error) = errNone, 3)
#define NetLibSocketOptionSet(ref, socket, level, option, value, size, timeout, error) \
	(stub_option(option, value), *(error) = errNone, 0)
#define NetLibSelect(ref, width, readable, writable, exceptions, timeout, error) (*(error) = errNone, 1)
#define NetLibGetHostByName(ref, name, buffer, timeout, error) ((NetHostInfoPtr)0)
void stub_option(int option, const void *value);
void stub_close(void);
NetIPAddr NetLibAddrAToIN(UInt16 ref, const Char *name);
Int16 NetLibSocketConnect(UInt16 ref, NetSocketRef socket, void *address, Int16 size, Int32 timeout,
			  Err *error);
Int16 NetLibSend(UInt16 ref, NetSocketRef socket, const void *data, UInt16 size, UInt16 flags,
		 void *to, UInt16 to_size, Int32 timeout, Err *error);
Int16 NetLibReceive(UInt16 ref, NetSocketRef socket, void *data, UInt16 size, UInt16 flags,
		    void *from, UInt16 *from_size, Int32 timeout, Err *error);

#endif
