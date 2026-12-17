#ifndef PELINKS_CE_NET_RAS_H
#define PELINKS_CE_NET_RAS_H

#include <windows.h>
#include <ras.h>

struct ce_ras_link {
	HRASCONN connection;
	int owned;
	int hanging_up;
	RASCONNSTATE progress;
};

enum ce_ras_state {
	CE_RAS_IDLE,
	CE_RAS_DIALLING,
	CE_RAS_CONNECTED,
	CE_RAS_DISCONNECTING,
	CE_RAS_FAILED
};

/* Free the returned entries array using free(). */
DWORD ce_ras_profiles(RASENTRYNAME **entries, DWORD *count);
DWORD ce_ras_dial(struct ce_ras_link *link, HWND window, const WCHAR *profile);
enum ce_ras_state ce_ras_check(struct ce_ras_link *link, DWORD *error);
DWORD ce_ras_disconnect(struct ce_ras_link *link);

#endif
