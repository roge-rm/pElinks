#include <stdlib.h>
#include <string.h>
#include <raserror.h>

#include "compat/stdlib_extra.h"
#include "net_ras.h"

#define INITIAL_RAS_ENTRIES 8
#define MAX_RAS_ENTRIES 128

static void reset_link(struct ce_ras_link *link)
{
	link->connection = NULL;
	link->hanging_up = 0;
	link->owned = 0;
	link->progress = RASCS_OpenPort;
}

DWORD ce_ras_profiles(RASENTRYNAME **entries, DWORD *count)
{
	DWORD length = INITIAL_RAS_ENTRIES * sizeof(**entries);
	DWORD result;
	RASENTRYNAME *list;

	*entries = NULL;
	*count = 0;
	list = calloc(1, length);
	if (!list)
		return ERROR_NOT_ENOUGH_MEMORY;
	list->dwSize = sizeof(*list);
	result = RasEnumEntries(NULL, NULL, list, &length, count);
	if (result == ERROR_BUFFER_TOO_SMALL && length >= sizeof(*list) &&
	    length <= MAX_RAS_ENTRIES * sizeof(*list)) {
		free(list);
		list = calloc(1, length);
		if (!list)
			return ERROR_NOT_ENOUGH_MEMORY;
		list->dwSize = sizeof(*list);
		result = RasEnumEntries(NULL, NULL, list, &length, count);
	}
	if (result) {
		free(list);
		return result;
	}
	*entries = list;
	return 0;
}

static DWORD existing_connection(const WCHAR *profile, HRASCONN *connection)
{
	RASCONN initial[INITIAL_RAS_ENTRIES];
	RASCONN *list = initial;
	DWORD length = sizeof(initial), count = 0;
	DWORD result;
	DWORD index;

	*connection = NULL;
	memset(initial, 0, sizeof(initial));
	list->dwSize = sizeof(*list);
	result = RasEnumConnections(list, &length, &count);
	if (result == ERROR_BUFFER_TOO_SMALL && length >= sizeof(*list) &&
	    length <= MAX_RAS_ENTRIES * sizeof(*list)) {
		list = calloc(1, length);
		if (!list)
			return ERROR_NOT_ENOUGH_MEMORY;
		list->dwSize = sizeof(*list);
		result = RasEnumConnections(list, &length, &count);
	}
	if (!result) {
		for (index = 0; index < count; ++index) {
			if (!lstrcmpiW(profile, list[index].szEntryName)) {
				*connection = list[index].hrasconn;
				break;
			}
		}
	}
	if (list != initial)
		free(list);
	return result;
}

DWORD ce_ras_dial(struct ce_ras_link *link, HWND window, const WCHAR *profile)
{
	RASDIALPARAMS parameters;
	BOOL password_saved = FALSE;
	DWORD result;
	int length = 0;
	volatile unsigned char *clear = (volatile unsigned char *)&parameters;
	unsigned int i;

	while (length <= RAS_MaxEntryName && profile[length])
		++length;
	if (!length || length > RAS_MaxEntryName)
		return ERROR_INVALID_PARAMETER;
	if (link->connection) {
		DWORD error;

		ce_ras_check(link, &error);
		if (link->owned)
			return ERROR_PORT_ALREADY_OPEN;
		/* A borrowed connection never prevents dialling another profile. */
		reset_link(link);
	}

	result = existing_connection(profile, &link->connection);
	if (result || link->connection)
		return result;

	memset(&parameters, 0, sizeof(parameters));
	parameters.dwSize = sizeof(parameters);
	memcpy(parameters.szEntryName, profile, (length + 1) * sizeof(*profile));
	RasGetEntryDialParams(NULL, &parameters, &password_saved);
	result = RasDial(NULL, NULL, &parameters, (DWORD)-1, window, &link->connection);
	for (i = 0; i < sizeof(parameters); ++i)
		clear[i] = 0;
	link->owned = link->connection != NULL;
	if (result)
		ce_ras_disconnect(link);
	return result;
}

enum ce_ras_state ce_ras_check(struct ce_ras_link *link, DWORD *error)
{
	RASCONNSTATUS status;
	DWORD result;

	*error = 0;
	if (!link->connection)
		return CE_RAS_IDLE;

	memset(&status, 0, sizeof(status));
	status.dwSize = sizeof(status);
	result = RasGetConnectStatus(link->connection, &status);
	if (link->hanging_up) {
		if (!result && status.rasconnstate != RASCS_Disconnected)
			return CE_RAS_DISCONNECTING;
		reset_link(link);
		return CE_RAS_IDLE;
	}
	if (result || status.dwError || status.rasconnstate == RASCS_Disconnected) {
		*error = result ? result : status.dwError;
		if (result || status.rasconnstate == RASCS_Disconnected)
			reset_link(link);
		else
			ce_ras_disconnect(link);
		return CE_RAS_FAILED;
	}
	link->progress = status.rasconnstate;
	return status.rasconnstate == RASCS_Connected ? CE_RAS_CONNECTED : CE_RAS_DIALLING;
}

DWORD ce_ras_disconnect(struct ce_ras_link *link)
{
	DWORD result = 0;

	if (!link->owned) {
		reset_link(link);
	} else if (!link->hanging_up) {
		result = RasHangUp(link->connection);
		if (!result)
			link->hanging_up = 1;
		else if (result == ERROR_INVALID_HANDLE)
			reset_link(link);
	}
	return result;
}
